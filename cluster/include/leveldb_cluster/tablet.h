// Copyright 2026 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.

#ifndef STORAGE_LEVELDB_CLUSTER_INCLUDE_TABLET_H_
#define STORAGE_LEVELDB_CLUSTER_INCLUDE_TABLET_H_

#include <memory>
#include <string>

#include "leveldb/db.h"
#include "leveldb/status.h"
#include "leveldb/write_batch.h"
#include "leveldb_cluster/key_range.h"
#include "leveldb_cluster/types.h"

namespace leveldb_cluster {

// Local LevelDB-backed replica storage for one tablet on one node.
// Directory: <data_root>/tablets/t<id>/r<node_id>
class TabletReplica {
 public:
  TabletReplica(TabletId tablet_id, NodeId node_id, KeyRange range,
                std::string data_root);
  ~TabletReplica();

  TabletReplica(const TabletReplica&) = delete;
  TabletReplica& operator=(const TabletReplica&) = delete;

  leveldb::Status Open(bool create_if_missing = true);
  void Close();

  TabletId tablet_id() const { return tablet_id_; }
  NodeId node_id() const { return node_id_; }
  const KeyRange& range() const { return range_; }
  void set_range(KeyRange range) { range_ = std::move(range); }
  const std::string& db_path() const { return db_path_; }
  bool is_open() const { return db_ != nullptr; }

  leveldb::Status Put(const leveldb::Slice& key, const leveldb::Slice& value);
  leveldb::Status Delete(const leveldb::Slice& key);
  leveldb::Status Write(leveldb::WriteBatch* batch);
  leveldb::Status Get(const leveldb::Slice& key, std::string* value);

  // Apply a committed Raft command payload. Format documented in raft.h.
  leveldb::Status ApplyCommand(const std::string& command);

  leveldb::DB* db() { return db_.get(); }

 private:
  leveldb::Status CheckKeyInRange(const leveldb::Slice& key) const;

  TabletId tablet_id_;
  NodeId node_id_;
  KeyRange range_;
  std::string data_root_;
  std::string db_path_;
  std::unique_ptr<leveldb::DB> db_;
};

std::string TabletReplicaPath(const std::string& data_root, TabletId tablet_id,
                              NodeId node_id);

}  // namespace leveldb_cluster

#endif  // STORAGE_LEVELDB_CLUSTER_INCLUDE_TABLET_H_
