(function () {
  const $ = (sel, root) => (root || document).querySelector(sel);
  const $$ = (sel, root) => Array.from((root || document).querySelectorAll(sel));

  function showSource(key) {
    const item = SRC[key];
    if (!item) return;
    $("#src-file").textContent = item.file;
    $("#src-fn").textContent = item.fn;
    $("#src-note").textContent = item.note;
    $("#src-code").textContent = item.code;
  }

  function switchPanel(id) {
    $$(".panel").forEach((p) => p.classList.toggle("active", p.id === id));
    $$(".nav-btn").forEach((b) =>
      b.classList.toggle("active", b.dataset.panel === id)
    );
    const firstSrc = {
      overview: "dbimpl",
      ikey: "ikey",
      write: WRITE_STEPS[writeStep].src,
      read: READ_STEPS[readStep].src,
      skiplist: "skip",
      format: "walFmt",
      compact: "compactPick",
      version: VER_STEPS[verStep].src,
    };
    showSource(firstSrc[id] || "dbimpl");
  }

  $$(".nav-btn").forEach((btn) => {
    btn.addEventListener("click", () => switchPanel(btn.dataset.panel));
  });

  $$("#overview .node").forEach((node) => {
    node.addEventListener("click", () => {
      $$("#overview .node").forEach((n) => n.classList.remove("selected"));
      node.classList.add("selected");
      showSource(node.dataset.src);
    });
  });

  /* ---------- Internal Key ---------- */
  const ikeyRows = [
    { user: "bar", seq: 3, type: 1 },
    { user: "foo", seq: 10, type: 1 },
    { user: "foo", seq: 9, type: 0 },
    { user: "foo", seq: 2, type: 1 },
  ];

  function encodeTag(seq, type) {
    // JS bitwise is 32-bit; use multiplication for the high part.
    const tag = BigInt(seq) * 256n + BigInt(type);
    const bytes = [];
    let x = tag;
    for (let i = 0; i < 8; i++) {
      bytes.push(Number(x & 0xffn));
      x >>= 8n;
    }
    return bytes;
  }

  function hex(n) {
    return n.toString(16).padStart(2, "0");
  }

  function renderIKey() {
    const user = $("#ikey-user").value || "";
    const seq = Math.max(0, Number($("#ikey-seq").value) || 0);
    const type = Number($("#ikey-type").value);
    const box = $("#ikey-bytes");
    box.innerHTML = "";
    for (const ch of user) {
      const el = document.createElement("div");
      el.className = "byte key";
      el.innerHTML = `${hex(ch.charCodeAt(0))}<small>${ch}</small>`;
      box.appendChild(el);
    }
    const tag = encodeTag(seq, type);
    tag.forEach((b, i) => {
      const el = document.createElement("div");
      el.className = i === 0 ? "byte type" : "byte seq";
      const label = i === 0 ? "type|seq0" : `seq${i}`;
      el.innerHTML = `${hex(b)}<small>${label}</small>`;
      box.appendChild(el);
    });
    $("#ikey-explain").textContent =
      `internal_key = user_key (${user.length}B) + EncodeFixed64((${seq} << 8) | ${type}). ` +
      `type 在最低字节，所以 little-endian 下第一个 tag 字节是 type。`;

    const sorted = ikeyRows.slice().sort((a, b) => {
      if (a.user < b.user) return -1;
      if (a.user > b.user) return 1;
      if (a.seq !== b.seq) return b.seq - a.seq;
      return b.type - a.type;
    });
    const tb = $("#ikey-table tbody");
    tb.innerHTML = sorted
      .map((r, i) => {
        const t = r.type === 1 ? "value" : "deletion";
        const why =
          i === 0
            ? "user_key 字典序最小"
            : sorted[i - 1].user === r.user
              ? "同 key，seq 更大的在前"
              : "换下一个 user_key";
        return `<tr class="${r.user === user && r.seq === seq ? "winner" : ""}">
          <td>#${i}</td><td>${r.user}</td><td>${r.seq}</td><td>${t}</td><td>${why}</td></tr>`;
      })
      .join("");
  }

  $("#ikey-user").addEventListener("input", renderIKey);
  $("#ikey-seq").addEventListener("input", renderIKey);
  $("#ikey-type").addEventListener("change", renderIKey);
  $("#ikey-add").addEventListener("click", () => {
    ikeyRows.push({
      user: $("#ikey-user").value || "",
      seq: Math.max(0, Number($("#ikey-seq").value) || 0),
      type: Number($("#ikey-type").value),
    });
    renderIKey();
    showSource("ikey");
  });
  $("#ikey-reset").addEventListener("click", () => {
    ikeyRows.splice(0, ikeyRows.length,
      { user: "bar", seq: 3, type: 1 },
      { user: "foo", seq: 10, type: 1 },
      { user: "foo", seq: 9, type: 0 },
      { user: "foo", seq: 2, type: 1 }
    );
    renderIKey();
  });

  /* ---------- Write path ---------- */
  let writeStep = 0;

  function renderWrite() {
    const step = WRITE_STEPS[writeStep];
    $("#write-step-label").textContent = `${writeStep + 1} / ${WRITE_STEPS.length}  ${step.title}`;
    $("#write-desc").innerHTML = `<strong>${step.title}</strong><p>${step.desc}</p>`;
    $("#write-queue").innerHTML = step.queue
      .map(
        (w) =>
          `<div class="writer ${w.state}"><div>${w.id}</div><div class="hint">${w.text}</div></div>`
      )
      .join("");
    $("#write-wal").innerHTML = step.wal
      ? `<div class="record full">${step.wal}</div>`
      : `<div class="hint">尚无新 record</div>`;
    $("#write-mem").textContent = step.mem;
    $("#write-room").textContent = step.room;
    $("#write-prev").disabled = writeStep === 0;
    $("#write-next").disabled = writeStep === WRITE_STEPS.length - 1;
    showSource(step.src);
  }

  $("#write-prev").addEventListener("click", () => {
    writeStep = Math.max(0, writeStep - 1);
    renderWrite();
  });
  $("#write-next").addEventListener("click", () => {
    writeStep = Math.min(WRITE_STEPS.length - 1, writeStep + 1);
    renderWrite();
  });

  /* ---------- Read path ---------- */
  let readStep = 0;

  function readVars() {
    const key = ($("#read-key").value || "foo").trim() || "foo";
    const snap = Math.max(0, Number($("#read-snap").value) || 0);
    return { key, snap, newer: snap + 2 };
  }

  function fillRead(text) {
    const v = readVars();
    return text
      .replace(/\{key\}/g, v.key)
      .replace(/\{snap\}/g, String(v.snap))
      .replace(/\{newer\}/g, String(v.newer));
  }

  function renderRead() {
    const step = READ_STEPS[readStep];
    $("#read-step-label").textContent = `${readStep + 1} / ${READ_STEPS.length}  ${step.title}`;
    $("#read-desc").innerHTML = `<strong>${step.title}</strong><p>${fillRead(step.desc)}</p>`;
    $("#read-layers").innerHTML = step.layers
      .map(
        (l) =>
          `<div class="layer ${l.state}"><div><strong>${fillRead(l.title)}</strong></div><div class="hint">${fillRead(l.body)}</div></div>`
      )
      .join("");
    $("#read-prev").disabled = readStep === 0;
    $("#read-next").disabled = readStep === READ_STEPS.length - 1;
    showSource(step.src);
  }

  $("#read-prev").addEventListener("click", () => {
    readStep = Math.max(0, readStep - 1);
    renderRead();
  });
  $("#read-next").addEventListener("click", () => {
    readStep = Math.min(READ_STEPS.length - 1, readStep + 1);
    renderRead();
  });
  $("#read-reset").addEventListener("click", () => {
    $("#read-key").value = "foo";
    $("#read-snap").value = "9";
    readStep = 0;
    renderRead();
  });
  $("#read-key").addEventListener("input", renderRead);
  $("#read-snap").addEventListener("input", renderRead);

  /* ---------- SkipList ---------- */
  const MAX_H = 5;
  let skipNodes = [];

  function randomHeight() {
    let h = 1;
    while (h < MAX_H && Math.random() < 0.25) h++;
    return h;
  }

  function seedSkip() {
    skipNodes = [];
    [
      ["apple", 2],
      ["cherry", 1],
      ["mango", 3],
      ["peach", 1],
    ].forEach(([k, h]) => skipNodes.push({ key: k, height: h }));
    skipNodes.sort((a, b) => (a.key < b.key ? -1 : a.key > b.key ? 1 : 0));
  }

  function findPath(key) {
    const path = [];
    const prev = new Array(MAX_H).fill("HEAD");
    for (let level = MAX_H - 1; level >= 0; level--) {
      let cur = "HEAD";
      while (true) {
        const next = nextAt(cur, level);
        if (next && next.key < key) {
          path.push({ from: cur, to: next.key, level, kind: "forward" });
          cur = next.key;
        } else {
          prev[level] = cur;
          path.push({ from: cur, to: next ? next.key : "NIL", level, kind: "down" });
          break;
        }
      }
    }
    return { path, prev };
  }

  function nextAt(fromKey, level) {
    const idx =
      fromKey === "HEAD" ? -1 : skipNodes.findIndex((n) => n.key === fromKey);
    for (let i = idx + 1; i < skipNodes.length; i++) {
      if (skipNodes[i].height > level) return skipNodes[i];
    }
    return null;
  }

  let skipHighlight = { edges: [], nodes: [] };

  function renderSkip() {
    const svg = $("#skip-svg");
    const width = Math.max(720, 120 + skipNodes.length * 130);
    svg.setAttribute("width", width);
    const top = 36;
    const rowH = 36;
    const xOf = (i) => 90 + i * 130;
    const yOf = (level) => top + (MAX_H - 1 - level) * rowH;

    const nodeX = { HEAD: 30 };
    skipNodes.forEach((n, i) => {
      nodeX[n.key] = xOf(i);
    });

    let html = "";
    for (let level = MAX_H - 1; level >= 0; level--) {
      html += `<text x="4" y="${yOf(level) + 14}" fill="#6f6a5c" font-size="11" font-family="monospace">L${level}</text>`;
      const chain = ["HEAD", ...skipNodes.filter((n) => n.height > level).map((n) => n.key)];
      for (let i = 0; i < chain.length; i++) {
        const a = chain[i];
        const b = chain[i + 1];
        const x1 = nodeX[a] + (a === "HEAD" ? 36 : 44);
        const y = yOf(level) + 12;
        const x2 = b ? nodeX[b] : width - 24;
        const hit = skipHighlight.edges.some(
          (e) => e.level === level && e.from === a && (e.to === b || e.to === (b || "NIL"))
        );
        html += `<line x1="${x1}" y1="${y}" x2="${x2}" y2="${y}" stroke="${hit ? "#d4a017" : "#4a5240"}" stroke-width="${hit ? 2.4 : 1}" />`;
        if (!b) {
          html += `<text x="${x2}" y="${y - 6}" fill="#6f6a5c" font-size="10">NIL</text>`;
        }
      }
    }

    const drawBox = (name, x, height, special) => {
      const h = height * rowH - 8;
      const y = yOf(height - 1) - 4;
      const active = skipHighlight.nodes.includes(name);
      html += `<rect x="${x}" y="${y}" width="${name === "HEAD" ? 44 : 56}" height="${h}" rx="6"
        fill="${special ? "#2b2716" : "#20241b"}" stroke="${active ? "#d4a017" : "#4a5240"}" stroke-width="${active ? 2 : 1}"/>`;
      html += `<text x="${x + (name === "HEAD" ? 22 : 28)}" y="${y + h / 2 + 4}" text-anchor="middle"
        fill="#ece7d8" font-size="11" font-family="monospace">${name}</text>`;
    };
    drawBox("HEAD", 18, MAX_H, true);
    skipNodes.forEach((n) => drawBox(n.key, nodeX[n.key], n.height, false));
    svg.innerHTML = html;
  }

  function insertSkip() {
    const key = ($("#skip-key").value || "").trim();
    if (!key) return;
    if (skipNodes.some((n) => n.key === key)) {
      $("#skip-status").textContent = `${key} 已存在。SkipList::Insert 要求没有相等 key。`;
      return;
    }
    let h = Number($("#skip-height").value);
    if (!h) h = randomHeight();
    h = Math.min(MAX_H, Math.max(1, h));
    const { prev } = findPath(key);
    skipNodes.push({ key, height: h });
    skipNodes.sort((a, b) => (a.key < b.key ? -1 : 1));
    skipHighlight = {
      nodes: [key, ...prev],
      edges: prev.map((p, level) => ({ from: p, to: key, level })),
    };
    $("#skip-status").textContent =
      `插入 ${key}，高度 ${h}。prev[] = [${prev.join(", ")}]。` +
      `对应 Insert：先 FindGreaterOrEqual 填 prev，再按层改指针。`;
    renderSkip();
    showSource("skipInsert");
  }

  function seekSkip() {
    const key = ($("#skip-key").value || "").trim();
    if (!key) return;
    const { path, prev } = findPath(key);
    const hit = skipNodes.find((n) => n.key === key);
    skipHighlight = {
      nodes: [...new Set(path.map((p) => p.from))],
      edges: path.map((p) => ({ from: p.from, to: p.to, level: p.level })),
    };
    $("#skip-status").textContent = hit
      ? `找到 ${key}。查找下降路径已标出。prev[] = [${prev.join(", ")}]`
      : `${key} 不在表中。FindGreaterOrEqual 停在其后继。prev[] = [${prev.join(", ")}]`;
    renderSkip();
    showSource("skip");
  }

  $("#skip-insert").addEventListener("click", insertSkip);
  $("#skip-find").addEventListener("click", seekSkip);
  $("#skip-reset").addEventListener("click", () => {
    seedSkip();
    skipHighlight = { edges: [], nodes: [] };
    $("#skip-status").textContent =
      "示例表。插入会按 1/4 概率加高；查找从最高层向右再向下。";
    renderSkip();
    showSource("skip");
  });

  /* ---------- WAL / SST ---------- */
  function renderWal() {
    $("#wal-view").innerHTML = WAL_DEMO.map(
      (block) => `<div class="wal-block"><h4>${block.title}</h4><div class="records">${block.recs
        .map(
          (r) =>
            `<div class="record ${r.cls}" data-note="${encodeURIComponent(r.note)}" data-src="${r.src}">${r.text}</div>`
        )
        .join("")}</div></div>`
    ).join("");
    $$("#wal-view .record").forEach((el) => {
      el.addEventListener("click", () => {
        $$("#wal-view .record").forEach((r) => r.classList.remove("selected"));
        el.classList.add("selected");
        showSource(el.dataset.src);
        $("#src-note").textContent = decodeURIComponent(el.dataset.note);
      });
    });
  }

  function renderSst() {
    $("#sst-layout").innerHTML = SST_PARTS.map(
      (p) =>
        `<div class="sst-part ${p.id === "footer" ? "footer" : ""}" data-id="${p.id}">
          <strong>${p.title}</strong>
          <div class="hint">${p.hint}</div>
        </div>`
    ).join("");
    $$("#sst-layout .sst-part").forEach((el) => {
      el.addEventListener("click", () => {
        $$("#sst-layout .sst-part").forEach((x) => x.classList.remove("selected"));
        el.classList.add("selected");
        const part = SST_PARTS.find((p) => p.id === el.dataset.id);
        $("#sst-detail").innerHTML = `<strong>${part.title}</strong><p>${part.detail}</p>`;
        showSource(part.src);
      });
    });
  }

  /* ---------- Compaction sandbox ---------- */
  const KEYS = "abcdefghijklmnopqrstuvwxyz";
  function span(from, to) {
    const a = KEYS.indexOf(from);
    const b = KEYS.indexOf(to);
    return { left: (a / 26) * 100, width: ((b - a + 1) / 26) * 100 };
  }

  let compactMode = "init";

  const compactStates = {
    init: {
      src: "compactPick",
      desc: "初始：L0 四个文件互相重叠；L1 三段不重叠。点击按钮看三种 compact。",
      levels: [
        {
          name: "L0",
          files: [
            { id: "#12", range: "a-m", cls: "l0" },
            { id: "#13", range: "f-t", cls: "l0" },
            { id: "#14", range: "b-p", cls: "l0" },
            { id: "#15", range: "c-g", cls: "l0" },
          ],
        },
        {
          name: "L1",
          files: [
            { id: "#8", range: "a-g", cls: "ln" },
            { id: "#9", range: "h-q", cls: "ln" },
            { id: "#10", range: "r-z", cls: "ln" },
          ],
        },
        { name: "L2", files: [{ id: "#4", range: "a-z", cls: "ln" }] },
      ],
      keys: [
        { key: "foo", seq: 12, type: "value", keep: true, why: "该 user_key 最新且 seq>snapshot" },
        { key: "foo", seq: 7, type: "value", keep: false, why: "last_seq 已是 12 ≤ 不成立；7 被更新版本挡住" },
        { key: "bar", seq: 4, type: "deletion", keep: false, why: "seq≤snapshot 且是 base level，删除标记可丢" },
        { key: "baz", seq: 8, type: "value", keep: true, why: "唯一版本，保留" },
      ],
    },
    l0: {
      src: "compactPick",
      desc: "L0→L1：四个 L0 文件互相重叠，必须一起作为 input[0]；再并上 L1 中与它们范围相交的 #8 和 #9。#10(r-z) 不相交。",
      levels: [
        {
          name: "L0 输入",
          files: [
            { id: "#12", range: "a-m", cls: "l0 picked" },
            { id: "#13", range: "f-t", cls: "l0 picked" },
            { id: "#14", range: "b-p", cls: "l0 picked" },
            { id: "#15", range: "c-g", cls: "l0 picked" },
          ],
        },
        {
          name: "L1 重叠",
          files: [
            { id: "#8", range: "a-g", cls: "ln picked" },
            { id: "#9", range: "h-q", cls: "ln picked" },
            { id: "#10", range: "r-z", cls: "ln" },
          ],
        },
        {
          name: "输出 L1",
          files: [
            { id: "#20", range: "a-k", cls: "ln" },
            { id: "#21", range: "l-q", cls: "ln" },
            { id: "#10", range: "r-z", cls: "ln" },
          ],
        },
      ],
      keys: [
        { key: "foo", seq: 12, type: "value", keep: true, why: "输出到 #20/#21" },
        { key: "foo", seq: 7, type: "value", keep: false, why: "drop 规则 (A)" },
        { key: "bar", seq: 4, type: "deletion", keep: false, why: "IsBaseLevelForKey 为真则丢删除" },
        { key: "baz", seq: 8, type: "value", keep: true, why: "写入新文件" },
      ],
    },
    ln: {
      src: "compact",
      desc: "L1→L2：只挑一个 L1 文件（这里 #9），带上 L2 中重叠的整文件（#4 覆盖 a-z，整文件参加）。输出按 2MB 切文件，并避免和下下层重叠过多。",
      levels: [
        { name: "L0", files: [{ id: "（已清空）", range: "a-a", cls: "l0" }] },
        {
          name: "L1",
          files: [
            { id: "#20", range: "a-k", cls: "ln" },
            { id: "#9", range: "h-q", cls: "ln picked" },
            { id: "#10", range: "r-z", cls: "ln" },
          ],
        },
        { name: "L2", files: [{ id: "#4", range: "a-z", cls: "ln picked" }] },
      ],
      keys: [
        { key: "foo", seq: 12, type: "value", keep: true, why: "归并进 L2 新文件" },
        { key: "foo", seq: 7, type: "value", keep: false, why: "仍被 seq=12 挡住" },
        { key: "bar", seq: 4, type: "deletion", keep: false, why: "更高层已无该 key，删除可丢" },
        { key: "baz", seq: 8, type: "value", keep: true, why: "保留" },
      ],
    },
    trivial: {
      src: "compact",
      desc: "Trivial Move：input[0] 只有一个文件，且与下一层无重叠、也不会让再下一层重叠过多。直接改 VersionEdit，不读不写数据。",
      levels: [
        { name: "L0", files: [] },
        { name: "L1 移走", files: [{ id: "#10", range: "r-z", cls: "ln picked" }] },
        { name: "L2 接收", files: [{ id: "#4", range: "a-q", cls: "ln" }, { id: "#10", range: "r-z", cls: "ln picked" }] },
      ],
      keys: [
        { key: "—", seq: 0, type: "n/a", keep: true, why: "不重写记录，只改元数据" },
      ],
    },
  };

  function renderCompact(mode) {
    compactMode = mode;
    const st = compactStates[mode];
    $("#c-levels").innerHTML = st.levels
      .map((lv) => {
        const files = lv.files
          .map((f) => {
            const [a, b] = f.range.split("-");
            const s = span(a, b);
            return `<div class="range-file ${f.cls}" style="left:${s.left}%;width:${s.width}%">${f.id} ${f.range}</div>`;
          })
          .join("");
        return `<div class="level-row" style="margin:8px 0"><div class="lvl">${lv.name}</div>
          <div class="range-bar">${files}</div></div>`;
      })
      .join("");
    $("#c-keys").innerHTML = st.keys
      .map(
        (k) =>
          `<div class="kv ${k.keep ? "" : "drop"}"><span>${k.key}</span><span>${k.why}</span><span>seq ${k.seq}</span><span>${k.type}</span></div>`
      )
      .join("");
    $("#c-desc").innerHTML = st.desc;
    showSource(st.src);
    if (mode === "l0" || mode === "ln") showSource("compactDrop");
  }

  $("#c-l0").addEventListener("click", () => renderCompact("l0"));
  $("#c-ln").addEventListener("click", () => renderCompact("ln"));
  $("#c-trivial").addEventListener("click", () => renderCompact("trivial"));
  $("#c-reset").addEventListener("click", () => renderCompact("init"));

  /* ---------- Version / recovery ---------- */
  let verStep = 0;

  function renderVer() {
    const step = VER_STEPS[verStep];
    $("#ver-step-label").textContent = `${verStep + 1} / ${VER_STEPS.length}  ${step.title}`;
    $("#ver-desc").innerHTML = `<strong>${step.title}</strong><p>${step.desc}</p>`;
    $("#ver-timeline").innerHTML = step.items
      .map((it) => `<div class="edit"><strong>${it.t}</strong><div class="hint">${it.d}</div></div>`)
      .join("");
    $("#ver-prev").disabled = verStep === 0;
    $("#ver-next").disabled = verStep === VER_STEPS.length - 1;
    showSource(step.src);
  }

  $("#ver-prev").addEventListener("click", () => {
    verStep = Math.max(0, verStep - 1);
    renderVer();
  });
  $("#ver-next").addEventListener("click", () => {
    verStep = Math.min(VER_STEPS.length - 1, verStep + 1);
    renderVer();
  });

  /* ---------- boot ---------- */
  seedSkip();
  renderIKey();
  renderWrite();
  renderRead();
  renderSkip();
  renderWal();
  renderSst();
  renderCompact("init");
  renderVer();
  showSource("dbimpl");
})();
