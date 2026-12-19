"use strict";
/* İnceleme / Disassembler — ShizukaProtect "serve" oturumu üzerinden (standart Lua 5.3) */
(() => {
  const { $, $$, esc, human, icon, h, base, pad, debounce } = R.util;
  const COLOR = { "8a90a0": "c-addr", "5b6170": "c-raw", "ffb81c": "c-mn", "eef0f4": "c-ops", "34d399": "c-auto", "7dd3fc": "c-user", "f472b6": "c-func", "f87171": "c-bad" };
  const ida = (cmd, params = {}) => R.host.call("ida", { cmd, ...params });
  // Motor çıktısındaki sayılar/renkler de metin gibi ele alınır: bozuk ya da kötü niyetli bir dosya HTML enjekte edemesin.
  const num = v => esc(v == null ? "" : v);
  const HEXC = /^[0-9a-fA-F]{3,8}$/;

  R.page("ida", {
    title: () => R.t("page.ida.title"), navLabel: () => R.t("page.ida.nav"), dockLabel: () => R.t("page.ida.dock"), icon: "cpu", fill: true,
    sub() { return this.file ? this.file.path : ""; },
    mount(el) {
      this.tab = "code"; this.pseudo = R.store.get("ida_pseudo", true); this.hist = []; this.fwd = [];
      // Dil değişiminde sayfa yeniden kurulur: taşınan oturum durumunu sıfırla ki boş durum tutarlı olsun
      // (açık dosya varsa R.retranslate yeniden açar).
      this.file = null; this.lines = []; this.loaded = {}; this.srcLoaded = false; this.dirty = 0;
      el.innerHTML = `<div class="card" style="flex:1;min-height:0;display:flex;flex-direction:column;overflow:hidden">
        <div class="wsbar wrapm">
          <div class="file"><button class="btn icon sm ghost" data-side title="${esc(R.t("ida.functions"))}" aria-label="${esc(R.t("ida.functions"))}">${icon("sidebar")}</button><span class="ico inst-capsule">${icon("cpu")}</span><div style="min-width:0"><b data-name>${esc(R.t("ida.noFile"))}</b><small data-meta></small></div></div>
          <div class="tools"><button class="btn sm" data-open>${icon("folder")}<span>${esc(R.t("common.open"))}</span></button>
          <button class="btn sm" data-pseudo title="${esc(R.t("ida.pseudoAsm"))}" aria-label="${esc(R.t("ida.pseudoAsm"))}">${icon("wand")}<span>${esc(R.t("ida.pseudo"))}</span></button>
          <button class="btn icon sm" data-goto title="${esc(R.t("ida.goto"))}" aria-label="${esc(R.t("ida.goto"))}">${icon("target")}</button>
          <button class="btn icon sm" data-find title="${esc(R.t("ida.find"))}" aria-label="${esc(R.t("ida.find"))}">${icon("search")}</button>
          <button class="btn sm primary" data-save title="${esc(R.t("ida.save"))}" aria-label="${esc(R.t("ida.save"))}">${icon("save")}<span>${esc(R.t("common.save"))}</span><span class="count" data-dirty hidden>0</span></button>
          <button class="btn icon sm ghost" data-close title="${esc(R.t("common.close"))}" aria-label="${esc(R.t("common.close"))}">${icon("x")}</button></div>
        </div>
        <div class="tabs2" data-tabs></div>
        <div class="ws" style="flex:1;min-height:0;gap:0">
          <aside class="side card"><div class="searchbox">${icon("search")}<input placeholder="${esc(R.t("ida.funcSearch"))}" data-fq></div><div class="sidelist" data-funcs></div></aside>
          <div class="main"><div class="pane" data-pane></div><div class="status" data-status></div></div>
        </div></div>`;
      const tabs = [["code", R.t("ida.tab.code"), "code"], ["src", R.t("ida.tab.src"), "braces"], ["funcs", R.t("ida.tab.funcs"), "list"], ["strs", R.t("ida.tab.strs"), "type"], ["consts", R.t("ida.tab.consts"), "hash"], ["hex", R.t("ida.tab.hex"), "layers"]];
      const tb = $("[data-tabs]", el);
      tabs.forEach(([k, l, ic]) => { const b = h(`<button data-t="${k}">${icon(ic)}<span>${esc(l)}</span><span class="n" data-n="${k}"></span></button>`); b.onclick = () => this.select(k); tb.append(b); });
      this.pane = $("[data-pane]", el);
      this.views = {};
      for (const [k] of tabs) { const v = h(`<div style="position:absolute;inset:0" hidden></div>`); this.pane.append(v); this.views[k] = v; }
      this.list = new R.VList(this.views.code, {
        render: (i, cur) => this.renderLine(i, cur),
        onClick: (i, e) => this.lineClick(i, e),
        onDbl: i => this.follow(i),
        onContext: (i, at) => this.lineMenu(i, at),
      });
      this.hexList = new R.VList(this.views.hex, { cls: "hexv", render: i => `<div class="ln" data-i="${i}">${this.hexRow(i)}</div>` });
      this.editor = new R.Editor(this.views.src, { onSave: () => this.compileSave(), onChange: () => this.status(R.t("ida.srcChanged")) });
      const srcBar = h(`<div style="position:absolute;right:12px;bottom:12px;z-index:3;display:flex;gap:8px;flex-wrap:wrap;justify-content:flex-end"></div>`);
      const sb = (l, ic, fn, k = "sm") => { const b = h(`<button class="btn ${k}">${icon(ic)}<span>${esc(l)}</span></button>`); b.onclick = fn; srcBar.append(b); return b; };
      sb(R.t("ida.sendToLab"), "flask", () => R.go("lab", { text: this.editor.value, name: base(this.file.path).replace(/\.\w+$/, "") + R.t("ida.sourceSuffix") + ".lua" }));
      sb(R.t("ida.reExtract"), "undo", () => this.loadSource(true));
      sb(R.t("ida.compileSave"), "save", () => this.compileSave(), "sm primary");
      this.views.src.append(srcBar);
      $("[data-open]", el).onclick = () => this.pickOpen();
      $("[data-pseudo]", el).onclick = () => { this.pseudo = !this.pseudo; R.store.set("ida_pseudo", this.pseudo); this.refreshListing(true); this.syncButtons(); };
      $("[data-goto]", el).onclick = () => this.gotoPrompt();
      $("[data-find]", el).onclick = () => this.find();
      $("[data-save]", el).onclick = () => this.save();
      $("[data-close]", el).onclick = () => this.close();
      $("[data-side]", el).onclick = () => $(".ws", el).classList.toggle("side-open");
      $("[data-fq]", el).oninput = debounce(e => this.drawFuncs(e.target.value), 100);
      $("[data-funcs]", el).onclick = e => { const it = e.target.closest(".sfn"); if (it) { this.jumpTo(it.dataset.p, -1); $(".ws", el).classList.remove("side-open"); } };
      this.syncButtons();
      this.empty();
    },
    syncButtons() {
      const el = this.el, open = !!this.file;
      $$("[data-pseudo],[data-goto],[data-find],[data-save],[data-close]", el).forEach(b => b.disabled = !open);
      $("[data-pseudo]", el).classList.toggle("primary", false);
      $("[data-pseudo] span", el).textContent = this.pseudo ? R.t("ida.pseudo") : R.t("ida.asm");
      $$("[data-tabs] button", el).forEach(b => { b.classList.toggle("on", b.dataset.t === this.tab); b.disabled = !open; });
    },
    empty() {
      this.views.code.hidden = true;
      let e = $("[data-empty]", this.pane);
      if (!e) { e = h(`<div data-empty class="scroll" style="display:flex;padding:20px"></div>`); this.pane.append(e); }
      e.hidden = false;
      const rec = R.store.get("ida_recent", []);
      e.innerHTML = `<div class="empty" style="max-width:460px">
        <svg viewBox="0 0 120 120" width="108" height="108" fill="none"><rect x="16" y="20" width="88" height="80" stroke="var(--rule-strong)" stroke-width="1.5"/><g font-family="monospace" font-size="8" fill="var(--faint)"><text x="25" y="41">0000</text><text x="25" y="55">0001</text><text x="25" y="69">0002</text><text x="25" y="83">0003</text></g><g stroke-width="3" stroke-linecap="square"><path d="M52 38h40" stroke="var(--ink)"/><path d="M52 52h28" stroke="var(--ink-2)"/><path d="M52 66h34" stroke="var(--muted)"/><path d="M52 80h22" stroke="var(--accent)"/></g></svg>
        <b style="font-size:16px;color:var(--ink)">${esc(R.t("ida.empty.title"))}</b>
        <div style="color:var(--muted);font-size:13px;margin:-4px 0 4px;font-family:var(--mono)">${esc(R.t("ida.empty.kinds"))}</div>
        <button class="btn primary" data-o2>${icon("folder")}<span>${esc(R.t("ida.empty.pick"))}</span></button>
        ${rec.length ? `<div style="width:100%;text-align:left;margin-top:10px;border:1px solid var(--rule)">${rec.slice(0, 5).map(p => `<div class="fi t-lua" data-r="${esc(p)}"><div class="fic">${icon("code")}</div><div class="fn"><b>${esc(base(p))}</b><small class="mono">${esc(p)}</small></div></div>`).join("")}</div>` : ""}
      </div>`;
      $("[data-o2]", e).onclick = () => this.pickOpen();
      $$("[data-r]", e).forEach(x => x.onclick = () => this.open(x.dataset.r));
      $("[data-funcs]", this.el).innerHTML = "";
      $("[data-name]", this.el).textContent = R.t("ida.noFile");
      $("[data-meta]", this.el).textContent = R.t("ida.stdLua");
      this.status(R.t("ida.ready"));
    },
    async pickOpen() {
      const start = R.getPath("ida_dir") || R.home();
      const p = await R.pick({ mode: "file", title: R.t("ida.pickTitle"), exts: [".lua", ".luac", ".lhc", ".luab", ".lub", ".out", ".bin"], start });
      if (p) this.open(p);
    },
    // Kaydedilmemiş komut/sabit yamaları ya da Kaynak düzenlemeleri varsa sor.
    async confirmDiscard(what) {
      const n = (this.dirty || 0) + (this.editor && this.editor.dirty ? 1 : 0);
      if (!this.file || !n) return true;
      return R.confirm(R.t("ida.unsaved.title"), R.t("ida.unsaved.body", { what }), R.t("common.continue"), "danger");
    },
    async open(path) {
      if (!(await this.confirmDiscard(R.t("ida.unsaved.openAnother")))) return;
      if (this.editor) this.editor.dirty = false;
      try {
        this.status(R.t("ida.opening"));
        const r = await R.islandRun(R.t("ida.islandOpen"), () => ida("open", { file: path }), { doneMsg: base(path) });
        this.file = { path, ...r };
        R.setPath("ida_dir", base(path) ? path.slice(0, path.length - base(path).length) : R.home());
        const rec = [path, ...R.store.get("ida_recent", []).filter(x => x !== path)].slice(0, 8);
        R.store.set("ida_recent", rec);
        const e = $("[data-empty]", this.pane); if (e) e.hidden = true;
        $("[data-name]", this.el).textContent = r.name;
        $("[data-meta]", this.el).textContent = R.t("ida.meta", { size: human(r.size), n: r.functions, kind: r.from_source ? R.t("ida.kind.source") : r.from_capsule ? R.t("ida.kind.capsule") : R.t("ida.kind.bytecode") });
        R.setSub(path);
        this.hist = []; this.srcLoaded = false; this.loaded = {};
        await this.refreshListing();
        this.loadFuncs();
        this.select("code");
        this.syncButtons();
        if (r.from_source) { R.toast(R.t("ida.openedSource", { name: r.name }), "info", 4500); this.select("src"); }
        else R.toast(R.t("ida.opened", { name: r.name }), "ok", 1500);
        R.event({ cat: "inspect", op: "ida.open", name: r.name, msg: this.file.size != null ? R.t("ida.meta", { size: human(r.size), n: r.functions, kind: r.from_source ? R.t("ida.kind.source") : r.from_capsule ? R.t("ida.kind.capsule") : R.t("ida.kind.bytecode") }) : "" });
      } catch (e) {
        R.event({ cat: "inspect", op: "ida.open", lvl: "err", name: base(path), msg: e.message });
        if (/bulunamadı|not found|no such/i.test(e.message)) R.store.set("ida_recent", R.store.get("ida_recent", []).filter(x => x !== path));
        R.toast(e.message, "err", 4500); this.status(e.message, "err");
        if (!this.file) this.empty();
      }
    },
    async close() {
      if (!(await this.confirmDiscard(R.t("ida.unsaved.close")))) return;
      this.forceClose();
    },
    // Motor tarafında oturum yoksa (ör. proje klasörü değişti) sormadan kapat.
    async forceClose() {
      await ida("close").catch(() => { });
      this.file = null; this.lines = []; this.setDirty(0);
      this.syncButtons(); this.empty(); R.setSub(this.sub());
      for (const k in this.views) this.views[k].hidden = true;
    },
    select(k) {
      if (!this.file) return;
      this.tab = k;
      for (const v in this.views) this.views[v].hidden = v !== k;
      this.syncButtons();
      if (k === "code") this.list.refresh();
      if (k === "src" && !this.srcLoaded) this.loadSource();
      const guard = pr => pr.catch(e => this.lost(e));
      if (k === "funcs" && !this.loaded.funcs) guard(this.loadFuncTable());
      if (k === "strs" && !this.loaded.strs) guard(this.loadStrings());
      if (k === "consts" && !this.loaded.consts) guard(this.loadConsts());
      if (k === "hex" && !this.loaded.hex) guard(this.loadHex());
    },
    // Bir sekme yüklenemedi: oturum kaybolduysa dosyayı kapat, değilse hatayı göster.
    lost(e) {
      if (/açık dosya yok|kapandı/i.test(e.message)) {
        if (this.editor) this.editor.dirty = false;
        this.dirty = 0;
        this.forceClose();
        R.toast(R.t("ida.sessionClosed"), "err", 5000);
      } else { this.status(e.message, "err"); R.toast(e.message, "err", 4500); }
    },
    setDirty(n) { this.dirty = n; const d = $("[data-dirty]", this.el); d.hidden = !n; d.textContent = n; },
    status(t, cls) { $("[data-status]", this.el).innerHTML = `<span class="msg ${cls || ""}" title="${esc(t)}">${esc(t)}</span><span class="fname">${this.file ? esc(base(this.file.path)) + " · " + (this.pseudo ? R.t("ida.fname.pseudo") : R.t("ida.fname.asm")) : ""}</span>`; },

    /* ── kod listesi ── */
    async refreshListing(keep) {
      const cur = keep && this.lines && this.lines[this.list.cur];
      const top = this.list.el.scrollTop;
      const r = await ida("listing", { pseudo: this.pseudo });
      this.lines = r.lines.map(l => ({ k: l[0], p: l[1], pc: l[2], s: l[3], t: l[4], plain: l[3].map(x => x[1]).join("") }));
      this.idx = new Map();
      this.lines.forEach((l, i) => { const key = l.p + ":" + (l.k === "func" ? -1 : l.pc); if (l.k !== "blank" && l.k !== "info" && !this.idx.has(key)) this.idx.set(key, i); });
      this.setDirty(r.dirty || 0);
      this.list.set(this.lines.length);
      $("[data-n=code]", this.el).textContent = this.lines.length;
      if (cur) { const i = this.idx.get(cur.p + ":" + (cur.k === "func" ? -1 : cur.pc)); if (i != null) { this.list.cur = i; this.list.el.scrollTop = top; this.list.paint(true); } }
      this.status(R.t("ida.lines", { n: this.lines.length }));
    },
    renderLine(i, cur) {
      const l = this.lines[i]; if (!l) return "";
      let s = "";
      for (const [c, t] of l.s) { const cls = R.util.own(COLOR, c) ? COLOR[c] : null; s += cls ? `<span class="${cls}">${esc(t)}</span>` : c && HEXC.test(c) ? `<span style="color:#${c}">${esc(t)}</span>` : esc(t); }
      return `<div class="ln k-${l.k} ${l.t.length ? "hasT" : ""} ${cur ? "cur" : ""}" data-i="${i}">${s || " "}</div>`;
    },
    lineClick(i) {
      const l = this.lines[i];
      if (this.list.cur === i && l && l.t.length && "ontouchstart" in window) return this.follow(i);
      this.list.setCur(i);
      if (l) this.status(R.t("ida.status.linePc", { path: l.p, pc: l.pc >= 0 ? " +" + pad(l.pc) : "" }) + (l.t.length ? R.t("ida.status.lineHint") : ""));
    },
    follow(i) { const l = this.lines[i]; if (l && l.t.length) this.jumpTo(l.t[0][0], l.t[0][1], true); },
    jumpTo(path, pc, push = true) {
      let i = this.idx.get(path + ":" + pc);
      if (i == null && pc >= 0) i = this.idx.get(path + ":-1");
      if (i == null) return R.toast(R.t("ida.notFoundPath", { target: path + (pc >= 0 ? ":" + pc : "") }), "err");
      if (push && this.list.cur >= 0) { this.hist.push(this.list.cur); this.fwd = []; }
      if (this.tab !== "code") this.select("code");
      this.list.setCur(i); this.list.scrollTo(i); this.list.flash(i);
      $$("[data-funcs] .sfn", this.el).forEach(x => x.classList.toggle("on", x.dataset.p === path));
    },
    goBack() { if (!this.hist.length) return false; const i = this.hist.pop(); this.fwd.push(this.list.cur); this.list.setCur(i); this.list.scrollTo(i); return true; },
    lineMenu(i, at) {
      const l = this.lines[i]; if (!l || l.k === "blank") return;
      this.list.setCur(i);
      const items = [];
      if (l.t.length) items.push({ label: R.t("ida.menu.follow"), icon: "arrow", kbd: "Enter", run: () => this.follow(i) });
      if (l.k === "ins" || l.k === "func" || l.k === "label") items.push({ label: R.t("ida.menu.xrefs"), icon: "link", kbd: "X", run: () => this.xrefs(l) });
      items.push({ label: R.t("ida.menu.comment"), icon: "msg", kbd: ";", run: () => this.comment(l) });
      if (l.k === "func") items.push({ label: R.t("ida.menu.rename"), icon: "edit", kbd: "N", run: () => this.rename(l) }, { label: R.t("ida.menu.showSource"), icon: "braces", run: () => this.funcSource(l.p) });
      if (l.k === "ins") items.push("-", { label: R.t("ida.menu.editIns"), icon: "edit", kbd: "E", run: () => this.patch(l) }, { label: R.t("ida.menu.nop"), icon: "slash", danger: true, run: () => this.nop(l) });
      items.push("-", { label: R.t("ida.menu.copyLine"), icon: "copy", run: () => R.copy(l.plain) });
      R.menu(items, at, `${l.p}${l.pc >= 0 ? " +" + pad(l.pc) : ""}`);
    },
    async xrefs(l) {
      try {
        const r = await ida("xrefs", { path: l.p, pc: l.k === "func" ? -1 : l.pc });
        if (!r.refs.length) return R.toast(R.t("ida.xref.none"), "info");
        this.refsMenu(R.t("ida.menu.xrefs"), r.refs);
      } catch (e) { R.toast(e.message, "err"); }
    },
    refsMenu(title, refs) {
      if (refs.length === 1) return this.jumpTo(refs[0][0], refs[0][1]);
      R.menu(refs.slice(0, 60).map(r => ({ label: r[2], icon: "arrow", run: () => this.jumpTo(r[0], r[1]) })), null, title);
    },
    async comment(l) {
      const pc = l.k === "func" ? -1 : l.pc;
      const info = await ida("info", { path: l.p, pc }).catch(e => (R.toast(e.message, "err"), null)); if (!info) return;
      const v = await R.prompt(R.t("ida.menu.comment"), info.asm ? info.asm : info.name, info.comment, { hint: R.t("ida.comment.hint") });
      if (v == null) return;
      await ida("comment", { path: l.p, pc, text: v }).then(() => this.refreshListing(true)).catch(e => R.toast(e.message, "err"));
    },
    async rename(l) {
      const info = await ida("info", { path: l.p }).catch(e => (R.toast(e.message, "err"), null)); if (!info) return;
      const v = await R.prompt(R.t("ida.rename.title"), l.p, info.name, { mono: true });
      if (v == null) return;
      try { await ida("rename", { path: l.p, name: v }); await this.refreshListing(true); this.loadFuncs(); this.loaded.funcs = false; } catch (e) { R.toast(e.message, "err"); }
    },
    async patch(l) {
      const info = await ida("info", { path: l.p, pc: l.pc }).catch(e => (R.toast(e.message, "err"), null)); if (!info) return;
      const v = await R.prompt(R.t("ida.patch.title"), `${l.p} +${pad(l.pc)}`, info.asm, {
        mono: true, hint: R.t("ida.patch.hint"),
        validate: async t => { const r = await ida("patch", { path: l.p, pc: l.pc, text: t }); this.setDirty(r.dirty); },
      });
      if (v == null) return;
      await this.refreshListing(true); this.status(R.t("ida.patch.applied"), "ok");
    },
    async nop(l) {
      try { const r = await ida("nop", { path: l.p, pc: l.pc }); this.setDirty(r.dirty); await this.refreshListing(true); this.status(R.t("ida.nop.applied"), "ok"); } catch (e) { R.toast(e.message, "err"); }
    },
    async gotoPrompt() {
      if (!this.file) return;
      const cur = this.lines[this.list.cur];
      const v = await R.prompt(R.t("ida.goto.title"), R.t("ida.goto.label"), "", { mono: true, hint: R.t("ida.goto.hint") });
      if (!v) return;
      try { const r = await ida("resolve", { expr: v, current: cur ? cur.p : "main" }); this.jumpTo(r.path, r.pc); } catch (e) { R.toast(e.message, "err"); }
    },
    async find(again) {
      if (!this.file) return;
      if (!again || !this.q) { const v = await R.prompt(R.t("ida.find.title"), R.t("ida.find.label"), this.q || ""); if (!v) return; this.q = v.toLocaleLowerCase("tr"); }
      if (this.tab !== "code") this.select("code");
      const n = this.lines.length, s = Math.max(0, this.list.cur) + 1;
      for (let k = 0; k < n; k++) {
        const i = (s + k) % n;
        if (this.lines[i].plain.toLocaleLowerCase("tr").includes(this.q)) { this.hist.push(this.list.cur); this.list.setCur(i); this.list.scrollTo(i); this.list.flash(i); this.status(R.t("ida.find.status", { q: this.q })); return; }
      }
      R.toast(R.t("ida.notFound"), "info");
    },
    async save() {
      if (!this.file) return;
      if (this.tab === "src" && this.editor.dirty) return this.compileSave();
      if (!this.dirty) return R.toast(R.t("ida.noChanges"), "info");
      try {
        const r = await ida("save");
        this.setDirty(0); this.loaded.consts = false; await this.refreshListing(true);
        R.toast(R.t("ida.saved", { count: r.count }), "ok");
        R.log.add(R.t("ida.log.saved", { count: r.count, path: this.file.path, backup: r.backup }));
        R.addHistory({ kind: "ida", ok: true, title: R.t("ida.hist.save"), sub: R.t("ida.hist.save.sub", { name: base(this.file.path), count: r.count }) });
        R.event({ cat: "inspect", op: "ida.save", name: base(this.file.path), msg: R.t("ida.hist.save.sub", { name: base(this.file.path), count: r.count }) });
      } catch (e) { R.toast(e.message, "err", 5000); R.event({ cat: "inspect", op: "ida.save", lvl: "err", name: base(this.file.path), msg: e.message }); }
    },

    /* ── yan liste ── */
    async loadFuncs() {
      try { const r = await ida("functions"); this.funcs = r.rows; this.drawFuncs(""); $("[data-n=funcs]", this.el).textContent = r.rows.length; } catch (e) { }
    },
    drawFuncs(q) {
      q = (q || "").toLocaleLowerCase("tr");
      const rows = (this.funcs || []).filter(f => !q || f[1].toLocaleLowerCase("tr").includes(q) || f[0].includes(q));
      $("[data-funcs]", this.el).innerHTML = rows.map(f => `<div class="sfn" data-p="${esc(f[0])}"><div class="fx">ƒ</div><div class="tx"><b>${esc(f[1])}</b><small>${esc(f[0])} · ${esc(R.t("ida.func.insXref", { ins: f[2], xref: f[4] }))}</small></div></div>`).join("");
    },

    /* ── sekmeler ── */
    table(view, head, rows, rowHtml, onClick, onCtx) {
      view.innerHTML = `<div class="scroll"><table class="dtable"><thead><tr>${head.map(x => `<th>${esc(x)}</th>`).join("")}</tr></thead><tbody></tbody></table>${rows.length ? "" : `<div class="empty">${icon("search")}<div>${esc(R.t("ida.table.empty"))}</div></div>`}</div>`;
      const tb = $("tbody", view);
      tb.innerHTML = rows.map((r, i) => rowHtml(r, i)).join("");
      tb.onclick = e => { const tr = e.target.closest("tr"); if (tr) onClick(+tr.dataset.i, tr, e); };
      if (onCtx) R.onContext(tb, (e, at) => { const tr = e.target.closest("tr"); if (tr) onCtx(+tr.dataset.i, at); });
    },
    async loadFuncTable() {
      const r = await ida("functions"); this.loaded.funcs = true;
      this.table(this.views.funcs, [R.t("ida.table.path"), R.t("ida.table.name"), R.t("ida.table.ins"), R.t("ida.table.const"), R.t("ida.table.xref")], r.rows, (f, i) => `<tr data-i="${i}"><td class="p">${esc(f[0])}</td><td class="f">${esc(f[1])}</td><td class="n">${num(f[2])}</td><td class="n">${num(f[3])}</td><td class="n">${num(f[4])}</td></tr>`, i => this.jumpTo(r.rows[i][0], -1));
    },
    async loadStrings() {
      const r = await ida("strings"); this.loaded.strs = true;
      $("[data-n=strs]", this.el).textContent = r.rows.length;
      this.table(this.views.strs, [R.t("ida.table.text"), R.t("ida.table.func"), R.t("ida.table.use")], r.rows, (s, i) => `<tr data-i="${i}"><td class="s">${esc(JSON.stringify(s[0]))}</td><td class="n">${num(s[1])}</td><td class="p">${s[2].slice(0, 3).map(x => esc(x[2])).join(", ")}${s[2].length > 3 ? " …" : ""}</td></tr>`, i => { const refs = r.rows[i][2]; if (refs.length) this.refsMenu(R.t("ida.uses"), refs); else R.toast(R.t("ida.use.none"), "info"); });
    },
    async loadConsts() {
      const r = await ida("consts"); this.loaded.consts = true; this.consts = r.rows;
      $("[data-n=consts]", this.el).textContent = r.rows.length;
      this.table(this.views.consts, [R.t("ida.table.func"), R.t("ida.consts.num"), R.t("ida.consts.type"), R.t("ida.consts.value")], r.rows, (c, i) => `<tr data-i="${i}" class="${c[4] ? "pending" : ""}"><td class="p">${esc(c[0])}</td><td class="n">${num(c[1])}</td><td><span class="tag ${esc(c[2])}">${esc(c[2])}</span></td><td class="${c[2] === "str" ? "s" : "n"}">${esc(c[3])}</td></tr>`,
        (i, tr) => this.editConst(i, tr),
        async (i, at) => { const c = this.consts[i]; R.menu([{ label: R.t("ida.const.edit"), icon: "edit", run: () => this.editConst(i, $(`tr[data-i="${i}"]`, this.views.consts)) }, { label: R.t("ida.uses"), icon: "link", run: async () => { const x = await ida("const_refs", { path: c[0], idx: c[1] }); x.refs.length ? this.refsMenu(R.t("ida.uses"), x.refs) : R.toast(R.t("ida.use.none"), "info"); } }, { label: R.t("common.copy"), icon: "copy", run: () => R.copy(c[3]) }], at, `${c[0]} #${c[1]}`); });
    },
    async editConst(i, tr) {
      const c = this.consts[i];
      const v = await R.prompt(R.t("ida.editConst.title", { path: c[0], idx: c[1] }), R.t("ida.editConst.label", { type: c[2] }), c[3], {
        mono: true, hint: R.t("ida.editConst.hint"),
        validate: async t => { const r = await ida("set_const", { path: c[0], idx: c[1], value: t }); c[3] = r.text; c[4] = true; this.setDirty(r.dirty); },
      });
      if (v == null) return;
      if (tr) { tr.classList.add("pending"); tr.lastElementChild.textContent = c[3]; }
      this.status(R.t("ida.const.changed"), "ok");
    },
    async loadHex() {
      const r = await ida("hex"); this.loaded.hex = true; this.hex = r.lines;
      this.hexList.set(r.lines.length);
    },
    hexRow(i) {
      const l = this.hex[i] || "";
      const a = l.slice(0, 8), hx = l.slice(10, 57), asc = l.slice(59);
      return `<span class="ha">${esc(a)}</span>  <span class="hx">${esc(hx).replace(/\b00\b/g, '<span class="hz">00</span>')}</span>  <span class="hasc">${esc(asc)}</span>`;
    },
    async loadSource(force) {
      if (force && this.editor.dirty && !(await R.confirm(R.t("ida.discard.title"), R.t("ida.discard.body"), R.t("ida.discard.ok"), "danger"))) return;
      this.status(R.t("ida.decompiling"));
      try {
        const r = await R.islandRun(R.t("ida.islandDecompile"), () => ida("source", { path: "main" }), { doneMsg: base(this.file.path) });
        this.editor.value = r.source; this.srcLoaded = true;
        const msg = R.t("ida.src.msg", { funcs: r.functions, structured: r.structured, flat: r.flat, failed: r.failed ? R.t("ida.src.failed", { n: r.failed }) : "", compiles: r.compiles ? R.t("ida.src.compiles") : R.t("ida.src.notCompiles", { err: r.compile_error }) });
        this.status(msg, r.compiles ? "ok" : "err");
        if (r.notes && r.notes.length) R.log.add(r.notes.map(n => "[~] " + n).join("\n"));
        R.event({ cat: "inspect", op: "ida.decompile", lvl: r.compiles ? "ok" : "warn", name: base(this.file.path), msg });
      } catch (e) { this.status(e.message, "err"); R.toast(e.message, "err"); R.event({ cat: "inspect", op: "ida.decompile", lvl: "err", name: this.file ? base(this.file.path) : "", msg: e.message }); }
    },
    async funcSource(path) {
      try {
        const r = await ida("source", { path });
        const box = h(`<div style="position:relative;height:min(60vh,560px);border:1px solid var(--rule);overflow:hidden"></div>`);
        const ed = new R.Editor(box, { readonly: true }); ed.value = r.source;
        R.modal({ title: R.t("ida.source.title", { path }), wide: true, body: box, actions: [{ label: R.t("common.copy"), icon: "copy", onClick: () => { R.copy(r.source); return false; } }, { label: R.t("common.close"), kind: "primary" }] });
      } catch (e) { R.toast(e.message, "err"); }
    },
    async compileSave() {
      if (!this.file || this.tab !== "src") return;
      if (this.dirty) return R.toast(R.t("ida.saveFirst"), "err", 4000);
      this.status(R.t("ida.compiling"));
      try {
        const r = await R.islandRun(R.t("ida.islandCompile"), () => ida("compile_save", { source: this.editor.value }), { doneMsg: base(this.file.path) });
        this.editor.dirty = false;
        this.file.size = r.size;
        $("[data-meta]", this.el).textContent = R.t("ida.meta", { size: human(r.size), n: r.functions, kind: this.file.from_source ? R.t("ida.kind.source") : this.file.from_capsule ? R.t("ida.kind.capsule") : R.t("ida.kind.bytecode") });
        await this.refreshListing(); this.loadFuncs(); this.loaded = {};
        this.status(R.t("ida.compiled.status", { backup: r.backup }), "ok");
        (r.warnings || []).forEach(w => R.log.add("[~] " + w));
        R.toast(R.t("ida.compiled.toast"), "ok");
        R.addHistory({ kind: "ida", ok: true, title: R.t("ida.hist.compiled"), sub: base(this.file.path) });
        R.event({ cat: "inspect", op: "ida.recompile", name: base(this.file.path), msg: R.t("ida.compiled.status", { backup: r.backup }) });
      } catch (e) {
        R.event({ cat: "inspect", op: "ida.recompile", lvl: "err", name: this.file ? base(this.file.path) : "", msg: e.message });
        const m = /:(\d+):/.exec(e.message);
        if (m) this.editor.markError(+m[1]);
        this.status(e.message, "err"); R.toast(e.message, "err", 6000);
      }
    },

    key(e, typing) {
      if (!this.file) return;
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "s") { e.preventDefault(); return this.save(); }
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "f") { e.preventDefault(); return this.find(); }
      if (e.key === "F3") { e.preventDefault(); return this.find(true); }
      if (typing || this.tab !== "code") return;
      const l = this.lines[this.list.cur];
      const k = e.key;
      if (k === "g" || k === "G") { e.preventDefault(); this.gotoPrompt(); }
      else if (k === "Escape") this.goBack();
      else if (k === "ArrowDown" || k === "ArrowUp") { e.preventDefault(); const i = Math.max(0, Math.min(this.lines.length - 1, this.list.cur + (k === "ArrowDown" ? 1 : -1))); this.list.setCur(i, true); }
      else if (k === "PageDown" || k === "PageUp") { e.preventDefault(); const step = Math.floor(this.list.el.clientHeight / this.list.rowH); const i = Math.max(0, Math.min(this.lines.length - 1, this.list.cur + (k === "PageDown" ? step : -step))); this.list.setCur(i, true); }
      else if (!l) return;
      else if (k === "Enter") this.follow(this.list.cur);
      else if (k === "x" || k === "X") this.xrefs(l);
      else if (k === ";") { e.preventDefault(); this.comment(l); }
      else if ((k === "n" || k === "N") && l.k === "func") this.rename(l);
      else if ((k === "e" || k === "E") && l.k === "ins") this.patch(l);
    },
    back() { if (this.tab === "code" && this.goBack()) return true; if ($(".ws.side-open", this.el)) { $(".ws", this.el).classList.remove("side-open"); return true; } return false; },
    show(args) { if (args && args.open) this.open(args.open); },
  });
  R.cmd({ label: () => R.t("cmd.ida.goto"), hint: () => R.t("cmd.ida.goto.hint"), icon: "target", run: () => { R.go("ida"); R.pages.ida.gotoPrompt(); }, when: () => R.pages.ida.file });
  R.cmd({ label: () => R.t("cmd.ida.save"), hint: () => R.t("cmd.ida.save.hint"), icon: "save", run: () => R.pages.ida.save(), when: () => R.pages.ida.file });
  R.cmd({ label: () => R.t("cmd.ida.source"), hint: () => R.t("cmd.ida.source.hint"), icon: "braces", run: () => { R.go("ida"); R.pages.ida.select("src"); }, when: () => R.pages.ida.file });
})();
