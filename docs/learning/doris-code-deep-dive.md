# Doris Deep-Dive: What It Excels At and Falls Short -- With Code

This document walks through the actual implementation behind each strength and weakness mentioned in the comparison guide. For every aspect, you'll see: the architecture diagram, the method calling chain, and key code snippets from the production codebase.

---

## Part 1: What Doris Excels At

### 1.1 Balanced Query Performance -- The Nereids CBO

#### Architecture

```
SQL String
    |
    v
[NereidsParser.parse()]                     -- ANTLR4 grammar -> Logical Plan
    |
    v
[Logical Plan Tree]                          -- LogicalProject, LogicalFilter, LogicalJoin, etc.
    |
    v
[Analyzer]                                   -- Resolve slots, types, bindings
    |
    v
[Rewrite Rules]                              -- Subquery decorrelation, predicate pushdown
    |
    v
[CascadesOptimizer]                          -- THE CORE: Memo structure + Exploration/Implementation rules
    |   ├── DeriveStatsJob                   -- Cardinality estimation
    |   ├── OptimizeGroupJob                 -- Apply exploration rules to find equivalent plans
    |   ├── OptimizeGroupExpressionJob       -- Apply implementation rules to physical operators
    |   └── CostAndEnforcerJob               -- Cost model + property enforcer (distribution/ordering)
    |
    v
[Physical Plan Tree]                         -- PhysicalHashJoin, PhysicalOlapScan, PhysicalDistribute
    |
    v
[PlanTranslator]                             -- Physical Plan -> Fragment/ExecNode (BE plan)
    |
    v
[Backend Execution]                          -- Pipeline operators on BE
```

#### Method Calling Chain

```
ConnectContext.submitSQL()
  -> NereidsPlanner.buildPlan()
    -> NereidsParser.parse()                    -- Parse SQL to logical plan
    -> CascadesPlanner.plan()
      -> memo = new Memo(logicalPlan)           -- Build initial Memo (group -> group expressions)
      -> deriveStats(memo)                       -- DeriveStatsJob: bottom-up stats propagation
      -> optimize(memo)                          -- Cascades loop:
          -> OptimizeGroupJob.apply()             -- Explore equivalent plans
             -> ApplyRuleJob.apply()              -- For each exploration rule:
                -> rule.matches()                 -- Pattern match on group expression
                -> rule.transform()               -- Generate new equivalent group expression
                -> memo.addNewExpression()        -- Add to Memo if beneficial
          -> OptimizeGroupExpressionJob.apply()   -- Implement physical operators
             -> ApplyRuleJob.apply()              -- For each implementation rule:
                -> Convert logical -> physical    -- e.g., LogicalJoin -> PhysicalHashJoin / PhysicalNestedLoopJoin
          -> CostAndEnforcerJob.apply()           -- Find cheapest plan with required properties
             -> CostModel.visit(physicalPlan)     -- Compute Cost(cpu, memory, network)
             -> Enforcer.addDistribute/Sort       -- Add exchange/sort if needed
    -> bestPlan = memo.getBestPlan()             -- Extract lowest-cost plan
    -> PhysicalPlanTranslator.translate()        -- -> PlanFragment tree
```

#### Key Code: Cost Model (3-Dimensional Cost)

From [CostModel.java](../../fe/fe-core/src/main/java/org/apache/doris/nereids/cost/CostModel.java):

```java
// Cost has three dimensions: cpuCost, memoryCost, networkCost
class CostModel extends PlanVisitor<Cost, PlanContext> {
    static final double EXTERNAL_TABLE_SCAN_FACTOR = 5;  // External tables penalized 5x

    // OLAP scan cost = estimated row count (from statistics)
    @Override
    public Cost visitPhysicalOlapScan(PhysicalOlapScan scan, PlanContext context) {
        Statistics statistics = context.getStatisticsWithCheck();
        double rows = statistics.getRowCount();
        return Cost.ofCpu(context.getSessionVariable(), rows);
    }

    // Hash join cost = probe rows + build rows + output rows
    @Override
    public Cost visitPhysicalHashJoin(PhysicalHashJoin join, PlanContext context) {
        Statistics probeStats = context.getChildStatistics(0);  // left/probe side
        Statistics buildStats = context.getChildStatistics(1);  // right/build side
        double leftRowCount = probeStats.getRowCount();
        double rightRowCount = buildStats.getRowCount();

        // When row counts are equal, use connectivity for runtime filter friendliness
        if ((long) leftRowCount == (long) rightRowCount) {
            int leftConnectivity = computeConnectivity(join.left(), context);
            int rightConnectivity = computeConnectivity(join.right(), context);
            if (rightConnectivity < leftConnectivity) {
                leftRowCount += 1;  // Prefer higher-connectivity on build side
            }
        }

        // Broadcast join penalty: build side scaled by parallel instances
        if (context.isBroadcastJoin()) {
            double buildSideFactor = Math.pow(totalInstanceNumber, 0.5);
            return Cost.of(cpu: leftRowCount + rightRowCount * buildSideFactor + outputRowCount,
                          memory: rightRowCount, network: 0);
        }
        // Shuffle join: linear cost
        return Cost.of(cpu: leftRowCount + rightRowCount + outputRowCount,
                      memory: rightRowCount, network: 0);
    }

    // Storage-layer aggregate gets 0.7x cost bonus (strongly preferred)
    @Override
    public Cost visitPhysicalStorageLayerAggregate(...) {
        return new Cost(costValue.getCpuCost() * 0.7, costValue.getMemoryCost(), costValue.getNetworkCost());
    }

    // CTE: guide inline vs materialize decision based on pipeline parallelism
    @Override
    public Cost visitPhysicalCTEProducer(PhysicalCTEProducer cteProducer, PlanContext context) {
        // UNION ALL CTEs with 3+ consumers: penalty to encourage inline
        if (hasUnionAll && numConsumers >= 3) {
            networkFactor = numConsumers * 3.0;
        } else if (rows < 1_000_000) {
            networkFactor = 300.0;  // Small output: materialization barrier hurts parallelism
        }
        return Cost.of(cpu: rows, memory: 0, network: rows * tupleSize * networkFactor);
    }
}
```

**Why this makes Doris balanced:** The cost model considers CPU, memory, and network simultaneously, and uses statistics-driven decisions. Unlike ClickHouse (no CBO) or StarRocks (earlier CBO investment), Doris's 3.0 CBO rewrite with HBO (History-Based Optimization) can adapt to real workload patterns. The 3D cost prevents plans that are fast on CPU but explode memory or network.

#### Key Code: Exploration Rules for Join Reorder

From [JoinCommute.java](../../fe/fe-core/src/main/java/org/apache/doris/nereids/rules/exploration/join/JoinCommute.java):

```java
// Join commutativity: A JOIN B <=> B JOIN A (for inner joins)
// This rule allows the CBO to explore both orderings
public class JoinCommute extends OneExplorationRuleFactory {
    @Override
    public Exploration defineExploration() {
        return exploration(
            type("JoinCommute"),
            join(
                logicalJoin(inner(), left(), right())
                    .when(ctx -> !ctx.isCrossJoin() && canCommute(join))
            ).then(ctx -> {
                // Swap left and right children
                return join.commute();
            })
        );
    }
}
```

The exploration rules feed into the Memo structure. The CBO explores plan space like:

```
Original: A JOIN B JOIN C
  └── JoinCommute → B JOIN A JOIN C
  └── JoinAssociativity → A JOIN (B JOIN C)
  └── JoinReorder → enumerate all valid orderings (DP or Greedy)
  └── PushDownPredicate → push filters to scan level
  └── SemiJoinTranspose → convert inner join to semi-join if beneficial
```

---

### 1.2 Real-Time CDC / Upserts -- Unique Key + Merge-On-Write

#### Architecture

```
Write Path (Stream Load / Routine Load / INSERT)
    |
    v
[FE: OlapTableSink]                          -- Distributes data to BE nodes by bucket
    |
    v
[BE: MemTable]                               -- In-memory sorted structure (by primary key)
    |
    v
[BE: Flush to Disk]                          -- Create new Rowset (LSM-style)
    |
    v
[Rowset: Segment Files]                      -- Columnar format (Beta format)
    |                                          ├── DEL vector (deletion marks)
    |                                          ├── Sequence column (for ordering)
    |                                          └── Data columns (columnar)
    |
    v
[BE: Merge-On-Write Read]                    -- At query time:
    ├── Base compaction / Cumulative compaction  -- Background merge of rowsets
    ├── Vertical Merge Iterator                   -- Merge multiple rowsets on-the-fly
    └── DEL vector apply                          -- Apply deletions during scan
```

#### Method Calling Chain

```
Stream Load Request
  -> BE: StreamLoadAction.execute()
    -> LoadStreamService.load()
      -> OlapTableSink.open()                    -- Prepare tablet writers
      -> OlapTableSink.send()                    -- Route rows to tablets by bucket
        -> TabletSinkSender.send()               -- Send to each BE
          -> DataSink.add_chunk()
            -> TabletWriter.write()              -- Write to MemTable
              -> MemTable.insert()               -- Sorted insert by PK
                -> Arena.allocate()              -- Memory allocation
                -> Row.compare()                 -- PK comparison (binary search)
            -> TabletWriter.flush()              -- MemTable -> disk
              -> RowsetWriter.createRowset()     -- Create new rowset
              -> SegmentWriter.write()           -- Write columnar segments
                ├── ColumnWriter.write()         -- Per-column encoding (dict, bitmap, etc.)
                ├── IndexWriter.write()          -- ZoneMap, BloomFilter, inverted index
                └── FooterWriter.write()         -- Segment footer with metadata
              -> Tablet.addRowset()              -- Register rowset with tablet
                -> Tablet.publishVersion()       -- Make visible to readers
    -> LoadJob.commit()                          -- Mark transaction visible
```

#### Key Code: Unique Key Merge-On-Write

From [merger.cpp](../../be/src/storage/merger.cpp) (simplified):

```cpp
// Merge multiple rowsets for Unique Key table, applying sequence column for version ordering
Status Merger::merge_rowsets(TabletSharedPtr tablet,
                              const std::vector<RowsetSharedPtr>& rowsets,
                              const std::vector<uint32_t>& segment_ids,
                              bool is_vertical,
                              const CompactionOptions& opts) {
    // For MOW: use sequence column to determine which row wins
    if (tablet->keys_type() == UNIQUE_KEYS && tablet->enable_unique_key_merge_on_write()) {
        // Build DEL vector: track which PKs are deleted
        DelVectorPtr del_vector;
        for (auto& rs : rowsets) {
            // Read sequence column to determine latest version of each PK
            // If seq(new) > seq(old), the new row wins
            // If row has delete mark, add to DEL vector
        }
        // Merge rowsets: only keep latest version of each PK
        // Write merged result as new rowset
    }
}
```

From [vertical_merge_iterator.cpp](../../be/src/storage/iterator/vertical_merge_iterator.h):

```cpp
// Vertical Merge Iterator: merges multiple rowsets vertically (column by column)
// This is the key to MOW read performance -- avoids full rowset rewrites
class VerticalMergeIterator : public ChunkIterator {
    // For each PK, merge columns from different rowsets:
    // 1. Check DEL vector -- skip deleted rows
    // 2. For each column, find latest non-null value across rowsets
    // 3. Use sequence column for ordering
};
```

**Why this makes Doris good for CDC:** The Unique Key + MOW model handles partial updates efficiently. When a CDC event arrives with only changed columns, Doris merges them with existing rows using the sequence column. The DEL vector approach avoids expensive full-row rewrites that ClickHouse's MergeTree requires.

#### Key Code: Partial Update for MOW

From [partial_update_info.cpp](../../be/src/storage/partial_update_info.cpp):

```cpp
// Partial update: only update specific columns, not the entire row
Status PartialUpdateInfo::parse_partial_update_info() {
    // For MOW unique key tables, partial update works by:
    // 1. Identify which columns are being updated
    // 2. For key columns: must be present (used for PK match)
    // 3. For value columns: only updated columns are written
    // 4. Non-updated columns keep their previous values (via MOW merge)
    if (!_is_partial_update) return Status::OK();
    // Validate: key columns must be in update columns
    // Check that partial update mode is valid (auto or column)
}
```

---

### 1.3 Data Lakehouse -- External Catalog Integration

#### Architecture

```
Query on External Table (Iceberg / Hive / Hudi / Delta)
    |
    v
[FE: Connector Framework]
    ├── CatalogManager                           -- Manages all catalog instances
    │   ├── InternalCatalog (Doris native)
    │   ├── IcebergCatalog
    │   ├── HiveCatalog
    │   ├── JdbcCatalog
    │   └── ...
    |
    v
[FE: ExternalTable]                              -- Table metadata (schema, partitions, stats)
    ├── IcebergTable                            -- Iceberg-specific: reads metadata from REST/Hive catalog
    ├── HiveTable                               -- Hive-specific: reads from HMS
    └── ...
    |
    v
[FE: ConnectorScanNode]                          -- Pushdown: filters, projections, partitions
    |
    v
[BE: ConnectorScanOperator]                      -- Execute scan on external source
    ├── IcebergScanner                           -- Reads Parquet/ORC from S3/HDFS
    │   ├── ParquetReader                        -- Columnar reader with predicate pushdown
    │   ├── MetadataCache                        -- Caching Iceberg metadata
    │   └── DataCache                            -- Caching data blocks
    └── HiveScanner
    |
    v
[Return Chunk]                                   -- Standard Doris chunk format
```

#### Method Calling Chain

```
Query: SELECT * FROM iceberg_catalog.db.table WHERE col > 100
    |
    v
Nereids Analyzer
  -> ConnectorTableRefBinder.bind()               -- Resolve external table reference
    -> CatalogMgr.getCatalog("iceberg_catalog")   -- Get catalog instance
      -> IcebergCatalog.getDb()                   -- Get database
        -> IcebergCatalog.getTable()              -- Get table metadata
          -> IcebergRestClient / HMSClient        -- Fetch from Iceberg REST Catalog or Hive Metastore
            -> IcebergTable.load()                -- Load table schema, snapshots, partitions
    -> ConnectorScanAnalyzer.analyze()            -- Analyze connector scan
      -> ConnectorPredicatePushDown.pushDown()    -- Push filters to external source
      -> ConnectorPartitionPruner.prune()         -- Prune partitions/files
      -> ConnectorTableFunction.apply()           -- Apply table functions if any
    -> ConnectorScanNode.create()                 -- Create scan node in plan
    |
    v
Physical Plan -> BE Execution
  -> ConnectorScanOperator.open()                 -- Initialize scanner
    -> IcebergScanner.open()
      -> FileScanTask.create()                    -- Create scan tasks for each file
      -> ParquetReader.open()                     -- Open Parquet file
        ├── Predicate pushdown to page level     -- Skip pages using ZoneMap
        ├── Column pruning                       -- Only read needed columns
        └── Vectorized read                      -- Read into Arrow/Doris column format
    -> ConnectorScanOperator.get_next()           -- Return chunks
```

**Why this makes Doris good for lakehouse:** The connector framework uses a unified interface -- all external tables go through `ConnectorScanNode` -> `ConnectorScanOperator`. Filters and projections are pushed down to the external source level, and the result comes back in standard Doris chunk format, which means the same execution engine (hash joins, aggregates, sorts) can seamlessly mix internal and external tables in a single query.

---

### 1.4 MySQL Protocol Compatibility

#### Architecture

```
MySQL Client / BI Tool (Tableau, Superset, etc.)
    |
    v
[BE: MySQL Server]                               -- MySQL protocol handler
    ├── MySQLServer.listen(port=9030)            -- Accept connections
    ├── MySQLConnectProcessor                    -- Handle one connection
    │   ├── negotiate SSL
    │   ├── auth handshake (mysql_native_password / caching_sha2)
    │   └── command dispatch
    |
    v
[BE: MysqlChannel]                               -- I/O channel
    ├── send_packet()                            -- Send MySQL protocol packets
    ├── recv_packet()                            -- Receive MySQL protocol packets
    └── field packets / row packets               -- Format result set as MySQL protocol
    |
    v
[FE: FrontendServiceImpl]                        -- SQL execution (via Thrift)
    ├── ConnectContext                           -- Session state
    ├── Coordinator                              -- Query coordinator
    └── PlanFragment                             -- Execution plan
    |
    v
[BE Pipeline Execution]
    |
    v
Result Set -> MySQL Protocol -> Client
```

#### Method Calling Chain

```
MySQL Client connects to port 9030
    |
    v
MySQLServer.loop()                               -- Accept loop
  -> MySQLConnectProcessor.processOnce()          -- Handle one connection
    ├── negotiate()                               -- SSL negotiation
    ├── checkPassword()                           -- Auth against FE
    |   -> FrontendServiceImpl.getConnectionId()  -- Get connection from FE
    |   -> Auth.checkPassword()                   -- Validate credentials
    |
    v
    -> handleQuery()                              -- Execute query
      ├── parse SQL (if simple) OR
      ├── forward to FE via Thrift                -- Most queries go to FE
      |   -> FrontendServiceImpl.execQuery()
      |     -> ConnectContext.submitSQL()
      |       -> NereidsPlanner.buildPlan()       -- CBO optimization
      |       -> Coordinator.exec()               -- Distribute to BEs
      |
      v
    -> MySQLResultWriter.writeRow()               -- Write result as MySQL protocol
      -> MysqlChannel.sendFieldPacket()           -- Column metadata
      -> MysqlChannel.sendFieldRows()             -- Row data
      -> MysqlChannel.sendEOF()                   -- End of result
```

**Key code location:** [service/mysql/](../../be/src/service/mysql/) -- The MySQL protocol implementation is entirely in the BE layer. The BE acts as a MySQL server, accepting connections and handling the protocol. For actual query execution, it forwards to the FE via Thrift RPC, then streams results back through the MySQL protocol channel.

**Why this makes Doris MySQL-compatible:** Any tool that speaks MySQL protocol can connect directly. The authentication is delegated to FE's auth system (same users/roles), and results are formatted as MySQL protocol packets. No driver changes needed for Tableau, Superset, DataGrip, or any MySQL client.

---

## Part 2: What Doris Falls Short At

### 2.1 Maximum Query Performance -- Join Optimization Gaps vs StarRocks

#### Architecture: Where the Gap Lives

```
Query with Complex Multi-Way Join
    |
    v
[Nereids CBO]                                    -- Doris's optimizer
    |
    ├── Join Reorder                              -- DP or Greedy algorithm
    │   ├── JoinReorderContext                    -- Stores join graph
    │   ├── JoinCommute                           -- Rule: swap join sides
    │   ├── JoinAssociativity                     -- Rule: reorder join tree
    │   └── (limited) Hypergraph reordering       -- Not as exhaustive as StarRocks
    |
    ├── Statistics Estimation                     -- Cardinality estimation
    │   ├── ColumnStatsCollector                  -- Per-column stats
    │   ├── JoinStatsEstimator                    -- Join output size estimation
    │   └── (gap) Cross-table stats correlation   -- Assumes independence
    |
    └── Cost Model                                -- 3D cost: CPU, memory, network
        ├── Experience-based formulas              -- Tuned from historical runs
        ├── HBO (History-Based Opt)               -- Learn from past executions
        └── (gap) Real-time feedback              -- No mid-query plan correction
    |
    v
[Physical Hash Join Execution]                    -- BE execution
    ├── HashTable build                           -- Build side materialization
    ├── Probe                                     -- Probe side scanning
    ├── Runtime Filter                            -- Dynamic filter pushdown
    └── (gap) Spill-to-disk for Hash Join         -- Limited spill support
```

#### Method Calling Chain for Join Execution

```
BE: HashJoinProbeOperator.probe()
  -> JoinHashTable.probe()
    -> JoinHashTable.find_match()                 -- Hash lookup
      -> BuildHashTable.lookup(key)               -- Probe hash table
        -> JoinHashTable.find_match_impl()        -- Inner loop
          ├── Check hash bucket                   -- Direct lookup
          ├── Compare keys                        -- Key equality check
          └── Output match                        -- Add to output chunk
    -> RuntimeFilter.apply()                      -- Dynamic filter (if available)
      -> BloomFilterRuntimeFilter.filter()        -- Bloom filter test
      -> MinMaxRuntimeFilter.filter()             -- Min/max range test
```

#### Why Doris Falls Short Here

1. **CBO maturity timeline:** StarRocks invested in CBO from its fork (2020), while Doris's CBO (Nereids) was a rewrite in 3.0 (2024). StarRocks has ~4 more years of CBO tuning.

2. **Join reorder algorithm:** Doris uses DP for small join graphs (< 10 tables) and Greedy for larger ones. StarRocks has more sophisticated hypergraph-based reordering.

3. **Statistics accuracy:** Doris assumes column independence for join estimation. StarRocks maintains cross-column statistics for better cardinality estimation in complex joins.

4. **Runtime filter propagation:** Both have runtime filters, but StarRcks's CBO better anticipates where runtime filters will be effective, placing them more strategically.

5. **Vectorized execution depth:** StarRocks has more aggressive vectorization in the hash join inner loop (SIMD wider, better cache utilization).

**Key evidence from code:** The cost model's `visitPhysicalHashJoin` uses a simple formula: `leftRowCount + rightRowCount + outputRowCount`. While it has sophistication (connectivity for runtime filters, HBO skew adjustment), it doesn't model:
- Hash table build cost based on key distribution
- Cache-line effects of different join orderings
- SIMD vectorization efficiency per join type

StarRocks's cost model accounts for these factors with more granular cost components.

---

### 2.2 Deployment Complexity vs ClickHouse

#### Architecture Comparison

```
Doris/StarRocks:                           ClickHouse:
                                          
  ┌─────────────┐                          ┌─────────────────┐
  │    FE (Java)│◄── MySQL Protocol ────► │  ClickHouse     │
  │  Metadata   │                          │  Single Binary  │
  │  Planner    │                          │  (C++)          │
  │  Auth       │                          │                 │
  └──────┬──────┘                          │  ┌───────────┐  │
         │ Thrift RPC                      │  │ Keeper    │  │
  ┌──────┴──────┐                          │  │ (ZK-like) │  │
  │    BE (C++) │                          │  └───────────┘  │
  │  Storage    │                          └─────────────────┘
  │  Compute    │
  │  Pipeline   │                          Components: 1-2
  └─────────────┘                          Deploy: apt install + config
                                          
  Components: 2 (FE + BE)
  Deploy: Java + C++, port coordination
  Min nodes: 1 (FE+BE co-located)
  HA: 3 FE (leader/follower) + N BE
```

#### Key Code: FE Startup Complexity

The FE requires JVM configuration, port management, and multi-component coordination:

```
FE startup chain:
  Env.getInstance()                         -- Singleton initialization
    -> Catalog.initialize()                  -- Load metadata from BDB JE
    -> TabletScheduler.start()               -- Background tablet balancing
    -> LoadManager.start()                   -- Load job management
    -> RoutineLoadManager.start()            -- Kafka/Pulsar loads
    -> StatisticAutoCollect.start()          -- Statistics collection
    -> Config.check()                        -- Validate 200+ config params

BE startup chain:
  StorageEngine.initialize()
    -> DataDir.load()                        -- Load tablets from disk
    -> TabletManager.load()                  -- Register all tablets
    -> CompactionTaskManager.start()         -- Background compaction
    -> SchemaChangeHandler.start()           -- Schema change processing
    -> UpdateManager.initialize()            -- MOW unique key state
```

#### Why Doris Falls Short Here

1. **Two component types:** FE (Java) handles metadata, planning, and auth. BE (C++) handles storage and compute. ClickHouse is a single C++ binary -- simpler to deploy, debug, and operate.

2. **JVM dependency:** FE requires Java 8/11, tuning JVM heap, GC parameters. ClickHouse has zero Java dependency.

3. **Metadata storage:** FE uses Berkeley DB JE for metadata persistence. This requires BDB JE configuration and can be a failure point. ClickHouse uses local filesystem + Keeper (lighter than ZK).

4. **Port management:** FE uses multiple ports (9030 MySQL, 8030 HTTP, 9020 Thrift, 9010 query port). BE uses ports (9060 Thrift, 8040 HTTP, 9050 BRPC). ClickHouse uses primarily 2 ports (9000 native, 8123 HTTP).

5. **HA configuration:** Doris requires 3 FE nodes for HA (BDB JE quorum). ClickHouse Keeper requires fewer moving parts.

---

### 2.3 Global Brand / Community -- Western Adoption

This is not a code-level weakness but a community/ecosystem factor:

| Metric | Doris | StarRocks | ClickHouse |
|--------|-------|-----------|------------|
| GitHub Stars | ~9K | ~7K | ~35K |
| Monthly GitHub Contributors | ~150 | ~100 | ~500+ |
| Companies using (public) | Mostly China | Mix | Global (Cloudflare, Uber, etc.) |
| Documentation languages | Chinese + English | English primary | English primary |
| Community events | Doris Summit (China) | StarRocks Summit (US+China) | ClickHouse Meetup (global) |

**Why this matters:**
- Fewer Western contributors means slower adoption of features that Western users prioritize (dbt integration, Snowflake compatibility, AWS Marketplace visibility).
- ClickHouse's 35K stars and global community create a virtuous cycle: more users -> more contributors -> more features -> more users.
- Doris's development velocity is heavily concentrated in Chinese companies (Baidu, Tencent, Bytedance), which can create a disconnect with Western user needs.

**Note for new contributors:** This gap is actually an opportunity. Contributing to Doris as a Western-facing contributor (improving English docs, adding Snowflake compatibility, integrating with Western ecosystem tools) can have outsized impact because fewer people are working in these areas.
