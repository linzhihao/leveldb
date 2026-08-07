// Copyright 2026 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.

#include "leveldb_cluster/metadata.h"

#include <algorithm>

namespace leveldb_cluster {

bool MetadataService::RangesOverlapLocked(const KeyRange& range,
                                          TabletId ignore_id) const {
  for (const auto& kv : tablets_) {
    if (kv.first == ignore_id) {
      continue;
    }
    KeyRange existing(kv.second.start_key, kv.second.end_key);
    if (existing.Overlaps(range)) {
      return true;
    }
  }
  return false;
}

leveldb::Status MetadataService::BootstrapStaticRangeTablets(
    size_t tablet_count, const std::vector<NodeId>& replica_nodes) {
  if (tablet_count == 0) {
    return leveldb::Status::InvalidArgument("tablet_count must be > 0");
  }
  if (replica_nodes.empty()) {
    return leveldb::Status::InvalidArgument("replica_nodes must be non-empty");
  }
  std::lock_guard<std::mutex> lock(mu_);
  if (!tablets_.empty()) {
    return leveldb::Status::InvalidArgument("metadata already bootstrapped");
  }
  std::vector<KeyRange> ranges = KeyRange::UniformSplits(tablet_count);
  for (const KeyRange& range : ranges) {
    TabletDescriptor desc;
    desc.id = next_id_++;
    desc.start_key = range.start();
    desc.end_key = range.end();
    desc.replicas = replica_nodes;
    desc.leader = replica_nodes.front();
    tablets_[desc.id] = desc;
  }
  return leveldb::Status::OK();
}

leveldb::Status MetadataService::Lookup(const leveldb::Slice& key,
                                        TabletDescriptor* out) const {
  if (out == nullptr) {
    return leveldb::Status::InvalidArgument("null output");
  }
  std::lock_guard<std::mutex> lock(mu_);
  for (const auto& kv : tablets_) {
    KeyRange range(kv.second.start_key, kv.second.end_key);
    if (range.Contains(key)) {
      *out = kv.second;
      return leveldb::Status::OK();
    }
  }
  return leveldb::Status::NotFound("no tablet for key");
}

leveldb::Status MetadataService::GetTablet(TabletId id,
                                           TabletDescriptor* out) const {
  if (out == nullptr) {
    return leveldb::Status::InvalidArgument("null output");
  }
  std::lock_guard<std::mutex> lock(mu_);
  auto it = tablets_.find(id);
  if (it == tablets_.end()) {
    return leveldb::Status::NotFound("tablet not found");
  }
  *out = it->second;
  return leveldb::Status::OK();
}

std::vector<TabletDescriptor> MetadataService::ListTablets() const {
  std::lock_guard<std::mutex> lock(mu_);
  std::vector<TabletDescriptor> out;
  out.reserve(tablets_.size());
  for (const auto& kv : tablets_) {
    out.push_back(kv.second);
  }
  return out;
}

leveldb::Status MetadataService::SplitTablet(TabletId id,
                                             const leveldb::Slice& split_key,
                                             TabletId new_tablet_id,
                                             TabletDescriptor* left_out,
                                             TabletDescriptor* right_out) {
  if (left_out == nullptr || right_out == nullptr) {
    return leveldb::Status::InvalidArgument("null split output");
  }
  std::lock_guard<std::mutex> lock(mu_);
  auto it = tablets_.find(id);
  if (it == tablets_.end()) {
    return leveldb::Status::NotFound("tablet not found");
  }
  if (tablets_.find(new_tablet_id) != tablets_.end()) {
    return leveldb::Status::InvalidArgument("new tablet id already exists");
  }
  KeyRange range(it->second.start_key, it->second.end_key);
  KeyRange left;
  KeyRange right;
  leveldb::Status s = range.Split(split_key, &left, &right);
  if (!s.ok()) {
    return s;
  }
  if (RangesOverlapLocked(left, id) || RangesOverlapLocked(right, id)) {
    return leveldb::Status::Corruption("split would overlap existing tablet");
  }

  TabletDescriptor left_desc = it->second;
  left_desc.start_key = left.start();
  left_desc.end_key = left.end();

  TabletDescriptor right_desc = it->second;
  right_desc.id = new_tablet_id;
  right_desc.start_key = right.start();
  right_desc.end_key = right.end();

  tablets_[id] = left_desc;
  tablets_[new_tablet_id] = right_desc;
  if (new_tablet_id >= next_id_) {
    next_id_ = new_tablet_id + 1;
  }
  *left_out = left_desc;
  *right_out = right_desc;
  return leveldb::Status::OK();
}

leveldb::Status MetadataService::MigrateReplica(TabletId id, NodeId from_node,
                                                NodeId to_node) {
  if (from_node == to_node) {
    return leveldb::Status::InvalidArgument("from_node == to_node");
  }
  std::lock_guard<std::mutex> lock(mu_);
  auto it = tablets_.find(id);
  if (it == tablets_.end()) {
    return leveldb::Status::NotFound("tablet not found");
  }
  auto& reps = it->second.replicas;
  auto from_it = std::find(reps.begin(), reps.end(), from_node);
  if (from_it == reps.end()) {
    return leveldb::Status::NotFound("from_node not a replica");
  }
  if (std::find(reps.begin(), reps.end(), to_node) != reps.end()) {
    return leveldb::Status::InvalidArgument("to_node already a replica");
  }
  *from_it = to_node;
  if (it->second.leader == from_node) {
    it->second.leader = to_node;
  }
  return leveldb::Status::OK();
}

leveldb::Status MetadataService::Failover(TabletId id,
                                          NodeId preferred_leader) {
  std::lock_guard<std::mutex> lock(mu_);
  auto it = tablets_.find(id);
  if (it == tablets_.end()) {
    return leveldb::Status::NotFound("tablet not found");
  }
  if (it->second.replicas.empty()) {
    return leveldb::Status::Corruption("tablet has no replicas");
  }
  NodeId next = it->second.replicas.front();
  if (preferred_leader != UINT32_MAX) {
    if (std::find(it->second.replicas.begin(), it->second.replicas.end(),
                  preferred_leader) == it->second.replicas.end()) {
      return leveldb::Status::InvalidArgument("preferred leader not a replica");
    }
    next = preferred_leader;
  } else {
    // Pick a different replica from the current leader when possible.
    for (NodeId n : it->second.replicas) {
      if (n != it->second.leader) {
        next = n;
        break;
      }
    }
  }
  it->second.leader = next;
  return leveldb::Status::OK();
}

TabletId MetadataService::next_tablet_id() const {
  std::lock_guard<std::mutex> lock(mu_);
  return next_id_;
}

}  // namespace leveldb_cluster
