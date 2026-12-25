"use strict";
/* Lua Lab — ShizukaProtect motoru: derle, kapsülle, geri yükle, incele */
(() => {
  const { $, $$, esc, human, icon, h, base, pad, debounce } = R.util;
  // Örnek betik: başlık yorumu yerelleştirilir, Lua kodu tüm dillerde aynı kalır.
  const SAMPLE_CODE = `\n\nlocal Stats = {hp = 100, shield = 25, name = "player"}\n\nlocal function clamp(v, lo, hi)\n  if v < lo then return lo elseif v > hi then return hi end\n  return v\nend\n\nfunction Stats:damage(n)\n  local left = self.shield - n\n  if left < 0 then\n    self.shield = 0\n    self.hp = clamp(self.hp + left, 0, 100)\n  else\n    self.shield = left\n  end\n  return self.hp, self.shield\nend\n\nfor i = 1, 3 do\n  print(i, Stats:damage(15))\nend\n\nreturn Stats\n`;
  const sampleSrc = () => R.t("lab.sample") + SAMPLE_CODE;
  // Supported Lua versions. The engine reports the authoritative list via status.luaVersions;
  // this is the fallback order used for the picker and for validating the stored choice.
  const LUAV = ["5.1", "5.3", "5.4"];
  const COND = new Set("EQ LT LE TEST TESTSET".split(" "));

  function parseListing(text) {
    const funcs = []; let cur = null, sect = "";
    (text || "").split("\n").forEach(raw => {
      let m;
      if ((m = raw.match(/^(main|function) <([^:>]*):(\d+),(\d+)> \((\d+) instructions? at (0x[0-9a-fA-F]+|[0-9a-fA-F]+)\)/))) {
        cur = { main: m[1] === "main", file: m[2], l1: +m[3], l2: +m[4], n: +m[5], addr: m[6], ins: [], consts: [], locals: [], upv: [], info: "" };
        funcs.push(cur); sect = ""; return;
      }
      if (!cur) return;
      const t = raw.trim();
      if (/^\d+\+? params?,/.test(t)) { cur.info = t; return; }
      if ((m = t.match(/^(constants|locals|upvalues) \((\d+)\)/))) { sect = m[1]; return; }
      if (!sect && (m = raw.match(/^\s+(\d+)\s+\[(-|\d+)\]\s+([A-Z][A-Z0-9_]*)\s*([^;]*?)\s*(?:;\s?(.*))?$/))) {
        const ins = { pc: +m[1], line: m[2] === "-" ? 0 : +m[2], op: m[3], args: m[4].trim(), cm: (m[5] || "").trim() };
        const tg = ins.cm.match(/\bto (\d+)\b/); ins.target = tg ? +tg[1] : null;
        cur.ins.push(ins); return;
      }
      if (sect === "constants" && (m = raw.match(/^\s+(\d+)\s+(.*)$/))) cur.consts.push({ i: +m[1], v: m[2].trim() });
      else if (sect === "locals" && (m = raw.match(/^\s+(\d+)\s+(.+?)\s+(\d+)\s+(\d+)\s*$/))) cur.locals.push({ i: +m[1], name: m[2], from: +m[3], to: +m[4] });
      else if (sect === "upvalues" && (m = raw.match(/^\s+(\d+)\s+(\S+)/))) cur.upv.push({ i: +m[1], name: m[2] });
    });
    const byAddr = new Map();
    funcs.forEach((f, i) => { f.name = f.main ? "main" : `sub_${f.l1}`; f.id = i; byAddr.set(f.addr.replace(/^0x/, "").toLowerCase(), f); });
    for (const f of funcs) for (const ins of f.ins) if (ins.op === "CLOSURE") {
      const a = /0x([0-9a-fA-F]+)/.exec(ins.cm), g = a && byAddr.get(a[1].toLowerCase());
      if (g) ins.fref = g.id;
    }
    return funcs;
  }
  function rows(funcs, src) {
    const out = [], lines = src ? src.split("\n") : null;
    for (const f of funcs) {
      const sig = lines && lines[f.l1 - 1] ? lines[f.l1 - 1].trim() : "";
      out.push({ k: "func", f: f.id, html: `<span class="c-func">; ════ ${f.main ? "main" : "function"} ${esc(f.name)}  ‹${esc(f.file)}:${f.l1}-${f.l2}›  ${f.n} komut</span>` });
      if (sig && !f.main) out.push({ k: "info", html: `<span class="c-auto">; ${esc(sig)}</span>` });
      if (f.info) out.push({ k: "info", html: `<span class="c-addr">; ${esc(f.info)}</span>` });
      const labels = new Set(f.ins.filter(x => x.target).map(x => x.target));
      for (const ins of f.ins) {
        if (labels.has(ins.pc)) out.push({ k: "label", f: f.id, pc: ins.pc, html: `<span class="c-user">loc_${pad(ins.pc)}:</span>` });
        const op = ins.op.padEnd(10), args = ins.args.padEnd(14);
        const cm = ins.fref != null ? `<span class="c-raw">; </span><span class="c-func">→ ${esc(funcs[ins.fref].name)}</span>`
          : ins.cm ? `<span class="c-raw">; </span><span class="${ins.target ? "c-user" : COND.has(ins.op) ? "c-auto" : "c-addr"}">${esc(ins.target ? ins.cm.replace(/\bto (\d+)\b/, (s, n) => "→ loc_" + pad(+n)) : ins.cm)}</span>` : "";
        out.push({ k: "ins", f: f.id, pc: ins.pc, t: ins.target || (ins.fref != null ? -1 : null), fref: ins.fref, html: `<span class="c-addr">${pad(ins.pc)}</span> <span class="c-raw">${ins.line ? ("[" + ins.line + "]").padEnd(6) : "      "}</span> <span class="c-mn">${esc(op)}</span> <span class="c-ops">${esc(args)}</span> ${cm}` });
      }
      if (f.consts.length) {
        out.push({ k: "info", html: `<span class="c-addr">; sabitler (${f.consts.length})</span>` });
        f.consts.forEach(c => out.push({ k: "info", html: `<span class="c-raw">;   K${c.i - 1}</span>  <span class="${c.v.startsWith('"') ? "hs" : "hn"}">${esc(c.v)}</span>` }));
      }
      out.push({ k: "blank", html: "" });
    }
    return out;
  }

  R.page("lab", {
    title: () => R.t("page.lab.title"), icon: "flask", fill: true,
    sub: "",
    mount(el) {
      this.docs = []; this.cur = -1; this.view = "src";
      this.opts = R.store.get("labopts", { keepSource: true, compress: true, strip: true, raw: false, protect: "off" });
      if (!this.opts.protect) this.opts.protect = "off";
      if (!LUAV.includes(this.opts.lua)) this.opts.lua = "5.3";
      el.innerHTML = `<div class="lab" data-m="dev">
        <div class="mseg" data-mseg></div>
        <section class="card files" style="display:flex;flex-direction:column;overflow:hidden">
          <div class="wsbar"><b class="label">${esc(R.t("lab.docs"))}</b>
            <button class="btn icon xs ghost" data-new title="${esc(R.t("lab.new"))}" aria-label="${esc(R.t("lab.new"))}">${icon("plus")}</button>
            <button class="btn icon xs ghost" data-openp title="${esc(R.t("lab.openDevice"))}" aria-label="${esc(R.t("lab.openDevice"))}">${icon("folder")}</button>
            <button class="btn icon xs ghost" data-imp title="${esc(R.t("common.import"))}" aria-label="${esc(R.t("common.import"))}">${icon("upl")}</button>
            <input type="file" data-file hidden multiple>
          </div>
          <div class="sidelist" data-docs></div>
        </section>
        <section class="card edcard termwin" aria-label="Lua">
          <div class="tw-frame">
            <div class="tw-title"><span class="tw-dots" aria-hidden="true"><i></i><i></i><i></i></span><span class="tw-path mono"><b>shizuka</b>:~/lab</span><button class="tw-tag mono" data-luaver type="button" title="${esc(R.t("lab.lua.pick"))}" aria-label="${esc(R.t("lab.lua.pick"))}">Lua 5.3</button></div>
            <div class="screen">
              <div class="wsbar"><div class="file"><span class="ico">${icon("flask")}</span><div style="min-width:0"><b data-dname>—</b><small data-dmeta></small></div></div><button class="btn icon xs ghost" data-syms title="${esc(R.t("lab.sym.title"))}" aria-label="${esc(R.t("lab.sym.title"))}">${icon("list")}</button><button class="btn icon xs ghost" data-snip title="${esc(R.t("lab.snip.title"))}" aria-label="${esc(R.t("lab.snip.title"))}">${icon("braces")}</button><button class="btn icon xs ghost" data-dock-toggle title="${esc(R.t("lab.dock.toggle"))}" aria-label="${esc(R.t("lab.dock.toggle"))}">${icon("term")}</button><div data-vseg></div></div>
              <div class="pane"><div data-ed style="position:absolute;inset:0"></div><div data-dis style="position:absolute;inset:0" hidden></div><div data-bin class="scroll" hidden></div></div>
              <div class="status" data-status></div>
              <div class="screen-cta"><button class="btn ghost" data-run>${icon("play")}<span>${esc(R.t("lab.act.run"))}</span></button><button class="btn primary" data-compile>${icon("lock")}<span>${esc(R.t("lab.act.compile"))}</span></button></div>
            </div>
          </div>
        </section>
        <section class="opts stack" style="min-height:0;overflow:auto">
          <div class="card optcard"><h4>${esc(R.t("lab.capsule"))}</h4><div class="actgrid" data-acts></div></div>
          <div class="card optcard"><h4>${esc(R.t("lab.tools"))}</h4><div class="actgrid" data-tools></div><div class="hint" style="margin-top:10px">${icon("info")}<div>${esc(R.t("lab.tools.hint"))}</div></div></div>
          <div class="card optcard"><h4>${esc(R.t("lab.outputs"))}</h4><div class="outlist" data-outs><div class="empty" style="padding:14px">${icon("archive")}<div style="font-size:12.5px">${esc(R.t("lab.noOutputs"))}</div></div></div></div>
        </section></div>`;
      this.pw = "";  // kapsül parolası yalnızca bellekte (localStorage'a yazılmaz); şifreleme kipinden ayarlanır
      this.editor = new R.Editor($("[data-ed]", el), {
        // Metin her değişimde hemen o belgeye yazılır (belge değiştirilince son düzenleme kaybolmasın);
        // yalnızca liste çizimi ve kalıcı kayıt gecikmeli.
        onChange: () => {
          const d = this.doc(); if (!d || d.kind !== "src") return;
          d.text = this.editor.value;
          if (!d.dirty) { d.dirty = true; this.drawDocs(); }
          this.persist();
        },
        onSave: () => this.openEncrypt(),
        onIdle: () => this.idleCheck(),
      });
      this.dis = new R.VList($("[data-dis]", el), {
        render: (i, cur) => { const r = this.disRows[i]; return `<div class="ln k-${r.k} ${r.t ? "hasT" : ""} ${cur ? "cur" : ""}" data-i="${i}">${r.html || " "}</div>`; },
        onClick: i => { const r = this.disRows[i]; if (this.dis.cur === i && r.t) return this.disJump(r); this.dis.setCur(i); },
        onDbl: i => this.disJump(this.disRows[i]),
      });
      this.vseg = R.seg([{ v: "src", label: R.t("lab.vseg.src"), icon: "braces" }, { v: "dis", label: R.t("lab.vseg.dis"), icon: "cpu" }], "src", v => this.setView(v));
      $("[data-vseg]", el).append(this.vseg);
      // Telefonda üç bölme tek tek gösterilir: kod, belgeler, kapsül işlemleri.
      this.mseg = R.seg([{ v: "dev", label: R.t("lab.m.code"), icon: "code" }, { v: "files", label: R.t("lab.m.docs"), icon: "file" }, { v: "opts", label: R.t("lab.m.caps"), icon: "lock" }], "dev", v => this.showPane(v));
      this.mseg.classList.add("full");
      $("[data-mseg]", el).append(this.mseg);
      const acts = $("[data-acts]", el);
      // Derle → .lhc: şifreleme ayarları ayrı bir modal pencerede açılır (telefonda sığsın).
      const A = (op, l, ic, cls = "") => { const b = h(`<button class="btn ${cls}" data-op="${op}">${icon(ic)}<span>${esc(l)}</span></button>`); b.onclick = () => op === "compile" ? this.openEncrypt() : this.act(op); acts.append(b); };
      A("compile", R.t("lab.act.compile"), "lock", "primary full");
      A("check", R.t("lab.act.check"), "check");
      A("inspect", R.t("lab.act.inspect"), "cpu");
      A("restore", R.t("lab.act.restore"), "unlock");
      A("extract", R.t("lab.act.extract"), "down");
      A("info", R.t("lab.act.info"), "info", "full");
      // Developer tools (source only): format, lint, benchmark, bytecode diff.
      const tools = $("[data-tools]", el);
      const TL = (op, l, ic, fn, cls = "") => { const b = h(`<button class="btn ${cls}" data-top="${op}">${icon(ic)}<span>${esc(l)}</span></button>`); b.onclick = fn; tools.append(b); };
      TL("format", R.t("lab.act.format"), "type", () => this.fmtDoc());
      TL("lint", R.t("lab.act.lint"), "pulse", () => this.lintDoc());
      TL("benchmark", R.t("lab.act.bench"), "zap", () => this.benchDoc());
      TL("diff", R.t("lab.act.diff"), "git", () => this.diffDoc());
      TL("minify", R.t("lab.act.minify"), "zap", () => this.minifyDoc());
      TL("convert", R.t("lab.act.convert"), "refresh", () => this.convertDoc());
      TL("metrics", R.t("lab.act.metrics"), "grid", () => this.metricsDoc());
      TL("compat", R.t("lab.act.compat"), "shield", () => this.compatDoc());
      TL("strings", R.t("lab.act.strings"), "type", () => this.stringsDoc());
      { const c2 = $("[data-compile]", el); if (c2) c2.onclick = () => this.openEncrypt(); }
      { const rb = $("[data-run]", el); if (rb) rb.onclick = () => this.act("run"); }
      { const lv = $("[data-luaver]", el); if (lv) lv.onclick = e => this.pickLua(e.currentTarget); }
      { const sb = $("[data-syms]", el); if (sb) sb.onclick = e => this.gotoSymbol(e.currentTarget); }
      { const dt = $("[data-dock-toggle]", el); if (dt) dt.onclick = () => this.toggleDock(); }
      { const sn = $("[data-snip]", el); if (sn) sn.onclick = e => { const r = e.currentTarget.getBoundingClientRect(); this.insertSnippet({ x: r.left, y: r.bottom + 6 }); }; }
      this.buildDock(el);
      this.syncLuaTag();
      $("[data-new]", el).onclick = () => this.add({ name: R.t("lab.newDoc", { n: this.docs.length + 1 }), kind: "src", text: R.t("lab.newScript") });
      $("[data-openp]", el).onclick = async () => { const p = await R.pick({ mode: "file", title: R.t("lab.pickTitle"), exts: [".lua", ".luac", ".lhc", ".txt", ".out", ".bin"], start: R.getPath("lab_dir") || R.home() }); if (p) this.openPath(p); };
      const fi = $("[data-file]", el);
      $("[data-imp]", el).onclick = () => fi.click();
      fi.onchange = () => { Array.from(fi.files).forEach(f => this.importFile(f)); fi.value = ""; };
      $("[data-docs]", el).onkeydown = e => { const it = e.target.closest(".sfn"); if (it && e.target === it && (e.key === "Enter" || e.key === " ")) { e.preventDefault(); this.select(+it.dataset.i); } };
      $("[data-docs]", el).onclick = e => {
        const x = e.target.closest("[data-x]"); const it = e.target.closest(".sfn");
        if (x) { e.stopPropagation(); return this.remove(+x.dataset.x); }
        if (it) this.select(+it.dataset.i);
      };
      $("[data-docs]", el).oncontextmenu = e => {
        const it = e.target.closest(".sfn"); if (!it) return;
        e.preventDefault(); this.docMenu(+it.dataset.i, { x: e.clientX, y: e.clientY });
      };
      // önceki oturum
      const saved = R.store.get("labdocs", null);
      if (saved && saved.length) { saved.forEach(d => this.docs.push(d)); this.select(Math.min(R.store.get("labcur", 0), this.docs.length - 1)); }
      else this.add({ name: R.t("lab.sampleName"), kind: "src", text: sampleSrc() });
    },
    persist: debounce(function () { R.store.set("labdocs", R.pages.lab.docs.filter(d => d.kind === "src").slice(0, 12).map(d => ({ name: d.name, kind: "src", text: d.text }))); }, 400),
    // Dil değişiminde sayfa yeniden kurulmadan önce geçerli metni hemen kalıcılaştır (debounce'u atlar).
    flush() { const d = this.doc(); if (d && d.kind === "src" && this.editor) d.text = this.editor.value; R.store.set("labdocs", this.docs.filter(x => x.kind === "src").slice(0, 12).map(x => ({ name: x.name, kind: "src", text: x.text }))); },
    doc() { return this.docs[this.cur]; },
    add(d) { this.docs.push(d); this.select(this.docs.length - 1); this.persist(); return d; },
    async remove(i) {
      const d = this.docs[i];
      if (d.kind === "src" && d.dirty && d.text.trim() && !(await R.confirm(R.t("lab.close.title"), R.t("lab.close.body", { name: d.name }), R.t("common.close"), "danger"))) return;
      this.docs.splice(i, 1);
      if (!this.docs.length) this.add({ name: R.t("lab.newName"), kind: "src", text: "" });
      else this.select(Math.min(i, this.docs.length - 1));
      this.persist();
    },
    showPane(v) {
      const lab = $(".lab", this.el); if (!lab) return;
      lab.dataset.m = v; if (this.mseg) this.mseg.set(v);
    },
    back() { const lab = $(".lab", this.el); if (lab && lab.dataset.m !== "dev") { this.showPane("dev"); return true; } return false; },
    // Terminal title-bar tag shows the Lua version the engine will use for compile/check/run/inspect.
    syncLuaTag() { const t = $("[data-luaver]", this.el); if (t) t.textContent = "Lua " + (this.opts.lua || "5.3"); if (this.editor && this.editor.setLang) this.editor.setLang("Lua " + (this.opts.lua || "5.3")); },
    // Version picker. Uses the engine-reported list when available, else the static fallback.
    pickLua(btn) {
      const sv = R.state.info && R.state.info.lua && R.state.info.lua.luaVersions;
      const list = (Array.isArray(sv) && sv.length ? sv.map(v => v.version) : LUAV);
      const rc = btn && btn.getBoundingClientRect ? btn.getBoundingClientRect() : null;
      R.menu(list.map(v => ({
        label: "Lua " + v, icon: v === this.opts.lua ? "check" : "code",
        run: () => { this.opts.lua = v; R.store.set("labopts", this.opts); this.syncLuaTag(); },
      })), rc ? { x: rc.left, y: rc.bottom + 6 } : null, R.t("lab.lua.pick"));
    },
    // Show the result of a sandboxed run: captured output, return values, limit notices.
    showRun(d, r) {
      const run = r.run || {};
      const v = r.lua || this.opts.lua || "5.3";
      const out = (run.output || "");
      const outBody = out ? `<pre class="runout mono">${esc(out)}</pre>` : `<div class="hint" style="margin:0">${esc(R.t("lab.run.none"))}</div>`;
      const rets = run.returns != null && run.returns !== "" ? `<pre class="runout mono">${esc(String(run.returns).replace(/\t/g, "    "))}</pre>` : `<div class="hint" style="margin:0">${esc(R.t("lab.run.empty"))}</div>`;
      const notes = [];
      if (run.stepLimit) notes.push(R.t("lab.run.stopStep"));
      if (run.memLimit) notes.push(R.t("lab.run.stopMem"));
      if (run.outputCut) notes.push(R.t("lab.run.cut"));
      if (run.error && !run.stepLimit && !run.memLimit) notes.push(run.error);
      const ok = r.ok !== false;
      const meta = [];
      if (run.steps) meta.push(R.t("lab.run.steps", { n: run.steps.toLocaleString(R.locale()) }));
      if (typeof run.micros === "number") meta.push(R.t("lab.run.time", { ms: (run.micros / 1000).toLocaleString(R.locale(), { maximumFractionDigits: run.micros < 10000 ? 2 : 0 }) }));
      const head = `<div class="result ${ok ? "ok" : "err"}" style="margin:0 0 12px"><div class="head" style="margin:0">${icon(ok ? "play" : "info")}<div><b>${esc(ok ? R.t("lab.run.title", { v }) : (run.error || R.t("common.error")))}</b>${meta.length ? `<small>${esc(meta.join(" · "))}</small>` : ""}</div></div></div>`;
      const noteHtml = notes.length ? `<div class="hint" style="margin:10px 0 0"><div>${notes.map(esc).join("<br>")}</div></div>` : "";
      R.modal({
        title: R.t("lab.run.title", { v }),
        body: `${head}<div class="field"><label>${esc(R.t("lab.run.output"))}</label>${outBody}</div><div class="field" style="margin-top:10px"><label>${esc(R.t("lab.run.returns"))}</label>${rets}</div>${noteHtml}<div class="hint" style="margin-top:12px">${icon("info")}<div>${esc(R.t("lab.run.hint"))}</div></div>`,
        actions: [{ label: R.t("common.ok"), kind: "primary" }],
      });
    },
    // ---- Developer tools: format, lint, benchmark, diff --------------------------------------
    // Shared runner: sends the current source document through an engine op with a progress island.
    async runTool(op, extra, islandKey) {
      const d = this.doc();
      if (!d || d.kind !== "src") return null;
      d.text = this.editor.value;
      const opts = { ...this.opts, ...(extra || {}) };
      delete opts.protect;
      let r;
      try {
        r = await R.islandRun(R.t(islandKey), () => R.host.call("lua", { op, name: d.name, text: d.text, opts }), { doneMsg: d.name });
      } catch (e) { R.toast(e.message, "err", 5000); return this.report(op, d, false, e.message); }
      if (r && r.ok === false) R.island.done(false, r.message || R.t("common.error"));
      return r;
    },
    async fmtDoc() {
      const d = this.doc(); if (!d || d.kind !== "src") return;
      const r = await this.runTool("format", { indent: this.opts.indent || 2, tabs: !!this.opts.tabs }, "lab.island.format");
      if (!r) return;
      if (r.ok === false) { R.toast(r.message || R.t("common.error"), "err", 5000); return this.report("format", d, false, r.message); }
      const changed = typeof r.formatted === "string" && r.formatted !== this.editor.value;
      if (changed) { this.editor.value = r.formatted; d.text = r.formatted; if (!d.dirty) { d.dirty = true; this.drawDocs(); } this.persist(); }
      R.toast(R.t(changed ? "lab.fmt.done" : "lab.fmt.clean"), "ok");
      this.report("format", d, true, R.t(changed ? "lab.fmt.done" : "lab.fmt.clean"));
    },
    async lintDoc() {
      const d = this.doc(); if (!d || d.kind !== "src") return;
      const r = await this.runTool("lint", {}, "lab.island.lint");
      if (!r) return;
      if (r.ok === false) { R.toast(r.message || R.t("common.error"), "err", 5000); return this.report("lint", d, false, r.message); }
      const list = Array.isArray(r.lint) ? r.lint : [];
      if (this.editor && this.editor.setDiagnostics) this.editor.setDiagnostics(list);  // inline squiggles + gutter marks
      this.showLint(d, list);
      this.report("lint", d, true, R.t("lab.lint.sum", { n: list.length }));
    },
    async benchDoc() {
      const d = this.doc(); if (!d || d.kind !== "src") return;
      const r = await this.runTool("benchmark", { runs: 20, warmup: 3 }, "lab.island.bench");
      if (!r) return;
      if (r.ok === false) { R.toast(r.message || R.t("common.error"), "err", 5000); return this.report("benchmark", d, false, r.message); }
      this.showBench(d, r.bench || {}, r.lua);
      this.report("benchmark", d, true, R.t("lab.bench.sum", { n: (r.bench && r.bench.okRuns) || 0 }));
    },
    async diffDoc() {
      const d = this.doc(); if (!d || d.kind !== "src") return;
      d.text = this.editor.value;
      const others = this.docs.filter(x => x.kind === "src" && x !== d);
      if (!others.length) { R.toast(R.t("lab.diff.need"), "info", 4500); return; }
      const run = other => this.runDiff(d, other);
      if (others.length === 1) return run(others[0]);
      const body = h(`<div class="stack" data-pick></div>`);
      const close = await new Promise(res => {
        others.forEach(o => { const b = h(`<button class="btn ghost full" style="justify-content:flex-start">${icon("file")}<span>${esc(o.name)}</span></button>`); b.onclick = () => res(o); $("[data-pick]", body).append(b); });
        R.modal({ title: R.t("lab.diff.pick"), body, actions: [{ label: R.t("common.cancel"), value: null }] }).then(() => res(null));
      });
      if (close) run(close);
    },
    async runDiff(d, other) {
      const opts = { ...this.opts, other: other.text };
      delete opts.protect;
      let r;
      try { r = await R.islandRun(R.t("lab.island.diff"), () => R.host.call("lua", { op: "diff", name: d.name, text: d.text, opts }), { doneMsg: d.name }); }
      catch (e) { R.toast(e.message, "err", 5000); return this.report("diff", d, false, e.message); }
      if (r.ok === false) { R.island.done(false, r.message || R.t("common.error")); R.toast(r.message || R.t("common.error"), "err", 5000); return this.report("diff", d, false, r.message); }
      this.showDiff(d, other, r.diff || {});
      this.report("diff", d, true, r.message || "");
    },
    async minifyDoc() {
      const d = this.doc(); if (!d || d.kind !== "src") return;
      const r = await this.runTool("minify", {}, "lab.island.minify");
      if (!r) return;
      if (r.ok === false) { R.toast(r.message || R.t("common.error"), "err", 5000); return this.report("minify", d, false, r.message); }
      this.showMinify(d, r.minified || "");
      this.report("minify", d, true, r.message || "");
    },
    // library: true or false adds or leaves out stand-ins for Luau's library; without it the engine decides.
    async convertDoc(library) {
      const d = this.doc(); if (!d || d.kind !== "src") return;
      const r = await this.runTool("convert", typeof library === "boolean" ? { library } : {}, "lab.island.convert");
      if (!r) return;
      if (r.ok === false) { R.toast(r.message || R.t("common.error"), "err", 5000); return this.report("convert", d, false, r.message); }
      this.showConvert(d, r, library);
      this.report("convert", d, true, r.message || "");
    },
    async metricsDoc() {
      const d = this.doc(); if (!d || d.kind !== "src") return;
      const r = await this.runTool("metrics", {}, "lab.island.metrics");
      if (!r) return;
      if (r.ok === false) { R.toast(r.message || R.t("common.error"), "err", 5000); return this.report("metrics", d, false, r.message); }
      this.showMetrics(d, r.metrics || {});
      this.report("metrics", d, true, R.t("lab.metrics.sum", { n: (r.metrics && r.metrics.code) || 0 }));
    },
    async compatDoc() {
      const d = this.doc(); if (!d || d.kind !== "src") return;
      const r = await this.runTool("compat", {}, "lab.island.compat");
      if (!r) return;
      if (r.ok === false) { R.toast(r.message || R.t("common.error"), "err", 5000); return this.report("compat", d, false, r.message); }
      this.showCompat(d, r.compat || {});
      this.report("compat", d, true, r.message || "");
    },
    async stringsDoc() {
      const d = this.doc(); if (!d || d.kind !== "src") return;
      const r = await this.runTool("strings", {}, "lab.island.strings");
      if (!r) return;
      if (r.ok === false) { R.toast(r.message || R.t("common.error"), "err", 5000); return this.report("strings", d, false, r.message); }
      this.showStrings(d, Array.isArray(r.strings) ? r.strings : []);
      this.report("strings", d, true, r.message || "");
    },
    showStrings(d, list) {
      if (!list.length) { R.toast(R.t("lab.strings.none"), "info", 2600); return; }
      const el = h(`<div class="stack"><div class="result ok" style="margin:0"><div class="head" style="margin:0">${icon("type")}<div><b>${esc(R.t("lab.strings.found", { n: list.length }))}</b><small>${esc(d.name)}</small></div></div></div><div class="field" style="margin:0"><input class="in" data-sf placeholder="${esc(R.t("lab.strings.filter"))}" autocapitalize="off" autocomplete="off" spellcheck="false"></div><div class="lintlist" data-sl></div></div>`);
      const sl = $("[data-sl]", el), sf = $("[data-sf]", el);
      const draw = q => {
        sl.textContent = "";
        const ql = (q || "").toLowerCase();
        let shown = 0;
        list.forEach(s => {
          const txt = String(s.text || "");
          if (ql && txt.toLowerCase().indexOf(ql) < 0) return;
          shown++;
          const row = h(`<button class="lintrow"><span class="ln mono">L${s.line}</span><span class="tx"><b class="mono">${esc(txt)}</b><small>${esc(s.kind)} · ${esc(String(s.len))} ${esc(R.t("lab.strings.bytes"))}</small></span></button>`);
          row.onclick = () => { R.closeTopModal && R.closeTopModal(); this.setView("src"); this.editor.gotoLine(s.line); };
          sl.append(row);
        });
        if (!shown) sl.append(h(`<div class="dockempty">${esc(R.t("lab.find.none"))}</div>`));
      };
      draw("");
      sf.addEventListener("keydown", e => e.stopPropagation());
      sf.addEventListener("input", R.util.debounce(() => draw(sf.value), 120));
      R.modal({ title: R.t("lab.strings.title"), body: el, wide: true, actions: [{ label: R.t("common.ok"), kind: "primary" }] });
    },
    showMinify(d, code) {
      const srcLen = new Blob([this.editor.value || ""]).size;
      const outLen = new Blob([code || ""]).size;
      const saved = srcLen > 0 ? Math.round((srcLen - outLen) * 100 / srcLen) : 0;
      const head = `<div class="result ok" style="margin:0 0 12px"><div class="head" style="margin:0">${icon("zap")}<div><b>${esc(R.t("lab.min.done"))}</b><small>${esc(R.t("lab.min.saved", { from: human(srcLen), to: human(outLen), pct: saved }))}</small></div></div></div>`;
      const box = `<div class="field"><label>${esc(R.t("lab.min.output"))}</label><pre class="diffout mono">${esc(code)}</pre></div>`;
      R.modal({
        title: R.t("lab.min.title"), wide: true, body: `${head}${box}`,
        actions: [
          { label: R.t("common.copy"), icon: "copy", onClick: () => { R.copy(code); return false; } },
          { label: R.t("lab.min.apply"), icon: "check", kind: "primary", onClick: () => {
            this.editor.value = code; d.text = code; if (!d.dirty) { d.dirty = true; this.drawDocs(); } this.persist();
            R.toast(R.t("lab.min.applied"), "ok");
          } },
          { label: R.t("common.close") },
        ],
      });
    },
    showConvert(d, r, library) {
      const names = l => (Array.isArray(l) ? l : []), code = r.converted || "";
      const notes = names(r.notes), added = names(r.added), held = names(r.held);
      if (code === (this.editor.value || "") && !notes.length && library !== false) { R.toast(R.t("lab.conv.clean"), "ok"); return; }
      const el = h(`<div class="stack"><div class="result ok" style="margin:0"><div class="head" style="margin:0">${icon("refresh")}<div><b>${esc(R.t("lab.conv.done", { v: r.lua || "5.3" }))}</b><small>${esc(d.name)}</small></div></div></div>`
        + (added.length || held.length || library === false ? `<div class="field" style="margin:0"><label>${esc(R.t(added.length ? "lab.conv.added" : "lab.conv.held"))}</label>${added.length || held.length ? `<div class="hint mono" style="overflow-wrap:anywhere">${esc((added.length ? added : held).join(", "))}</div>` : ""}<button class="btn sm ghost" data-lib style="align-self:flex-start">${esc(R.t(added.length ? "lab.conv.without" : "lab.conv.with"))}</button></div>` : "")
        + (notes.length ? `<div class="field" style="margin:0"><label>${esc(R.t("lab.conv.notes", { n: notes.length }))}</label><div class="lintlist" data-nl></div></div>` : "")
        + `<div class="field" style="margin:0"><label>${esc(R.t("lab.conv.output"))}</label><pre class="diffout mono">${esc(code)}</pre></div>`
        + `<div class="hint">${icon("info")}<div>${esc(R.t("lab.conv.hint"))}</div></div></div>`);
      const lib = $("[data-lib]", el);
      if (lib) lib.onclick = () => { R.closeTopModal && R.closeTopModal(); this.convertDoc(!added.length); };
      const nl = $("[data-nl]", el);
      notes.forEach(n => {
        const row = h(`<button class="lintrow"><span class="ln mono">L${esc(String(n.line))}</span><span class="tx"><b>${esc(n.msg)}</b></span></button>`);
        row.onclick = () => { R.closeTopModal && R.closeTopModal(); this.setView("src"); this.editor.gotoLine(n.line); };
        nl.append(row);
      });
      R.modal({
        title: R.t("lab.conv.title"), wide: true, body: el,
        actions: [
          { label: R.t("common.copy"), icon: "copy", onClick: () => { R.copy(code); return false; } },
          { label: R.t("lab.min.apply"), icon: "check", kind: "primary", onClick: () => {
            this.editor.value = code; d.text = code; if (!d.dirty) { d.dirty = true; this.drawDocs(); } this.persist();
            R.toast(R.t("lab.conv.applied"), "ok");
          } },
          { label: R.t("common.close") },
        ],
      });
    },
    showMetrics(d, m) {
      const loc = R.locale();
      const num = n => (typeof n === "number" ? n.toLocaleString(loc) : "—");
      const kv = (k, val) => `<div class="c"><span>${esc(k)}</span><b>${esc(val)}</b></div>`;
      const body = `<div class="result ok" style="margin:0 0 12px"><div class="head" style="margin:0">${icon("grid")}<div><b>${esc(R.t("lab.metrics.title"))}</b><small>${esc(d.name)}</small></div></div></div>`
        + `<div class="kv">`
        + kv(R.t("lab.metrics.lines"), num(m.lines))
        + kv(R.t("lab.metrics.code"), num(m.code))
        + kv(R.t("lab.metrics.comment"), num(m.comment))
        + kv(R.t("lab.metrics.blank"), num(m.blank))
        + kv(R.t("lab.metrics.functions"), num(m.functions))
        + kv(R.t("lab.metrics.complexity"), num(m.complexity))
        + kv(R.t("lab.metrics.maxDepth"), num(m.maxDepth))
        + kv(R.t("lab.metrics.tokens"), num(m.tokens))
        + kv(R.t("lab.metrics.chars"), num(m.chars))
        + kv(R.t("lab.metrics.longestLine"), num(m.longestLine))
        + kv(R.t("lab.metrics.avgLineLen"), num(m.avgLineLen))
        + `</div>`
        + `<div class="hint" style="margin-top:12px">${icon("info")}<div>${esc(R.t("lab.metrics.hint"))}</div></div>`;
      R.modal({ title: R.t("lab.metrics.title"), body, actions: [{ label: R.t("common.ok"), kind: "primary" }] });
    },
    showCompat(d, c) {
      const vers = Array.isArray(c.versions) ? c.versions : [];
      const all = vers.length > 0 && vers.every(v => v.ok);
      const head = `<div class="result ${all ? "ok" : "err"}" style="margin:0 0 12px"><div class="head" style="margin:0">${icon(all ? "check" : "alert")}<div><b>${esc(all ? R.t("lab.compat.allok") : R.t("lab.compat.some", { ok: (c.ok || 0), total: (c.total || vers.length) }))}</b><small>${esc(d.name)}</small></div></div></div>`;
      const el = h(`<div class="stack">${head}<div class="lintlist" data-cl></div></div>`);
      const cl = $("[data-cl]", el);
      vers.forEach(v => {
        const row = h(`<div class="lintrow" style="cursor:default"><span class="badge ${v.ok ? "ok" : "err"}">${v.ok ? esc(R.t("lab.compat.ok")) : esc(R.t("lab.compat.no"))}</span><span class="ln mono">${esc(v.release || ("Lua " + (v.v || "?")))}</span><span class="tx"><b>${esc(v.ok ? R.t("lab.compat.accepts") : (v.err || ""))}</b></span></div>`);
        cl.append(row);
      });
      R.modal({ title: R.t("lab.compat.title"), body: el, actions: [{ label: R.t("common.ok"), kind: "primary" }] });
    },
    // Symbol outline (Go to symbol): list functions in the current source and jump.
    gotoSymbol(btn) {
      const d = this.doc();
      if (!d || d.kind !== "src") { R.toast(R.t("lab.sym.srcOnly"), "info", 3000); return; }
      const out = (this.editor.symbols().outline) || [];
      if (!out.length) { R.toast(R.t("lab.sym.none"), "info", 3000); return; }
      const rc = btn && btn.getBoundingClientRect ? btn.getBoundingClientRect() : null;
      R.menu(out.map(o => ({
        label: o.name, icon: "git", kbd: "L" + o.line,
        run: () => { if (R.isMobile()) this.showPane("dev"); this.setView("src"); this.editor.gotoLine(o.line); },
      })), rc ? { x: rc.left, y: rc.bottom + 6 } : null, R.t("lab.sym.title"));
    },
    // Jump the editor to a line flagged by the linter.
    gotoLine(n) {
      const d = this.doc(); if (!d || d.kind !== "src" || !n) return;
      if (R.isMobile()) this.showPane("dev");
      this.setView("src");
      if (this.editor.markError) this.editor.markError(n);  // highlights and scrolls to the line
    },
    showLint(d, list) {
      const SEV = { warn: "err", info: "" };
      const CODE = c => R.t("lab.lint.code." + c);
      let body;
      if (!list.length) {
        body = `<div class="result ok" style="margin:0"><div class="head" style="margin:0">${icon("check")}<div><b>${esc(R.t("lab.lint.clean"))}</b><small>${esc(d.name)}</small></div></div></div>`;
        R.modal({ title: R.t("lab.lint.title"), body, actions: [{ label: R.t("common.ok"), kind: "primary" }] });
        return;
      }
      const warns = list.filter(x => x.sev === "warn").length;
      const el = h(`<div class="stack"><div class="result ${warns ? "err" : "ok"}" style="margin:0"><div class="head" style="margin:0">${icon(warns ? "alert" : "info")}<div><b>${esc(R.t("lab.lint.found", { n: list.length }))}</b><small>${esc(R.t("lab.lint.breakdown", { w: warns, i: list.length - warns }))}</small></div></div></div><div class="lintlist" data-ll></div></div>`);
      const ll = $("[data-ll]", el);
      list.forEach(f => {
        const row = h(`<button class="lintrow" data-line="${+f.line || 0}"><span class="badge ${SEV[f.sev] || ""}">${esc((f.sev || "info").toUpperCase())}</span><span class="ln mono">L${+f.line || "?"}</span><span class="tx"><b>${esc(f.msg || "")}</b><small>${esc(CODE(f.code || ""))}</small></span></button>`);
        row.onclick = () => this.gotoLine(+f.line || 0);
        ll.append(row);
      });
      R.modal({ title: R.t("lab.lint.title"), body: el, actions: [{ label: R.t("common.ok"), kind: "primary" }] });
    },
    showBench(d, b, v) {
      const loc = R.locale();
      const ms = n => (typeof n === "number" ? (n / 1000).toLocaleString(loc, { maximumFractionDigits: n < 10000 ? 3 : 1 }) + " ms" : "—");
      const kv = (k, val, w) => `<div class="c ${w ? "wide" : ""}"><span>${esc(k)}</span><b>${esc(val)}</b></div>`;
      const stepsRow = typeof b.steps === "number" && b.steps > 0 ? kv(R.t("lab.bench.steps"), b.steps.toLocaleString(loc)) : "";
      const body = `<div class="result ok" style="margin:0 0 12px"><div class="head" style="margin:0">${icon("zap")}<div><b>${esc(R.t("lab.bench.title"))}</b><small>${esc(d.name)}${v ? " · Lua " + v : ""}</small></div></div></div>`
        + `<div class="kv">${kv(R.t("lab.bench.median"), ms(b.medianUs))}${kv(R.t("lab.bench.mean"), ms(b.meanUs))}${kv(R.t("lab.bench.min"), ms(b.minUs))}${kv(R.t("lab.bench.max"), ms(b.maxUs))}${kv(R.t("lab.bench.p95"), ms(b.p95Us))}${kv(R.t("lab.bench.stddev"), ms(b.stddevUs))}${kv(R.t("lab.bench.runs"), (b.okRuns || 0) + " / " + (b.runs || 0))}${stepsRow}</div>`
        + `<div class="hint" style="margin-top:12px">${icon("info")}<div>${esc(R.t("lab.bench.hint"))}</div></div>`;
      R.modal({ title: R.t("lab.bench.title"), body, actions: [{ label: R.t("common.ok"), kind: "primary" }] });
    },
    showDiff(d, other, df) {
      const same = df.identical === true;
      const head = `<div class="result ${same ? "ok" : "err"}" style="margin:0 0 12px"><div class="head" style="margin:0">${icon("git")}<div><b>${esc(same ? R.t("lab.diff.same") : R.t("lab.diff.changed"))}</b><small>${esc(d.name)} ↔ ${esc(other.name)}${same ? "" : " · " + R.t("lab.diff.counts", { add: df.added || 0, rem: df.removed || 0 })}</small></div></div></div>`;
      const lines = Array.isArray(df.lines) ? df.lines : [];
      const cls = t => t === "+" ? "dadd" : t === "-" ? "drem" : "dctx";
      const code = lines.length
        ? `<pre class="diffout mono">${lines.map(l => `<span class="${cls(l.t)}">${esc((l.t === " " ? "  " : l.t + " ") + (l.s || ""))}</span>`).join("\n")}</pre>`
        : `<div class="hint" style="margin:0">${icon("info")}<div>${esc(R.t("lab.diff.none"))}</div></div>`;
      const trunc = df.truncated ? `<div class="hint" style="margin-top:10px">${icon("alert")}<div>${esc(R.t("lab.diff.trunc"))}</div></div>` : "";
      R.modal({ title: R.t("lab.diff.title"), wide: true, body: `${head}<div class="field"><label>${esc(R.t("lab.diff.bytecode"))}</label>${code}</div>${trunc}`, actions: [{ label: R.t("common.ok"), kind: "primary" }] });
    },
    select(i) {
      if (R.isMobile()) this.showPane("dev");
      const prev = this.doc();
      if (prev && prev.kind === "src" && this.cur !== i) prev.text = this.editor.value;
      this.cur = i;
      const d = this.doc();
      // Yalnızca kaynak belgeler saklanır: konumu onların arasındaki sıra olarak kaydet.
      const si = this.docs.filter(x => x.kind === "src").indexOf(d);
      if (si >= 0 && si < 12) R.store.set("labcur", si);
      $("[data-dname]", this.el).textContent = d.name;
      $("[data-dmeta]", this.el).textContent = d.kind === "src" ? R.t("lab.meta.src", { size: human(new Blob([d.text || ""]).size) }) : R.t("lab.meta.bin", { kind: d.capsule ? R.t("lab.kind.capsule") : R.t("lab.kind.bytecode"), size: human(d.size || 0), path: d.path ? " · " + d.path : "" });
      if (d.kind === "src") { this.editor.value = d.text || ""; }
      this.drawDocs();
      this.setView(d.kind === "src" ? (d.lastView || "src") : "dis");
      if (d.kind === "bin" && !d.inspected) this.act("inspect", true);
      $$("[data-op]", this.el).forEach(b => {
        const op = b.dataset.op;
        b.disabled = !R.pages.lab.applies(op, d);
      });
      { const rb = $("[data-run]", this.el); if (rb) rb.disabled = !this.applies("run", d); }
      // Developer tools run on source text only.
      $$("[data-top]", this.el).forEach(b => { b.disabled = d.kind !== "src"; });
      R.emit("labdoc");
    },
    // Bir işlem bu belge türüne uygulanabilir mi? (Lua Lab düğmeleri ve Hızlı İşlemler aynı kuralı kullanır.)
    applies(op, d) {
      if (!d) return false;
      if (d.kind === "src") return !["restore", "extract", "info"].includes(op);
      // run only applies to source text (never to a capsule/bytecode doc).
      if (op === "run") return false;
      return !["compile", "check"].includes(op) && (!!d.capsule || !["restore", "extract", "info"].includes(op));
    },
    setView(v) {
      const d = this.doc(); if (d) d.lastView = v;
      this.view = v; this.vseg.set(v);
      const src = d && d.kind === "src";
      $("[data-ed]", this.el).hidden = !(v === "src" && src);
      $("[data-bin]", this.el).hidden = !(v === "src" && !src);
      $("[data-dis]", this.el).hidden = v !== "dis";
      if (v === "src" && !src) $("[data-bin]", this.el).innerHTML = `<div class="empty">${icon(d.capsule ? "lock" : "cpu")}<b style="color:var(--fg)">${esc(d.capsule ? R.t("lab.bin.capsule.title") : R.t("lab.bin.bytecode.title"))}</b><div>${d.capsule ? R.rich(R.t("lab.bin.capsule.body")) : esc(R.t("lab.bin.bytecode.body"))}</div></div>`;
      if (v === "dis") { if (d && (!d.rows || (src && d.inspectedText !== d.text))) this.act("inspect", true); else this.showDis(); }
    },
    // Solution Explorer: documents grouped by kind (source / bytecode / capsule), VS-style.
    drawDocs() {
      const groupOf = d => d.kind === "src" ? "src" : (d.capsule ? "lhc" : "bc");
      const groups = [["src", "braces", "lab.kind.src"], ["bc", "cpu", "lab.kind.bytecode"], ["lhc", "shield", "lab.kind.capsule"]];
      const row = (d, i) => `<div class="sfn ${i === this.cur ? "on" : ""}" data-i="${i}" tabindex="0" role="button" aria-current="${i === this.cur}"><div class="fx ${d.kind === "src" ? "" : "is-bin"}">${d.kind === "src" ? "lua" : d.capsule ? "lhc" : "bc"}</div><div class="tx"><b>${esc(d.name)}${d.dirty ? " •" : ""}</b><small>${esc(d.kind === "src" ? R.t("lab.kind.src") : d.capsule ? R.t("lab.kind.capsule") : R.t("lab.kind.bytecode"))}</small></div><button class="btn icon xs ghost" data-x="${i}" aria-label="${esc(R.t("lab.closeDoc", { name: d.name }))}" title="${esc(R.t("common.close"))}">${icon("x")}</button></div>`;
      let html = "";
      groups.forEach(([g, ic, lblKey]) => {
        const items = this.docs.map((d, i) => ({ d, i })).filter(x => groupOf(x.d) === g);
        if (!items.length) return;
        html += `<div class="sxgroup">${icon(ic)}<span>${esc(R.t(lblKey))}</span><span class="n">${items.length}</span></div>`;
        html += items.map(({ d, i }) => row(d, i)).join("");
      });
      $("[data-docs]", this.el).innerHTML = html;
    },
    // Context menu for a document in the Solution Explorer.
    docMenu(i, at) {
      const d = this.docs[i]; if (!d) return;
      const items = [{ label: R.t("lab.sx.open"), icon: "file", run: () => this.select(i) }];
      if (d.kind === "src") items.push({ label: R.t("lab.sx.rename"), icon: "edit", run: () => this.renameDoc(i) });
      items.push({ label: R.t("common.close"), icon: "x", danger: true, run: () => this.remove(i) });
      items.push("-", { label: R.t("lab.new"), icon: "plus", run: () => this.add({ name: R.t("lab.newDoc", { n: this.docs.length + 1 }), kind: "src", text: R.t("lab.newScript") }) });
      R.menu(items, at, d.name);
    },
    renameDoc(i) {
      const d = this.docs[i]; if (!d) return;
      R.prompt(R.t("lab.sx.renameTitle"), R.t("lab.sx.renameLabel"), d.name).then(v => {
        if (v == null) return; const nm = v.trim(); if (!nm) return;
        d.name = nm; if (this.cur === i) $("[data-dname]", this.el).textContent = nm;
        this.drawDocs(); this.persist();
      });
    },
    // ──────────────────────────────────────────────────────────────────────
    // Developer dock: Error List · Output · Console (Immediate window)
    // ──────────────────────────────────────────────────────────────────────
    buildDock(el) {
      const screen = $(".termwin .screen", el);
      if (!screen) return;
      this.replHist = [];     // accepted statements, replayed each eval so locals persist
      this.replInput = [];    // typed-line history for ↑/↓
      this.replIx = 0;
      this.dockTab = R.store.get("labdocktab", "errors");
      const dock = h(`<div class="dock" data-dock hidden>
        <div class="dockgrip" data-dockgrip title="${esc(R.t("lab.dock.resize"))}" aria-hidden="true"></div>
        <div class="dockbar">
          <div class="docktabs" role="tablist">
            <button class="dtab" data-dt="errors" role="tab">${icon("alert")}<span>${esc(R.t("lab.dock.errors"))}</span><span class="dcount zero" data-dcount>0</span></button>
            <button class="dtab" data-dt="output" role="tab">${icon("list")}<span>${esc(R.t("lab.dock.output"))}</span></button>
            <button class="dtab" data-dt="search" role="tab">${icon("search")}<span>${esc(R.t("lab.dock.search"))}</span></button>
            <button class="dtab" data-dt="console" role="tab">${icon("term")}<span>${esc(R.t("lab.dock.console"))}</span></button>
          </div>
          <div class="dockacts">
            <button class="btn icon xs ghost" data-dock-clear title="${esc(R.t("lab.dock.clear"))}" aria-label="${esc(R.t("lab.dock.clear"))}">${icon("refresh")}</button>
            <button class="btn icon xs ghost" data-dock-close title="${esc(R.t("common.close"))}" aria-label="${esc(R.t("common.close"))}">${icon("x")}</button>
          </div>
        </div>
        <div class="dockbody">
          <div class="dockpane" data-dp="errors"></div>
          <div class="dockpane" data-dp="output" hidden><div class="outlog" data-outlog></div></div>
          <div class="dockpane" data-dp="search" hidden>
            <div class="findwrap">
              <div class="findbar">
                <input type="text" data-findq spellcheck="false" autocomplete="off" autocapitalize="off" placeholder="${esc(R.t("lab.find.query"))}" aria-label="${esc(R.t("lab.find.query"))}">
                <button class="btn icon xs ghost" data-find-case title="${esc(R.t("lab.find.case"))}" aria-label="${esc(R.t("lab.find.case"))}" aria-pressed="false">Aa</button>
                <button class="btn icon xs ghost" data-find-re title="${esc(R.t("lab.find.regex"))}" aria-label="${esc(R.t("lab.find.regex"))}" aria-pressed="false">.*</button>
              </div>
              <div class="findbar">
                <input type="text" data-findr spellcheck="false" autocomplete="off" autocapitalize="off" placeholder="${esc(R.t("lab.find.replace"))}" aria-label="${esc(R.t("lab.find.replace"))}">
                <button class="btn xs ghost" data-find-all>${esc(R.t("lab.find.replaceAll"))}</button>
              </div>
              <div class="findres" data-findres></div>
            </div>
          </div>
          <div class="dockpane" data-dp="console" hidden>
            <div class="repl">
              <div class="log" data-repllog></div>
              <div class="inrow"><span class="pr">&gt;</span><input type="text" data-replin spellcheck="false" autocomplete="off" autocapitalize="off" placeholder="${esc(R.t("lab.console.placeholder"))}" aria-label="${esc(R.t("lab.dock.console"))}"></div>
            </div>
          </div>
        </div>
      </div>`);
      const st = $(":scope > .status", screen);
      screen.insertBefore(dock, st || null);
      this.dock = dock;
      $$("[data-dt]", dock).forEach(b => (b.onclick = () => this.selectDockTab(b.dataset.dt)));
      $("[data-dock-close]", dock).onclick = () => this.hideDock();
      $("[data-dock-clear]", dock).onclick = () => this.clearDock();
      const savedH = R.store.get("labdockh", 0); if (savedH) dock.style.setProperty("--dock-h", savedH + "px");
      // Drag the grip to resize the dock (mouse + touch).
      const grip = $("[data-dockgrip]", dock);
      const onDown = e => {
        e.preventDefault();
        const y0 = e.touches ? e.touches[0].clientY : e.clientY;
        const h0 = dock.getBoundingClientRect().height;
        const move = ev => {
          const y = ev.touches ? ev.touches[0].clientY : ev.clientY;
          dock.style.setProperty("--dock-h", Math.max(90, h0 + (y0 - y)) + "px");
        };
        const up = () => {
          document.removeEventListener("mousemove", move); document.removeEventListener("mouseup", up);
          document.removeEventListener("touchmove", move); document.removeEventListener("touchend", up);
          R.store.set("labdockh", parseInt(dock.style.getPropertyValue("--dock-h")) || 0);
        };
        document.addEventListener("mousemove", move); document.addEventListener("mouseup", up);
        document.addEventListener("touchmove", move, { passive: false }); document.addEventListener("touchend", up);
      };
      grip.addEventListener("mousedown", onDown); grip.addEventListener("touchstart", onDown, { passive: false });
      // Console input: Enter submits, ↑/↓ walk the input history.
      const ri = $("[data-replin]", dock);
      ri.addEventListener("keydown", e => {
        e.stopPropagation();
        if (e.key === "Enter") { e.preventDefault(); const v = ri.value; ri.value = ""; this.replSubmit(v); }
        else if (e.key === "ArrowUp") { e.preventDefault(); if (this.replInput.length) { this.replIx = Math.max(0, this.replIx - 1); ri.value = this.replInput[this.replIx] || ""; } }
        else if (e.key === "ArrowDown") { e.preventDefault(); this.replIx = Math.min(this.replInput.length, this.replIx + 1); ri.value = this.replInput[this.replIx] || ""; }
      });
      // Find in Files wiring.
      this.findOpts = { case: false, re: false };
      const fq = $("[data-findq]", dock), fr = $("[data-findr]", dock);
      const doFind = R.util.debounce(() => this.findInFiles(), 180);
      fq.addEventListener("keydown", e => { e.stopPropagation(); if (e.key === "Enter") { e.preventDefault(); this.findInFiles(); } });
      fq.addEventListener("input", doFind);
      fr.addEventListener("keydown", e => e.stopPropagation());
      const tog = (sel, key) => { const b = $(sel, dock); b.onclick = () => { this.findOpts[key] = !this.findOpts[key]; b.setAttribute("aria-pressed", String(this.findOpts[key])); b.classList.toggle("on", this.findOpts[key]); this.findInFiles(); }; };
      tog("[data-find-case]", "case"); tog("[data-find-re]", "re");
      $("[data-find-all]", dock).onclick = () => this.replaceAllInFiles();
      this.replReset();
    },
    toggleDock() { if (this.dock) (this.dock.hidden ? this.showDock() : this.hideDock()); },
    showDock(tab) {
      if (!this.dock) return;
      if (R.isMobile()) this.showPane("dev");
      this.dock.hidden = false;
      this.selectDockTab(tab || this.dockTab || "errors");
    },
    hideDock() { if (this.dock) this.dock.hidden = true; },
    selectDockTab(tab) {
      if (!this.dock) return;
      this.dockTab = tab; R.store.set("labdocktab", tab);
      $$("[data-dt]", this.dock).forEach(b => b.classList.toggle("on", b.dataset.dt === tab));
      $$("[data-dp]", this.dock).forEach(p => (p.hidden = p.dataset.dp !== tab));
      if (tab === "errors") this.refreshErrors();
      if (tab === "console") setTimeout(() => { const i = $("[data-replin]", this.dock); if (i) i.focus(); }, 30);
      if (tab === "search") setTimeout(() => { const i = $("[data-findq]", this.dock); if (i) i.focus(); }, 30);
    },
    // Build the search RegExp from the query + options, or null if the query is empty/invalid.
    _findRe(global) {
      const q = ($("[data-findq]", this.dock) || {}).value || "";
      if (!q) return null;
      const flags = (this.findOpts.case ? "" : "i") + (global ? "g" : "");
      try { return new RegExp(this.findOpts.re ? q : q.replace(/[.*+?^${}()|[\]\\]/g, "\\$&"), flags); }
      catch (e) { return false; }   // false = invalid regex
    },
    // Find in Files: search every open source document; list matches with line previews.
    findInFiles() {
      if (!this.dock) return;
      const res = $("[data-findres]", this.dock);
      const cur = this.doc(); if (cur && cur.kind === "src") cur.text = this.editor.value;
      const re = this._findRe(true);
      if (re === false) { res.innerHTML = `<div class="dockempty">${icon("alert")}<div>${esc(R.t("lab.find.badRe"))}</div></div>`; return; }
      if (!re) { res.innerHTML = `<div class="dockempty">${icon("search")}<div>${esc(R.t("lab.find.hint"))}</div></div>`; return; }
      const srcs = this.docs.map((d, i) => ({ d, i })).filter(x => x.d.kind === "src" && (x.d.text || "").trim());
      let total = 0; res.innerHTML = "";
      srcs.forEach(({ d, i }) => {
        const lines = d.text.split("\n"); const hits = [];
        lines.forEach((ln, li) => { re.lastIndex = 0; if (re.test(ln)) hits.push({ li: li + 1, ln }); });
        if (!hits.length) return;
        total += hits.length;
        const grp = h(`<div class="findgrp"><div class="findfile">${icon(d.kind === "src" ? "braces" : "file")}<b>${esc(d.name)}</b><span class="n">${hits.length}</span></div></div>`);
        hits.forEach(hAt => {
          const row = h(`<button class="findrow"><span class="ln mono">${hAt.li}</span><span class="tx mono">${esc(hAt.ln.trim() || " ")}</span></button>`);
          row.onclick = () => { this.select(i); this.setView("src"); this.gotoLine(hAt.li); };
          grp.append(row);
        });
        res.append(grp);
      });
      if (!total) res.innerHTML = `<div class="dockempty">${icon("info")}<div>${esc(R.t("lab.find.none"))}</div></div>`;
    },
    async replaceAllInFiles() {
      if (!this.dock) return;
      const re = this._findRe(true);
      if (!re) return;
      const rep = ($("[data-findr]", this.dock) || {}).value || "";
      const cur = this.doc(); if (cur && cur.kind === "src") cur.text = this.editor.value;
      const srcs = this.docs.map((d, i) => ({ d, i })).filter(x => x.d.kind === "src" && (x.d.text || "").trim());
      let count = 0, files = 0;
      srcs.forEach(({ d }) => { const m = d.text.match(re); if (m) { count += m.length; files++; } });
      if (!count) { R.toast(R.t("lab.find.none"), "info", 2500); return; }
      if (!(await R.confirm(R.t("lab.find.replaceAll"), R.t("lab.find.replaceConfirm", { n: count, f: files }), R.t("lab.find.replaceDo")))) return;
      srcs.forEach(({ d, i }) => {
        if (!re.test(d.text)) return; re.lastIndex = 0;
        d.text = d.text.replace(re, this.findOpts.re ? rep : rep.replace(/\$/g, "$$$$"));
        if (!d.dirty) d.dirty = true;
        if (i === this.cur) this.editor.value = d.text;
      });
      this.drawDocs(); this.persist(); this.findInFiles();
      R.toast(R.t("lab.find.replaced", { n: count, f: files }), "ok");
    },
    clearDock() {
      if (!this.dock) return;
      if (this.dockTab === "output") $("[data-outlog]", this.dock).innerHTML = "";
      else if (this.dockTab === "console") this.replReset();
      else this.refreshErrors();
    },
    // Output window: a running log of operations and captured run() output.
    dockLog(text, cls) {
      if (!this.dock || text == null) return;
      const log = $("[data-outlog]", this.dock);
      const ts = new Date().toLocaleTimeString(R.locale ? R.locale() : undefined, { hour12: false });
      log.append(h(`<div class="ln ${cls || ""}"><span class="ts">${esc(ts)}</span>${esc(String(text))}</div>`));
      log.scrollTop = log.scrollHeight;
      if (log.childElementCount > 500) log.firstElementChild.remove();
    },
    // Error List: aggregate the linter across every open source document.
    async refreshErrors() {
      if (!this.dock) return;
      const pane = $('[data-dp="errors"]', this.dock);
      const cur = this.doc(); if (cur && cur.kind === "src") cur.text = this.editor.value;
      const lua = this.opts.lua || "5.3";
      const srcs = this.docs.map((d, i) => ({ d, i })).filter(x => x.d.kind === "src" && (x.d.text || "").trim());
      const token = (this._errTok = (this._errTok || 0) + 1);
      const all = [];
      for (const { d, i } of srcs) {
        try {
          const r = await R.host.call("lua", { op: "lint", name: d.name, text: d.text, opts: { lua } });
          if (token !== this._errTok) return;  // a newer refresh superseded this one
          if (r && Array.isArray(r.lint)) r.lint.forEach(f => all.push({ ...f, di: i, name: d.name }));
        } catch (e) { /* ignore a single doc's failure */ }
      }
      all.sort((a, b) => (a.sev === b.sev ? 0 : a.sev === "warn" ? -1 : 1) || a.di - b.di || (+a.line || 0) - (+b.line || 0));
      const warns = all.filter(a => a.sev === "warn").length;
      const dc = $("[data-dcount]", this.dock);
      dc.textContent = all.length; dc.classList.toggle("zero", !all.length); dc.classList.toggle("warn", warns > 0);
      if (!all.length) { pane.innerHTML = `<div class="dockempty">${icon("check")}<div>${esc(R.t("lab.dock.noErrors"))}</div></div>`; return; }
      pane.innerHTML = "";
      all.forEach(f => {
        const codeTx = f.code ? R.t("lab.lint.code." + f.code) : "";
        const fixable = f.code === "implicit-global" || f.code === "unused-local";
        const rowEl = h(`<div class="errrow" role="button" tabindex="0"><span class="sev ${f.sev === "warn" ? "" : "info"}"></span><span class="loc">${esc(f.name)}:${+f.line || "?"}</span><span class="m">${esc(f.msg || "")}</span><span class="code">${esc(codeTx)}</span>${fixable ? `<button class="btn xs ghost errfix" data-fix title="${esc(R.t("lab.fix.title"))}">${icon("wand")}<span>${esc(R.t("lab.fix.do"))}</span></button>` : ""}</div>`);
        const jump = () => { this.select(f.di); this.setView("src"); this.gotoLine(+f.line || 0); };
        rowEl.onclick = e => { if (e.target.closest("[data-fix]")) return; jump(); };
        rowEl.onkeydown = e => { if (e.key === "Enter" || e.key === " ") { e.preventDefault(); jump(); } };
        const fx = $("[data-fix]", rowEl); if (fx) fx.onclick = e => { e.stopPropagation(); this.quickFix(f); };
        pane.append(rowEl);
      });
    },
    // Quick Fix for the two mechanical lint findings (VS-style lightbulb action).
    quickFix(f) {
      const d = this.docs[f.di]; if (!d || d.kind !== "src") return;
      this.select(f.di); this.setView("src");
      const lines = this.editor.value.split("\n");
      const li = (+f.line || 1) - 1;
      if (li < 0 || li >= lines.length) return;
      if (f.code === "implicit-global") {
        const m = /^(\s*)([A-Za-z_]\w*)(\s*=)/.exec(lines[li]);
        if (!m) { R.toast(R.t("lab.fix.cant"), "info", 2500); return; }
        lines[li] = lines[li].replace(/^(\s*)([A-Za-z_]\w*)(\s*=)/, "$1local $2$3");
      } else if (f.code === "unused-local") {
        lines[li] = lines[li].replace(/^(\s*)(\S)/, "$1-- $2");
      } else { R.toast(R.t("lab.fix.cant"), "info", 2500); return; }
      this.editor.value = lines.join("\n");
      d.text = this.editor.value; if (!d.dirty) { d.dirty = true; this.drawDocs(); } this.persist();
      this.editor.gotoLine(li + 1);
      R.toast(R.t("lab.fix.done"), "ok");
      setTimeout(() => this.refreshErrors(), 50);
    },
    // Snippets: insert a common Lua template at the caret (VS code-snippet style).
    insertSnippet(at) {
      const d = this.doc();
      if (!d || d.kind !== "src") { R.toast(R.t("lab.sym.srcOnly"), "info", 3000); return; }
      const S = {
        func: "local function name(args)\n  \nend\n",
        iff: "if cond then\n  \nend\n",
        ifelse: "if cond then\n  \nelse\n  \nend\n",
        fornum: "for i = 1, n do\n  \nend\n",
        foripairs: "for i, v in ipairs(t) do\n  \nend\n",
        forpairs: "for k, v in pairs(t) do\n  \nend\n",
        whilel: "while cond do\n  \nend\n",
        repeatl: "repeat\n  \nuntil cond\n",
        pcall: "local ok, err = pcall(function()\n  \nend)\nif not ok then\n  \nend\n",
        module: "local M = {}\n\nfunction M.new()\n  local self = {}\n  return self\nend\n\nreturn M\n",
        class: "local Class = {}\nClass.__index = Class\n\nfunction Class.new(...)\n  local self = setmetatable({}, Class)\n  return self\nend\n\nfunction Class:method()\nend\n\nreturn Class\n",
      };
      const items = [
        ["func", "local function"], ["iff", "if / then / end"], ["ifelse", "if / else / end"],
        ["fornum", "for i = 1, n"], ["foripairs", "for ipairs"], ["forpairs", "for pairs"],
        ["whilel", "while"], ["repeatl", "repeat / until"], ["pcall", "pcall { }"],
        ["module", "module skeleton"], ["class", "class (metatable)"],
      ].map(([k, label]) => ({ label, icon: "braces", run: () => { if (R.isMobile()) this.showPane("dev"); this.setView("src"); this.editor.focus(); this.editor.insert(S[k]); } }));
      R.menu(items, at || null, R.t("lab.snip.title"));
    },
    // ── Console (Immediate window) ───────────────────────────────────────────
    replReset() {
      this.replHist = [];
      if (this.dock) $("[data-repllog]", this.dock).innerHTML = `<div class="r note">${esc(R.t("lab.console.intro"))}</div>`;
    },
    replEcho(cls, text, prefix) {
      if (!this.dock) return;
      const log = $("[data-repllog]", this.dock);
      log.append(h(`<div class="r ${cls}">${prefix ? `<span class="pr">${esc(prefix)}</span>` : ""}${esc(text)}</div>`));
      log.scrollTop = log.scrollHeight;
    },
    cleanErr(s) { return String(s || "").replace(/^console:\d+:\s*/, ""); },
    async replSubmit(line) {
      line = (line || "").trim();
      if (!line) return;
      if (line === ".clear") { this.replReset(); return; }
      if (line === ".reset") { this.replReset(); this.replEcho("note", R.t("lab.console.didReset")); return; }
      if (line === ".load") { this.replImportScript(); return; }
      if (line === ".help") { this.replEcho("note", R.t("lab.console.help")); return; }
      this.replInput.push(line); this.replIx = this.replInput.length;
      this.replEcho("in", line, "›");
      const lua = this.opts.lua || "5.3";
      let r;
      try { r = await R.host.call("lua", { op: "repl", name: "console", text: line, opts: { lua, history: this.replHist.join("\n") } }); }
      catch (e) { this.replEcho("err", e.message); return; }
      const rp = (r && r.repl) || {};
      if (rp.output) rp.output.replace(/\n$/, "").split("\n").forEach(l => this.replEcho("out", l));
      if (!r || r.ok === false) { this.replEcho("err", this.cleanErr(rp.error || (r && r.message) || R.t("common.error"))); return; }
      if (rp.stepLimit) this.replEcho("note", R.t("lab.console.stepLimit"));
      if (rp.expr && rp.value != null) this.replEcho("val", String(rp.value).replace(/\t/g, "  "));
      if (rp.canReplay) { this.replHist.push(line); if (this.replHist.length > 200) this.replHist.shift(); }
    },
    // Load the current editor script into the console session so its globals/functions are callable.
    replImportScript() {
      const d = this.doc();
      if (!d || d.kind !== "src") { R.toast(R.t("lab.console.srcOnly"), "info", 3000); return; }
      const src = this.editor.value;
      if (!src.trim()) { R.toast(R.t("lab.console.empty"), "info", 3000); return; }
      // Wrap in an IIFE so a top-level `return` (module pattern) does not abort the replay.
      this.replHist.unshift("(function()\n" + src + "\nend)()");
      this.showDock("console");
      this.replEcho("note", R.t("lab.console.imported", { name: d.name }));
    },
    // ── Refactoring: find references · rename symbol · peek definition ────────
    withSymbol(cb) {
      const d = this.doc();
      if (!d || d.kind !== "src") { R.toast(R.t("lab.sym.srcOnly"), "info", 3000); return; }
      if (R.isMobile()) this.showPane("dev");
      this.setView("src");
      const w = this.editor.currentWord();
      if (!w || !w.word) { R.toast(R.t("lab.refactor.noWord"), "info", 3000); return; }
      cb(w.word, d);
    },
    findReferences() {
      this.withSymbol((word, d) => {
        const occ = this.editor.occurrences(word);
        if (!occ.length) { R.toast(R.t("lab.refactor.noRefs", { name: word }), "info", 3000); return; }
        const el = h(`<div class="stack"><div class="result ok" style="margin:0"><div class="head" style="margin:0">${icon("search")}<div><b>${esc(R.t("lab.refactor.refsFound", { name: word, n: occ.length }))}</b><small>${esc(d.name)}</small></div></div></div><div class="lintlist" data-rl></div></div>`);
        const rl = $("[data-rl]", el);
        occ.forEach(o => {
          const lineTx = this.editor.lineText(o.line).trim();
          const r2 = h(`<button class="lintrow"><span class="ln mono">L${o.line}:${o.col}</span><span class="tx"><b class="mono">${esc(lineTx || " ")}</b></span></button>`);
          r2.onclick = () => { R.closeTopModal && R.closeTopModal(); this.setView("src"); this.editor.gotoLine(o.line); };
          rl.append(r2);
        });
        R.modal({ title: R.t("lab.refactor.refs"), body: el, actions: [{ label: R.t("common.ok"), kind: "primary" }] });
      });
    },
    renameSymbol() {
      this.withSymbol(async (word, d) => {
        const occ = this.editor.occurrences(word);
        if (!occ.length) { R.toast(R.t("lab.refactor.noRefs", { name: word }), "info", 3000); return; }
        const nn = await R.prompt(R.t("lab.refactor.renameTitle", { name: word }), R.t("lab.refactor.renameLabel"), word, {
          mono: true, hint: R.t("lab.refactor.renameHint", { n: occ.length }),
          validate: v => { if (!/^[A-Za-z_]\w*$/.test((v || "").trim())) throw new Error(R.t("lab.refactor.badName")); return true; },
        });
        if (nn == null) return;
        const name = nn.trim();
        if (name === word) return;
        this.editor.replaceRanges(occ, name);
        d.text = this.editor.value; if (!d.dirty) { d.dirty = true; this.drawDocs(); } this.persist();
        R.toast(R.t("lab.refactor.renamed", { n: occ.length, to: name }), "ok");
        this.report("rename", d, true, R.t("lab.refactor.renamed", { n: occ.length, to: name }), true);
      });
    },
    peekSymbol() {
      this.withSymbol((word, d) => {
        const pk = this.editor.peekDefinition(word);
        if (!pk) { R.toast(R.t("ed.noDef", { name: word }), "info", 2500); return; }
        const code = pk.lines.map(l => `<span class="${l.n === pk.line ? "defln" : ""}">${esc(String(l.n).padStart(4))}  ${esc(l.text)}</span>`).join("\n");
        const body = `<div class="peekpop"><div class="ph">${icon("eye")}<span>${esc(word)} · ${esc(d.name)}:${pk.line}</span></div><pre>${code}</pre></div>`;
        R.modal({ title: R.t("lab.refactor.peek"), body, actions: [{ label: R.t("lab.refactor.goThere"), value: "go" }, { label: R.t("common.close"), kind: "primary" }] }).then(v => { if (v === "go") { this.setView("src"); this.editor.gotoLine(pk.line); } });
      });
    },
    // ── Editor text transforms (sort/dedupe/case/trim/join) ──────────────────
    edTransform(fn, label) {
      const d = this.doc();
      if (!d || d.kind !== "src") { R.toast(R.t("lab.sym.srcOnly"), "info", 3000); return; }
      if (R.isMobile()) this.showPane("dev");
      this.setView("src"); this.editor.focus();
      fn(this.editor);
      d.text = this.editor.value; if (!d.dirty) { d.dirty = true; this.drawDocs(); } this.persist();
      if (label) this.dockLog(label);
    },
    // ── Task List: TODO / FIXME / HACK / XXX / BUG / NOTE across the document ──
    taskList() {
      const d = this.doc();
      if (!d || d.kind !== "src") { R.toast(R.t("lab.sym.srcOnly"), "info", 3000); return; }
      this.setView("src");
      const tasks = this.editor.tasks();
      if (!tasks.length) { R.toast(R.t("lab.tasks.none"), "info", 2600); return; }
      const el = h(`<div class="stack"><div class="result ok" style="margin:0"><div class="head" style="margin:0">${icon("check")}<div><b>${esc(R.t("lab.tasks.found", { n: tasks.length }))}</b><small>${esc(d.name)}</small></div></div></div><div class="lintlist" data-tl></div></div>`);
      const tl = $("[data-tl]", el);
      tasks.forEach(t => {
        const row = h(`<button class="lintrow"><span class="ln mono">L${t.line}</span><span class="tx"><b class="tasktag tag-${t.tag}">${esc(t.tag)}</b> ${esc(t.text || "")}</span></button>`);
        row.onclick = () => { R.closeTopModal && R.closeTopModal(); this.setView("src"); this.editor.gotoLine(t.line); };
        tl.append(row);
      });
      R.modal({ title: R.t("lab.tasks.title"), body: el, actions: [{ label: R.t("common.ok"), kind: "primary" }] });
    },
    // ── Bookmarks: toggle on the caret line, list and jump between them ───────
    toggleBookmark() {
      const d = this.doc();
      if (!d || d.kind !== "src") { R.toast(R.t("lab.sym.srcOnly"), "info", 3000); return; }
      this.setView("src"); this.editor.focus();
      const on = this.editor.toggleBookmark();
      R.toast(R.t(on ? "lab.bm.added" : "lab.bm.removed", { n: this.editor.caretLine() }), "ok", 1300);
    },
    bookmarkJump(dir) {
      const d = this.doc();
      if (!d || d.kind !== "src") { R.toast(R.t("lab.sym.srcOnly"), "info", 3000); return; }
      this.setView("src");
      if (!this.editor.nextBookmark(dir)) R.toast(R.t("lab.bm.none"), "info", 2200);
    },
    bookmarkList() {
      const d = this.doc();
      if (!d || d.kind !== "src") { R.toast(R.t("lab.sym.srcOnly"), "info", 3000); return; }
      this.setView("src");
      const list = this.editor.bookmarkList();
      if (!list.length) { R.toast(R.t("lab.bm.none"), "info", 2200); return; }
      const el = h(`<div class="stack"><div class="result ok" style="margin:0"><div class="head" style="margin:0">${icon("target")}<div><b>${esc(R.t("lab.bm.count", { n: list.length }))}</b><small>${esc(d.name)}</small></div></div></div><div class="lintlist" data-bl></div></div>`);
      const bl = $("[data-bl]", el);
      list.forEach(ln => {
        const row = h(`<button class="lintrow"><span class="ln mono">L${ln}</span><span class="tx"><b class="mono">${esc((this.editor.lineText(ln) || " ").trim())}</b></span></button>`);
        row.onclick = () => { R.closeTopModal && R.closeTopModal(); this.setView("src"); this.editor.gotoLine(ln); };
        bl.append(row);
      });
      R.modal({ title: R.t("lab.bm.title"), body: el, actions: [{ label: R.t("lab.bm.clear"), value: "clear" }, { label: R.t("common.ok"), kind: "primary" }] }).then(v => { if (v === "clear") this.editor.clearBookmarks(); });
    },
    // ── Keyboard shortcuts cheat-sheet ───────────────────────────────────────
    shortcutsHelp() {
      const rows = [
        ["Ctrl+Space", "ed.sc.complete"], ["Ctrl+S", "ed.sc.save"], ["Ctrl+F", "ed.sc.find"], ["Ctrl+H", "ed.sc.replace"],
        ["Ctrl+G", "ed.sc.goto"], ["Ctrl+/", "ed.sc.comment"], ["Alt+↑ / Alt+↓", "ed.sc.move"], ["Shift+Alt+↑ / ↓", "ed.sc.dup"],
        ["Ctrl+Shift+K", "ed.sc.del"], ["Ctrl+Shift+J", "ed.sc.join"], ["Ctrl+F2", "ed.sc.bm"], ["F12", "ed.sc.def"],
        ["Shift+F12", "ed.sc.refs"], ["Alt+F12", "ed.sc.peek"], ["F2", "ed.sc.rename"], ["Ctrl+Shift+O", "ed.sc.symbol"],
        ["Ctrl+Shift+F", "ed.sc.findFiles"], ["Ctrl+`", "ed.sc.console"], ["Ctrl+Enter", "ed.sc.compile"], ["Ctrl+K", "ed.sc.palette"],
      ];
      const body = `<div class="sclist">${rows.map(([k, t]) => `<div class="scrow"><kbd>${esc(k)}</kbd><span>${esc(R.t(t))}</span></div>`).join("")}</div>`;
      R.modal({ title: R.t("lab.sc.title"), body, wide: true, actions: [{ label: R.t("common.close"), kind: "primary" }] });
    },
    // ── Workspace export / import (all source documents as one JSON file) ─────
    exportWorkspace() {
      const srcs = this.docs.filter(x => x.kind === "src").map(x => ({ name: x.name, text: x.text || "" }));
      if (!srcs.length) { R.toast(R.t("lab.ws.empty"), "info", 2600); return; }
      const payload = { format: "shizuka-workspace", version: 1, exported: new Date().toISOString(), documents: srcs };
      const json = JSON.stringify(payload, null, 2);
      try {
        const blob = new Blob([json], { type: "application/json" });
        const url = URL.createObjectURL(blob);
        const a = document.createElement("a");
        a.href = url; a.download = "shizuka-workspace.json"; a.click();
        setTimeout(() => URL.revokeObjectURL(url), 2000);
        R.toast(R.t("lab.ws.exported", { n: srcs.length }), "ok");
        this.dockLog(R.t("lab.ws.exported", { n: srcs.length }));
      } catch (e) { R.toast(e.message, "err", 4000); }
    },
    importWorkspace() {
      const inp = document.createElement("input");
      inp.type = "file"; inp.accept = ".json,application/json";
      inp.onchange = () => {
        const f = inp.files && inp.files[0]; if (!f) return;
        const rd = new FileReader();
        rd.onload = () => {
          let data;
          try { data = JSON.parse(String(rd.result || "")); }
          catch { R.toast(R.t("lab.ws.badFile"), "err", 4000); return; }
          const docs = data && Array.isArray(data.documents) ? data.documents : null;
          if (!docs || data.format !== "shizuka-workspace") { R.toast(R.t("lab.ws.badFile"), "err", 4000); return; }
          let n = 0;
          docs.forEach(doc => {
            if (doc && typeof doc.text === "string") { this.add({ name: String(doc.name || R.t("lab.newName")), kind: "src", text: doc.text }); n++; }
          });
          if (n) { R.toast(R.t("lab.ws.imported", { n }), "ok"); this.dockLog(R.t("lab.ws.imported", { n })); }
          else R.toast(R.t("lab.ws.badFile"), "err", 4000);
        };
        rd.readAsText(f);
      };
      inp.click();
    },
    async openPath(p) {
      R.setPath("lab_dir", R.util.dirname(p));
      try {
        const r = await R.host.call("fs.read", { path: p, max: 16 << 20 });
        if (r.binary || /^\x1bLua|^SHZCAPS/.test(r.text || "")) {
          const head = r.b64 ? atob(r.b64.slice(0, 12)) : (r.text || "").slice(0, 8);
          this.add({ name: base(p), kind: "bin", path: p, size: r.size, capsule: head.startsWith("SHZCAPS") });
        } else {
          this.add({ name: base(p), kind: "src", text: r.text, path: p });
          if (r.truncated) R.toast(R.t("lab.tooBig"), "err", 4500);
          else if (r.encoding && !/^utf-8/.test(r.encoding)) R.toast(R.t("lab.encoding", { name: base(p), enc: r.encoding }), "info");
        }
      } catch (e) { R.toast(e.message, "err", 4500); }
    },
    importFile(f) {
      const rd = new FileReader();
      rd.onload = () => {
        const u8 = new Uint8Array(rd.result);
        const head = String.fromCharCode(...u8.slice(0, 8));
        const utf16 = u8.length >= 2 && ((u8[0] === 0xff && u8[1] === 0xfe) || (u8[0] === 0xfe && u8[1] === 0xff));
        if (utf16) return this.add({ name: f.name, kind: "src", text: new TextDecoder(u8[0] === 0xff ? "utf-16le" : "utf-16be").decode(u8.subarray(2)) });
        if (head.startsWith("\x1bLua") || head.startsWith("SHZCAPS") || u8.includes(0)) {
          let s = ""; for (let i = 0; i < u8.length; i += 0x8000) s += String.fromCharCode.apply(null, u8.subarray(i, i + 0x8000));
          this.add({ name: f.name, kind: "bin", b64: btoa(s), size: u8.length, capsule: head.startsWith("SHZCAPS") });
        } else {
          let text;
          try { text = new TextDecoder("utf-8", { fatal: true, ignoreBOM: false }).decode(u8); }
          catch { try { text = new TextDecoder("windows-1254").decode(u8); } catch { text = new TextDecoder().decode(u8); } }
          this.add({ name: f.name, kind: "src", text });
        }
      };
      rd.readAsArrayBuffer(f);
    },
    payload(d) { return d.kind === "src" ? { text: d.text } : d.path ? { path: d.path } : { b64: d.b64 }; },
    status(t, cls) { $("[data-status]", this.el).innerHTML = `<span class="${cls || ""}">${esc(t)}</span>`; },
    // Parola alanı (göster/gizle). Değer yalnızca bellekte tutulur, localStorage'a yazılmaz.
    pwField(value) {
      const el = h(`<div class="input">${icon("key")}<input type="password" placeholder="AES-256 · PBKDF2" autocomplete="off" autocapitalize="off" spellcheck="false"><button class="btn icon xs ghost" data-eye type="button" aria-label="${esc(R.t("lab.showPassword"))}" aria-pressed="false">${icon("eye")}</button></div>`);
      const inp = $("input", el); inp.value = value || "";
      $("[data-eye]", el).onclick = e => { const show = inp.type === "password"; inp.type = show ? "text" : "password"; e.currentTarget.setAttribute("aria-pressed", String(show)); };
      return { el, input: inp, get: () => inp.value };
    },
    // Şifreleme modalı: parola + seçenekler + birincil "Derle / Şifrele". Küçük ekrana sığar (.mb iç kaydırma).
    openEncrypt() {
      const pf = this.pwField(this.pw || "");
      const body = h(`<div class="stack"><div class="field" data-pwf><label>${esc(R.t("lab.password"))}</label></div><div class="field"><label>${esc(R.t("lab.opt.protect"))}</label><div data-protect></div><div class="hint" data-protecth style="margin-top:8px"></div></div><div class="stack" data-tg style="gap:10px"></div><div class="hint">${icon("info")}<div>${R.rich(R.t("lab.encrypt.hint"))}</div></div></div>`);
      $("[data-pwf]", body).append(pf.el);
      // Kod koruması: Kapalı / Gizle (kaynak dönüşümü) / Sanallaştır (en güçlü, VM).
      const ph = $("[data-protecth]", body);
      const setProtectHint = v => { ph.innerHTML = `${icon("shield")}<div>${R.rich(R.t("lab.opt.protect.hint." + v))}</div>`; };
      const seg = R.seg(
        [{ v: "off", label: R.t("lab.opt.protect.off") }, { v: "obf", label: R.t("lab.opt.protect.obf") }, { v: "vm", label: R.t("lab.opt.protect.vm") }],
        this.opts.protect,
        v => { this.opts.protect = v; R.store.set("labopts", this.opts); setProtectHint(v); }
      );
      $("[data-protect]", body).append(seg);
      setProtectHint(this.opts.protect);
      const tg = $("[data-tg]", body);
      const T = (k, l) => tg.append(R.toggle(l, "", this.opts[k], v => { this.opts[k] = v; R.store.set("labopts", this.opts); }));
      T("keepSource", R.t("lab.opt.keepSource"));
      T("compress", R.t("lab.opt.compress"));
      T("strip", R.t("lab.opt.strip"));
      T("raw", R.t("lab.opt.raw"));
      R.modal({
        title: R.t("lab.encrypt.title"), body,
        actions: [
          { label: R.t("common.cancel"), value: null },
          { label: R.t("lab.encrypt.run"), kind: "primary", icon: "lock", onClick: close => { this.pw = pf.get(); close(); this.act("compile"); return false; } },
        ],
      });
      setTimeout(() => pf.input.focus(), 60);
    },
    // Şifreli kapsülü çözmek için parola iste (restore/extract/info). Değer döner ya da null (vazgeç).
    async pwPrompt() {
      const pf = this.pwField(this.pw || "");
      const body = h(`<div class="stack"><div class="field" data-pwf><label>${esc(R.t("lab.decrypt.label"))}</label></div><div class="hint">${icon("info")}<div>${R.rich(R.t("lab.decrypt.hint"))}</div></div></div>`);
      $("[data-pwf]", body).append(pf.el);
      pf.input.addEventListener("keydown", e => { if (e.key === "Enter") { e.preventDefault(); const b = R.util.$$(".scrim footer .btn").pop(); b && b.click(); } });
      setTimeout(() => pf.input.focus(), 60);
      const ok = await R.modal({ title: R.t("lab.decrypt.title"), body, actions: [{ label: R.t("common.cancel"), value: false }, { label: R.t("common.continue"), kind: "primary", value: true }] });
      return ok ? pf.get() : null;
    },
    // Bir işlemin sonucunu Hızlı İşlemler'e ve Olay Günlüğü'ne bildir (motorun gerçek iletisi).
    report(op, d, ok, msg, silent) {
      const res = { op, ok, name: d ? d.name : "", msg: msg || "", t: Date.now() };
      this.lastOp = res;
      if (!silent) this.dockLog(`${ok ? "✓" : "✗"} ${op}${res.name ? " · " + res.name : ""}${res.msg ? " — " + res.msg : ""}`, ok ? "o" : "e");
      R.emit("labop", res);
      // Otomatik (sessiz) incelemeler günlüğü doldurmasın; başarısız olanlar yine kaydedilir.
      if (!silent || !ok) R.event({ cat: ["compile", "restore", "extract", "info"].includes(op) ? "capsule" : "lab", lvl: ok ? "ok" : "err", op, name: res.name, msg: res.msg });
      // "Parolayı oturum boyunca hatırla" kapalıysa işlemden sonra bellekteki parolayı sil.
      if (!R.store.get("rememberPw", true) && !silent) this.pw = "";
      return res;
    },
    forgetPassword() { const had = !!this.pw; this.pw = ""; return had; },
    // Debounced background syntax check (from the editor's idle callback): marks the error line
    // without toasts or log noise. Skips empty/huge buffers and stale responses.
    idleCheck() {
      const d = this.doc();
      if (!d || d.kind !== "src") return;
      const text = this.editor.value;
      if (!text.trim()) { this.editor.clearError(); return; }
      if (text.length > 200000) return;
      if (text === this._idleText) return;
      this._idleText = text;
      const lua = this.opts.lua || "5.3";
      R.host.call("lua", { op: "check", name: d.name, text, opts: { lua } }).then(r => {
        if (this.editor.value !== text || this.doc() !== d) return;  // buffer changed meanwhile
        if (r && r.ok === false) { const m = /:(\d+):/.exec(r.message || ""); if (m) this.editor.markError(+m[1]); }
        else this.editor.clearError();
      }).catch(() => {});
    },
    async act(op, silent) {
      const d = this.doc(); if (!d) return null;
      if (d.kind === "src") d.text = this.editor.value;
      // Çözme (restore/extract/info) için parola gerekebilir: bellekte yoksa açık bir parola penceresi sor.
      if (!silent && !this.pw && (op === "restore" || op === "extract" || op === "info")) {
        const v = await this.pwPrompt();
        if (v == null) return null;   // kullanıcı vazgeçti
        this.pw = v;
      }
      const opts = { ...this.opts, password: this.pw || "" };
      // "protect" bir UI kısayolu: motora açık bayraklara çevrilir (compile dışında anlamsız).
      const protect = opts.protect; delete opts.protect;
      if (op === "compile") {
        if (protect === "vm") opts.virtualize = true;
        else if (protect === "obf") { opts.obfuscate = true; opts.level = 3; }
      }
      this.status(R.t("lab.status.run", { op }));
      // Derle / incele gibi işlemlerde dinamik ada çalışma durumunu gösterir (hızlı ama görünür).
      const ISLAND = { compile: R.t("lab.island.compile"), inspect: R.t("lab.island.inspect"), restore: R.t("lab.island.restore"), extract: R.t("lab.island.extract"), info: R.t("lab.island.info"), check: R.t("lab.island.check"), run: R.t("lab.island.run") };
      const useIsland = R.util.own(ISLAND, op);
      let r;
      try {
        r = useIsland
          ? await R.islandRun(ISLAND[op], () => R.host.call("lua", { op, name: d.name, ...this.payload(d), opts }), { doneMsg: d.name })
          : await R.host.call("lua", { op, name: d.name, ...this.payload(d), opts });
      }
      catch (e) { this.status(e.message, "err"); R.toast(e.message, "err"); return this.report(op, d, false, e.message, silent); }
      this.last = r;
      const ok = r.ok !== false;
      // Motor "ok:false" döndürdüyse (ör. sözdizimi hatası) adayı da başarısız göster.
      if (useIsland && !ok) { R.island.done(false, r.message || R.t("common.error")); }
      this.status(R.t("lab.status.msg", { name: d.name, msg: r.message || (ok ? R.t("lab.ok") : R.t("common.error")) }), ok ? "ok" : "err");
      // Run is shown in its own modal (output + returns) for both success and failure, so the
      // user always sees captured output; a syntax error still marks the offending line.
      if (op === "run") {
        if (!ok && r.run && r.run.error) { const m = /:(\d+):/.exec(r.run.error); if (m && d.kind === "src") { this.setView("src"); this.editor.markError(+m[1]); } }
        this.showRun(d, r);
        if (r.run && r.run.output) r.run.output.replace(/\n$/, "").split("\n").forEach(l => this.dockLog(l));
        R.log.add(R.t("lab.log", { sign: ok ? "+" : "!", op, name: d.name, msg: (r.run && r.run.error) || r.message || "" }));
        return this.report(op, d, ok, r.message || "", silent);
      }
      if (!ok) {
        const m = /:(\d+):/.exec(r.message || "");
        if (m && d.kind === "src") { this.setView("src"); this.editor.markError(+m[1]); }
        if (!silent || op !== "inspect") R.toast(r.message || R.t("common.error"), "err", 5000);
        R.log.add(R.t("lab.log", { sign: "!", op, name: d.name, msg: r.message || "" }));
        if (op === "inspect") { d.rows = [{ k: "info", html: `<span class="c-bad">; ${esc(r.message || R.t("lab.inspect.failed"))}</span>` }]; d.inspectedText = d.text; this.showDis(); }
        return this.report(op, d, false, r.message || R.t("common.error"), silent);
      }
      R.log.add(R.t("lab.log", { sign: "+", op, name: d.name, msg: r.message || "" }));
      if (op === "check") R.toast(r.message || R.t("lab.check.clean"), "ok");
      if (op === "inspect") {
        d.inspected = true; d.inspectedText = d.text; d.header = r.header;
        const funcs = parseListing(r.disasm);
        d.rows = r.disasmErr ? [{ k: "info", html: `<span class="c-bad">; ${esc(r.disasmErr)}</span>` }] : rows(funcs, r.source);
        // Motor 16 MB'ı aşan listeyi son tam satırda keser: kullanıcı eksik olduğunu bilsin.
        if (r.disasmTruncated) d.rows.push({ k: "info", html: `<span class="c-bad">; ${esc(R.t("lab.inspect.truncNote"))}</span>` });
        d.funcs = funcs;
        if (d.kind === "bin" && r.source && !d.restoredHint) { d.restoredHint = true; }
        if (!silent) this.setView("dis"); else this.showDis();
        this.status(R.t("lab.inspect.status", { funcs: funcs.length, ins: funcs.reduce((a, f) => a + f.ins.length, 0), cap: r.header ? R.t("lab.inspect.cap") : "", trunc: r.disasmTruncated ? R.t("lab.inspect.trunc") : "" }), r.disasmTruncated ? "err" : "ok");
      }
      if (op === "info" && r.header) {
        const hd = r.header, kv = (k, v, w) => `<div class="c ${w ? "wide" : ""}"><span>${esc(k)}</span><b>${esc(v)}</b></div>`;
        R.modal({ title: R.t("lab.info.title"), body: `<div class="result ${ok ? "ok" : "err"}" style="margin:0 0 12px"><div class="head" style="margin:0">${icon("shield")}<div><b>${esc(r.message)}</b></div></div></div><div class="kv">${kv(R.t("lab.info.name"), hd.name)}${kv(R.t("lab.info.lua"), hd.lua)}${kv(R.t("lab.info.cipher"), hd.cipher)}${kv(R.t("lab.info.password"), hd.flags & 4 ? R.t("lab.info.present") : R.t("lab.info.absent"))}${kv(R.t("lab.info.hasSource"), hd.flags & 1 ? R.t("lab.info.yes") : R.t("lab.info.no"))}${kv(R.t("lab.info.source"), human(hd.source_size))}${kv(R.t("lab.info.bytecode"), human(hd.bytecode_size))}${kv(R.t("lab.info.kdf"), hd.kdf_iter ? R.t("lab.info.kdfIter", { n: hd.kdf_iter }) : "—")}${kv(R.t("lab.info.created"), hd.created ? new Date(hd.created * 1000).toLocaleString(R.locale()) : "—")}${kv(R.t("lab.info.tool"), hd.tool + " " + hd.version, true)}${kv(R.t("lab.info.sha"), hd.source_sha256 || "—", true)}</div>`, actions: [{ label: R.t("common.ok"), kind: "primary" }] });
      }
      if (Array.isArray(r.outputs) && r.outputs.length) {
        this.addOutputs(r.outputs);
        R.addHistory({ kind: "lab", ok: true, title: { compile: R.t("lab.hist.compile"), restore: R.t("lab.hist.restore"), extract: R.t("lab.hist.extract") }[op] || "Lua Lab", sub: r.outputs.map(o => o.name).join(", ") });
        if (op === "compile") R.toast(`${r.outputs[0].name} · ${r.message}`, "ok", 3500);
        if (op === "restore") { const o = r.outputs[0]; const t = await R.host.call("fs.read", { path: o.path }).catch(() => null); if (t && t.text != null) this.add({ name: o.name, kind: "src", text: t.text, path: o.path }); R.toast(R.t("lab.restored"), "ok"); }
      }
      let msg = r.message || R.t("lab.ok");
      if (op === "inspect" && d.funcs) msg += " · " + R.t("qa.inspectSum", { funcs: d.funcs.length, ins: d.funcs.reduce((a, f) => a + f.ins.length, 0) });
      if (Array.isArray(r.outputs) && r.outputs.length) msg += " → " + r.outputs.map(o => o.name).join(", ");
      return this.report(op, d, true, msg, silent);
    },
    showDis() {
      const d = this.doc(); this.disRows = (d && d.rows) || [];
      this.dis.cur = -1; this.dis.set(this.disRows.length); this.dis.el.scrollTop = 0;
    },
    disJump(r) {
      if (!r || !r.t) return;
      const i = r.fref != null ? this.disRows.findIndex(x => x.k === "func" && x.f === r.fref) : this.disRows.findIndex(x => x.k === "label" && x.f === r.f && x.pc === r.t);
      if (i >= 0) { this.dis.setCur(i); this.dis.scrollTo(i); this.dis.flash(i); }
    },
    addOutputs(outs) {
      const box = $("[data-outs]", this.el);
      if ($(".empty", box)) box.innerHTML = "";
      outs.forEach(o => {
        const it = h(`<div class="o" title="${esc(o.path || "")}"><span class="oi">${icon(R.ficon(o.name))}</span><div class="tx"><b>${esc(o.name)}</b><small>${esc(o.sub || "")} · ${human(o.size)}</small></div>${R.host.android ? `<button class="btn icon xs ghost" data-e title="${esc(R.t("files.export"))}" aria-label="${esc(R.t("files.export"))}">${icon("down")}</button>` : ""}<button class="btn icon xs ghost" data-s title="${esc(R.t("files.share"))}" aria-label="${esc(R.t("files.share"))}">${icon("share")}</button><button class="btn icon xs ghost" data-f title="${esc(R.t("files.showIn"))}" aria-label="${esc(R.t("files.showIn"))}">${icon("folder")}</button></div>`);
        $("[data-s]", it).onclick = () => R.share(o.path);
        if ($("[data-e]", it)) $("[data-e]", it).onclick = () => R.exportFile(o.path);
        $("[data-f]", it).onclick = () => R.go("files", { path: R.util.dirname(o.path) });
        box.prepend(it);
      });
    },
    key(e) {
      if ((e.ctrlKey || e.metaKey) && e.key === "Enter") { e.preventDefault(); this.openEncrypt(); return; }
      if ((e.ctrlKey || e.metaKey) && e.shiftKey && e.key.toLowerCase() === "o") { e.preventDefault(); this.gotoSymbol(); return; }
      if ((e.ctrlKey || e.metaKey) && (e.key === "`" || e.code === "Backquote")) { e.preventDefault(); this.toggleDock(); return; }
      if ((e.ctrlKey || e.metaKey) && e.shiftKey && e.key.toLowerCase() === "f") { e.preventDefault(); this.showDock("search"); return; }
      if (e.key === "F2") { e.preventDefault(); this.renameSymbol(); return; }
      if (e.key === "F12" && e.shiftKey) { e.preventDefault(); this.findReferences(); return; }
      if (e.key === "F12" && e.altKey) { e.preventDefault(); this.peekSymbol(); return; }
      if (e.key === "F7") { e.preventDefault(); this.taskList(); return; }
      if (e.key === "F8" && !e.altKey && !e.ctrlKey && !e.metaKey) { e.preventDefault(); this.bookmarkJump(e.shiftKey ? -1 : 1); return; }
    },
    show(args) {
      if (!args) return;
      if (args.text != null) this.add({ name: args.name || R.t("lab.newName"), kind: "src", text: args.text });
      if (args.path) this.openPath(args.path);
    },
  });
  R.cmd({ label: () => R.t("cmd.lab.compile"), hint: () => R.t("cmd.lab.compile.hint"), icon: "lock", run: () => { R.go("lab"); R.pages.lab.openEncrypt(); } });
  R.cmd({ label: () => R.t("cmd.lab.check"), icon: "check", run: () => { R.go("lab"); R.pages.lab.act("check"); } });
  R.cmd({ label: () => R.t("cmd.lab.new"), icon: "plus", run: () => { R.go("lab"); R.pages.lab.add({ name: R.t("lab.newName"), kind: "src", text: "" }); } });
  R.cmd({ label: () => R.t("cmd.lab.format"), icon: "type", run: () => { R.go("lab"); R.pages.lab.fmtDoc(); } });
  R.cmd({ label: () => R.t("cmd.lab.lint"), icon: "pulse", run: () => { R.go("lab"); R.pages.lab.lintDoc(); } });
  R.cmd({ label: () => R.t("cmd.lab.bench"), icon: "zap", run: () => { R.go("lab"); R.pages.lab.benchDoc(); } });
  R.cmd({ label: () => R.t("cmd.lab.diff"), icon: "git", run: () => { R.go("lab"); R.pages.lab.diffDoc(); } });
  R.cmd({ label: () => R.t("cmd.lab.minify"), icon: "zap", run: () => { R.go("lab"); R.pages.lab.minifyDoc(); } });
  R.cmd({ label: () => R.t("cmd.lab.convert"), icon: "refresh", run: () => { R.go("lab"); R.pages.lab.convertDoc(); } });
  R.cmd({ label: () => R.t("cmd.lab.metrics"), icon: "grid", run: () => { R.go("lab"); R.pages.lab.metricsDoc(); } });
  R.cmd({ label: () => R.t("cmd.lab.compat"), icon: "shield", run: () => { R.go("lab"); R.pages.lab.compatDoc(); } });
  R.cmd({ label: () => R.t("cmd.lab.strings"), icon: "type", run: () => { R.go("lab"); R.pages.lab.stringsDoc(); } });
  R.cmd({ label: () => R.t("cmd.lab.symbol"), hint: () => "Ctrl+Shift+O", icon: "list", run: () => { R.go("lab"); R.pages.lab.gotoSymbol(); } });
  R.cmd({ label: () => R.t("cmd.lab.refs"), hint: () => "Shift+F12", icon: "search", run: () => { R.go("lab"); R.pages.lab.findReferences(); } });
  R.cmd({ label: () => R.t("cmd.lab.rename"), hint: () => "F2", icon: "edit", run: () => { R.go("lab"); R.pages.lab.renameSymbol(); } });
  R.cmd({ label: () => R.t("cmd.lab.peek"), hint: () => "Alt+F12", icon: "eye", run: () => { R.go("lab"); R.pages.lab.peekSymbol(); } });
  R.cmd({ label: () => R.t("cmd.lab.errors"), icon: "alert", run: () => { R.go("lab"); R.pages.lab.showDock("errors"); } });
  R.cmd({ label: () => R.t("cmd.lab.output"), icon: "list", run: () => { R.go("lab"); R.pages.lab.showDock("output"); } });
  R.cmd({ label: () => R.t("cmd.lab.console"), hint: () => "Ctrl+`", icon: "term", run: () => { R.go("lab"); R.pages.lab.showDock("console"); } });
  R.cmd({ label: () => R.t("cmd.lab.consoleLoad"), icon: "down", run: () => { R.go("lab"); R.pages.lab.replImportScript(); } });
  R.cmd({ label: () => R.t("cmd.lab.findFiles"), hint: () => "Ctrl+Shift+F", icon: "search", run: () => { R.go("lab"); R.pages.lab.showDock("search"); } });
  R.cmd({ label: () => R.t("cmd.lab.snippet"), icon: "braces", run: () => { R.go("lab"); R.pages.lab.insertSnippet(); } });
  R.cmd({ label: () => R.t("cmd.lab.goto"), hint: () => "Ctrl+G", icon: "right", run: () => { R.go("lab"); const L = R.pages.lab; if (L.doc() && L.doc().kind === "src") { L.setView("src"); L.editor.promptGoto(); } } });
  R.cmd({ label: () => R.t("cmd.lab.comment"), hint: () => "Ctrl+/", icon: "slash", run: () => { R.go("lab"); const L = R.pages.lab; if (L.doc() && L.doc().kind === "src") { L.setView("src"); L.editor.focus(); L.editor.toggleComment(); } } });
  R.cmd({ label: () => R.t("cmd.lab.sortAsc"), icon: "list", run: () => { R.go("lab"); R.pages.lab.edTransform(ed => ed.sortLines(false), R.t("cmd.lab.sortAsc")); } });
  R.cmd({ label: () => R.t("cmd.lab.sortDesc"), icon: "list", run: () => { R.go("lab"); R.pages.lab.edTransform(ed => ed.sortLines(true), R.t("cmd.lab.sortDesc")); } });
  R.cmd({ label: () => R.t("cmd.lab.dedupe"), icon: "layers", run: () => { R.go("lab"); R.pages.lab.edTransform(ed => ed.dedupeLines(), R.t("cmd.lab.dedupe")); } });
  R.cmd({ label: () => R.t("cmd.lab.upper"), icon: "type", run: () => { R.go("lab"); R.pages.lab.edTransform(ed => ed.transformCase("upper")); } });
  R.cmd({ label: () => R.t("cmd.lab.lower"), icon: "type", run: () => { R.go("lab"); R.pages.lab.edTransform(ed => ed.transformCase("lower")); } });
  R.cmd({ label: () => R.t("cmd.lab.trim"), icon: "wand", run: () => { R.go("lab"); R.pages.lab.edTransform(ed => ed.trimTrailing(), R.t("cmd.lab.trim")); } });
  R.cmd({ label: () => R.t("cmd.lab.join"), hint: () => "Ctrl+Shift+J", icon: "slash", run: () => { R.go("lab"); R.pages.lab.edTransform(ed => ed.joinLines()); } });
  R.cmd({ label: () => R.t("cmd.lab.tasks"), hint: () => "F7", icon: "check", run: () => { R.go("lab"); R.pages.lab.taskList(); } });
  R.cmd({ label: () => R.t("cmd.lab.bmToggle"), hint: () => "Ctrl+F2", icon: "target", run: () => { R.go("lab"); R.pages.lab.toggleBookmark(); } });
  R.cmd({ label: () => R.t("cmd.lab.bmNext"), hint: () => "F8", icon: "down", run: () => { R.go("lab"); R.pages.lab.bookmarkJump(1); } });
  R.cmd({ label: () => R.t("cmd.lab.bmList"), icon: "target", run: () => { R.go("lab"); R.pages.lab.bookmarkList(); } });
  R.cmd({ label: () => R.t("cmd.lab.shortcuts"), icon: "cmd", run: () => { R.go("lab"); R.pages.lab.shortcutsHelp(); } });
  R.cmd({ label: () => R.t("cmd.lab.wsExport"), icon: "upl", run: () => { R.go("lab"); R.pages.lab.exportWorkspace(); } });
  R.cmd({ label: () => R.t("cmd.lab.wsImport"), icon: "down", run: () => { R.go("lab"); R.pages.lab.importWorkspace(); } });
})();
