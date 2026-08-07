// Copyright 2026 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.

#include "leveldb_cluster/tablet.h"

#include <sys/stat.h>

#include <cstdio>

#include "leveldb/options.h"
#include "leveldb_cluster/raft.h"

namespace leveldb_cluster {

namespace {

bool MkDirIfMissing(const std::string& path) {
  struct stat st;
  if (stat(path.c_str(), &st) == 0) {
    return S_ISDIR(st.st_mode);
  }
  return mkdir(path.c_str(), 0755) == 0;
}

bool MkDirs(const std::string& path) {
  if (path.empty()) {
    return false;
  }
  std::string cur;
  for (size_t i = 0; i < path.size(); ++i) {
    cur.push_back(path[i]);
    if (path[i] == '/' || i + 1 == path.size()) {
      if (cur.size() == 1 && cur[0] == '/') {
        continue;
      }
      // Trim trailing slash for mkdir except root.
      std::string d = cur;
      if (d.size() > 1 && d.back() == '/') {
        d.pop_back();
      }
      if (!MkDirIfMissing(d)) {
        struct stat st;
        if (stat(d.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
          return false;
        }
      }
    }
  }
  return true;
}

}  // namespace

std::string TabletReplicaPath(const std::string& data_root, TabletId tablet_id,
                              NodeId node_id) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "tablets/t%llu/r%u",
                static_cast<unsigned long long>(tablet_id), node_id);
  if (data_root.empty()) {
    return buf;
  }
  if (data_root.back() == '/') {
    return data_root + buf;
  }
  return data_root + "/" + buf;
}

TabletReplica::TabletReplica(TabletId tablet_id, NodeId node_id, KeyRange range,
                             std::string data_root)
    : tablet_id_(tablet_id),
      node_id_(node_id),
      range_(std::move(range)),
      data_root_(std::move(data_root)),
      db_path_(TabletReplicaPath(data_root_, tablet_id_, node_id_)) {}

TabletReplica::~TabletReplica() { Close(); }

leveldb::Status TabletReplica::Open(bool create_if_missing) {
  if (db_) {
    return leveldb::Status::OK();
  }
  if (!MkDirs(db_path_)) {
    return leveldb::Status::IOError("failed to create tablet directory",
                                    db_path_);
  }
  leveldb::Options options;
  options.create_if_missing = create_if_missing;
  leveldb::DB* raw = nullptr;
  leveldb::Status s = leveldb::DB::Open(options, db_path_, &raw);
  if (!s.ok()) {
    return s;
  }
  db_.reset(raw);
  return leveldb::Status::OK();
}

void TabletReplica::Close() { db_.reset(); }

leveldb::Status TabletReplica::CheckKeyInRange(
    const leveldb::Slice& key) const {
  if (!range_.Contains(key)) {
    return leveldb::Status::InvalidArgument("key out of tablet range");
  }
  return leveldb::Status::OK();
}

leveldb::Status TabletReplica::Put(const leveldb::Slice& key,
                                   const leveldb::Slice& value) {
  if (!db_) {
    return leveldb::Status::IOError("tablet not open");
  }
  leveldb::Status s = CheckKeyInRange(key);
  if (!s.ok()) {
    return s;
  }
  return db_->Put(leveldb::WriteOptions(), key, value);
}

leveldb::Status TabletReplica::Delete(const leveldb::Slice& key) {
  if (!db_) {
    return leveldb::Status::IOError("tablet not open");
  }
  leveldb::Status s = CheckKeyInRange(key);
  if (!s.ok()) {
    return s;
  }
  return db_->Delete(leveldb::WriteOptions(), key);
}

leveldb::Status TabletReplica::Write(leveldb::WriteBatch* batch) {
  if (!db_) {
    return leveldb::Status::IOError("tablet not open");
  }
  return db_->Write(leveldb::WriteOptions(), batch);
}

leveldb::Status TabletReplica::Get(const leveldb::Slice& key,
                                   std::string* value) {
  if (!db_) {
    return leveldb::Status::IOError("tablet not open");
  }
  leveldb::Status s = CheckKeyInRange(key);
  if (!s.ok()) {
    return s;
  }
  return db_->Get(leveldb::ReadOptions(), key, value);
}

leveldb::Status TabletReplica::ApplyCommand(const std::string& command) {
  return DecodeAndApply(command, this);
}

}  // namespace leveldb_cluster
