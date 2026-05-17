# Apache Doris 2026 Roadmap: "Scale Intelligence, Accelerate Insights"

> Source: Official GitHub Issue [#60036](https://github.com/apache/doris/issues/60036) (Jan 2026)

## Overview

The 2026 roadmap builds on Doris 3.0's major engine improvements (CBO rewrite, pipeline execution) and focuses on four strategic pillars: **AI & Hybrid Search**, **Query Engine**, **Data Storage**, and **Data Lakes**. The overarching theme is expanding Doris from a traditional OLAP engine into a unified analytics platform with AI capabilities.

---

## 1. AI & Hybrid Search (Flagship Direction)

This is the most prominent strategic focus for 2026, following 2025's initial vector search work.

### Vector Index
- Scale to **10 billion vectors** per table with disk-based ANN (Approximate Nearest Neighbor)
- Index-only scan for vector index (avoid full table scans)
- Optimize compaction policy for vector index
- Support vector index on Iceberg tables
- Support vector index in Merge-On-Write (MOW) engine

### Full-Text Search
- Query string and Boolean query expressions
- Scoring functionality in text index
- Multi-index support for a single column
- Text index support for Iceberg tables
- Scoring integration with global lazy materialization

### Hybrid Search
- Extended hybrid search to Iceberg for unified analytics across internal and external tables

---

## 2. Query Engine

### Performance Optimizations
- Column pruning for complex data types (struct, array, map)
- Expression execution optimization for `CASE WHEN` and non-const `LIKE`
- Enhanced partition pruning
- Broadcast join performance optimization
- Query condition cache
- Zonemap evaluation extended to expressions

### ETL / Incremental Processing
- Spill-to-disk: support TPC-DS 10TB with only 16GB memory
- `MERGE INTO` statement
- Binlog and incremental materialized views
- Global query buffer management
- Progress bar for long-running queries

### New Features
- `UNNEST` functionality
- Recursive CTE
- ASOF join
- Python UDF support
- Nested variant data type
- Snowflake function compatibility
- Timestamp with timezone
- Binary data type

---

## 3. Data Storage

### Storage Format
- Optimize compression ratio for string data
- Support **10,000 columns** in a single file
- Optimize column metadata for random access
- Optimize nullable column read performance
- Optimize sparse column storage in variant data type
- Partial update for variant sub-fields

### Data Management
- Ultra-large tablet support (100GB+)
- MOW import performance optimization for large tablets

### Compute-Storage Separation
- Cross-compute group synchronized file cache preheating
- Partition time-based TTL for file cache
- Fine-grained cache block/allow list policies
- Diskless/slow disk scenario optimization
- Ultra-fast elastic balance scheduling
- Read-write separation (bind compaction to write compute groups)
- Distributed cache sharing across compute groups
- Persistent metadata caching

---

## 4. Data Lakes

### Iceberg & Paimon
- Parquet Page Cache
- Data Cache enabled by default
- Enhanced metadata parsing/planning/caching for ultra-large scale
- Condition Cache for Iceberg/Paimon
- Full Iceberg V3 support
- Iceberg data sorting, rewrite, delete/update
- Iceberg/Parquet Variant data type
- Paimon data write support
- Native reader for Paimon MOR tables
- Paimon Vector and Blob data type
- Fluss integration

### Materialized Views on Lake Data
- Snapshot-level incremental refresh for Iceberg/Paimon-based MVs
- MV construction on Paimon and Iceberg

### Metadata Interoperability
- Unified permission management for Iceberg REST Catalog
- Third-party auth/integration
- Open Metadata API
- Standardized Arrow Flight Data Catalog

---

## 5. Security & Infrastructure

- Enhanced object storage IAM role-based authentication (more cloud vendors)
- Refactor all third-party builds to CMake
- Hermetic build support

---

## Community Discussions (Ongoing)

- **Cluster Snapshot / DR**: Backup/restore for compute-storage separation mode is a critical gap. A POC draft exists; the team is building an open framework.
- **More AI Providers**: Community requested Azure OpenAI and Mistral AI support -- team agreed.
- **Release 4.1**: Schedule discussed in community (April 2026).

---

## What This Means for New Contributors

As a new contributor, the most accessible entry points in the 2026 roadmap are:

1. **Query engine optimizations** - Expression optimization, partition pruning, and zonemap work are well-scoped and good first contributions.
2. **Data lake readers** - Iceberg/Paimon readers and cache implementations have clear interfaces.
3. **New data types** - Timestamp with timezone, binary type, and nested variant types are self-contained features.
4. **Python UDF** - If you have Python experience, this is a high-visibility feature.
5. **Build system** - CMake refactor is infrastructure-heavy but low-risk for new contributors.

For the AI/hybrid search direction, expect deeper involvement since it involves ANN algorithms and index structures.
