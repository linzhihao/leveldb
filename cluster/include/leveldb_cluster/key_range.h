// Copyright 2026 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.

#ifndef STORAGE_LEVELDB_CLUSTER_INCLUDE_KEY_RANGE_H_
#define STORAGE_LEVELDB_CLUSTER_INCLUDE_KEY_RANGE_H_

#include <string>
#include <utility>
#include <vector>

#include "leveldb/slice.h"
#include "leveldb/status.h"

namespace leveldb_cluster {

// Half-open key range [start, end). Empty start means -inf; empty end means +inf.
class KeyRange {
 public:
  KeyRange() = default;
  KeyRange(std::string start, std::string end);

  const std::string& start() const { return start_; }
  const std::string& end() const { return end_; }

  bool Contains(const leveldb::Slice& key) const;
  bool Overlaps(const KeyRange& other) const;

  // Split into [start, mid) and [mid, end). mid must be inside this range.
  leveldb::Status Split(const leveldb::Slice& mid, KeyRange* left,
                        KeyRange* right) const;

  std::string DebugString() const;

  // Build N contiguous ranges covering the full keyspace using evenly spaced
  // one-byte split points when possible; otherwise a single full range.
  static std::vector<KeyRange> UniformSplits(size_t n);

 private:
  std::string start_;
  std::string end_;
};

// Byte-wise compare with empty acting as -inf (start) / +inf (end).
int CompareKeys(const leveldb::Slice& a, const leveldb::Slice& b);

}  // namespace leveldb_cluster

#endif  // STORAGE_LEVELDB_CLUSTER_INCLUDE_KEY_RANGE_H_
