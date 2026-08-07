// Copyright 2026 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.

#include "leveldb_cluster/proxy.h"

#include <algorithm>

#include "leveldb/iterator.h"
#include "leveldb/options.h"

namespace leveldb_cluster {

ClusterProxy::ClusterProxy(std::string data_root)
    : data_root_(std::move(data_root)) {}

ClusterProxy::~ClusterProxy() = default;

leveldb::Status ClusterProxy::OpenReplica(const TabletDescriptor& desc,
                                          NodeId node_id) {
  const ReplicaKey key = MakeReplicaKey(desc.id, node_id);
  if (replicas_.find(key) != replicas_.end()) {
    return leveldb::Status::OK();
  }
  KeyRange range(desc.start_key, desc.end_key);
  auto replica =
      std::make_unique<TabletReplica>(desc.id, node_id, range, data_root_);
  leveldb::Status s = replica->Open(true);
  if (!s.ok()) {
    return s;
  }
  replicas_[key] = std::move(replica);
  return leveldb::Status::OK();
}

leveldb::Status ClusterProxy::EnsureRaft(const TabletDescriptor& desc) {
  auto it = raft_groups_.find(desc.id);
  if (it == raft_groups_.end()) {
    auto raft =
        std::make_unique<RaftGroup>(desc.id, desc.replicas, desc.leader);
    it = raft_groups_.emplace(desc.id, std::move(raft)).first;
  }
  RaftGroup* raft = it->second.get();
  for (NodeId node : desc.replicas) {
    TabletReplica* replica = FindReplica(desc.id, node);
    if (replica == nullptr) {
      return leveldb::Status::NotFound("replica missing for raft register");
    }
    raft->RegisterReplica(node, replica);
  }
  leveldb::Status s = raft->SetLeader(desc.leader);
  return s;
}

TabletReplica* ClusterProxy::FindReplica(TabletId id, NodeId node_id) {
  auto it = replicas_.find(MakeReplicaKey(id, node_id));
  if (it == replicas_.end()) {
    return nullptr;
  }
  return it->second.get();
}

RaftGroup* ClusterProxy::FindRaft(TabletId id) {
  auto it = raft_groups_.find(id);
  if (it == raft_groups_.end()) {
    return nullptr;
  }
  return it->second.get();
}

leveldb::Status ClusterProxy::Bootstrap(
    size_t tablet_count, const std::vector<NodeId>& replica_nodes) {
  leveldb::Status s =
      metadata_.BootstrapStaticRangeTablets(tablet_count, replica_nodes);
  if (!s.ok()) {
    return s;
  }
  std::lock_guard<std::mutex> lock(mu_);
  for (const TabletDescriptor& desc : metadata_.ListTablets()) {
    for (NodeId node : desc.replicas) {
      s = OpenReplica(desc, node);
      if (!s.ok()) {
        return s;
      }
    }
    s = EnsureRaft(desc);
    if (!s.ok()) {
      return s;
    }
  }
  return leveldb::Status::OK();
}

leveldb::Status ClusterProxy::ProposeOnLeader(TabletId id,
                                              const std::string& command) {
  std::lock_guard<std::mutex> lock(mu_);
  RaftGroup* raft = FindRaft(id);
  if (raft == nullptr) {
    return leveldb::Status::NotFound("raft group not found");
  }
  return raft->Propose(command);
}

leveldb::Status ClusterProxy::Put(const leveldb::Slice& key,
                                  const leveldb::Slice& value) {
  TabletDescriptor desc;
  leveldb::Status s = metadata_.Lookup(key, &desc);
  if (!s.ok()) {
    return s;
  }
  return ProposeOnLeader(desc.id, EncodePutCommand(key, value));
}

leveldb::Status ClusterProxy::Delete(const leveldb::Slice& key) {
  TabletDescriptor desc;
  leveldb::Status s = metadata_.Lookup(key, &desc);
  if (!s.ok()) {
    return s;
  }
  return ProposeOnLeader(desc.id, EncodeDeleteCommand(key));
}

leveldb::Status ClusterProxy::Get(const leveldb::Slice& key,
                                  std::string* value) {
  TabletDescriptor desc;
  leveldb::Status s = metadata_.Lookup(key, &desc);
  if (!s.ok()) {
    return s;
  }
  std::lock_guard<std::mutex> lock(mu_);
  TabletReplica* replica = FindReplica(desc.id, desc.leader);
  if (replica == nullptr) {
    return leveldb::Status::NotFound("leader replica not open");
  }
  return replica->Get(key, value);
}

leveldb::Status ClusterProxy::Scan(
    const leveldb::Slice& start, const leveldb::Slice& end, size_t limit,
    std::vector<std::pair<std::string, std::string>>* out) {
  if (out == nullptr) {
    return leveldb::Status::InvalidArgument("null scan output");
  }
  out->clear();
  std::vector<TabletDescriptor> tablets = metadata_.ListTablets();
  std::sort(tablets.begin(), tablets.end(),
            [](const TabletDescriptor& a, const TabletDescriptor& b) {
              return a.start_key < b.start_key;
            });

  std::lock_guard<std::mutex> lock(mu_);
  for (const TabletDescriptor& desc : tablets) {
    KeyRange range(desc.start_key, desc.end_key);
    // Skip tablets entirely before [start, end).
    if (!end.empty() && !desc.start_key.empty() && desc.start_key >= end.ToString()) {
      continue;
    }
    if (!start.empty() && !desc.end_key.empty() && desc.end_key <= start.ToString()) {
      continue;
    }
    TabletReplica* replica = FindReplica(desc.id, desc.leader);
    if (replica == nullptr || replica->db() == nullptr) {
      return leveldb::Status::IOError("leader replica missing during scan");
    }
    std::unique_ptr<leveldb::Iterator> it(
        replica->db()->NewIterator(leveldb::ReadOptions()));
    if (start.empty()) {
      it->SeekToFirst();
    } else {
      it->Seek(start);
    }
    for (; it->Valid(); it->Next()) {
      if (!end.empty() && it->key().compare(end) >= 0) {
        break;
      }
      if (!range.Contains(it->key())) {
        continue;
      }
      out->emplace_back(it->key().ToString(), it->value().ToString());
      if (limit != 0 && out->size() >= limit) {
        return leveldb::Status::OK();
      }
    }
    if (!it->status().ok()) {
      return it->status();
    }
  }
  return leveldb::Status::OK();
}

leveldb::Status ClusterProxy::SplitTablet(TabletId id,
                                          const leveldb::Slice& split_key) {
  TabletDescriptor old_desc;
  leveldb::Status s = metadata_.GetTablet(id, &old_desc);
  if (!s.ok()) {
    return s;
  }
  const TabletId new_id = metadata_.next_tablet_id();
  TabletDescriptor left;
  TabletDescriptor right;
  s = metadata_.SplitTablet(id, split_key, new_id, &left, &right);
  if (!s.ok()) {
    return s;
  }

  std::lock_guard<std::mutex> lock(mu_);
  // Update left replica ranges; create right replicas by opening new dirs.
  // Prototype split does not physically move existing keys; keys already in
  // the left LevelDB that belong to the right range remain until compacted /
  // migrated. Reads route by metadata, so Get for right-range keys hits the
  // new tablet (empty until rewritten). For the prototype we copy overlapping
  // keys into the new tablet from the old leader.
  for (NodeId node : left.replicas) {
    TabletReplica* replica = FindReplica(left.id, node);
    if (replica != nullptr) {
      replica->set_range(KeyRange(left.start_key, left.end_key));
    }
  }

  for (NodeId node : right.replicas) {
    s = OpenReplica(right, node);
    if (!s.ok()) {
      return s;
    }
  }
  s = EnsureRaft(right);
  if (!s.ok()) {
    return s;
  }

  // Copy keys in [split, old_end) from old leader into the new tablet via Raft.
  TabletReplica* src = FindReplica(left.id, left.leader);
  RaftGroup* right_raft = FindRaft(right.id);
  if (src == nullptr || src->db() == nullptr || right_raft == nullptr) {
    return leveldb::Status::IOError("split copy source/dest missing");
  }
  std::unique_ptr<leveldb::Iterator> it(
      src->db()->NewIterator(leveldb::ReadOptions()));
  KeyRange right_range(right.start_key, right.end_key);
  for (it->Seek(split_key); it->Valid(); it->Next()) {
    if (!right_range.Contains(it->key())) {
      break;
    }
    s = right_raft->Propose(EncodePutCommand(it->key(), it->value()));
    if (!s.ok()) {
      return s;
    }
  }
  return it->status();
}

leveldb::Status ClusterProxy::Failover(TabletId id, NodeId preferred_leader) {
  leveldb::Status s = metadata_.Failover(id, preferred_leader);
  if (!s.ok()) {
    return s;
  }
  TabletDescriptor desc;
  s = metadata_.GetTablet(id, &desc);
  if (!s.ok()) {
    return s;
  }
  std::lock_guard<std::mutex> lock(mu_);
  RaftGroup* raft = FindRaft(id);
  if (raft == nullptr) {
    return leveldb::Status::NotFound("raft group not found");
  }
  return raft->SetLeader(desc.leader);
}

leveldb::Status ClusterProxy::MigrateReplica(TabletId id, NodeId from_node,
                                             NodeId to_node) {
  TabletDescriptor before;
  leveldb::Status s = metadata_.GetTablet(id, &before);
  if (!s.ok()) {
    return s;
  }
  s = metadata_.MigrateReplica(id, from_node, to_node);
  if (!s.ok()) {
    return s;
  }
  TabletDescriptor after;
  s = metadata_.GetTablet(id, &after);
  if (!s.ok()) {
    return s;
  }

  std::lock_guard<std::mutex> lock(mu_);
  // Open destination replica and copy from a surviving replica (prefer leader).
  s = OpenReplica(after, to_node);
  if (!s.ok()) {
    return s;
  }
  TabletReplica* src = FindReplica(id, after.leader);
  if (src == nullptr || src->node_id() == to_node) {
    // Leader was migrated; use any other replica as source.
    src = nullptr;
    for (NodeId n : after.replicas) {
      if (n != to_node) {
        src = FindReplica(id, n);
        if (src != nullptr) {
          break;
        }
      }
    }
  }
  TabletReplica* dst = FindReplica(id, to_node);
  if (src == nullptr || dst == nullptr || src->db() == nullptr) {
    return leveldb::Status::IOError("migrate copy source/dest missing");
  }
  std::unique_ptr<leveldb::Iterator> it(
      src->db()->NewIterator(leveldb::ReadOptions()));
  for (it->SeekToFirst(); it->Valid(); it->Next()) {
    s = dst->Put(it->key(), it->value());
    if (!s.ok()) {
      return s;
    }
  }
  if (!it->status().ok()) {
    return it->status();
  }

  RaftGroup* raft = FindRaft(id);
  if (raft == nullptr) {
    return leveldb::Status::NotFound("raft group not found");
  }
  raft->UnregisterReplica(from_node);
  raft->RegisterReplica(to_node, dst);
  replicas_.erase(MakeReplicaKey(id, from_node));
  return raft->SetLeader(after.leader);
}

std::vector<TabletDescriptor> ClusterProxy::ListTablets() const {
  return metadata_.ListTablets();
}

}  // namespace leveldb_cluster
