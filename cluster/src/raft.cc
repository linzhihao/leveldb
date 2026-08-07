// Copyright 2026 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.

#include "leveldb_cluster/raft.h"

#include <algorithm>

namespace leveldb_cluster {

namespace {

void PutFixed32(std::string* dst, uint32_t v) {
  char buf[4];
  buf[0] = static_cast<char>((v >> 24) & 0xff);
  buf[1] = static_cast<char>((v >> 16) & 0xff);
  buf[2] = static_cast<char>((v >> 8) & 0xff);
  buf[3] = static_cast<char>(v & 0xff);
  dst->append(buf, 4);
}

bool ReadFixed32(const char** p, const char* limit, uint32_t* out) {
  if (*p + 4 > limit) {
    return false;
  }
  const auto* u = reinterpret_cast<const unsigned char*>(*p);
  *out = (static_cast<uint32_t>(u[0]) << 24) | (static_cast<uint32_t>(u[1]) << 16) |
         (static_cast<uint32_t>(u[2]) << 8) | static_cast<uint32_t>(u[3]);
  *p += 4;
  return true;
}

}  // namespace

std::string EncodePutCommand(const leveldb::Slice& key,
                             const leveldb::Slice& value) {
  std::string out;
  out.push_back(static_cast<char>(RaftCommandType::kPut));
  PutFixed32(&out, static_cast<uint32_t>(key.size()));
  out.append(key.data(), key.size());
  PutFixed32(&out, static_cast<uint32_t>(value.size()));
  out.append(value.data(), value.size());
  return out;
}

std::string EncodeDeleteCommand(const leveldb::Slice& key) {
  std::string out;
  out.push_back(static_cast<char>(RaftCommandType::kDelete));
  PutFixed32(&out, static_cast<uint32_t>(key.size()));
  out.append(key.data(), key.size());
  return out;
}

leveldb::Status DecodeAndApply(const std::string& command,
                               TabletReplica* replica) {
  if (replica == nullptr) {
    return leveldb::Status::InvalidArgument("null replica");
  }
  if (command.empty()) {
    return leveldb::Status::Corruption("empty raft command");
  }
  const char* p = command.data();
  const char* limit = p + command.size();
  const char type = *p++;
  uint32_t key_len = 0;
  if (!ReadFixed32(&p, limit, &key_len) || p + key_len > limit) {
    return leveldb::Status::Corruption("bad raft key length");
  }
  leveldb::Slice key(p, key_len);
  p += key_len;
  if (type == static_cast<char>(RaftCommandType::kPut)) {
    uint32_t val_len = 0;
    if (!ReadFixed32(&p, limit, &val_len) || p + val_len > limit) {
      return leveldb::Status::Corruption("bad raft value length");
    }
    leveldb::Slice value(p, val_len);
    return replica->Put(key, value);
  }
  if (type == static_cast<char>(RaftCommandType::kDelete)) {
    return replica->Delete(key);
  }
  return leveldb::Status::Corruption("unknown raft command type");
}

RaftGroup::RaftGroup(TabletId tablet_id, std::vector<NodeId> peers,
                     NodeId leader)
    : tablet_id_(tablet_id), peers_(std::move(peers)), leader_(leader) {
  for (NodeId n : peers_) {
    match_index_[n] = 0;
  }
}

NodeId RaftGroup::leader() const {
  std::lock_guard<std::mutex> lock(mu_);
  return leader_;
}

std::vector<NodeId> RaftGroup::peers() const {
  std::lock_guard<std::mutex> lock(mu_);
  return peers_;
}

RaftIndex RaftGroup::commit_index() const {
  std::lock_guard<std::mutex> lock(mu_);
  return commit_index_;
}

RaftIndex RaftGroup::last_applied() const {
  std::lock_guard<std::mutex> lock(mu_);
  return last_applied_;
}

void RaftGroup::RegisterReplica(NodeId node_id, TabletReplica* replica) {
  std::lock_guard<std::mutex> lock(mu_);
  replicas_[node_id] = replica;
  if (match_index_.find(node_id) == match_index_.end()) {
    match_index_[node_id] = 0;
  }
  if (std::find(peers_.begin(), peers_.end(), node_id) == peers_.end()) {
    peers_.push_back(node_id);
  }
}

void RaftGroup::UnregisterReplica(NodeId node_id) {
  std::lock_guard<std::mutex> lock(mu_);
  replicas_.erase(node_id);
  match_index_.erase(node_id);
  peers_.erase(std::remove(peers_.begin(), peers_.end(), node_id),
               peers_.end());
}

leveldb::Status RaftGroup::SetLeader(NodeId new_leader) {
  std::lock_guard<std::mutex> lock(mu_);
  if (std::find(peers_.begin(), peers_.end(), new_leader) == peers_.end()) {
    return leveldb::Status::InvalidArgument("new leader not in peer set");
  }
  leader_ = new_leader;
  ++term_;
  return leveldb::Status::OK();
}

leveldb::Status RaftGroup::AppendEntry(NodeId node_id,
                                       const RaftLogEntry& entry) {
  // In-process stand-in for AppendEntries RPC: acknowledge that follower
  // node_id has stored `entry` (shared log already holds it).
  std::lock_guard<std::mutex> lock(mu_);
  if (replicas_.find(node_id) == replicas_.end()) {
    return leveldb::Status::NotFound("replica not registered");
  }
  if (entry.index == 0 || entry.index > log_.size()) {
    return leveldb::Status::Corruption("append for unknown log index");
  }
  match_index_[node_id] = entry.index;
  return leveldb::Status::OK();
}

leveldb::Status RaftGroup::ApplyThrough(RaftIndex up_to) {
  while (last_applied_ < up_to) {
    RaftIndex idx = last_applied_ + 1;
    if (idx == 0 || idx > log_.size()) {
      return leveldb::Status::Corruption("apply past end of log");
    }
    const RaftLogEntry& entry = log_[idx - 1];
    for (NodeId peer : peers_) {
      auto it = replicas_.find(peer);
      if (it == replicas_.end() || it->second == nullptr) {
        continue;
      }
      leveldb::Status s = it->second->ApplyCommand(entry.command);
      if (!s.ok()) {
        return s;
      }
    }
    last_applied_ = idx;
  }
  return leveldb::Status::OK();
}

leveldb::Status RaftGroup::Propose(const std::string& command) {
  std::lock_guard<std::mutex> lock(mu_);
  if (replicas_.find(leader_) == replicas_.end()) {
    return leveldb::Status::IOError("leader replica not registered");
  }

  RaftLogEntry entry;
  entry.term = term_;
  entry.index = next_index_++;
  entry.command = command;
  log_.push_back(entry);

  // Synchronous in-process replication: every registered replica acks.
  size_t acks = 0;
  for (NodeId peer : peers_) {
    if (replicas_.find(peer) == replicas_.end()) {
      continue;
    }
    match_index_[peer] = entry.index;
    ++acks;
  }

  const size_t majority = peers_.size() / 2 + 1;
  if (acks < majority) {
    return leveldb::Status::IOError("failed to reach raft majority");
  }

  commit_index_ = std::max(commit_index_, entry.index);
  return ApplyThrough(commit_index_);
}

}  // namespace leveldb_cluster
