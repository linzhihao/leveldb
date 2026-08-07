// Copyright 2026 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.

#ifndef STORAGE_LEVELDB_CLUSTER_INCLUDE_TYPES_H_
#define STORAGE_LEVELDB_CLUSTER_INCLUDE_TYPES_H_

#include <cstdint>
#include <string>
#include <vector>

namespace leveldb_cluster {

using TabletId = uint64_t;
using NodeId = uint32_t;
using RaftTerm = uint64_t;
using RaftIndex = uint64_t;

// Identity of one replica of a tablet hosted on a node.
struct ReplicaId {
  TabletId tablet_id = 0;
  NodeId node_id = 0;

  bool operator==(const ReplicaId& o) const {
    return tablet_id == o.tablet_id && node_id == o.node_id;
  }
};

// Routing / placement descriptor for a tablet.
struct TabletDescriptor {
  TabletId id = 0;
  std::string start_key;  // inclusive; empty => -inf
  std::string end_key;    // exclusive; empty => +inf
  NodeId leader = 0;
  std::vector<NodeId> replicas;
};

}  // namespace leveldb_cluster

#endif  // STORAGE_LEVELDB_CLUSTER_INCLUDE_TYPES_H_
