// Copyright 2026 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.

#include "leveldb_cluster/key_range.h"

#include <cassert>

namespace leveldb_cluster {

namespace {

// Compare with empty acting as -inf when as_start is true, else +inf.
int BoundCompare(const leveldb::Slice& key, const std::string& bound,
                 bool bound_is_start) {
  if (bound.empty()) {
    return bound_is_start ? 1 : -1;  // key > -inf ; key < +inf
  }
  return key.compare(bound);
}

}  // namespace

KeyRange::KeyRange(std::string start, std::string end)
    : start_(std::move(start)), end_(std::move(end)) {}

int CompareKeys(const leveldb::Slice& a, const leveldb::Slice& b) {
  return a.compare(b);
}

bool KeyRange::Contains(const leveldb::Slice& key) const {
  if (BoundCompare(key, start_, true) < 0) {
    return false;
  }
  if (!end_.empty() && key.compare(end_) >= 0) {
    return false;
  }
  return true;
}

bool KeyRange::Overlaps(const KeyRange& other) const {
  // [s1, e1) overlaps [s2, e2) iff s1 < e2 && s2 < e1 (with empty bounds).
  auto less = [](const std::string& a, const std::string& b, bool a_is_start,
                 bool b_is_start) {
    if (a.empty() && b.empty()) {
      // -inf < -inf is false; -inf < +inf true; +inf < +inf false; +inf < -inf false
      if (a_is_start && !b_is_start) return true;
      return false;
    }
    if (a.empty()) {
      return a_is_start;  // -inf < anything; +inf < anything is false
    }
    if (b.empty()) {
      return !b_is_start;  // anything < +inf; anything < -inf is false
    }
    return a < b;
  };
  return less(start_, other.end_, true, false) &&
         less(other.start_, end_, true, false);
}

leveldb::Status KeyRange::Split(const leveldb::Slice& mid, KeyRange* left,
                                KeyRange* right) const {
  if (left == nullptr || right == nullptr) {
    return leveldb::Status::InvalidArgument("null split output");
  }
  if (!Contains(mid)) {
    return leveldb::Status::InvalidArgument("split key not in range");
  }
  if (!start_.empty() && mid.compare(start_) == 0) {
    return leveldb::Status::InvalidArgument("split key equals range start");
  }
  *left = KeyRange(start_, mid.ToString());
  *right = KeyRange(mid.ToString(), end_);
  return leveldb::Status::OK();
}

std::string KeyRange::DebugString() const {
  std::string s = "[";
  s += start_.empty() ? "-inf" : start_;
  s += ", ";
  s += end_.empty() ? "+inf" : end_;
  s += ")";
  return s;
}

std::vector<KeyRange> KeyRange::UniformSplits(size_t n) {
  std::vector<KeyRange> out;
  if (n == 0) {
    return out;
  }
  if (n == 1) {
    out.emplace_back("", "");
    return out;
  }
  // Split the unsigned byte space using single-byte boundaries when n-1 <= 255.
  // For larger n, fall back to fewer coarse splits then leave remainder merged.
  size_t splits = n;
  if (splits > 256) {
    splits = 256;
  }
  std::string prev;
  for (size_t i = 1; i < splits; ++i) {
    unsigned char b =
        static_cast<unsigned char>((i * 256) / splits);  // 0..255 exclusive ends
    if (b == 0) {
      continue;
    }
    std::string bound(1, static_cast<char>(b));
    if (bound == prev) {
      continue;
    }
    out.emplace_back(prev, bound);
    prev = bound;
  }
  out.emplace_back(prev, "");
  // If we produced fewer than n due to collisions, that is acceptable for the
  // prototype bootstrap helper.
  return out;
}

}  // namespace leveldb_cluster
