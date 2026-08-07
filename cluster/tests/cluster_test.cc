// Copyright 2026 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "leveldb_cluster/key_range.h"
#include "leveldb_cluster/metadata.h"
#include "leveldb_cluster/proxy.h"
#include "leveldb_cluster/raft.h"

namespace leveldb_cluster {
namespace {

std::string TestDir(const std::string& name) {
  const std::string dir = "tmp_cluster_" + name;
  // Best-effort cleanup for repeated runs.
  std::string cmd = "rm -rf " + dir;
  (void)std::system(cmd.c_str());
  return dir;
}

TEST(KeyRangeTest, ContainsAndSplit) {
  KeyRange full("", "");
  EXPECT_TRUE(full.Contains("a"));
  EXPECT_TRUE(full.Contains("\xff\xff"));

  KeyRange left;
  KeyRange right;
  ASSERT_TRUE(full.Split("m", &left, &right).ok());
  EXPECT_TRUE(left.Contains("a"));
  EXPECT_FALSE(left.Contains("m"));
  EXPECT_TRUE(right.Contains("m"));
  EXPECT_TRUE(right.Contains("z"));
}

TEST(KeyRangeTest, UniformSplitsCoverSpace) {
  auto ranges = KeyRange::UniformSplits(4);
  ASSERT_EQ(ranges.size(), 4u);
  EXPECT_TRUE(ranges.front().start().empty());
  EXPECT_TRUE(ranges.back().end().empty());
  for (size_t i = 1; i < ranges.size(); ++i) {
    EXPECT_EQ(ranges[i - 1].end(), ranges[i].start());
  }
}

TEST(MetadataTest, BootstrapLookupFailoverMigrate) {
  MetadataService meta;
  ASSERT_TRUE(meta.BootstrapStaticRangeTablets(2, {1, 2, 3}).ok());
  auto tablets = meta.ListTablets();
  ASSERT_EQ(tablets.size(), 2u);

  TabletDescriptor d;
  ASSERT_TRUE(meta.Lookup("\x00", &d).ok());
  EXPECT_EQ(d.leader, 1u);

  ASSERT_TRUE(meta.Failover(d.id, 2).ok());
  ASSERT_TRUE(meta.GetTablet(d.id, &d).ok());
  EXPECT_EQ(d.leader, 2u);

  ASSERT_TRUE(meta.MigrateReplica(d.id, 3, 4).ok());
  ASSERT_TRUE(meta.GetTablet(d.id, &d).ok());
  EXPECT_EQ(std::count(d.replicas.begin(), d.replicas.end(), 4), 1);
  EXPECT_EQ(std::count(d.replicas.begin(), d.replicas.end(), 3), 0);
}

TEST(RaftTest, EncodeDecodeRoundTrip) {
  const std::string dir = TestDir("raft");
  TabletReplica replica(1, 0, KeyRange("", ""), dir);
  ASSERT_TRUE(replica.Open(true).ok());
  std::string cmd = EncodePutCommand("k", "v");
  ASSERT_TRUE(DecodeAndApply(cmd, &replica).ok());
  std::string value;
  ASSERT_TRUE(replica.Get("k", &value).ok());
  EXPECT_EQ(value, "v");
  ASSERT_TRUE(DecodeAndApply(EncodeDeleteCommand("k"), &replica).ok());
  EXPECT_TRUE(replica.Get("k", &value).IsNotFound());
}

TEST(ClusterProxyTest, StaticShardingPutGetScan) {
  const std::string dir = TestDir("proxy");
  ClusterProxy proxy(dir);
  ASSERT_TRUE(proxy.Bootstrap(4, {0, 1, 2}).ok());
  ASSERT_EQ(proxy.ListTablets().size(), 4u);

  ASSERT_TRUE(proxy.Put("apple", "1").ok());
  ASSERT_TRUE(proxy.Put("banana", "2").ok());
  ASSERT_TRUE(proxy.Put("cherry", "3").ok());
  ASSERT_TRUE(proxy.Put("\x90mango", "4").ok());

  std::string value;
  ASSERT_TRUE(proxy.Get("banana", &value).ok());
  EXPECT_EQ(value, "2");

  std::vector<std::pair<std::string, std::string>> rows;
  ASSERT_TRUE(proxy.Scan("a", "d", 0, &rows).ok());
  ASSERT_EQ(rows.size(), 3u);
  EXPECT_EQ(rows[0].first, "apple");
  EXPECT_EQ(rows[1].first, "banana");
  EXPECT_EQ(rows[2].first, "cherry");
}

TEST(ClusterProxyTest, ReplicationVisibleOnAllReplicas) {
  const std::string dir = TestDir("repl");
  ClusterProxy proxy(dir);
  ASSERT_TRUE(proxy.Bootstrap(1, {0, 1, 2}).ok());
  ASSERT_TRUE(proxy.Put("key", "val").ok());

  auto tablets = proxy.ListTablets();
  ASSERT_EQ(tablets.size(), 1u);
  // Failover to another replica and read the same key.
  ASSERT_TRUE(proxy.Failover(tablets[0].id, 1).ok());
  std::string value;
  ASSERT_TRUE(proxy.Get("key", &value).ok());
  EXPECT_EQ(value, "val");
}

TEST(ClusterProxyTest, SplitAndFailover) {
  const std::string dir = TestDir("split");
  ClusterProxy proxy(dir);
  ASSERT_TRUE(proxy.Bootstrap(1, {0, 1}).ok());
  ASSERT_TRUE(proxy.Put("a1", "x").ok());
  ASSERT_TRUE(proxy.Put("m1", "y").ok());
  ASSERT_TRUE(proxy.Put("z1", "z").ok());

  auto tablets = proxy.ListTablets();
  ASSERT_EQ(tablets.size(), 1u);
  ASSERT_TRUE(proxy.SplitTablet(tablets[0].id, "m").ok());
  tablets = proxy.ListTablets();
  ASSERT_EQ(tablets.size(), 2u);

  std::string value;
  ASSERT_TRUE(proxy.Get("a1", &value).ok());
  EXPECT_EQ(value, "x");
  ASSERT_TRUE(proxy.Get("m1", &value).ok());
  EXPECT_EQ(value, "y");
  ASSERT_TRUE(proxy.Get("z1", &value).ok());
  EXPECT_EQ(value, "z");
}

TEST(ClusterProxyTest, MigrateReplica) {
  const std::string dir = TestDir("migrate");
  ClusterProxy proxy(dir);
  ASSERT_TRUE(proxy.Bootstrap(1, {0, 1}).ok());
  ASSERT_TRUE(proxy.Put("k", "v").ok());
  auto tablets = proxy.ListTablets();
  ASSERT_TRUE(proxy.MigrateReplica(tablets[0].id, 1, 5).ok());
  tablets = proxy.ListTablets();
  EXPECT_EQ(std::count(tablets[0].replicas.begin(), tablets[0].replicas.end(),
                       5),
            1);
  std::string value;
  ASSERT_TRUE(proxy.Get("k", &value).ok());
  EXPECT_EQ(value, "v");
}

}  // namespace
}  // namespace leveldb_cluster
