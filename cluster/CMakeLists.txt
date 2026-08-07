# Copyright 2026 The LevelDB Authors. All rights reserved.
# Optional multi-node tablet/proxy layer built on top of LevelDB.

option(LEVELDB_BUILD_CLUSTER "Build LevelDB multi-node cluster prototype" ON)

if(NOT LEVELDB_BUILD_CLUSTER)
  return()
endif()

add_library(leveldb_cluster
  src/key_range.cc
  src/tablet.cc
  src/raft.cc
  src/metadata.cc
  src/proxy.cc
)

target_include_directories(leveldb_cluster
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(leveldb_cluster
  PUBLIC
    leveldb
)

add_executable(cluster_proxy_demo
  examples/cluster_proxy_demo.cc
)
target_link_libraries(cluster_proxy_demo leveldb_cluster)

if(LEVELDB_BUILD_TESTS)
  add_executable(leveldb_cluster_tests
    tests/cluster_test.cc
  )
  target_link_libraries(leveldb_cluster_tests
    leveldb_cluster
    gmock
    gtest
    gtest_main
  )
  add_test(NAME leveldb_cluster_tests COMMAND leveldb_cluster_tests)
endif()
