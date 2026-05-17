# Apache Doris (Open Source) vs SelectDB (Commercial): Comparison

## Relationship

**Apache Doris** is the open-source real-time analytical database, donated to Apache in 2018 and graduated to a Top-Level Project in 2022. Licensed under Apache 2.0.

**SelectDB** is a commercial company founded in 2022 by core Doris creators. Their relationship mirrors Confluent/Kafka or Databricks/Spark -- the commercial entity builds proprietary features on top of the open-source core while being its largest contributor.

---

## Feature Comparison

### Included in Apache Doris (Free, Apache 2.0)

The open-source version includes the **full core engine**:

| Category | Features |
|----------|----------|
| Storage | Columnar storage, vectorized execution |
| Query Engine | MPP architecture, CBO optimizer |
| Data Models | Aggregate Key, Unique Key, Duplicate Key |
| Tables | Standard, partitioned, bucketed tables |
| Materialized Views | Sync and async (multi-table) |
| Data Lake | Hive, Iceberg, Hudi, Delta Lake, JDBC, Elasticsearch |
| Ingestion | Stream Load, Routine Load, Broker Load; Kafka, Flink, CDC |
| Semi-structured | JSON, VARIANT type |
| Indexes | Bitmap, Bloom filter, inverted index |
| Protocol | MySQL-compatible |
| Architecture | FE/BE with horizontal scaling |
| Multi-tenancy | Basic resource groups |

### SelectDB Enterprise (Commercial License)

Exclusive features added on top of open-source Doris:

| Feature | Description |
|---------|-------------|
| Advanced Workload Management | Fine-grained query queuing, prioritization, admission control beyond basic resource groups |
| Enterprise Security | TDE (encryption at rest), data masking, row-level security, column-level ACL, audit logging |
| High Availability | Enhanced failover, cross-DC disaster recovery, multi-active deployments |
| Diagnostics & Monitoring | Built-in observability dashboards, query profiling, automated performance tuning |
| Backup & Restore | Advanced backup strategies, point-in-time recovery (PITR) |
| Cloud Storage Integration | Deeper S3/OSS integration with caching tier optimization |
| Lakehouse Acceleration | Enhanced external table performance with intelligent caching |
| ARM/AARCH64 Builds | Optimized commercial builds for ARM architectures |
| LTS Versions | Long-term support releases with extended support windows |

### SelectDB Cloud (Fully Managed DBaaS)

| Feature | Description |
|---------|-------------|
| Fully Managed | AWS, GCP, Azure marketplace; one-click deployment |
| Serverless | Compute-storage separation, auto-scaling, pay-per-use |
| Multi-Cloud | Cross-cloud deployment with unified management |
| Zero-Operations | Automated upgrades, patching, scaling, backup |
| SLA | Enterprise SLA (99.9%+ availability) |
| Pricing | Consumption-based or reserved instances |

---

## Performance

- **Core engine performance is identical** -- both use the same Doris query engine and storage.
- SelectDB may show better performance in specific scenarios due to proprietary optimizations (enhanced caching, smarter workload management, query tuning recommendations).
- SelectDB Cloud's compute-storage separation provides better elasticity for bursty workloads.

---

## When to Choose Each

| Choose | When |
|--------|------|
| **Apache Doris** | You have in-house expertise, don't need enterprise security/compliance, are cost-sensitive, want full deployment control |
| **SelectDB Enterprise** | You need enterprise security, dedicated vendor support, LTS versions, advanced workload management for multi-tenant environments |
| **SelectDB Cloud** | You want fully managed, serverless, zero operational overhead, auto-scaling, consumption-based pricing |

---

## Key Takeaway

The commercial features are **additive** -- SelectDB does not remove features from the open-source version. Most new features are developed in Apache Doris first, with commercial features layered on top. This is unlike some dual-license models where features get pulled out of open source.
