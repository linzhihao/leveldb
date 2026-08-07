// Copyright 2026 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.
//
// Static range-sharded LevelDB cluster proxy demo (in-process replicas).

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "leveldb_cluster/proxy.h"

int main(int argc, char** argv) {
  const char* root = (argc > 1) ? argv[1] : "cluster_demo_data";
  std::string cleanup = std::string("rm -rf ") + root;
  (void)std::system(cleanup.c_str());

  leveldb_cluster::ClusterProxy proxy(root);
  leveldb::Status s = proxy.Bootstrap(/*tablet_count=*/4, /*replicas=*/{0, 1, 2});
  if (!s.ok()) {
    std::cerr << "bootstrap failed: " << s.ToString() << "\n";
    return 1;
  }

  std::cout << "Bootstrapped tablets:\n";
  for (const auto& t : proxy.ListTablets()) {
    std::printf("  tablet=%llu range=[%s, %s) leader=%u replicas=%zu\n",
                static_cast<unsigned long long>(t.id),
                t.start_key.empty() ? "-inf" : t.start_key.c_str(),
                t.end_key.empty() ? "+inf" : t.end_key.c_str(), t.leader,
                t.replicas.size());
  }

  const char* keys[] = {"alpha", "beta", "mu", "omega", "\xA0late"};
  for (const char* k : keys) {
    s = proxy.Put(k, std::string("v:") + k);
    if (!s.ok()) {
      std::cerr << "put " << k << " failed: " << s.ToString() << "\n";
      return 1;
    }
  }

  std::string value;
  s = proxy.Get("mu", &value);
  if (!s.ok()) {
    std::cerr << "get failed: " << s.ToString() << "\n";
    return 1;
  }
  std::cout << "Get(mu) => " << value << "\n";

  std::vector<std::pair<std::string, std::string>> rows;
  s = proxy.Scan("a", "n", 0, &rows);
  if (!s.ok()) {
    std::cerr << "scan failed: " << s.ToString() << "\n";
    return 1;
  }
  std::cout << "Scan[a,n) =>\n";
  for (const auto& row : rows) {
    std::cout << "  " << row.first << " = " << row.second << "\n";
  }

  auto tablets = proxy.ListTablets();
  if (!tablets.empty()) {
    s = proxy.Failover(tablets.front().id, 1);
    if (!s.ok()) {
      std::cerr << "failover failed: " << s.ToString() << "\n";
      return 1;
    }
    std::cout << "Failover tablet " << tablets.front().id << " -> leader 1\n";
  }

  std::cout << "Demo OK\n";
  return 0;
}
