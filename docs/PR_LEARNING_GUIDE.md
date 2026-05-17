# Apache Doris Nereids 查询优化器 — PR 学习指南

> **仓库：** `~/projects/doris`（master 分支，commit `66dbb85f`）
> **语言：** Java（FE 前端）
> **入手目录：** `fe/fe-core/src/main/java/org/apache/doris/nereids/`
> **生成日期：** 2026-05-17

---

## 0. Doris 架构速览

```
                    SQL
                     │
              ┌──────▼──────┐
              │   Parser     │  ANTLR4 词法/语法分析
              └──────┬──────┘
                     │
              ┌──────▼──────┐
              │  Analyzer    │  绑定列、表、函数 → LogicalPlan
              └──────┬──────┘
                     │
              ┌──────▼──────┐
              │  Rewriter    │  RBO: 300+ 条规则重写
              └──────┬──────┘
                     │
              ┌──────▼──────┐
              │  Optimizer   │  CBO: Cascades 框架搜索最优计划
              └──────┬──────┘
                     │
              ┌──────▼──────┐
              │ Translator   │  Logical → Physical
              └──────┬──────┘
                     │
              ┌──────▼──────┐
              │ Distribute   │  分布式计划切分
              └──────┬──────┘
                     │
              ┌──────▼──────┐
              │  PlanFragment│  → BE (C++) 执行
              └─────────────┘
```

---

## 1. Nereids 优化流水线（来自 NereidsPlanner.java）

```java
// NereidsPlanner.planWithoutLock()
private Plan planWithoutLock(...) {
    // 1. 分析阶段 — 绑定列/表/函数
    analyze(showAnalyzeProcess);

    // 2. RBO 阶段 — 规则重写
    rewrite(showRewriteProcess);

    // 3. MV 预重写
    preMaterializedViewRewrite();

    // 4. CBO 阶段 — Cascades 搜索最优计划
    optimize(showPlanProcess);

    // 5. 从 Memo 中选最优物理计划
    PhysicalPlan physicalPlan = chooseNthPlan(getRoot(), requireProperties, nth);

    // 6. 后处理（ShuffleKeyPruner 等）
    physicalPlan = postProcess(physicalPlan);
}
```

---

## 2. PR #43546 — Nereids 小 SQL 极致优化（⭐ 最推荐入门）

**作者：** @924060929
**合并时间：** 2024-11-10
**改动：** +3627/-1261，323 文件，288 条评论
**链接：** https://github.com/apache/doris/pull/43546

### 2.1 问题

简单查询如 `select date from test.tbl` 在 Nereids 中走了太多不必要的规则匹配和树遍历，优化开销太大。

### 2.2 10 个优化点（逐一对照代码）

#### 优化点 1：减少 Cascades 框架中的 memo 遍历次数

**原理：** 在 CascadesContext 中增加短路逻辑，不需要 CBO 的简单 SQL 直接跳过 Memo 构建。

```java
// CascadesContext.java
// in analyze/rewrite stage, the plan will storage in this field
private Plan plan;
// in optimize stage, the plan will storage in the memo
private Memo memo;

// PR 改动：对简单 SQL，跳过 memo 初始化
public void toMemo() {
    this.memo = new Memo(getConnectContext(), plan);
    // MV 预重写逻辑...
}
```

#### 优化点 2：避免无用的 rule match

**原理：** 在 Rewriter 中给每个 topic 加了前置判断，跳过不适用的规则集。

```java
// Rewriter.java — 带前置条件触发的规则
topic("eliminate join according unique or foreign key",
    // 只有 plan 中有 LogicalJoin 才执行
    cascadesContext -> cascadesContext.rewritePlanContainsTypes(LogicalJoin.class),
    bottomUp(new EliminateJoinByFK()),
    topDown(new EliminateJoinByUnique())
),
```

#### 优化点 3：简化 CascadesContext 的初始化

简单 SQL 不需要完整的 cascades 优化流程。在 `NereidsPlanner.java` 的 `planWithoutLock()` 中，小 SQL 可以提前返回。

#### 优化点 4：减少 Unbound 到 Bound 的转换开销

`UnboundRelation.java` 和 `UnboundStar.java` 中减少重复查找表的次数。

#### 优化点 5：Column Pruning 规则重写（⭐ 核心）

**问题案例：**
```
Project(Filter(Project(OlapScan)))  ← 多余的 Project
```

**优化路径：**
```
ColumnPruning → logicalProject(logicalFilter(logicalProject(localcalOlapScan)))
→ PushDownFilterThroughProject → logicalProject(logicalProject(logicalFilter(localcalOlapScan)))
→ MergeProjects → logicalProject(logicalFilter(localcalOlapScan))  ✅
```

**关键规则：**

```java
// PushDownFilterThroughProject — 将 Filter 下推到 Project 之下
public class PushDownFilterThroughProject extends OneRewriteRuleFactory {
    @Override
    public Rule build() {
        return logicalRewrite(
            PatternTree.of(
                logicalProject().with(
                    logicalFilter().with(any().as("child"))
                )
            ),
            ctx -> {
                LogicalProject<Plan> topProject = ctx.root();
                LogicalFilter<Plan> filter = topProject.child();
                Plan child = filter.child();
                // Project(Filter(child)) → Filter(child) + 调整 Project 表达式
                return transform(...);
            }
        );
    }
}
```

#### 优化点 6：用 for 循环替代 stream API

```java
// Before（慢）
list.stream().filter(x -> x != null).collect(Collectors.toList());

// After（快）
List<T> result = new ArrayList<>();
for (T x : list) { if (x != null) result.add(x); }
```

#### 优化点 7：快速字符串处理

format、split 等高频操作避免不必要的对象创建。

#### 优化点 8：一条 rule 内尽可能合并多个 project

```java
// project(project(oneRowRelation)) → oneRowRelation
// 在 MergeProjectable.java 中
```

#### 优化点 9：复用 ConnectContext 生成 exprId

避免多次 `ConnectContext.get()` 调用。

#### 优化点 10：不重复查表计算 ColumnStatistic

同一表的多个 ColumnStatistic 计算共享缓存。

### 2.3 效果

```sql
explain select date from test.tbl;
-- 21,000 QPS → 32,000 QPS（+52%）

-- 复杂 SQL 优化耗时：11.8s → 2.9s（-75%）
```

### 2.4 学习顺序

1. **NereidsPlanner.java**（1267行）— 先看整体流水线
2. **Rewriter.java**（997行）— 再看规则组织方式（topic 分组）
3. **CascadesContext.java**（618行）— 最后看 Memo/Job 调度

---

## 3. PR #49982 — 常量传播 Constant Propagation

**作者：** @yujun777
**合并时间：** 2025-07-25
**改动：** +3201/-1214，85 文件，236 条评论
**链接：** https://github.com/apache/doris/pull/49982

### 3.1 原始设计

```sql
-- 原始
a = 10 AND a + b > 30
-- 常量传播后
a = 10 AND 10 + b > 30
```

**核心思路：**
1. 遍历 plan tree，收集所有子节点的等式集合（equal sets）和常量统一体
2. 用等式推导出新的等式和常量
3. 用推导结果替换表达式中的 slot 为 literal

### 3.2 讨论中的关键改变

| 阶段 | 讨论内容 | 改变 |
|------|----------|------|
| 初版 | 未处理 LogicalRepeat | 补充 GROUPING SETS 场景 |
| 规则顺序 | 常量传播在谓词下推之前还是之后？ | 调整 Rewriter 中 Rule 顺序 |
| 测试覆盖 | 需要 agg/join/subquery/repeat 测试 | 补充 4 类测试用例 |

### 3.3 最终代码精华

```java
// ConstantPropagation.java（673 行新增）
public class ConstantPropagation extends OneRewriteRuleFactory {
    @Override
    public Rule build() {
        return logicalRewrite(
            PatternTree.of(
                logicalFilter().or(logicalHavingQuantifier()).or(logicalProject())
            ),
            context -> {
                DataTrait.Builder builder = new DataTrait.Builder();
                // 收集子节点的等式和常量
                for (Plan child : context.getPlan().children()) {
                    builder.merge(child.getDataTrait());
                }
                // 用常量替换 slot
                return replaceWithConstants(context.getPlan(), builder.build());
            }
        );
    }
}
```

**关键文件：**
- `fe/fe-core/src/main/java/org/apache/doris/nereids/rules/rewrite/ConstantPropagation.java`（新增 673 行）
- `fe/fe-core/src/main/java/org/apache/doris/nereids/properties/DataTrait.java`（+8）

---

## 4. PR #49096 — SaltJoin + countDistinctSkewRewrite + Window Skew

**作者：** @feiniaofeiafei
**合并时间：** 2025-07-16
**改动：** +4313/-362，136 文件，140 条评论
**链接：** https://github.com/apache/doris/pull/49096

### 4.1 问题

**Join 倾斜：** join 某一侧有倾斜值，单个 reducer 执行极慢。
**Count Distinct 倾斜：** a 的某个值对应 b 的 NDV 极大。

### 4.2 SaltJoin 方案

通过 hint 指定倾斜值：
```sql
select /*+leading(tl shuffle[skew(tl.a(1,2))] tr)*/ *
from tl inner join tr on tl.a=tr.a;
```

对倾斜值加盐，分散到不同节点处理。

### 4.3 最终代码精华

```java
// JoinSkewInfo.java
public class JoinSkewInfo {
    private final List<Expression> skewColumns;
    private final List<List<Expression>> skewValues;
}

// SaltJoin.java
public class SaltJoin extends OneRewriteRuleFactory {
    @Override
    public Rule build() {
        return logicalRewrite(
            logicalJoin().when(ctx -> ctx.getSkewInfo().isPresent()),
            context -> buildSaltedJoin(context.getJoin(), context.getSkewInfo())
        );
    }
}
```

**关键文件：**
- `fe/fe-core/src/main/java/org/apache/doris/nereids/rules/rewrite/SaltJoin.java`（新增）
- `fe/fe-core/src/main/java/org/apache/doris/nereids/rules/rewrite/CountDistinctRewrite.java`（修改）

---

## 5. PR #50895 — MV 物化视图 RBO 阶段预重写

**作者：** @seawinde
**合并时间：** 2025-08-22
**改动：** +8999/-1041，250 文件，254 条评论
**链接：** https://github.com/apache/doris/pull/50895

### 5.1 问题

MV 定义 SQL 和查询 SQL 经过不同 RBO 规则后，plan 结构不一致，导致 CBO 阶段的透明重写失败。

**典型案例：**
```sql
-- MV 定义中 join condition 不可消除
select ... from lineitem left join orders on ...

-- 用户查询中 WHERE 让 EliminateConstHashJoinCondition 消掉了 join 条件
select ... from lineitem left join orders ... where l_shipdate = '2024-01-01';
-- → plan 结构不同 → 透明重写失败
```

### 5.2 解决方案

在 RBO 阶段先做一轮"预重写"，提前对齐 MV 和查询的 plan 结构。

### 5.3 最终代码精华

```java
// Rewriter.java — 新增 pre-RBO 阶段
// 在 CBO 之前统一处理 MV 和查询的结构差异
public class Rewriter {
    // MV 预重写规则集
    public static final List<RewriteJob> MV_PRE_REWRITE_JOBS = ...;
}
```

**关键文件：**
- `fe/fe-core/src/main/java/org/apache/doris/nereids/jobs/executor/Rewriter.java`（核心 227 行新增）

---

## 6. PR #52701 — Virtual Slot Ref 虚拟槽引用

**作者：** @zhiqiang-hhhh
**合并时间：** 2025-07-28
**改动：** +4249/-313，69 文件，161 条评论
**链接：** https://github.com/apache/doris/pull/52701

### 6.1 问题

相同表达式被重复计算：
```sql
select funcC(funcA(colA)), funcB(funcA(colA)) from table;
-- funcA(colA) 算 2 次！
```

### 6.2 方案

1. 优化阶段识别重复表达式
2. 首次计算存为"虚拟列"
3. 后续引用改为读虚拟列（类似 CSE 通用子表达式消除）
4. BE 实现 VirtualColumnIterator

### 6.3 最终代码精华

```java
// FE 侧
public class VirtualSlotRef extends SlotReference {
    private final Expression originalExpression;
    private final int virtualSlotId;
}

// 规则：识别重复表达式并替换为 VirtualSlotRef
public class PushDownVirtualColumnsIntoOlapScan extends OneRewriteRuleFactory {
    ...
}
```

**关键文件：**
- `fe/fe-core/src/main/java/org/apache/doris/nereids/rules/rewrite/PushDownVirtualColumnsIntoOlapScan.java`（新增）

---

## 7. PR #60572 — AGG Shuffle Key 选择优化

**作者：** @feiniaofeiafei
**合并时间：** 2026-04-16
**改动：** +3586/-357，48 文件，119 条评论
**链接：** https://github.com/apache/doris/pull/60572

### 7.1 问题

Hash shuffle 对 shuffle key 每行计算 hash，字符串列越多开销越大。

### 7.2 ShuffleKeyPruner 三步策略

```
前提检查 → 优先单列裁剪 → 热点均衡检查
(列统计信息)    (数值>日期>字符串)   (数据分布均匀)
```

### 7.3 最终代码精华

```java
// ShuffleKeyPruner.java（559 行新增）
public class ShuffleKeyPruner {
    public List<Expression> prune(
        List<Expression> originalKeys,
        Map<Expression, ColumnStats> colStats
    ) {
        // 1. 按类型优先级排序
        List<Expression> candidates = originalKeys.stream()
            .sorted(Comparator.comparing(this::typePriority))
            .collect(toList());
        // 2. 逐个尝试移除
        for (int i = candidates.size() - 1; i >= 0; i--) {
            List<Expression> pruned = new ArrayList<>(candidates);
            pruned.remove(i);
            if (ShuffleKeyPruneUtils.isSafeToPrune(pruned, colStats)) {
                candidates = pruned;
            }
        }
        return candidates;
    }
}
```

**关键文件：**
- `fe/fe-core/src/main/java/org/apache/doris/nereids/processor/post/ShuffleKeyPruner.java`（新增 559 行）
- `fe/fe-core/src/main/java/org/apache/doris/nereids/properties/ShuffleKeyPruneUtils.java`（新增 279 行）
- `fe/fe-core/src/main/java/org/apache/doris/nereids/processor/post/RecomputePhysicalPropertiesPostProcessor.java`（新增 71 行）

---

## 8. PR #60513 — MOR 表谓词下推控制

**作者：** @dataroaring
**合并时间：** 2026-03-16
**改动：** +1047/-6，20 文件，106 条评论
**链接：** https://github.com/apache/doris/pull/60513

### 8.1 问题

MOR 表 value 列有倒排索引，但 value 谓词不下推到存储层，索引无法利用。

### 8.2 双层谓词设计

1. **ColumnPredicate（存储层）：** 按 segment 下推，利用倒排索引/zone map/bloom filter
2. **VExpr（计算层）：** 保留在 conjuncts 作为 merge 后安全网

### 8.3 最终代码精华

```java
// SessionVariable.java
public class SessionVariable {
    // enable_mor_value_predicate_pushdown_tables
    // 支持 db.table, table, 或 * 通配符
    private String morValuePredicatePushdownTables = "";

    public boolean shouldPushdownMorPredicate(String dbName, String tableName) {
        // 匹配逻辑：db.table > table > *
    }
}
```

---

## 9. PR #61495 — Bucketed Agg Operator

**合并时间：** 2026-03-18
**改动：** 86 条评论
**链接：** https://github.com/apache/doris/pull/61495

### 9.1 问题

Bucketed 表的 group by key 和 bucket key 一致时，可以做局部聚合减少 shuffle。

### 9.2 方案

新增 `PhysicalBucketedAggregate` 执行计划节点。

---

## 10. PR #57204 — 复杂类型列裁剪

**合并时间：** 2025-10-21
**改动：** 159 条评论
**链接：** https://github.com/apache/doris/pull/57204

### 10.1 问题

读取 STRUCT/ARRAY/MAP 列时，即使只访问嵌套字段一部分，也读取整个列。

### 10.2 方案

实现复杂类型列裁剪——只读取被查询引用的嵌套字段。

---

## 附录 A：入手路径

### Step 1：克隆仓库 ✅ 已完成

```bash
cd ~/projects/doris
git checkout master  # 当前分支
```

### Step 2：IDE 项目

用 IntelliJ IDEA 打开 `fe/` 目录作为 Maven 项目。

⚠️ **注意：** 完整编译需要 Doris toolchain（thrift/protobuf 等，需先运行 `sh build.sh` 下载 ~10GB 依赖）。学习 PR 代码只需看 Java 源码，不需要编译。如果只想看代码不编译，IDE 可直接导入 `fe/` 目录。

如果需要编译：
```bash
cd ~/projects/doris
# 先下载 toolchain（需要约 10GB 磁盘和时间）
sh build.sh
# 然后编译 FE
cd fe && mvn compile -DskipTests
```

### Step 3：先看 #43546 核心文件

| 文件 | 行数 | 学习重点 |
|------|------|----------|
| `NereidsPlanner.java` | 1267 | 整体流水线：parse → analyze → rewrite → optimize |
| `Rewriter.java` | 997 | 规则组织方式：topic 分组、规则执行顺序 |
| `CascadesContext.java` | 618 | Memo 管理、Job 调度、上下文复用 |

### Step 4：跑 Nereids UT

```bash
cd ~/projects/doris/fe
mvn test -pl fe-core -Dtest="*Nereids*"
```

### Step 5：理解规则系统

在 `Rewriter.java` 中搜索：
- `topic("...")` — 规则分组
- `topDown(...)` — 自顶向下遍历
- `bottomUp(...)` — 自底向上遍历
- `custom(RuleType.XXX, ...)` — 自定义触发条件
- `when(...)` — 前置条件判断

---

## 附录 B：关键术语表

| 术语 | 含义 |
|------|------|
| Nereids | Doris 新一代查询优化器（基于 Cascades 框架） |
| RBO | Rule-Based Optimization（基于规则的优化） |
| CBO | Cost-Based Optimization（基于代价的优化） |
| Memo | Cascades 框架中的记忆化结构，存储等价计划 |
| Group | Memo 中的组，包含等价的物理/逻辑计划 |
| GroupExpression | Group 中的一个具体计划表达式 |
| Rule | 重写规则，将一个 plan 模式转换为另一个 |
| CascadesContext | 优化器运行的上下文环境 |
| PhysicalProperties | 物理属性（分布、排序、分区等） |
| MV | Materialized View（物化视图） |
| MOR | Merge-On-Read（读时合并表） |
| Slot | 列/字段的抽象表示 |
| UnboundRelation | 未绑定的表引用（解析前） |

---

## 附录 C：PR 快速参考表

| PR | 标题 | 评论 | 文件 | 难度 |
|----|------|------|------|------|
| #43546 | 小 SQL 优化 | 288 | 323 | ⭐⭐ |
| #49982 | 常量传播 | 236 | 85 | ⭐⭐ |
| #49096 | SaltJoin + 倾斜重写 | 140 | 136 | ⭐⭐⭐ |
| #50895 | MV RBO 预重写 | 254 | 250 | ⭐⭐⭐ |
| #52701 | Virtual Slot Ref | 161 | 69 | ⭐⭐ |
| #60572 | Shuffle Key 裁剪 | 119 | 48 | ⭐⭐⭐ |
| #60513 | MOR 谓词下推 | 106 | 20 | ⭐⭐ |
| #61495 | Bucketed Agg | 86 | - | ⭐⭐ |
| #57204 | 复杂类型列裁剪 | 159 | - | ⭐⭐ |
| #22442 | Delete Predicate V2 | 103 | - | ⭐⭐ |

---

*最后更新：2026-05-17*
