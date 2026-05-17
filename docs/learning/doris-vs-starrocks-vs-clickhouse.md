# Apache Doris vs StarRocks vs ClickHouse: MPP Engine Comparison

## Origins & Architecture

| Aspect | Apache Doris | StarRocks | ClickHouse |
|--------|-------------|-----------|------------|
| Origin | Forked from Druid (Baidu, 2017); Apache TLP 2022 | Forked from Doris (2020); Apache-2.0 | Created by Yandex (2016); ClickHouse Inc. |
| Architecture | FE (metadata/planning) + BE (storage/compute) | FE + BE (same model as Doris) | Single binary per node; Keeper for coordination |
| Query Engine | Cascades-style CBO (rewritten in 3.0) | CBO from inception; aggressive vectorization | Vectorized engine with LLVM JIT |
| Storage | Columnar; Aggregate/Unique/Duplicate Key models | Columnar; Primary Key/Aggregate/Duplicate models | MergeTree family; LSM-style with background merges |
| Language | Java (FE) + C++ (BE) | Java (FE) + C++ (BE) | C++ only |
| Protocol | MySQL-compatible | MySQL-compatible | Native protocol + HTTP; limited MySQL compat |

**Key implication:** Doris and StarRocks share lineage and architecture (FE+BE split, MySQL protocol). ClickHouse has a simpler deployment (no Java, no separate FE) but a less mature optimizer for complex joins.

---

## Query Performance

### TPC-H (SF100, 22 queries)

| Database | Cold | Warm | Notes |
|----------|------|------|-------|
| StarRocks 3.x | ~40-60s | ~20-35s | Best published numbers; mature CBO + pipeline |
| Doris 3.x | ~50-80s | ~25-45s | 3.0 narrowed gap significantly |
| ClickHouse 24.x | ~60-120s | varies | Fast on single-table; struggles on multi-way joins |

### SSB (SF100, 13 queries)

| Database | Warm | Notes |
|----------|------|-------|
| StarRocks 3.x | ~2-5s | Optimized for star joins with colocation |
| Doris 3.x | ~3-8s | Colocation group feature for join locality |
| ClickHouse 24.x | ~3-6s | Excellent on SSB (limited joins) |

### TPC-DS (SF100, 99 queries)

| Database | Time | Notes |
|----------|------|-------|
| StarRocks 3.x | ~400-700s | Handles complex nested queries well |
| Doris 3.x | ~500-900s | CBO improvements in 3.0 brought it closer |
| ClickHouse 24.x | ~1000-2000s+ | Many queries unsupported or need rewrite |

**Relative ordering:** StarRocks >= Doris > ClickHouse for complex joins; ClickHouse >= StarRocks >= Doris for single-table aggregations.

---

## Detailed Feature Comparison

### Real-Time Analytics & Ingestion

| Aspect | Doris | StarRocks | ClickHouse |
|--------|-------|-----------|------------|
| Data freshness | Sub-second | Sub-second | ~1-3 seconds |
| Streaming | Stream/Routine Load, Kafka, Pulsar, Flink CDC | Stream/Routine Load, Kafka, Flink CDC | Kafka Engine, async inserts |
| UPSERT | Unique Key (merge-on-read) | Primary Key model | Limited (ReplacingMergeTree) |
| Ingestion rate | 3-5M rows/s/node | 5-10M rows/s/node | 5-20M rows/s/node (bulk) |

ClickHouse leads on raw bulk ingestion but requires careful batching. Doris/StarRocks handle high-concurrency small-batch loads and CDC/upserts better.

### Concurrency

| Database | Capacity | Notes |
|----------|----------|-------|
| Doris | 100-1000+ | FE-layer resource management, workload groups |
| StarRocks | 100-1000+ | Workload groups, resource isolation |
| ClickHouse | 50-200 complex; thousands simple | Simple queries scale well; complex queries consume more resources |

### Data Lake Integration

| Aspect | Doris | StarRocks | ClickHouse |
|--------|-------|-----------|------------|
| External catalogs | Hive, Iceberg, Hudi, Delta, ES, JDBC | Hive, Iceberg, Hudi, Delta, ES, JDBC | S3, HDFS (table functions only) |
| Query federation | Multi-catalog joins with pushdown | Multi-catalog joins with CBO stats | Limited cross-source optimization |
| Lakehouse mode | Dedicated mode (3.0) | External table mode with MV caching | S3/HDFS table functions only |
| MV on lake data | Supported | Async MV with refresh | Per-table MV only |

Doris and StarRocks have a clear advantage for lakehouse architectures.

### Ease of Use

| Aspect | Doris | StarRocks | ClickHouse |
|--------|-------|-----------|------------|
| Deployment | FE + BE; single-node possible | FE + BE; similar | Single binary; simplest |
| SQL dialect | MySQL | MySQL | Custom (non-standard in places) |
| Community | Large; strong in China | Large; growing globally | Very large globally |
| Cloud | SelectDB Cloud | StarRocks Cloud | ClickHouse Cloud (most mature) |

---

## Scenario Recommendations

### ClickHouse Excels
- Single-table aggregations, wide-table analytics
- Maximum raw ingestion throughput (bulk)
- Log analytics, observability, clickstream
- Simplest deployment (single binary, no Java)
- Cost efficiency for simple dashboards

### ClickHouse Falls Short
- Complex multi-table joins (degrades beyond 3-4 tables)
- Real-time UPSERTs and CDC
- Federated queries across data lake sources
- Multi-tenancy and resource governance

### StarRocks Excels
- Complex analytical queries with many joins
- Sub-second ad-hoc BI dashboards
- Real-time CDC + upserts
- Data lakehouse with multi-catalog joins
- Maximum published benchmark performance

### StarRocks Falls Short
- Simplest deployment (two components vs ClickHouse's one)
- Global brand recognition (smaller than ClickHouse)
- Mature cloud ecosystem (newer than ClickHouse Cloud)

### Doris Excels
- Balanced performance across query types
- Real-time data warehouse with upserts (Unique Key model)
- Data lakehouse with external catalogs
- MySQL ecosystem compatibility
- Apache governance (vendor-neutral, no single company controlling roadmap)
- Best cost-performance balance (80-90% of StarRocks with simpler tuning)

### Doris Falls Short
- Absolute maximum query performance (StarRocks leads, but gap is narrowing in 3.0)
- Global brand recognition (less known in Western markets than ClickHouse)

---

## Architecture Explains Performance

| Why | Explanation |
|-----|-------------|
| ClickHouse fast on single-table | LLVM JIT + SIMD + columnar storage optimized for wide-table scans |
| ClickHouse weak on joins | No CBO; hash join implementation less optimized; no colocation |
| Doris/StarRocks strong on joins | CBO chooses optimal join order; colocation groups keep related data on same BE |
| StarRocks faster than Doris (historically) | Invested in CBO earlier; more aggressive vectorized pipeline from start |
| Doris catching up | 3.0 CBO rewrite + pipeline execution closed most of the gap |
| Doris/StarRocs better for CDC | Tablet-based compaction model handles small frequent updates gracefully |
| ClickHouse struggles with updates | MergeTree part proliferation; ALTER UPDATE is slow and blocking |

---

## Summary Matrix

| Priority | Recommended Choice |
|----------|-------------------|
| Maximum join performance | StarRocks or Doris 3.0 |
| Single-table speed, log analytics | ClickHouse |
| Real-time CDC + upserts | Doris or StarRocks |
| Data lakehouse | Doris or StarRocks |
| Simplest deployment | ClickHouse |
| Largest ecosystem | ClickHouse |
| Vendor-neutral governance | Doris |
| Best MySQL compatibility | Doris or StarRocks |
| Balanced all-around | Doris 3.0 or StarRocks 3.x |

> **Note:** Benchmark numbers are hardware-dependent and should be verified on your own infrastructure. Vendor-published benchmarks tend to be optimistic.

---

## Operational Comparison: Operators, Monitoring, Auto-Recovery, Orchestration

This section covers the operational aspects that matter in production: Kubernetes operators, monitoring (Prometheus/OpenMetrics), auto-recovery mechanisms, and orchestration complexity.

### 1. Kubernetes Operators

#### Architecture: How Each Operator Works

```
Doris Operator (apache/doris-operator):
                                          StarRocks Operator (StarRocks/starrocks-kubernetes-operator):
┌─────────────────────────┐               ┌─────────────────────────┐
│  DorisCluster CRD       │               │  StarRocksCluster CRD   │
│  ├── feSpec             │               │  ├── starrocksFeSpec    │
│  ├── beSpec             │               │  ├── starrocksBeSpec    │
│  ├── cnSpec (optional)  │               │  └── feConfig/beConfig  │
│  └── searchSpec (FES)   │               │                       │
│                         │               │                       │
│  Controller reconciles: │               │  Controller reconciles: │
│  1. Create FE Stateful  │               │  1. Create FE Stateful  │
│  2. Wait FE leader      │               │  2. Wait FE leader      │
│  3. Create BE Stateful  │               │  3. Create BE Stateful  │
│  4. Register BE to FE   │               │  4. Register BE to FE   │
│  5. Setup Services      │               │  5. Setup Services      │
└─────────────────────────┘               └─────────────────────────┘

ClickHouse Operator (ClickHouse/clickhouse-operator by Altinity):
┌─────────────────────────┐
│  ClickHouseInstallation │
│  └── ClickHouseCluster  │
│      ├── shards         │
│      └── replicas       │
│                         │
│  Controller reconciles: │
│  1. Create StatefulSets │
│     per shard/replica   │
│  2. Configure Keeper    │
│  3. Setup ConfigMaps    │
│  4. Manage Config reload│
└─────────────────────────┘
```

#### Operator Comparison

| Aspect | Doris | StarRocks | ClickHouse |
|--------|-------|-----------|------------|
| **Repository** | `apache/doris-operator` | `StarRocks/starrocks-kubernetes-operator` | `ClickHouse/clickhouse-operator` (Altinity) |
| **CRD** | `DorisCluster` | `StarRocksCluster` | `ClickHouseInstallation` / `ClickHouseCluster` |
| **Maturity** | Moderate - official Apache project | Moderate - official StarRocks project | High - maintained by Altinity, widely adopted |
| **Features** | FE/BE lifecycle, CN (cloud native) scaling, config management, auto-registration | FE/BE lifecycle, HPA support, config management, auto-registration | Sharding, replication, backup, ConfigMap management, ZooKeeper/Keeper setup |
| **HPA (Horizontal Pod Autoscaling)** | Limited | Supported for BE/CN | Supported |
| **Version Upgrade** | Rolling upgrade (FE then BE) | Rolling upgrade | Rolling upgrade with canary |
| **Backup/Restore** | Manual (via kubectl exec) | Manual | Built-in backup operator integration |
| **Community Activity** | Growing (Chinese companies driving) | Growing | Very active (Altinity + global community) |

#### Key Implementation: Doris Operator Reconciliation

The Doris operator follows this reconciliation loop (Go-based controller):

```
Reconcile()
  -> Get DorisCluster CRD
  -> Check FE status:
    -> if no FE: create FE StatefulSet
    -> if FE exists: check leader election (BDB JE quorum)
    -> wait for FE leader ready
  -> Check BE status:
    -> if BE not registered: create BE StatefulSet
    -> register BE with FE via FE admin API
  -> Check CN status (cloud-native mode):
    -> create CN StatefulSet if needed
  -> Update Status subresource
  -> Requeue if not converged
```

**Why Doris's operator is moderate:** The operator handles the basic lifecycle (create, scale, delete) but lacks advanced features like automated backup/restore, canary upgrades, and sophisticated HPA. The StarRocks operator is similar in scope. ClickHouse's operator is more mature due to Altinity's investment.

---

### 2. Monitoring: Prometheus & OpenMetrics

#### Metrics Architecture

```
Doris Metrics:
                                      
  FE (port 8030/metrics)              BE (port 8040/metrics)
  ├── /metrics?type=prometheus        ├── /metrics?type=prometheus
  │   ├── doris_fe_* (gauge/counter)  │   ├── doris_be_* (gauge/counter)
  │   ├── jvm_* (heap, gc, threads)   │   ├── jvm_* (FE JVM stats)
  │   ├── node_info                   │   ├── system_* (CPU, memory, disk, IO)
  │   ├── workload_group_*            │   ├── segment_read_total
  │   └── table_data_size_*           │   ├── compaction_* (running, pending, failed)
  │                                   │   ├── load_* (rows, bytes, duration)
  ├── /metrics?type=json              │   ├── query_* (scan bytes, rows)
  │                                   │   └── tablet_* (version, compaction score)
  └── /metrics?type=core
                                      Prometheus Scrape Config:
                                      - job_name: 'doris-fe'
                                        metrics_path: '/metrics?type=prometheus'
                                      - job_name: 'doris-be'
                                        metrics_path: '/metrics?type=prometheus'
```

#### Key Code: Prometheus Metrics Export

**BE side** -- [metrics_action.cpp](../../be/src/service/http/action/metrics_action.cpp):

```cpp
void MetricsAction::handle(HttpRequest* req) {
    const std::string& type = req->param("type");
    if (type == "core") {
        str = _metric_registry->to_core_string();
    } else if (type == "json") {
        str = _metric_registry->to_json(with_tablet == "true");
    } else {
        str = _metric_registry->to_prometheus(with_tablet == "true");  // default format
    }
    req->add_output_header(HttpHeaders::CONTENT_TYPE, "text/plain; version=0.0.4");
    HttpChannel::send_reply(req, str);
}
```

**FE side** -- [PrometheusMetricVisitor.java](../../fe/fe-core/src/main/java/org/apache/doris/metric/PrometheusMetricVisitor.java):

```java
// Outputs standard Prometheus text format:
// # HELP doris_fe_job_load_broker_cost_ms doris_fe_job_load_broker_cost_ms
// # TYPE doris_fe_job_load_broker_cost_ms gauge
// doris_fe_job{job="load", type="mini", state="pending"} 0

@Override
public void visit(String prefix, Metric metric) {
    final String fullName = prefix + metric.getName();
    if (!metricNames.contains(fullName)) {
        sb.append(HELP).append(fullName).append(" ").append(metric.getDescription()).append("\n");
        sb.append(TYPE).append(fullName).append(" ").append(metric.getType().name().toLowerCase()).append("\n");
        metricNames.add(fullName);
    }
    // Labels: {key="value", key2="value2"}
    if (!labels.isEmpty()) {
        sb.append("{");
        List<String> labelStrs = labels.stream()
            .map(l -> l.getKey() + "=\"" + l.getValue() + "\"")
            .collect(Collectors.toList());
        sb.append(Joiner.on(", ").join(labelStrs));
        sb.append("}");
    }
    sb.append(" ").append(metric.getValue().toString()).append("\n");
}
```

**BE metrics categories** -- [doris_metrics.h](../../be/src/common/metrics/doris_metrics.h):

```cpp
class DorisMetrics {
    // Query metrics
    IntCounter* fragment_requests_total;
    IntCounter* query_scan_bytes;
    IntCounter* query_scan_rows;

    // Load metrics
    IntCounter* push_requests_success_total;
    IntCounter* load_rows;
    IntCounter* load_bytes;
    IntCounter* stream_load_txn_commit_request_total;
    IntCounter* routine_load_consume_bytes;

    // Compaction metrics
    IntCounter* base_compaction_request_total;
    IntCounter* cumulative_compaction_request_total;
    IntGauge* tablet_cumulative_max_compaction_score;
    IntGauge* tablet_base_max_compaction_score;

    // System metrics
    IntGauge* process_thread_num;
    IntGauge* process_fd_num_used;
    IntGauge* memory_pool_bytes_total;

    // Cache metrics
    UIntGauge* query_cache_memory_total_byte;

    // Memory tracking (per subsystem)
    UIntGauge* compaction_mem_consumption;
    UIntGauge* load_mem_consumption;
    UIntGauge* query_mem_consumption;
};
```

#### Monitoring Comparison

| Aspect | Doris | StarRocks | ClickHouse |
|--------|-------|-----------|------------|
| **Prometheus endpoint** | `/metrics?type=prometheus` (FE:8030, BE:8040) | `/metrics` (FE:8030, BE:8040) | `/metrics` (port 9363 or main HTTP port) |
| **OpenMetrics compliant** | Partially (Prometheus text format, not full OpenMetrics) | Partially (same as Doris) | Yes (full OpenMetrics support) |
| **Metric types** | Gauge, Counter, Histogram (quantiles: p75, p95, p98, p99, p999) | Gauge, Counter, Histogram | Gauge, Counter, Histogram |
| **JVM metrics** | Yes (heap, GC, threads via JMX) | Yes (same as Doris) | N/A (no JVM) |
| **System metrics** | Yes (CPU, memory, disk, FD, threads) | Yes (same as Doris) | Yes (OS-level via internal) |
| **Grafana dashboards** | Community-provided (basic) | Community-provided (similar to Doris) | Official, very comprehensive |
| **Tracing** | Limited (slow query log, profile) | Limited (query profile) | Yes (OpenTelemetry integration) |
| **Alerting rules** | Community-provided (basic) | Community-provided | Official, comprehensive |
| **Metric cardinality** | Moderate (labels by table, BE, job type) | Moderate (same as Doris) | Can be high (many per-table/per-partition metrics) |

#### Why ClickHouse Wins on Monitoring

1. **OpenMetrics compliance:** ClickHouse's `/metrics` endpoint follows the OpenMetrics spec fully, including `CONTENT_TYPE: application/openmetrics-text; version=1.0.0`.
2. **Grafana integration:** Official Grafana dashboards with pre-built alerts for every important metric.
3. **Tracing:** ClickHouse supports OpenTelemetry tracing natively, while Doris/StarRocks rely on slow query logs and profile analysis.
4. **Maturity:** Years of production use by large companies (Cloudflare, Uber) means the monitoring story is battle-tested.

**Doris's monitoring is adequate** for most production scenarios: Prometheus scraping works out of the box, JVM metrics are exposed, and system metrics are collected. But it lacks the polish and comprehensiveness of ClickHouse's offering.

---

### 3. Auto-Recovery

#### Doris Auto-Recovery Architecture

```
FE Heartbeat Detection (every 5 seconds):
    |
    v
[FrontendServiceImpl.heartbeat()]
    ├── BE sends heartbeat to FE every 5s
    ├── FE tracks last_heartbeat_time per BE
    └── If heartbeat missed for N intervals:
        -> Backend.isAlive = false
        -> trigger TabletChecker
    |
    v
[TabletChecker] -- runs every 20 seconds (Config.tablet_check_interval_ms)
    ├── Iterate all databases and tables
    ├── For each tablet, check health:
    │   ├── REPLICA_MISSING: not enough replicas
    │   ├── REPLICA_RELOCATING: replica being cloned
    │   ├── REPLICA_BAD: replica is corrupted
    │   ├── REPLICA_MISSING: replica version is behind
    │   └── REPLICA_REDUNDANT: too many replicas (after BE addition)
    ├── Calculate priority based on:
    │   ├── Number of missing replicas
    │   ├── Table importance
    │   └── BE load
    └── Add unhealthy tablets to TabletScheduler queue
    |
    v
[TabletScheduler] -- processes tablet repair queue
    ├── DECOMMISSION priority: BE being removed, replicate all tablets
    ├── HIGH priority: tablet has only 1 replica
    ├── MEDIUM priority: tablet has < replication_factor replicas
    ├── LOW priority: tablet balance (rebalancing after BE add/remove)
    |
    ├── For each scheduled tablet:
    │   -> Select source replica (healthy replica with latest version)
    │   -> Select destination BE (based on load, tags, disk space)
    │   -> Create CloneTask
    │   -> Send to destination BE via AgentTaskExecutor
    │
    v
[BE: CloneTask execution]
    ├── Clone tablet data from source BE
    ├── Apply rowsets to local storage
    ├── Report completion to FE
    └-> FE marks replica as HEALTHY
    |
    v
[TabletBalancer] -- background load balancing
    ├── Monitor BE disk usage ratio
    ├── Monitor tablet distribution across BEs
    └── Create migration tasks if imbalance detected
```

#### Key Code: TabletChecker Health Detection

From [TabletChecker.java](../../fe/fe-core/src/main/java/org/apache/doris/clone/TabletChecker.java):

```java
public class TabletChecker extends MasterDaemon {
    // Runs periodically (default 20s interval)
    @Override
    public void runAfterReady() {
        // Iterate all databases
        for (Database db : allDatabases) {
            for (OlapTable table : db.getTables()) {
                for (Partition partition : table.getPartitions()) {
                    for (MaterializedIndex index : partition.getSubPartitions()) {
                        for (Tablet tablet : index.getTablets()) {
                            TabletHealth health = tablet.getTabletHealth(
                                tablet.getReplicas(), replicaAlloc);
                            
                            // Check tablet status
                            switch (health.status) {
                                case REPLICA_MISSING:
                                    // Not enough healthy replicas
                                    tabletScheduler.addTablet(
                                        new TabletSchedCtx(
                                            Type.REPAIR,
                                            tablet,
                                            Priority.HIGH));
                                    break;
                                case REPLICA_BAD:
                                    // Replica is corrupted
                                    tabletScheduler.addTablet(
                                        new TabletSchedCtx(
                                            Type.REPAIR,
                                            tablet,
                                            Priority.HIGH));
                                    break;
                                case REPLICA_REDUNDANT:
                                    // Too many replicas (cleanup)
                                    tabletScheduler.addTablet(
                                        new TabletSchedCtx(
                                            Type.REBALANCE,
                                            tablet,
                                            Priority.LOW));
                                    break;
                            }
                        }
                    }
                }
            }
        }
    }
}
```

#### Auto-Recovery Comparison

| Aspect | Doris | StarRocks | ClickHouse |
|--------|-------|-----------|------------|
| **Heartbeat interval** | 5 seconds (FE-BE) | 5 seconds (FE-BE) | Keeper heartbeat (configurable) |
| **Failure detection** | Missed heartbeat -> BE marked dead | Same as Doris | Keeper detects node loss |
| **Tablet/chunk repair** | TabletChecker + TabletScheduler (priority queue) | Same architecture (shared lineage) | ReplicatedMergeTree background merge |
| **Replica selection for repair** | Automatic: picks healthy replica with latest version | Same as Doris | Automatic: picks from replica set |
| **Priority-based scheduling** | HIGH/MEDIUM/LOW based on replica count | Same as Doris | No priority; best-effort background |
| **Decommission support** | Yes: graceful tablet migration before BE removal | Same as Doris | Manual: requires manual replica management |
| **Disk failure handling** | Detects disk failure, migrates tablets off bad disk | Same as Doris | MergeTree marks broken parts, re-replicates |
| **Data corruption detection** | Checksum verification during clone | Same as Doris | SHA-256 checksums on replicated parts |
| **Auto-rebalance** | TabletBalancer: balances tablets across BEs by disk usage | Same as Doris | ClickHouse Keeper coordinates rebalance |
| **Recovery speed** | Configurable: `tablet_sched_concurrency`, `max_clone_task_num` | Same as Doris | Configurable: `number_of_free_entries_in_pool` |

#### Why Doris/StarRocks Have Similar Auto-Recovery

Since StarRocks forked from Doris, they share the same `TabletChecker` + `TabletScheduler` architecture. The core recovery logic is nearly identical. StarRocks may have minor optimizations in scheduling algorithms, but the fundamental approach is the same.

**Why ClickHouse is different:** ClickHouse's replication model is based on `ReplicatedMergeTree` -- each replica independently writes data, and replication happens via log entries in Keeper. Recovery is automatic: when a replica comes back, it catches up by replaying the log. This is simpler than Doris's explicit clone task system but less flexible for complex scenarios like cross-AZ replication with different replica counts.

---

### 4. Orchestration Complexity

#### Deployment Complexity Matrix

| Aspect | Doris | StarRocks | ClickHouse |
|--------|-------|-----------|------------|
| **Component types** | 2 (FE + BE) | 2 (FE + BE) | 1 (ClickHouse server) + optional Keeper |
| **Minimum HA** | 3 FE (BDB JE quorum) + 3 BE | 3 FE + 3 BE | 2+ replicas per shard + Keeper cluster |
| **Metadata store** | Berkeley DB JE (embedded in FE) | Berkeley DB JE (embedded in FE) | Keeper (ZooKeeper-compatible) |
| **Ports per node** | FE: 4 ports, BE: 3 ports | FE: 4 ports, BE: 3 ports | 2 ports (9000 native, 8123 HTTP) |
| **JVM dependency** | FE requires Java 8/11 | FE requires Java 8/11 | None (pure C++) |
| **Configuration params** | 200+ (FE) + 100+ (BE) | 200+ (FE) + 100+ (BE) | ~100 core params |
| **Scaling BE** | Add BE -> auto-register via heartbeat -> TabletBalancer redistributes | Same as Doris | Add replica -> configure in Keeper -> data replicates |
| **Scaling FE** | Add follower FE -> BDB JE quorum adjusts | Same as Doris | N/A (no FE) |
| **Cloud-native mode** | CN (compute node) + shared storage (separate BE for compute-only) | Same concept | ClickHouse Cloud (serverless, managed) |
| **Upgrade process** | Rolling: upgrade FE leader first, then followers, then BEs | Same as Doris | Rolling: upgrade replicas one at a time |
| **Backup/Restore** | Snapshot-based (FE metadata + BE data) | Same as Doris | `clickhouse-backup` tool or RESTORE FROM BACKUP |

#### Orchestration Complexity Visualized

```
Doris/StarRocks:                              ClickHouse:
                                              
  ┌──────────────────────────────────────┐    ┌──────────────────────────────────────┐
  │  Cluster Setup Steps                 │    │  Cluster Setup Steps                 │
  │                                      │    │                                      │
  │  1. Deploy 3 FE nodes                │    │  1. Deploy Keeper cluster (3 nodes)  │
  │     ├── Install Java 8/11            │    │     ├── Single binary per node       │
  │     ├── Configure BDB JE             │    │     ├── Configure keeper.xml         │
  │     ├── Configure ports (4 each)     │    │     └── Start keeper-server          │
  │     └── Start FE (leader election)   │    │                                      │
  │                                      │    │  2. Deploy ClickHouse nodes          │
  │  2. Deploy BE nodes                  │    │     ├── Single binary per node       │
  │     ├── No JVM needed                │    │     ├── Configure config.xml         │
  │     ├── Configure ports (3 each)     │    │     ├── Point to Keeper              │
  │     ├── Start BE                     │    │     └── Start clickhouse-server      │
  │     └── Auto-register to FE          │    │                                      │
  │                                      │    │  3. Create replicated tables         │
  │  3. Verify cluster                   │    │     ├── CREATE TABLE ...             │
  │     ├── SHOW FRONTENDS               │    │        ENGINE = ReplicatedMergeTree  │
  │     ├── SHOW BACKENDS                │    │     └── Data auto-replicates         │
  │     └── Wait for tablet balance      │    │                                      │
  │                                      │    │  Total steps: ~6                     │
  │  Total steps: ~8                     │    │  Config files: ~3                    │
  │  Config files: ~6 (FE + BE)          │    │  Dependencies: Keeper                │
  │  Dependencies: Java, BDB JE          │    │                                      │
  └──────────────────────────────────────┘    └──────────────────────────────────────┘
```

#### Key Complexity Factors

**Doris/StarRocks complexity drivers:**

1. **FE JVM tuning:** Heap size, GC parameters, thread pools -- all need tuning for production clusters.
2. **BDB JE configuration:** Berkeley DB JE is a dependency that needs proper disk configuration and can be a single point of failure if not configured correctly (3 FE minimum for HA).
3. **Port management:** 7 ports total across FE and BE, all need to be accessible and non-conflicting.
4. **Config propagation:** 300+ config parameters across FE and BE, many interdependent.

**ClickHouse complexity drivers:**

1. **Keeper cluster:** Requires separate Keeper/ZooKeeper cluster for replication coordination.
2. **MergeTree tuning:** Background merge/merge settings need tuning for write-heavy workloads.

**Why Doris is more complex to operate:** The FE+BE split with JVM dependency and BDB JE creates more moving parts. ClickHouse's single-binary model with Keeper coordination is fundamentally simpler.

---

### Summary: Operational Maturity Ranking

| Criterion | Winner | Runner-up | Third |
|-----------|--------|-----------|-------|
| **K8s Operator** | ClickHouse (Altinity) | StarRocks ≈ Doris | - |
| **Monitoring (Prometheus)** | ClickHouse (full OpenMetrics + tracing) | Doris ≈ StarRocks | - |
| **Auto-Recovery** | Doris ≈ StarRocks (priority-based) | ClickHouse (simpler but effective) | - |
| **Deployment Simplicity** | ClickHouse (single binary) | Doris ≈ StarRocks | - |
| **Scaling Operations** | Doris ≈ StarRocks (auto-register + rebalance) | ClickHouse (manual config) | - |
| **Overall Operations** | ClickHouse (simplest to run) | StarRocks | Doris |

**For a new contributor interested in operations:** Doris's `TabletChecker` + `TabletScheduler` system (in [fe/fe-core/src/main/java/org/apache/doris/clone/](../../fe/fe-core/src/main/java/org/apache/doris/clone/)) is one of the most well-engineered parts of the codebase. It's a good area to study if you're interested in distributed systems recovery patterns.
