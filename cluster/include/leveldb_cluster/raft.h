// Copyright 2026 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.

#ifndef STORAGE_LEVELDB_CLUSTER_INCLUDE_RAFT_H_
#define STORAGE_LEVELDB_CLUSTER_INCLUDE_RAFT_H_

#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "leveldb/status.h"
#include "leveldb_cluster/tablet.h"
#include "leveldb_cluster/types.h"

namespace leveldb_cluster {

// Command encoding for Raft log entries applied to LevelDB:
//   Put:    'P' + u32be key_len + key + u32be val_len + value
//   Delete: 'D' + u32be key_len + key
enum class RaftCommandType : char { kPut = 'P', kDelete = 'D' };

std::string EncodePutCommand(const leveldb::Slice& key,
                             const leveldb::Slice& value);
std::string EncodeDeleteCommand(const leveldb::Slice& key);
leveldb::Status DecodeAndApply(const std::string& command, TabletReplica* replica);

struct RaftLogEntry {
  RaftTerm term = 0;
  RaftIndex index = 0;
  std::string command;
};

// Minimal in-process Raft group for one tablet.
// Leader proposes -> append locally -> sync append to followers -> majority
// commit -> apply in order to each replica's LevelDB.
class RaftGroup {
 public:
  RaftGroup(TabletId tablet_id, std::vector<NodeId> peers, NodeId leader);
  ~RaftGroup() = default;

  RaftGroup(const RaftGroup&) = delete;
  RaftGroup& operator=(const RaftGroup&) = delete;

  TabletId tablet_id() const { return tablet_id_; }
  NodeId leader() const;
  std::vector<NodeId> peers() const;
  RaftIndex commit_index() const;
  RaftIndex last_applied() const;

  void RegisterReplica(NodeId node_id, TabletReplica* replica);
  void UnregisterReplica(NodeId node_id);

  // Transfer leadership (used by metadata failover).
  leveldb::Status SetLeader(NodeId new_leader);

  // Propose a command on the current leader. Blocks until majority commit +
  // apply on the leader replica.
  leveldb::Status Propose(const std::string& command);

  // Append an already-chosen entry on a follower (used by leader during Propose).
  leveldb::Status AppendEntry(NodeId node_id, const RaftLogEntry& entry);

 private:
  leveldb::Status ApplyThrough(RaftIndex up_to);

  mutable std::mutex mu_;
  TabletId tablet_id_;
  std::vector<NodeId> peers_;
  NodeId leader_;
  RaftTerm term_ = 1;
  RaftIndex next_index_ = 1;
  RaftIndex commit_index_ = 0;
  RaftIndex last_applied_ = 0;
  std::vector<RaftLogEntry> log_;  // 1-based via index field; vector is 0-based dense
  std::unordered_map<NodeId, TabletReplica*> replicas_;
  std::unordered_map<NodeId, RaftIndex> match_index_;
};

}  // namespace leveldb_cluster

#endif  // STORAGE_LEVELDB_CLUSTER_INCLUDE_RAFT_H_
