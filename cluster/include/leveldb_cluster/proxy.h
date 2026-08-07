// Copyright 2026 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.

#ifndef STORAGE_LEVELDB_CLUSTER_INCLUDE_PROXY_H_
#define STORAGE_LEVELDB_CLUSTER_INCLUDE_PROXY_H_

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "leveldb/status.h"
#include "leveldb_cluster/metadata.h"
#include "leveldb_cluster/raft.h"
#include "leveldb_cluster/tablet.h"
#include "leveldb_cluster/types.h"

namespace leveldb_cluster {

// Client-facing proxy over a set of range-sharded tablets with Raft replicas.
// Stage-1 prototype: all nodes/replicas live in one process; RPC can replace
// the local dispatch later without changing the tablet/metadata model.
class ClusterProxy {
 public:
  explicit ClusterProxy(std::string data_root);
  ~ClusterProxy();

  ClusterProxy(const ClusterProxy&) = delete;
  ClusterProxy& operator=(const ClusterProxy&) = delete;

  // Create `tablet_count` uniform range tablets, each with `replica_nodes`
  // replicas (first node is leader). Opens LevelDB dirs and Raft groups.
  leveldb::Status Bootstrap(size_t tablet_count,
                            const std::vector<NodeId>& replica_nodes);

  leveldb::Status Put(const leveldb::Slice& key, const leveldb::Slice& value);
  leveldb::Status Delete(const leveldb::Slice& key);
  leveldb::Status Get(const leveldb::Slice& key, std::string* value);

  // Ordered scan across one or more tablets covering [start, end).
  // Appends matching key/value pairs to `out` up to `limit` (0 = unlimited).
  leveldb::Status Scan(const leveldb::Slice& start, const leveldb::Slice& end,
                       size_t limit,
                       std::vector<std::pair<std::string, std::string>>* out);

  // Admin operations coordinated with metadata + local storage/Raft.
  leveldb::Status SplitTablet(TabletId id, const leveldb::Slice& split_key);
  leveldb::Status Failover(TabletId id, NodeId preferred_leader = UINT32_MAX);
  leveldb::Status MigrateReplica(TabletId id, NodeId from_node, NodeId to_node);

  MetadataService* metadata() { return &metadata_; }
  std::vector<TabletDescriptor> ListTablets() const;

 private:
  using ReplicaKey = uint64_t;
  static ReplicaKey MakeReplicaKey(TabletId tablet_id, NodeId node_id) {
    return (static_cast<uint64_t>(tablet_id) << 32) | node_id;
  }

  leveldb::Status OpenReplica(const TabletDescriptor& desc, NodeId node_id);
  leveldb::Status EnsureRaft(const TabletDescriptor& desc);
  RaftGroup* FindRaft(TabletId id);
  TabletReplica* FindReplica(TabletId id, NodeId node_id);
  leveldb::Status ProposeOnLeader(TabletId id, const std::string& command);

  std::string data_root_;
  MetadataService metadata_;
  mutable std::mutex mu_;
  std::map<ReplicaKey, std::unique_ptr<TabletReplica>> replicas_;
  std::map<TabletId, std::unique_ptr<RaftGroup>> raft_groups_;
};

}  // namespace leveldb_cluster

#endif  // STORAGE_LEVELDB_CLUSTER_INCLUDE_PROXY_H_
