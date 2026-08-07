# LevelDB Multi-Node Cluster Layer (Prototype)

This directory implements a **shared-nothing tablet** layer around LevelDB. LevelDB
remains a single-process local engine; clustering (routing, replication, metadata)
lives outside the core library.

## Architecture

```
Client -> Proxy -> MetadataService (key -> tablet/leader)
                -> RaftGroup (per tablet) -> LevelDB replica dirs
```

| Component | Role |
|-----------|------|
| `KeyRange` / tablet | Contiguous key range; one independent LevelDB directory per replica |
| `RaftGroup` | Per-tablet Raft-style log; majority commit then apply to LevelDB |
| `MetadataService` | Routing table; split / migrate / failover |
| `ClusterProxy` | Client API: Put/Get/Delete/Scan routed to the owning tablet leader |

## Directory layout

```
<data_root>/
  tablets/
    t<tablet_id>/
      r<node_id>/     # LevelDB database directory for one replica
```

Never open the same LevelDB directory from more than one process.

## Build

From the LevelDB build directory:

```bash
cmake -DLEVELDB_BUILD_CLUSTER=ON ..
cmake --build . --target leveldb_cluster leveldb_cluster_tests cluster_proxy_demo
ctest -R cluster
```

## Prototype scope

- In-process multi-replica simulation (no network RPC yet)
- Range sharding with static bootstrap and dynamic split
- Synchronous majority Raft commit + apply to LevelDB
- Single-tablet atomicity only (no cross-shard transactions)
