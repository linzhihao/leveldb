# LevelDB 核心实现可视化

纯静态页面，不依赖构建工具或真实数据库。用浏览器打开即可对照源码走核心路径。

## 打开方式

直接打开：

```bash
# 任意浏览器
open doc/visualize/index.html
```

或在仓库根目录起一个静态服务器（`file://` 下部分浏览器限制较少，本页不加载外部资源，两种方式都可以）：

```bash
python3 -m http.server 8000 --directory doc/visualize
# 然后访问 http://127.0.0.1:8000/
```

## 模块

1. **总览**：可点击 LSM 结构（WAL / mem / imm / SST / MANIFEST）
2. **Internal Key**：编码 `user_key + (seq<<8|type)`，以及同 key 新版本在前
3. **写路径**：`writers_` 队列、`MakeRoomForWrite`、`BuildBatchGroup`、先 WAL 再 mem
4. **读路径**：snapshot → mem → imm → `Version::Get` → Table index / Bloom / block
5. **SkipList**：插入与查找路径，对应 `FindGreaterOrEqual` / `prev[]`
6. **WAL / SSTable**：32KB 分片与 Footer → index → data
7. **Compaction**：L0 重叠合并、L1+ 选文件、drop 规则、trivial move
8. **Version / 恢复**：`VersionEdit`、`LogAndApply`、CURRENT → MANIFEST → 重放 WAL

右侧源码面板是手写摘录，方便对照，不是完整源文件。
