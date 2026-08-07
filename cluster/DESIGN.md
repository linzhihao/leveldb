# Design: Shared-Nothing LevelDB Cluster Layer

## Goals

- Scale LevelDB across machines without modifying the LevelDB engine.
- Keep each LevelDB directory single-writer / single-process.
- Provide range sharding, per-tablet replication, and metadata-driven routing.

## Sharding model

- Unit of placement is a **tablet**: half-open key range `[start, end)`.
- Each tablet replica is an independent LevelDB directory:

  `<data_root>/tablets/t<tablet_id>/r<node_id>/`

- Bootstrap creates N uniform range tablets (byte-space split points).
- Client requests never open a peer's DB directory; they go through `ClusterProxy`.

### RPC boundary (prototype vs production)

| Prototype (this tree) | Production evolution |
|-----------------------|----------------------|
| In-process method calls | gRPC/HTTP between Proxy, Meta, Node |
| Shared `RaftGroup` object | Raft over the network (AppendEntries) |
| Local `TabletReplica*` map | Node service hosting local replicas only |

The types and responsibilities stay the same when RPC is introduced.

## Raft apply path

```
Proxy.Put(key,val)
  -> Metadata.Lookup(key) => tablet + leader
  -> RaftGroup.Propose(EncodePut)
       1. append log entry (term, index, command)
       2. sync-ack from majority of registered replicas
       3. advance commit_index
       4. apply command to every replica LevelDB in order
```

Command encoding:

- Put: `P | key_len | key | val_len | val`
- Delete: `D | key_len | key`

Reads go to the current leader replica (lease/linearizable read can be added later).

## Metadata service

In-memory table of `TabletDescriptor { id, range, leader, replicas }`:

- `Lookup(key)` — route client ops
- `SplitTablet` — replace one range with two; proxy copies right-range keys
- `MigrateReplica` — rewrite placement; proxy copies data to the new node dir
- `Failover` — change leader; Raft group updates leader/term

Production metadata should itself be a small Raft group; the prototype keeps it in process.

## Consistency / semantics

- Atomicity: single-tablet only (LevelDB `WriteBatch` / Raft log entry).
- Cross-tablet transactions: out of scope (would need 2PC / Percolator).
- Ordered scan: proxy merges per-tablet iterators over range tablets.
