"use strict";
/* ShizukaProtect — komuta merkezi sayfaları: Hızlı İşlemler, Sistem Durumu, Olay Günlüğü, Kapsül Ayarları.
   Gezinme tuşu yoktur (başlıktaki altı tuş korunur); Ana sayfa kutucukları, komut paleti ve
   "daha fazla" menüsünden açılır. Her veri motorun/köprünün gerçek yanıtından gelir. */
(() => {
  const { $, $$, esc, icon, h, joinp, own } = R.util;

  // Motorun sabit kapsül parametreleri (engine/src/capsule.cpp: kKdfIterations, randomBytes(16)/(12), gcmSeal AAD).
  const KDF_ITER = 600000;
  const num = n => Number(n).toLocaleString(R.locale());
  const clock = t => new Date(t).toLocaleTimeString(R.locale(), { hour: "2-digit", minute: "2-digit", second: "2-digit" });
  const stamp = t => {
    const d = new Date(t), today = new Date().toDateString() === d.toDateString();
    return today ? clock(t) : d.toLocaleString(R.locale(), { dateStyle: "short", timeStyle: "medium" });
  };

  // Sayfa başlığı plakası: son sözcük pirinç (ör. "Hızlı <İşlemler>").
  const plate = (titleKey, desc, side) => {
    const t = R.t(titleKey), i = t.lastIndexOf(" ");
    const ttl = i > 0 ? `${esc(t.slice(0, i))} <span>${esc(t.slice(i + 1))}</span>` : `<span>${esc(t)}</span>`;
    return `<section class="cc-head"><div class="cc-ttl"><h2>${ttl}</h2><p>${esc(desc)}</p></div><div class="cc-side">${side || ""}</div></section>`;
  };
  // Geri yolu: sayfa çubuğunda Ana sayfa düğmesi (gezinme tuşu olmayan sayfalar için).
  const backTo = (a, page = "home", label = R.t("page.home.title"), ic = "left") => {
    const b = h(`<button class="btn sm ghost cc-back" title="${esc(label)}" aria-label="${esc(label)}">${icon(ic)}<span>${esc(label)}</span></button>`);
    b.onclick = () => R.go(page); a.append(b);
  };
  const lab = () => R.mountPage("lab");

  /* ═════════ HIZLI İŞLEMLER ═════════ */
  const ACTS = [
    { op: "check", ic: "check", need: "src" },
    { op: "compile", ic: "lock", need: "src" },
    { op: "inspect", ic: "cpu", need: "any" },
    { op: "info", ic: "shield", need: "cap" },
    { op: "restore", ic: "unlock", need: "cap" },
    { op: "extract", ic: "down", need: "cap" },
  ];
  R.page("quick", {
    title: () => R.t("page.quick.title"), icon: "zap", nav: false, dock: false,
    sub: () => R.t("page.quick.sub"),
    mount(el) {
      el.innerHTML = `<div class="wrap stack deck cc">
        ${plate("page.quick.title", R.t("qa.desc"), `<div class="qa-target" data-target></div>`)}
        <div class="qa-grid" data-grid role="group" aria-label="${esc(R.t("page.quick.title"))}"></div>
        <div class="qa-feed" data-feed aria-live="polite"></div>
      </div>`;
      const grid = $("[data-grid]", el);
      ACTS.forEach((a, i) => {
        const b = h(`<button class="qa-card" data-op="${a.op}"><span class="qa-top"><span class="qa-ic">${icon(a.ic)}</span><kbd class="qa-kbd" aria-hidden="true">${i + 1}</kbd></span><b>${esc(R.t("qa." + a.op))}</b><small>${esc(R.t("qa." + a.op + ".d"))}</small><span class="qa-why" data-why></span></button>`);
        b.onclick = () => this.run(a.op);
        grid.append(b);
      });
      if (!this._wired) {
        this._wired = true;
        R.on("labop", () => { this.busy = null; this.draw(); });
        R.on("labdoc", () => { if (R.cur === "quick") this.draw(); });
      }
      lab();
      this.draw();
    },
    async run(op) {
      const L = lab(), d = L && L.doc();
      if (!d || !L.applies(op, d) || this.busy) return;
      if (op === "compile") { L.openEncrypt(); return; }   // mevcut şifreleme/parola akışı; sonuç "labop" ile gelir
      this.busy = op; this.draw();
      try { await L.act(op); } finally { this.busy = null; this.draw(); }
    },
    draw() {
      const el = this.el; if (!el) return;
      const L = R.pages.lab && R.pages.lab.el ? R.pages.lab : null, d = L && L.doc();
      const tg = $("[data-target]", el);
      if (d) {
        const kind = d.kind === "src" ? R.t("lab.kind.src") : d.capsule ? R.t("lab.kind.capsule") : R.t("lab.kind.bytecode");
        tg.innerHTML = `<span class="qa-file"><span class="qa-fx ${d.kind === "src" ? "" : "bin"}">${d.kind === "src" ? "lua" : d.capsule ? "lhc" : "bc"}</span><span class="qa-fn"><small>${esc(R.t("qa.target"))} · ${esc(kind)}</small><b>${esc(d.name)}</b></span></span>` +
          `<span class="qa-tbtns">${L.docs.length > 1 ? `<button class="btn sm" data-pick>${icon("list")}<span>${esc(R.t("qa.change"))}</span></button>` : ""}<button class="btn sm" data-lab>${icon("flask")}<span>${esc(R.t("qa.openLab"))}</span></button></span>`;
        const pk = $("[data-pick]", tg);
        if (pk) pk.onclick = e => {
          const r = pk.getBoundingClientRect();
          R.menu(L.docs.map((x, i) => ({ label: x.name, icon: x.kind === "src" ? "code" : x.capsule ? "lock" : "cpu", run: () => { L.select(i); this.draw(); } })), { x: r.left, y: r.bottom + 6 }, R.t("qa.target"));
        };
        $("[data-lab]", tg).onclick = () => R.go("lab");
      } else tg.innerHTML = "";
      const grid = $("[data-grid]", el);
      grid.hidden = !d;
      $$(".qa-card", grid).forEach(b => {
        const op = b.dataset.op, a = ACTS.find(x => x.op === op);
        const ok = !!d && L.applies(op, d);
        b.disabled = !ok || !!this.busy;
        b.classList.toggle("run", this.busy === op);
        b.classList.toggle("na", !ok);
        $("[data-why]", b).textContent = ok ? "" : R.t(a.need === "src" ? "qa.needSrc" : "qa.needCap");
      });
      const fd = $("[data-feed]", el);
      const last = L && L.lastOp;
      let tag, cls, line;
      if (!d) { tag = R.t("qa.tag.idle"); cls = ""; line = esc(R.t("qa.noDoc")); }
      else if (this.busy) { tag = R.t("qa.tag.run"); cls = "run"; line = esc(R.t("qa.running", { op: R.t("qa." + this.busy), name: d.name })); }
      else if (last) { tag = R.t(last.ok ? "qa.tag.ok" : "qa.tag.err"); cls = last.ok ? "ok" : "err"; line = `<i>[${esc(clock(last.t))}]</i> <b>${esc(R.t("qa." + last.op))}</b> · ${esc(last.name)} — ${esc(last.msg)}`; }
      else { tag = R.t("qa.tag.ready"); cls = ""; line = esc(R.t("qa.ready", { name: d.name })); }
      fd.className = "qa-feed " + cls;
      fd.innerHTML = `<span class="qa-fi">${icon(cls === "err" ? "alert" : cls === "ok" ? "check" : "term")}</span><p>${line}</p><span class="qa-tag">${esc(tag)}</span>`;
      if (!d) { const b = h(`<button class="btn sm primary">${icon("flask")}<span>${esc(R.t("qa.openLab"))}</span></button>`); b.onclick = () => R.go("lab"); fd.append(b); }
    },
    actions(a) { backTo(a); },
    show() { lab(); this.draw(); },
    key(e, typing) {
      if (typing || e.ctrlKey || e.metaKey || e.altKey || !/^[1-6]$/.test(e.key)) return;
      e.preventDefault(); this.run(ACTS[+e.key - 1].op);
    },
  });

  /* ═════════ SİSTEM DURUMU ═════════ */
  // Sağlık denetiminin derleyip incelediği küçük, yerleşik betik (diske hiçbir şey yazılmaz).
  const SNIP = "local function add(a, b) return a + b end\nlocal t = {}\nfor i = 1, 4 do t[i] = add(i, i) end\nreturn t\n";
  const ROWS = ["bridge", "engine", "check", "inspect", "access"];
  const uptime = () => { const s = Math.floor(performance.now() / 1000); return [Math.floor(s / 3600), Math.floor(s / 60) % 60, s % 60].map(n => String(n).padStart(2, "0")).join(":"); };
  R.page("status", {
    title: () => R.t("page.status.title"), icon: "pulse", nav: false, dock: false,
    sub: () => R.t("page.status.sub"),
    mount(el) {
      el.innerHTML = `<div class="wrap stack deck cc">
        ${plate("page.status.title", R.t("ss.desc"), `<div class="ss-stamp" data-stamp></div><button class="btn primary" data-run>${icon("refresh")}<span>${esc(R.t("ss.run"))}</span></button>`)}
        <section class="ss-diag"><div class="sec-h"><span class="num">01</span><h3>${esc(R.t("ss.core"))}</h3><span class="meta" data-meta></span></div><div class="spec" data-spec></div></section>
        <div class="ss-low">
          <section><div class="sec-h"><span class="num">02</span><h3>${esc(R.t("ss.matrix"))}</h3><span class="meta" data-up></span></div><div class="ss-matrix" data-mx></div></section>
          <section><div class="sec-h"><span class="num">03</span><h3>${esc(R.t("ss.env"))}</h3></div><div class="card ss-env"><div class="kv" data-env></div></div></section>
        </div>
      </div>`;
      $("[data-run]", el).onclick = () => this.run();
      if (!this._wired) {
        this._wired = true;
        R.on("info", () => this.draw());
        setInterval(() => { if (R.cur === "status" && this.el) { const u = $("[data-up]", this.el); if (u) u.textContent = R.t("ss.uptime", { t: uptime() }); } }, 1000);
      }
      this.draw();
      if (!this.last) this.run();
    },
    async run() {
      if (this.running) return;
      this.running = true; this.draw();
      const rows = {}, res = { t: Date.now(), rows };
      let I = null;
      const t0 = performance.now();
      try {
        I = await R.host.call("info");
        res.rtt = performance.now() - t0;
        R.state.info = I; R.emit("info");
        rows.bridge = { ok: true, msg: R.t("ss.msg.bridge", { ms: res.rtt.toFixed(1) }) };
        rows.engine = I.lua ? { ok: true, msg: `${I.lua.lua || "Lua"} · ${I.lua.app || I.app || ""} ${I.lua.version || ""}` } : { ok: false, msg: R.t("home.engineMissing") };
        rows.access = { ok: !!I.access, msg: I.home || "—" };
      } catch (e) { rows.bridge = { ok: false, msg: e.message }; }
      if (I && I.lua) {
        try { const r = await R.host.call("lua", { op: "check", name: "health.lua", text: SNIP, opts: {} }); rows.check = { ok: r.ok !== false, msg: r.message || "" }; }
        catch (e) { rows.check = { ok: false, msg: e.message }; }
        try {
          const r = await R.host.call("lua", { op: "inspect", name: "health.lua", text: SNIP, opts: {} });
          const n = ((r.disasm || "").match(/^(main|function) </gm) || []).length;
          rows.inspect = { ok: r.ok !== false && !r.disasmErr && n > 0, msg: r.disasmErr || (r.message || "") + (n ? " · " + R.t("ss.msg.funcs", { n }) : "") };
        } catch (e) { rows.inspect = { ok: false, msg: e.message }; }
      }
      const done = ROWS.filter(k => rows[k]);
      res.pass = done.length === ROWS.length && done.every(k => rows[k].ok);
      res.okN = done.filter(k => rows[k].ok).length;
      this.last = res; this.running = false;
      R.event({ cat: "engine", op: "health", lvl: res.pass ? "ok" : "err", msg: R.t("ss.msg.summary", { ok: res.okN, n: ROWS.length, ms: res.rtt != null ? res.rtt.toFixed(1) : "—" }) });
      this.draw();
    },
    draw() {
      const el = this.el; if (!el) return;
      const I = R.state.info || {}, L = this.last, rows = (L && L.rows) || {};
      const luaOk = !!I.lua;
      const btn = $("[data-run]", el); btn.disabled = !!this.running; btn.classList.toggle("busy", !!this.running);
      $("[data-stamp]", el).innerHTML = this.running ? `<span class="cc-pill run">${esc(R.t("ss.checking"))}</span>`
        : L ? `<span class="cc-pill ${L.pass ? "ok" : "err"}"><i class="dot ${L.pass ? "ok" : "err"}"></i>${esc(R.t(L.pass ? "ss.pass" : "ss.fail", { ok: L.okN, n: ROWS.length }))}</span><small>${esc(R.t("ss.checkedAt", { t: clock(L.t) }))}</small>`
          : `<span class="cc-pill">${esc(R.t("ss.notRun"))}</span>`;
      $("[data-meta]", el).textContent = I.app ? `${I.app} ${I.version || ""}` : "";
      const ART = R.ART || {};
      const cell = (k, v, s, art, ft, ftc, bad) => `<div class="c ${bad ? "accent" : ""}"><div class="art ${art}" aria-hidden="true">${ART[art] || ""}</div><div class="k">${esc(k)}</div><div class="v">${esc(v)}</div><div class="s">${esc(s)}</div><div class="ft ${ftc || ""}">${esc(ft)}</div></div>`;
      const luaRel = I.lua ? String(I.lua.lua || "").replace(/^Lua\s*/i, "") : "—";
      const chk = rows.check;
      $("[data-spec]", el).innerHTML =
        cell(R.t("ss.card.engine"), luaOk ? R.t("home.spec.ready") : R.t("home.spec.missing"), `${(I.lua && I.lua.app) || "shizuka"} ${(I.lua && I.lua.version) || ""}`.trim(), "pulse", rows.bridge ? R.t(rows.bridge.ok ? "ss.ft.bridgeOk" : "ss.ft.bridgeBad") : R.t("ss.notRun"), rows.bridge ? (rows.bridge.ok ? "ok" : "err") : "", !luaOk) +
        cell(R.t("ss.card.lua"), luaRel, R.t("ss.card.luaS"), "nodes", chk ? R.t(chk.ok ? "ss.ft.syntaxOk" : "ss.ft.syntaxBad") : R.t("ss.notRun"), chk ? (chk.ok ? "ok" : "err") : "") +
        cell(R.t("ss.card.cipher"), "AES-256", R.t("ss.card.cipherS"), "lock", R.t("ss.ft.kdf", { n: num(KDF_ITER) })) +
        cell(R.t("ss.card.rtt"), L && L.rtt != null ? R.t("ss.ms", { ms: L.rtt < 10 ? L.rtt.toFixed(1) : Math.round(L.rtt) }) : "—", R.t("ss.card.rttS"), "ring", L ? R.t("ss.checkedAt", { t: clock(L.t) }) : R.t("ss.notRun"));
      $("[data-up]", el).textContent = R.t("ss.uptime", { t: uptime() });
      $("[data-mx]", el).innerHTML = ROWS.map(k => {
        const r = rows[k], st = this.running ? "run" : !r ? "na" : r.ok ? "ok" : "err";
        const lab = st === "run" ? R.t("ss.st.run") : st === "na" ? R.t("ss.st.na") : st === "ok" ? R.t("ss.st.ok") : R.t("ss.st.err");
        return `<div class="ss-row ${st}"><span class="ss-ic">${icon(st === "ok" ? "check" : st === "err" ? "x" : "pulse")}</span><div class="ss-tx"><b>${esc(R.t("ss.row." + k))}</b><small>${esc(r ? r.msg : R.t("ss.row." + k + ".d"))}</small></div><span class="ss-st">${esc(lab)}</span></div>`;
      }).join("");
      const kv = (k, v, w) => `<div class="c ${w ? "wide" : ""}"><span>${esc(k)}</span><b>${esc(v)}</b></div>`;
      $("[data-env]", el).innerHTML =
        kv(R.t("settings.about.app"), `${I.app || "ShizukaProtect"} ${I.version || ""}`) +
        kv(R.t("settings.about.platform"), I.platform === "android" ? R.t("settings.android", { sdk: I.sdk || "" }) : (I.platform || "—")) +
        kv(R.t("ss.env.lua"), I.lua ? (I.lua.lua || "—") : "—") +
        kv(R.t("ss.env.boot"), R.bootMs != null ? R.t("ss.ms", { ms: R.bootMs }) : "—") +
        kv(R.t("settings.projectFolder"), I.home || "—", true);
    },
    actions(a) { backTo(a); },
    show() { this.draw(); },
  });

  /* ═════════ OLAY GÜNLÜĞÜ ═════════ */
  const CATS = ["all", "lab", "capsule", "inspect", "engine", "err"];
  const CICON = { lab: "flask", capsule: "lock", inspect: "cpu", engine: "pulse" };
  const evTitle = e => { const k = "ev.op." + e.op; const s = R.t(k); return s === k ? e.op : s; };
  R.page("events", {
    title: () => R.t("page.events.title"), icon: "bell", nav: false, dock: false,
    sub: () => R.t("page.events.sub"),
    mount(el) {
      this.flt = this.flt || "all";
      el.innerHTML = `<div class="wrap stack deck cc">
        ${plate("page.events.title", R.t("ev.desc"), `<button class="btn sm" data-read>${icon("check")}<span>${esc(R.t("ev.markRead"))}</span></button><button class="btn sm primary" data-exp>${icon("down")}<span>${esc(R.t("ev.export"))}</span></button><button class="btn icon sm ghost" data-clr title="${esc(R.t("ev.clear"))}" aria-label="${esc(R.t("ev.clear"))}">${icon("x")}</button>`)}
        <div class="ev-bar"><div class="ev-flt" data-flt role="group" aria-label="${esc(R.t("ev.filter"))}"></div><span class="ev-sum" data-sum></span></div>
        <div class="ev-list" data-list></div>
      </div>`;
      $("[data-read]", el).onclick = () => { R.store.set("events.read", Date.now()); this.draw(); };
      $("[data-exp]", el).onclick = () => this.export();
      $("[data-clr]", el).onclick = async () => { if (!R.events.list.length) return; if (await R.confirm(R.t("ev.clear"), R.t("ev.clearConfirm", { n: R.events.list.length }), R.t("home.clear"), "danger")) R.events.clear(); };
      $("[data-flt]", el).onclick = e => { const b = e.target.closest("button[data-c]"); if (!b) return; this.flt = b.dataset.c; this.draw(); };
      if (!this._wired) { this._wired = true; R.on("events", () => { if (R.cur === "events") this.draw(); }); }
      this.draw();
    },
    draw() {
      const el = this.el; if (!el) return;
      const all = R.events.list, read = R.store.get("events.read", 0);
      const cnt = c => c === "all" ? all.length : c === "err" ? all.filter(e => e.lvl === "err").length : all.filter(e => e.cat === c).length;
      $("[data-flt]", el).innerHTML = CATS.map(c => `<button data-c="${c}" class="${c === this.flt ? "on" : ""} ${c === "err" ? "e" : ""}" aria-pressed="${c === this.flt}">${esc(R.t("ev.cat." + c))}<i>${cnt(c)}</i></button>`).join("");
      const unread = all.filter(e => e.t > read).length, errs = cnt("err");
      $("[data-sum]", el).textContent = R.t("ev.sum", { u: unread, e: errs });
      $("[data-read]", el).disabled = !unread;
      $("[data-exp]", el).disabled = !all.length;
      $("[data-clr]", el).disabled = !all.length;
      const rows = all.filter(e => this.flt === "all" || (this.flt === "err" ? e.lvl === "err" : e.cat === this.flt));
      const list = $("[data-list]", el);
      list.innerHTML = rows.map(e => `<article class="ev-it ${e.lvl} ${e.t > read ? "new" : ""}"><span class="ev-ic">${icon(e.lvl === "err" ? "alert" : CICON[e.cat] || "info")}</span><div class="ev-tx"><div class="ev-top"><b>${esc(evTitle(e))}</b><span class="ev-cat">${esc(R.t("ev.cat." + (own(CICON, e.cat) ? e.cat : "engine")))}</span><time>${esc(stamp(e.t))}</time></div><p>${e.name ? `<span class="mono">${esc(e.name)}</span> — ` : ""}${esc(e.msg)}</p></div><span class="ev-tag">${esc(R.t("ev.lvl." + e.lvl))}</span></article>`).join("")
        || `<div class="empty">${icon("bell")}<b>${esc(R.t(all.length ? "ev.empty.flt" : "ev.empty.title"))}</b><div>${esc(R.t(all.length ? "ev.empty.fltBody" : "ev.empty.body"))}</div>${all.length ? "" : `<button class="btn sm primary" data-go>${icon("zap")}<span>${esc(R.t("page.quick.title"))}</span></button>`}</div>`;
      const g = $("[data-go]", list); if (g) g.onclick = () => R.go("quick");
    },
    async export() {
      const all = R.events.list; if (!all.length) return R.toast(R.t("ev.nothing"), "info");
      const text = `ShizukaProtect — ${R.t("page.events.title")}\n${new Date().toISOString()}\n\n` + all.map(e =>
        `${new Date(e.t).toISOString()}  ${e.lvl.toUpperCase().padEnd(4)}  ${e.cat.padEnd(8)}  ${evTitle(e)}${e.name ? "  [" + e.name + "]" : ""}  ${e.msg}`).join("\n") + "\n";
      const ts = new Date().toISOString().replace(/[-:]/g, "").replace("T", "-").slice(0, 15);
      const path = joinp(R.home(), "logs", `shizuka-events-${ts}.txt`);
      try {
        await R.host.call("fs.write", { path, text });
        if (R.host.android) await R.exportFile(path); else { R.share(path); R.toast(R.t("ev.exported", { path }), "ok", 4000); }
      } catch (e) { R.toast(e.message, "err"); }
    },
    actions(a) { backTo(a); },
    show() { this.draw(); },
  });

  /* ═════════ KAPSÜL AYARLARI ═════════ */
  const LABDEF = { keepSource: true, compress: true, strip: true, raw: false, protect: "off" };
  const KEYS = ["protect", "keepSource", "compress", "strip", "raw", "rememberPw"];
  const readSaved = () => { const o = Object.assign({}, LABDEF, R.store.get("labopts", {})); return { protect: ["off", "obf", "vm"].includes(o.protect) ? o.protect : "off", keepSource: !!o.keepSource, compress: !!o.compress, strip: !!o.strip, raw: !!o.raw, rememberPw: !!R.store.get("rememberPw", true) }; };
  R.page("capset", {
    title: () => R.t("page.capset.title"), icon: "sliders", nav: false, dock: false,
    sub: () => R.t("page.capset.sub"),
    mount(el) {
      this.draft = readSaved(); this.savedAt = 0;
      el.innerHTML = `<div class="wrap stack deck cc cs">
        ${plate("page.capset.title", R.t("cs.desc"), `<span class="cc-pill" data-pill></span><button class="btn sm ghost" data-undo>${icon("undo")}<span>${esc(R.t("cs.discard"))}</span></button><button class="btn primary" data-save>${icon("save")}<span>${esc(R.t("cs.save"))}</span></button>`)}
        <div class="cs-grid">
          <section class="card pad"><h3><span class="ico">${icon("lock")}</span>${esc(R.t("cs.compile"))}</h3>
            <div class="field"><label>${esc(R.t("lab.opt.protect"))}</label><div data-protect></div><div class="hint" data-ph style="margin-top:var(--sp-sm)"></div></div>
            <div class="cs-tg" data-tg></div>
            <p class="cs-note">${esc(R.t("cs.compile.note"))}</p>
          </section>
          <section class="card pad"><h3><span class="ico">${icon("key")}</span>${esc(R.t("cs.pw"))}</h3>
            <div data-rem></div>
            <div class="cs-pwst" data-pwst></div>
            <p class="cs-note">${esc(R.t("cs.pw.note"))}</p>
          </section>
          <section class="card pad cs-wide"><h3><span class="ico">${icon("shield")}</span>${esc(R.t("cs.fixed"))}</h3>
            <div class="kv" data-fixed></div>
            <div class="hint" style="margin-top:var(--sp-lg)">${icon("info")}<div>${R.rich(R.t("cs.fixed.hint"))}</div></div>
          </section>
        </div>
      </div>`;
      const ph = $("[data-ph]", el);
      const setPh = v => { ph.innerHTML = `${icon("shield")}<div>${R.rich(R.t("lab.opt.protect.hint." + v))}</div>`; };
      this.seg = R.seg([{ v: "off", label: R.t("lab.opt.protect.off") }, { v: "obf", label: R.t("lab.opt.protect.obf") }, { v: "vm", label: R.t("lab.opt.protect.vm") }], this.draft.protect, v => { this.draft.protect = v; setPh(v); this.draw(); });
      this.seg.classList.add("full");
      $("[data-protect]", el).append(this.seg); setPh(this.draft.protect);
      this.tg = {};
      const tg = $("[data-tg]", el);
      [["keepSource", "lab.opt.keepSource"], ["compress", "lab.opt.compress"], ["strip", "lab.opt.strip"], ["raw", "lab.opt.raw"]].forEach(([k, l]) => {
        const t = R.toggle(R.t(l), R.t("cs." + k + ".d"), this.draft[k], v => { this.draft[k] = v; this.draw(); });
        this.tg[k] = t; tg.append(t);
      });
      this.tg.rememberPw = R.toggle(R.t("cs.remember"), R.t("cs.remember.d"), this.draft.rememberPw, v => { this.draft.rememberPw = v; this.draw(); });
      $("[data-rem]", el).append(this.tg.rememberPw);
      $("[data-save]", el).onclick = () => this.save();
      $("[data-undo]", el).onclick = () => { this.load(); };
      const I = R.state.info || {};
      const kv = (k, v, w) => `<div class="c ${w ? "wide" : ""}"><span>${esc(k)}</span><b>${esc(v)}</b></div>`;
      $("[data-fixed]", el).innerHTML =
        kv(R.t("cs.f.cipher"), "AES-256-GCM") + kv(R.t("cs.f.kdf"), "PBKDF2-HMAC-SHA256") +
        kv(R.t("cs.f.iter"), R.t("cs.f.iterV", { n: num(KDF_ITER) })) + kv(R.t("cs.f.salt"), R.t("cs.f.saltV")) +
        kv(R.t("cs.f.header"), R.t("cs.f.headerV")) + kv(R.t("cs.f.zip"), R.t("cs.f.zipV")) +
        kv(R.t("cs.f.format"), ".lhc · SHZCAPS v1") + kv(R.t("cs.f.lua"), I.lua ? (I.lua.lua || "—") : "—") +
        kv(R.t("cs.f.nopw"), R.t("cs.f.nopwV"), true);
      this.draw();
    },
    // Kaydedilmiş durumu yeniden oku (Lua Lab'in şifreleme penceresi aynı ayarları değiştirebilir).
    load() {
      this.draft = readSaved();
      if (!this.el) return;
      this.seg.set(this.draft.protect);
      $("[data-ph]", this.el).innerHTML = `${icon("shield")}<div>${R.rich(R.t("lab.opt.protect.hint." + this.draft.protect))}</div>`;
      Object.keys(this.tg).forEach(k => { this.tg[k].input.checked = this.draft[k]; });
      this.draw();
    },
    dirty() { const s = readSaved(); return KEYS.some(k => s[k] !== this.draft[k]); },
    save() {
      const d = this.draft;
      const lo = Object.assign({}, LABDEF, R.store.get("labopts", {}), { protect: d.protect, keepSource: d.keepSource, compress: d.compress, strip: d.strip, raw: d.raw });
      R.store.set("labopts", lo);
      R.store.set("rememberPw", d.rememberPw);
      const L = R.pages.lab;
      if (L && L.opts) Object.assign(L.opts, lo);
      if (!d.rememberPw && L && L.el) L.forgetPassword();
      // Kalıcı depodan geri okuyarak doğrula: kaydedilen gerçekten saklanan olsun.
      const ok = !this.dirty();
      this.savedAt = ok ? Date.now() : 0;
      R.toast(ok ? R.t("cs.saved") : R.t("cs.saveFail"), ok ? "ok" : "err");
      this.draw();
    },
    draw() {
      const el = this.el; if (!el) return;
      const dirty = this.dirty();
      const pill = $("[data-pill]", el);
      pill.className = "cc-pill " + (dirty ? "warn" : "ok");
      pill.innerHTML = `<i class="dot ${dirty ? "warn" : "ok"}"></i>${esc(dirty ? R.t("cs.unsaved") : this.savedAt ? R.t("cs.savedAt", { t: clock(this.savedAt) }) : R.t("cs.synced"))}`;
      $("[data-save]", el).disabled = !dirty;
      $("[data-undo]", el).hidden = !dirty;
      const L = R.pages.lab, has = !!(L && L.el && L.pw);
      const st = $("[data-pwst]", el);
      st.innerHTML = `<span class="cs-pwl"><i class="dot ${has ? "warn" : "ok"}"></i><span>${esc(R.t(has ? "cs.pw.held" : "cs.pw.none"))}</span></span><button class="btn sm danger" data-forget ${has ? "" : "disabled"}>${icon("x")}<span>${esc(R.t("cs.pw.forget"))}</span></button>`;
      $("[data-forget]", st).onclick = () => { if (L && L.forgetPassword()) { R.toast(R.t("cs.pw.forgotten"), "ok"); R.event({ cat: "capsule", op: "forgetpw", msg: R.t("cs.pw.forgotten") }); } this.draw(); };
    },
    actions(a) { backTo(a); },
    show() { if (this.draft && !this.dirty()) this.load(); else this.draw(); },
  });

  /* paletten erişim */
  const C = (key, ic, run) => R.cmd({ label: () => R.t(key), hint: () => R.t(key + ".hint"), icon: ic, run });
  C("cmd.quick", "zap", () => R.go("quick"));
  C("cmd.status", "pulse", () => R.go("status"));
  C("cmd.events", "bell", () => R.go("events"));
  C("cmd.capset", "sliders", () => R.go("capset"));
  C("cmd.health", "refresh", () => { R.go("status"); R.pages.status.run(); });
})();
