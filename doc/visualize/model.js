/* Source excerpts and demo data for the LevelDB visualizer. */
const SRC = {
  client: {
    file: "include/leveldb/db.h",
    fn: "DB::Put / DB::Get / DB::Write",
    note: "对外 API。Put/Delete 最终都走到 DBImpl::Write。",
    code: `virtual Status Put(const WriteOptions& options,
                   const Slice& key, const Slice& value);
virtual Status Delete(const WriteOptions& options, const Slice& key);
virtual Status Write(const WriteOptions& options, WriteBatch* updates);
virtual Status Get(const ReadOptions& options,
                   const Slice& key, std::string* value);`,
  },
  dbimpl: {
    file: "db/db_impl.h",
    fn: "class DBImpl",
    note: "运行时状态：mem_/imm_、WAL、writers_ 队列、VersionSet、后台 compact。",
    code: `MemTable* mem_;
MemTable* imm_;            // 正在刷盘的只读 memtable
WritableFile* logfile_;
log::Writer* log_;
std::deque<Writer*> writers_;
VersionSet* const versions_;
port::Mutex mutex_;`,
  },
  wal: {
    file: "db/log_format.h + db/log_writer.cc",
    fn: "log::Writer::AddRecord",
    note: "32KB block。记录头：checksum(4) + length(2) + type(1)。",
    code: `enum RecordType { kFullType=1, kFirstType=2, kMiddleType=3, kLastType=4 };
static const int kBlockSize = 32768;
static const int kHeaderSize = 4 + 2 + 1;  // crc, len, type

// 先写 WAL，再改 memtable，保证崩溃可重放
status = log_->AddRecord(WriteBatchInternal::Contents(write_batch));
if (status.ok() && options.sync) status = logfile_->Sync();`,
  },
  mem: {
    file: "db/memtable.cc",
    fn: "MemTable::Add",
    note: "Arena 分配一整条 entry，再把指针插入 SkipList。",
    code: `// key_size | userkey | tag=(seq<<8|type) | value_size | value
char* buf = arena_.Allocate(encoded_len);
char* p = EncodeVarint32(buf, internal_key_size);
memcpy(p, key.data(), key_size); p += key_size;
EncodeFixed64(p, (s << 8) | type); p += 8;
p = EncodeVarint32(p, val_size);
memcpy(p, value.data(), val_size);
table_.Insert(buf);`,
  },
  imm: {
    file: "db/db_impl.cc",
    fn: "DBImpl::MakeRoomForWrite / CompactMemTable",
    note: "mem 满则把当前表变成 imm_，开新 log/mem，后台刷成 SST。",
    code: `imm_ = mem_;
has_imm_.store(true, std::memory_order_release);
mem_ = new MemTable(internal_comparator_);
mem_->Ref();
MaybeScheduleCompaction();
// 后台：
Status s = WriteLevel0Table(imm_, &edit, base);
edit.SetLogNumber(logfile_number_);
s = versions_->LogAndApply(&edit, &mutex_);`,
  },
  version: {
    file: "db/version_set.h",
    fn: "class Version",
    note: "一个 Version 是各层 SST 的快照。Iterator / Get 会 Ref，防止 compact 删文件。",
    code: `std::vector<FileMetaData*> files_[config::kNumLevels];
void Ref();
void Unref();
Status Get(const ReadOptions&, const LookupKey& key,
           std::string* val, GetStats* stats);
int PickLevelForMemTableOutput(const Slice& smallest,
                               const Slice& largest);`,
  },
  manifest: {
    file: "doc/impl.md + db/version_set.cc",
    fn: "VersionSet::LogAndApply / Recover",
    note: "CURRENT 是一行文本，指向最新 MANIFEST。MANIFEST 本身是一条 VersionEdit 日志。",
    code: `// CURRENT 内容类似：MANIFEST-000028
Status VersionSet::LogAndApply(VersionEdit* edit, port::Mutex* mu);
Status VersionSet::Recover(bool* save_manifest);
edit->AddFile(level, number, file_size, smallest, largest);
edit->RemoveFile(level, number);
edit->SetLogNumber(logfile_number_);`,
  },
  compact: {
    file: "db/db_impl.cc",
    fn: "BackgroundCompaction / DoCompactionWork",
    note: "优先刷 imm_。否则 PickCompaction；可 trivial move，否则归并并按 snapshot 丢版本。",
    code: `if (imm_ != nullptr) { CompactMemTable(); return; }
c = versions_->PickCompaction();
if (!is_manual && c->IsTrivialMove()) {
  c->edit()->RemoveFile(c->level(), f->number);
  c->edit()->AddFile(c->level()+1, f->number, ...);
  versions_->LogAndApply(c->edit(), &mutex_);
} else {
  DoCompactionWork(compact);
}`,
  },
  ikey: {
    file: "db/dbformat.h",
    fn: "InternalKeyComparator / ParseInternalKey",
    note: "先比 user_key，再比递减的 sequence（编码在 tag 高 56 位）。",
    code: `enum ValueType { kTypeDeletion = 0x0, kTypeValue = 0x1 };
// tag = (sequence << 8) | type
uint64_t num = DecodeFixed64(internal_key.data() + n - 8);
result->sequence = num >> 8;
result->type = static_cast<ValueType>(num & 0xff);
// 比较：user_key 升序，sequence 降序，所以新版本排前面`,
  },
  write: {
    file: "db/db_impl.cc",
    fn: "DBImpl::Write",
    note: "队首线程负责 WAL + memtable，然后唤醒被 batch 进去的其它 Writer。",
    code: `writers_.push_back(&w);
while (!w.done && &w != writers_.front()) w.cv.Wait();
Status status = MakeRoomForWrite(updates == nullptr);
WriteBatch* write_batch = BuildBatchGroup(&last_writer);
WriteBatchInternal::SetSequence(write_batch, last_sequence + 1);
mutex_.Unlock();
status = log_->AddRecord(...);
status = WriteBatchInternal::InsertInto(write_batch, mem_);
mutex_.Lock();`,
  },
  writeRoom: {
    file: "db/db_impl.cc",
    fn: "DBImpl::MakeRoomForWrite",
    note: "L0≥8 延迟 1ms；mem 未满则返回；imm 未刷完或 L0≥12 则等待。",
    code: `if (NumLevelFiles(0) >= kL0_SlowdownWritesTrigger) Sleep(1ms);
else if (mem_->ApproximateMemoryUsage() <= write_buffer_size) break;
else if (imm_ != nullptr) background_work_finished_signal_.Wait();
else if (NumLevelFiles(0) >= kL0_StopWritesTrigger) Wait();
else { /* 切新 log/mem，imm_=旧 mem */ }`,
  },
  writeGroup: {
    file: "db/db_impl.cc",
    fn: "DBImpl::BuildBatchGroup",
    note: "把队首后面的小 WriteBatch 拼在一起，但 sync 写不会并入非 sync 组。",
    code: `size_t max_size = 1 << 20;
if (size <= (128 << 10)) max_size = size + (128 << 10);
if (w->sync && !first->sync) break;
WriteBatchInternal::Append(result, w->batch);`,
  },
  read: {
    file: "db/db_impl.cc",
    fn: "DBImpl::Get",
    note: "持锁 Ref mem/imm/Version，解锁后查，避免读文件时卡住写线程。",
    code: `snapshot = options.snapshot
  ? snapshot->sequence_number() : versions_->LastSequence();
mem->Ref(); if (imm) imm->Ref(); current->Ref();
mutex_.Unlock();
LookupKey lkey(key, snapshot);
if (mem->Get(lkey, value, &s)) { /* hit */ }
else if (imm && imm->Get(lkey, value, &s)) { /* hit */ }
else s = current->Get(options, lkey, value, &stats);`,
  },
  readVersion: {
    file: "db/version_set.cc",
    fn: "Version::Get / ForEachOverlapping",
    note: "L0 从新到旧扫重叠文件；L≥1 用 FindFile 二分。第一次 miss 的文件计入 seek compact。",
    code: `void ForEachOverlapping(..., bool (*func)(void*, int, FileMetaData*));
state.s = table_cache_->Get(..., ikey, &saver, SaveValue);
switch (saver.state) {
  case kNotFound: return true;   // 继续更老的文件
  case kFound:    return false;  // 最新可见版本
  case kDeleted:  return false;
}`,
  },
  readTable: {
    file: "table/table.cc + table/filter_block.cc",
    fn: "Table::InternalGet",
    note: "index block 定位 data block；filter 说不在则跳过 IO。",
    code: `Iterator* iiter = index_block->NewIterator(comparator);
iiter->Seek(k);
if (filter && !filter->KeyMayMatch(handle.offset(), k)) {
  // 确定不在，不必读 data block
} else {
  Iterator* block_iter = BlockReader(...);
  block_iter->Seek(k);
}`,
  },
  skip: {
    file: "db/skiplist.h",
    fn: "SkipList::FindGreaterOrEqual / Insert",
    note: "从最高层向右走到不能再走，记录 prev[level]，再降一层。插入用 release-store 发布指针。",
    code: `Node* x = head_;
int level = GetMaxHeight() - 1;
while (true) {
  Node* next = x->Next(level);
  if (KeyIsAfterNode(key, next)) x = next;
  else {
    if (prev) prev[level] = x;
    if (level == 0) return next;
    else level--;
  }
}`,
  },
  skipInsert: {
    file: "db/skiplist.h",
    fn: "SkipList::Insert / RandomHeight",
    note: "高度以 1/4 概率 +1，上限 12。节点永不删除，读无需锁。",
    code: `int height = 1;
while (height < kMaxHeight && rnd_.OneIn(4)) height++;
Node* x = NewNode(key, height);
for (int i = 0; i < height; i++) {
  x->NoBarrier_SetNext(i, prev[i]->NoBarrier_Next(i));
  prev[i]->SetNext(i, x);  // release
}`,
  },
  walFmt: {
    file: "doc/log_format.md",
    fn: "record layout",
    note: "块尾不足 7 字节只能填 trailer。跨块记录拆成 FIRST/MIDDLE/LAST。",
    code: `record := checksum:uint32 | length:uint16 | type:uint8 | data[length]
FULL=1 FIRST=2 MIDDLE=3 LAST=4
// 好处：损坏时跳到下一 32KB 边界即可重同步`,
  },
  sstFmt: {
    file: "doc/table_format.md + table/format.h",
    fn: "Footer / BlockHandle",
    note: "Footer 固定在文件末尾：metaindex_handle + index_handle + magic。",
    code: `[data blocks][meta/filter][metaindex][index][Footer]
BlockHandle { offset: varint64, size: varint64 }
Footer {
  metaindex_handle, index_handle,
  padding to 40 bytes,
  magic = 0xdb4775248b80fb57
}`,
  },
  sstBlock: {
    file: "table/block_builder.cc",
    fn: "BlockBuilder / restart",
    note: "块内前缀压缩；每隔 restart_interval 条记一个完整 key 偏移。",
    code: `// entry: shared | non_shared | value_len | key_delta | value
// trailer: restart_offset[] | num_restarts
Iterator 二分 restart 数组，再线性扫一个区间。`,
  },
  compactPick: {
    file: "db/version_set.cc",
    fn: "VersionSet::PickCompaction",
    note: "L0 因文件可重叠，可能一次带上多个 L0 文件。其它层轮转 key 空间。",
    code: `// score = L0 文件数/4  或  bytes(L) / MaxBytesForLevel(L)
// 选 level L 的一个文件 + L+1 中所有重叠文件
// L0 还要把互相重叠的其它 L0 文件并进来`,
  },
  compactDrop: {
    file: "db/db_impl.cc",
    fn: "DBImpl::DoCompactionWork",
    note: "同一 user_key 只保留对 oldest snapshot 仍可见的版本。",
    code: `if (last_sequence_for_key <= compact->smallest_snapshot)
  drop = true;  // 被更新的版本挡住
else if (ikey.type == kTypeDeletion
      && ikey.sequence <= smallest_snapshot
      && compaction->IsBaseLevelForKey(ikey.user_key))
  drop = true;  // 删除标记已覆盖所有更老层`,
  },
  recover: {
    file: "doc/impl.md + db/db_impl.cc",
    fn: "DBImpl::Recover / RecoverLogFile",
    note: "打开数据库时重建 Version，并把未 checkpoint 的 log 重放进 memtable / L0。",
    code: `Read CURRENT → 打开 MANIFEST → VersionSet::Recover
Clean up stale files
Convert leftover log to a new level-0 sstable
Start a new log with recovered sequence#`,
  },
};

const WRITE_STEPS = [
  {
    src: "write",
    title: "入队 Writer",
    desc: "每个 Write 在栈上构造 Writer，push 到 writers_。不是队首就 cv.Wait()，避免多线程同时写同一 log。",
    queue: [
      { id: "W1", text: "Put foo=v3", state: "head" },
      { id: "W2", text: "Put bar=1", state: "" },
      { id: "W3", text: "Put foo=v4 sync", state: "" },
    ],
    wal: "",
    mem: "foo@6=v2",
    room: "mem ≈ 2MB / 4MB，L0 = 2 个文件",
  },
  {
    src: "writeRoom",
    title: "MakeRoomForWrite",
    desc: "检查后台错误、L0 慢写（≥8）、mem 是否已满、imm 是否还在刷、L0 硬限制（≥12）。这里 mem 未满，继续。",
    queue: [
      { id: "W1", text: "Put foo=v3", state: "head" },
      { id: "W2", text: "Put bar=1", state: "" },
      { id: "W3", text: "Put foo=v4 sync", state: "" },
    ],
    wal: "",
    mem: "foo@6=v2",
    room: "未触发切表。kL0_SlowdownWritesTrigger=8，kL0_StopWritesTrigger=12",
  },
  {
    src: "writeGroup",
    title: "BuildBatchGroup",
    desc: "W1 是非 sync。W2 可并入同一批。W3 带 sync，不能并进非 sync 组，留给下一轮。",
    queue: [
      { id: "W1", text: "Put foo=v3", state: "head grouped" },
      { id: "W2", text: "Put bar=1", state: "grouped" },
      { id: "W3", text: "Put foo=v4 sync", state: "" },
    ],
    wal: "",
    mem: "foo@6=v2",
    room: "last_sequence=6 → 这批从 7 开始，共 2 条",
  },
  {
    src: "wal",
    title: "先写 WAL",
    desc: "解锁后 log_->AddRecord(batch 字节)。W1 未要求 sync，只推到 OS 缓冲。崩溃丢的是「未 sync 的尾巴」。",
    queue: [
      { id: "W1", text: "Put foo=v3", state: "head grouped" },
      { id: "W2", text: "Put bar=1", state: "grouped" },
      { id: "W3", text: "Put foo=v4 sync", state: "" },
    ],
    wal: "FULL seq=7 count=2  [Put foo=v3][Put bar=1]",
    mem: "foo@6=v2",
    room: "此时 mem 尚未改，崩溃重放 WAL 即可",
  },
  {
    src: "mem",
    title: "InsertInto mem_",
    desc: "WriteBatch::Iterate 回调 MemTableInserter：每条记录分配 Arena 条目并 SkipList::Insert。现在读能看到 seq 7/8。",
    queue: [
      { id: "W1", text: "Put foo=v3", state: "head grouped" },
      { id: "W2", text: "Put bar=1", state: "grouped" },
      { id: "W3", text: "Put foo=v4 sync", state: "" },
    ],
    wal: "FULL seq=7 count=2",
    mem: "bar@8=1  ·  foo@7=v3  ·  foo@6=v2",
    room: "SetLastSequence(8)。同 key 新版本在 SkipList 更前",
  },
  {
    src: "write",
    title: "出队并唤醒",
    desc: "弹出到 last_writer（W2），给 W2 填 status 并 Signal。再 Signal 新队首 W3。W3 下一轮单独做 sync 写。",
    queue: [
      { id: "W1", text: "Put foo=v3", state: "done" },
      { id: "W2", text: "Put bar=1", state: "done" },
      { id: "W3", text: "Put foo=v4 sync", state: "head" },
    ],
    wal: "FULL seq=7 count=2",
    mem: "bar@8=1  ·  foo@7=v3  ·  foo@6=v2",
    room: "W3 将再走 MakeRoomForWrite → 单独一批 → AddRecord + Sync",
  },
];

const READ_STEPS = [
  {
    src: "read",
    title: "钉住 snapshot",
    desc: "若 ReadOptions.snapshot 为空，用 LastSequence()。之后只接受 sequence ≤ snapshot 的版本。当前查找 {key}，snapshot={snap}。",
    layers: [
      { id: "snap", title: "snapshot = {snap}", body: "LookupKey({key}, {snap}) → memtable_key / internal_key", state: "active" },
      { id: "mem", title: "mem_", body: "{key}@{newer}=new（不可见） / {key}@7=v3", state: "" },
      { id: "imm", title: "imm_", body: "{key}@4=v1", state: "" },
      { id: "l0", title: "L0 SST #14,#13", body: "范围都覆盖 {key}，从新文件往旧文件扫", state: "" },
      { id: "ln", title: "L1+ SST", body: "FindFile 二分，每层最多查一个文件", state: "" },
    ],
  },
  {
    src: "read",
    title: "查 mem_",
    desc: "SkipList Seek 到 ≥ LookupKey 的第一条。{key}@{newer} 的 seq 大于 {snap}，比较时排在更前；探测键 {key}@{snap} 落在它之后、可见版本 {key}@7 处。",
    layers: [
      { id: "snap", title: "snapshot = {snap}", body: "只看 seq ≤ {snap}", state: "" },
      { id: "mem", title: "mem_ 命中", body: "{key}@7 = v3，type=kTypeValue → 返回", state: "hit" },
      { id: "imm", title: "imm_", body: "不会走到", state: "" },
      { id: "l0", title: "L0", body: "不会走到", state: "" },
      { id: "ln", title: "L1+", body: "不会走到", state: "" },
    ],
  },
  {
    src: "read",
    title: "mem 没有可见版本",
    desc: "假设换一个 mem 里没有的 key（示意为 {key} 不在 mem/imm）。继续 imm_->Get。仍没有则 Version::Get。",
    layers: [
      { id: "snap", title: "snapshot = {snap}", body: "key = {key}", state: "" },
      { id: "mem", title: "mem_ miss", body: "Get 返回 false", state: "miss" },
      { id: "imm", title: "imm_ miss", body: "Get 返回 false", state: "miss" },
      { id: "l0", title: "L0 待扫", body: "ForEachOverlapping 从最新文件开始", state: "active" },
      { id: "ln", title: "L1+", body: "", state: "" },
    ],
  },
  {
    src: "readVersion",
    title: "Version::Get 扫 SST",
    desc: "L0 可能多个文件重叠，必须从新到旧。TableCache 打开 table，走 InternalGet。查找 {key}。",
    layers: [
      { id: "snap", title: "snapshot = {snap}", body: "key = {key}", state: "" },
      { id: "mem", title: "mem_ miss", body: "", state: "miss" },
      { id: "imm", title: "imm_ miss", body: "", state: "miss" },
      { id: "l0", title: "L0 #14 miss → #13 命中", body: "第一次 miss 的文件记入 GetStats.seek_file，可能触发 seek compaction", state: "hit" },
      { id: "ln", title: "L1+", body: "已找到则不再往下", state: "" },
    ],
  },
  {
    src: "readTable",
    title: "Table::InternalGet",
    desc: "读 Footer → index block Seek → 可选 Bloom KeyMayMatch → 读 data block，在 restart 区间里找 key。",
    layers: [
      { id: "foot", title: "Footer", body: "index_handle / metaindex_handle / magic", state: "active" },
      { id: "idx", title: "Index block", body: "分隔键 ≥ block 内最后 key，value 是 BlockHandle", state: "active" },
      { id: "bloom", title: "Filter meta", body: "base=2KB，按 data block 偏移选一片 bloom", state: "active" },
      { id: "data", title: "Data block", body: "restart 数组二分 + 线性扫描", state: "hit" },
    ],
  },
];

const VER_STEPS = [
  {
    src: "manifest",
    title: "初始 Version",
    desc: "打开后 current_ 指向最新 Version。CURRENT 文件内容是 MANIFEST-000007。",
    items: [
      { t: "CURRENT", d: "MANIFEST-000007" },
      { t: "Version #3", d: "L0: #12,#13   L1: #8,#9,#10   log=000123" },
    ],
  },
  {
    src: "imm",
    title: "imm 刷成 SST",
    desc: "WriteLevel0Table 可能把输出推到 L0 以外（PickLevelForMemTableOutput，最高到 L2，且不制造重叠）。",
    items: [
      { t: "VersionEdit", d: "AddFile(L0, #15, 1.8MB, a..p)  SetLogNumber(000124)" },
      { t: "旧 Version #3", d: "仍被未释放的 Iterator Ref 住" },
    ],
  },
  {
    src: "manifest",
    title: "LogAndApply",
    desc: "持锁编码 edit，释放锁写 MANIFEST，再装新 Version。写失败不切换 current_。",
    items: [
      { t: "MANIFEST-000007", d: "追加一条 log record = VersionEdit" },
      { t: "Version #4 current", d: "L0: #12,#13,#15   L1 不变" },
    ],
  },
  {
    src: "compact",
    title: "L0 compact 再一次 edit",
    desc: "输入文件 RemoveFile，输出 AddFile 到 L1。RemoveObsoleteFiles 删除没被任何 Version 引用、也不在 pending_outputs_ 的文件。",
    items: [
      { t: "VersionEdit", d: "Remove #12,#13,#15,#8  Add L1 #16 a-q" },
      { t: "Version #5", d: "L0 空   L1: #16,#9,#10" },
    ],
  },
  {
    src: "recover",
    title: "崩溃恢复",
    desc: "读 CURRENT → 重放 MANIFEST 得到 Version → 丢掉游离文件 → 把未 checkpoint 的 000124.log 重放成 L0 → 换新 log。",
    items: [
      { t: "1 CURRENT", d: "找到 MANIFEST-000007" },
      { t: "2 MANIFEST", d: "顺序 apply 所有 VersionEdit" },
      { t: "3 WAL replay", d: "RecoverLogFile → 可能再 WriteLevel0Table" },
      { t: "4 新日志", d: "从恢复得到的 sequence 继续写" },
    ],
  },
];

const SST_PARTS = [
  {
    id: "data1",
    title: "data block 1",
    hint: "a..f  压缩后 ~4KB",
    src: "sstBlock",
    detail:
      "块内 entry 用共享前缀：shared / non_shared / value_len。每隔 16 条一个 restart，存完整 key 的偏移，便于二分。",
  },
  {
    id: "data2",
    title: "data block 2",
    hint: "g..p",
    src: "sstBlock",
    detail: "每个 data block 后有 5 字节 trailer：1 字节压缩类型 + 4 字节 crc32c。",
  },
  {
    id: "data3",
    title: "data block 3",
    hint: "q..z",
    src: "sstBlock",
    detail: "默认 block_size ≈ 4096 未压缩字节。点读多可调小，扫表可调大。",
  },
  {
    id: "filter",
    title: "filter meta block",
    hint: "Bloom，约 10 bit/key",
    src: "readTable",
    detail:
      "按 data block 文件偏移 / 2KB 分片。metaindex 里 key 为 filter.<PolicyName>。Get 时 KeyMayMatch 为假则跳过该 block。",
  },
  {
    id: "metaindex",
    title: "metaindex block",
    hint: "name → BlockHandle",
    src: "sstFmt",
    detail: "例如 filter.leveldb.BuiltinBloomFilter2 → {offset,size}。将来还可挂 stats 等其它 meta。",
  },
  {
    id: "index",
    title: "index block",
    hint: "每 data block 一条",
    src: "sstFmt",
    detail:
      "key 是 ≥ 本块最后 user key、且 < 下一块首 key 的最短分隔串（FindShortestSeparator）。value 是 BlockHandle。",
  },
  {
    id: "footer",
    title: "Footer（定长）",
    hint: "文件最后 48 字节",
    src: "sstFmt",
    detail:
      "打开 Table 先读末尾：两个 handle + padding + magic 0xdb4775248b80fb57。magic 不对则拒绝。",
  },
];

const WAL_DEMO = [
  {
    title: "block 0  (32KB)",
    recs: [
      { cls: "full", text: "FULL A 1000B", src: "walFmt", note: "整条用户记录落在本块。" },
      {
        cls: "first",
        text: "FIRST B 余下约 31KB",
        src: "walFmt",
        note: "B 总长 97270，本块装不下，先写 FIRST 碎片。",
      },
    ],
  },
  {
    title: "block 1  (32KB)",
    recs: [
      {
        cls: "middle",
        text: "MIDDLE B 整块",
        src: "walFmt",
        note: "中间碎片占满一块。Reader 拼回用户记录。",
      },
    ],
  },
  {
    title: "block 2  (32KB)",
    recs: [
      { cls: "last", text: "LAST B 尾部", src: "walFmt", note: "B 结束。余下 6 字节不足一条 header。" },
      {
        cls: "trailer",
        text: "trailer 6×0x00",
        src: "walFmt",
        note: "最后 6 字节必须是 0，读端跳过。下一条从 block 3 开始。",
      },
    ],
  },
  {
    title: "block 3",
    recs: [{ cls: "full", text: "FULL C 8000B", src: "walFmt", note: "下一条完整记录。" }],
  },
];
