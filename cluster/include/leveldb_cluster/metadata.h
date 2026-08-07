// Copyright 2026 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.

#ifndef STORAGE_LEVELDB_CLUSTER_INCLUDE_METADATA_H_
#define STORAGE_LEVELDB_CLUSTER_INCLUDE_METADATA_H_

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "leveldb/slice.h"
#include "leveldb/status.h"
#include "leveldb_cluster/key_range.h"
#include "leveldb_cluster/types.h"

namespace leveldb_cluster {

// In-memory metadata service: key-range routing, split, migrate, failover.
// Production deployments would persist this via a small Raft group; the
// prototype keeps state in process memory.
class MetadataService {
 public:
  MetadataService() = default;

  MetadataService(const MetadataService&) = delete;
  MetadataService& operator=(const MetadataService&) = delete;

  // Bootstrap N range tablets covering the full keyspace, each with the given
  // replica placement. replica_nodes[0] is the initial leader for every tablet
  // unless overridden later.
  leveldb::Status BootstrapStaticRangeTablets(
      size_t tablet_count, const std::vector<NodeId>& replica_nodes);

  leveldb::Status Lookup(const leveldb::Slice& key,
                         TabletDescriptor* out) const;
  leveldb::Status GetTablet(TabletId id, TabletDescriptor* out) const;
  std::vector<TabletDescriptor> ListTablets() const;

  // Split tablet at split_key into left (keeps id) and right (new id).
  // Caller is responsible for creating storage/Raft for the new tablet.
  leveldb::Status SplitTablet(TabletId id, const leveldb::Slice& split_key,
                              TabletId new_tablet_id,
                              TabletDescriptor* left_out,
                              TabletDescriptor* right_out);

  // Move one replica placement from from_node to to_node. Does not move data;
  // Cluster coordinates copy/open separately.
  leveldb::Status MigrateReplica(TabletId id, NodeId from_node, NodeId to_node);

  // Elect a new leader among current replicas (prefer preferred if set / valid).
  leveldb::Status Failover(TabletId id, NodeId preferred_leader = UINT32_MAX);

  TabletId next_tablet_id() const;

 private:
  bool RangesOverlapLocked(const KeyRange& range, TabletId ignore_id) const;

  mutable std::mutex mu_;
  std::map<TabletId, TabletDescriptor> tablets_;
  TabletId next_id_ = 1;
};

}  // namespace leveldb_cluster

#endif  // STORAGE_LEVELDB_CLUSTER_INCLUDE_METADATA_H_
