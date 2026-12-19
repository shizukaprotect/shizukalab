"use strict";
/* ShizukaProtect — Ana sayfa, Dosyalar, Konsol, Ayarlar */
(() => {
  const { $, $$, esc, human, icon, h, base, dirname, joinp, ago, debounce } = R.util;
  // Geçmiş kayıtlarının türleri: Lua Lab ve İnceleme iş akışları.
  const kindLabel = k => (k === "lab" || k === "ida") ? R.t("kind." + k) : k;
  const KICON = { lab: "flask", ida: "cpu" };

  const refreshInfo = async () => { try { R.state.info = await R.host.call("info"); R.emit("info"); } catch (e) { } };
  R.refreshInfo = refreshInfo;
  const GITHUB = "https://github.com/shizukaprotect";
  // GitHub profilini tarayıcıda aç: Android köprüsü reveal/open, masaüstünde düz bağlantı.
  R.openExternal = url => {
    if (R.host.android) { R.host.call("reveal", { url }).catch(() => R.host.call("share", { url }).catch(() => { })); return; }
    try { window.open(url, "_blank", "noopener,noreferrer"); } catch (e) { location.href = url; }
  };

  /* ═════════ ANA SAYFA — 3B komuta masası ═════════ */
  // Pirinç/buz 3B enstrümanlar: index.html'deki gBrass/gIce/gGlass degradelerini kullanan satır içi SVG.
  const ART = {
    // motor: eğik cam tablet + üstünde pirinç nabız çizgisi (iz + gezen parıltı)
    pulse: `<svg viewBox="0 0 140 84"><polygon points="34,40 112,40 126,60 48,60" fill="url(#gGlass)" stroke="rgba(220,223,225,.55)" stroke-width="1"/><polygon points="48,60 126,60 126,66 48,66" fill="rgba(175,182,186,.28)"/><polygon points="34,40 48,60 48,66 34,46" fill="rgba(175,182,186,.16)"/><polyline points="2,46 44,46 54,46 62,18 72,66 82,6 92,56 100,46 138,46" fill="none" stroke="#343638" stroke-width="5" stroke-linejoin="round" stroke-linecap="round" opacity=".55" transform="translate(1.5 2.5)"/><polyline points="2,46 44,46 54,46 62,18 72,66 82,6 92,56 100,46 138,46" fill="none" stroke="url(#gBrass)" stroke-width="4" stroke-linejoin="round" stroke-linecap="round"/><polyline class="beat" pathLength="100" points="2,46 44,46 54,46 62,18 72,66 82,6 92,56 100,46 138,46" fill="none" stroke="#e1e1e2" stroke-width="3" stroke-linejoin="round" stroke-linecap="round"/></svg>`,
    // yorumlayıcı: cam pano üstünde kalın düğüm blokları
    nodes: `<svg viewBox="0 0 84 84"><polygon points="14,22 70,14 74,66 18,74" fill="url(#gGlass)" stroke="rgba(220,223,225,.4)"/><path d="M42 22v10H24v12M42 32h18v12M24 54v6h18v6M60 54v6H42" fill="none" stroke="url(#gIce)" stroke-width="2.2"/><g><rect x="37" y="11" width="14" height="13" rx="3" fill="#343638"/><rect x="35" y="9" width="14" height="13" rx="3" fill="url(#gBrass)"/><rect x="21" y="45" width="14" height="12" rx="3" fill="#40464a"/><rect x="19" y="43" width="14" height="12" rx="3" fill="url(#gIce)"/><rect x="57" y="45" width="14" height="12" rx="3" fill="#343638"/><rect x="55" y="43" width="14" height="12" rx="3" fill="url(#gBrass)"/><rect x="38" y="64" width="14" height="12" rx="3" fill="#40464a"/><rect x="36" y="62" width="14" height="12" rx="3" fill="url(#gIce)"/></g><path d="M36 10.5h12M20 44.5h12M56 44.5h12M37 63.5h12" stroke="rgba(255,255,255,.7)" stroke-width="1.2" stroke-linecap="round"/></svg>`,
    // işlemler: gerçek CSS 3B — iç içe dönen halkalar
    ring: `<div class="r3"><i class="ri ice"></i><i class="ri arc"></i><i class="ri vert"></i><i class="ri core"></i></div>`,
    // kapsül: kalın pirinç kilit + arkadan öne geçen yörünge halkası
    lock: `<div class="lk3"><i class="orb back"></i><svg viewBox="0 0 64 64"><path d="M23 30v-9a10 10 0 0 1 20 0v9" fill="none" stroke="#343638" stroke-width="6" stroke-linecap="round" transform="translate(1.5 1.5)"/><path d="M21.5 29v-9a10.5 10.5 0 0 1 21 0v9" fill="none" stroke="url(#gBrass)" stroke-width="5.2" stroke-linecap="round"/><path d="M25 16a8 8 0 0 1 9-4" fill="none" stroke="rgba(255,255,255,.7)" stroke-width="1.4" stroke-linecap="round"/><rect x="16" y="30" width="36" height="27" rx="5" fill="#343638"/><rect x="13.5" y="28" width="36" height="27" rx="5" fill="url(#gBrass)"/><rect x="16" y="30" width="31" height="4" rx="2" fill="rgba(255,255,255,.45)"/><circle cx="31.5" cy="40" r="4" fill="#242526"/><path d="M31.5 42v7" stroke="#242526" stroke-width="3.2" stroke-linecap="round"/></svg><i class="orb front"></i></div>`,
    // istasyon: Lua Lab — kalın cam pencere içinde parlayan </>
    code: `<svg viewBox="0 0 72 64"><rect x="11" y="10" width="54" height="44" rx="7" fill="rgba(42,44,48,.6)"/><rect x="7" y="7" width="54" height="44" rx="7" fill="url(#gGlass)" stroke="url(#gIce)" stroke-width="2.2"/><path d="M7 17h54" stroke="url(#gIce)" stroke-width="1.4"/><circle cx="13" cy="12" r="1.8" fill="#ff6b7f"/><circle cx="19" cy="12" r="1.8" fill="#9c9fa2"/><circle cx="25" cy="12" r="1.8" fill="#5fe08a"/><path d="M26 26l-7 7.5 7 7.5M42 26l7 7.5-7 7.5M37.5 24l-7 19" fill="none" stroke="#ebeced" stroke-width="3.2" stroke-linecap="round" stroke-linejoin="round"/><path d="M10 9.5h40" stroke="rgba(255,255,255,.55)" stroke-width="1"/></svg>`,
    padlock: `<svg viewBox="0 0 64 64"><path d="M22.5 30v-10a11 11 0 0 1 22 0v10" fill="none" stroke="#343638" stroke-width="6.4" stroke-linecap="round" transform="translate(1.6 1.6)"/><path d="M21 29v-10a11 11 0 0 1 22 0v10" fill="none" stroke="url(#gBrass)" stroke-width="5.6" stroke-linecap="round"/><path d="M24.5 14a9 9 0 0 1 10-4.4" fill="none" stroke="rgba(255,255,255,.7)" stroke-width="1.5" stroke-linecap="round"/><rect x="15" y="30" width="38" height="30" rx="6" fill="#343638"/><rect x="12" y="28" width="38" height="30" rx="6" fill="url(#gBrass)"/><rect x="15" y="30.5" width="32" height="4.5" rx="2.2" fill="rgba(255,255,255,.45)"/><circle cx="31" cy="41" r="4.4" fill="#242526"/><path d="M31 43v8" stroke="#242526" stroke-width="3.4" stroke-linecap="round"/></svg>`,
    gears: `<svg viewBox="0 0 72 64"><g class="gear"><circle cx="27" cy="38" r="14" fill="none" stroke="#40464a" stroke-width="7.5" stroke-dasharray="4.6 3.2" transform="translate(1.5 2)"/><circle cx="27" cy="38" r="14" fill="none" stroke="url(#gIce)" stroke-width="7.5" stroke-dasharray="4.6 3.2"/><circle cx="27" cy="38" r="11" fill="url(#gIce)"/><circle cx="27" cy="38" r="4.4" fill="#151618"/><path d="M19 32a10 10 0 0 1 9-5" fill="none" stroke="rgba(255,255,255,.7)" stroke-width="1.4"/></g><g class="gear g2"><circle cx="50" cy="18" r="9.5" fill="none" stroke="#343638" stroke-width="6.4" stroke-dasharray="3.5 2.7" transform="translate(1.2 1.6)"/><circle cx="50" cy="18" r="9.5" fill="none" stroke="url(#gBrass)" stroke-width="6.4" stroke-dasharray="3.5 2.7"/><circle cx="50" cy="18" r="7.4" fill="url(#gBrass)"/><circle cx="50" cy="18" r="2.8" fill="#18191a"/></g><g class="gear g3"><circle cx="54" cy="46" r="7" fill="none" stroke="url(#gBrass)" stroke-width="4.8" stroke-dasharray="2.7 2.2"/><circle cx="54" cy="46" r="5.4" fill="url(#gBrass)"/><circle cx="54" cy="46" r="2" fill="#18191a"/></g></svg>`,
    shield: `<svg viewBox="0 0 64 64"><path d="M33.5 6.5l21 7.5v15c0 14.5-9 24.5-21 30.5C21.5 53.5 12.5 43.5 12.5 29V14z" fill="#343638"/><path d="M32 5l21 7.5v15c0 14.5-9 24.5-21 30.5C20 52 11 42 11 27.5v-15z" fill="url(#gBrass)"/><path d="M32 11.5l15.5 5.6v10.6c0 10.6-6.4 18.4-15.5 23.2-9.1-4.8-15.5-12.6-15.5-23.2V17.1z" fill="#212325"/><path d="M14 13.5 32 7" stroke="rgba(255,255,255,.65)" stroke-width="1.4" stroke-linecap="round"/><path d="M27 31v-3.5a5 5 0 0 1 10 0V31" stroke="url(#gBrass)" stroke-width="2.6" fill="none"/><rect x="24.5" y="30" width="15" height="12" rx="2.2" fill="url(#gBrass)"/><circle cx="32" cy="35.5" r="1.8" fill="#18191a"/></svg>`,
  };
  R.ART = ART;   // Sistem Durumu aynı 3B enstrümanları kullanır
  // Komuta merkezi sayfaları (gezinme tuşu yok): Ana sayfa kutucukları ve kompakt görünüm bağlantıları.
  const CENTER = [["quick", "zap"], ["status", "pulse"], ["events", "bell"], ["capset", "sliders"]];
  const compact = () => !!R.store.get("homeCompact", false);
  R.page("home", {
    title: () => R.t("page.home.title"), navLabel: () => R.t("page.home.nav"), dockLabel: () => R.t("page.home.dock"), icon: "home",
    sub: "",
    mount(el) {
      el.innerHTML = `<div class="wrap stack deck" data-deck>
        <section class="hero">
          <div class="plate">
            <div class="wordmark">Shizuka<span>protect</span></div>
            <p class="hero-tag">${esc(R.t("home.tagline"))}</p>
          </div>
          <div class="chips" data-sys></div>
        </section>
        <div class="desk">
          <section class="diag">
            <div class="sec-h"><span class="num">01</span><h3>${esc(R.t("home.sec.diag"))}</h3><span class="meta">${esc(R.t("home.sysMeta"))}</span></div>
            <div class="spec" data-spec></div>
          </section>
          <aside class="mside">
            <div class="sec-h"><h3>${esc(R.t("home.matrix"))}</h3></div>
            <div class="matrix" data-matrix></div>
            <div class="legs" aria-hidden="true"><i></i><i></i></div>
            <div class="term" data-term aria-live="polite"></div>
          </aside>
          <section class="pipew">
            <div class="sec-h"><span class="num">02</span><h3>${esc(R.t("home.sec.pipeline"))}</h3></div>
            <div class="tray"><div class="pipe" data-pipe></div></div>
          </section>
        </div>
        <div class="basebar" data-base></div>
        <div class="home-low">
          <section>
            <div class="sec-h"><span class="num">03</span><h3>${esc(R.t("home.sec.tools"))}</h3></div>
            <div class="tiles" data-tiles></div>
          </section>
          <section>
            <div class="sec-h"><span class="num">04</span><h3>${esc(R.t("home.sec.recent"))}</h3><span class="meta"><button class="btn xs ghost" data-clear>${esc(R.t("home.clear"))}</button></span></div>
            <div class="feed" data-feed></div>
          </section>
        </div>
      </div>
      <div class="wrap stack cmp" data-cmp>
        <section class="cmp-hero">
          <div class="cmp-id"><div class="wordmark">Shizuka<span>protect</span></div><p>${esc(R.t("home.tagline"))}</p></div>
          <div class="cmp-cta"><div class="chips" data-csys></div><button class="btn primary" data-clab>${icon("flask")}<span>${esc(R.t("cmp.openLab"))}</span></button></div>
        </section>
        <section><div class="sec-h"><span class="num">01</span><h3>${esc(R.t("home.sec.diag"))}</h3><span class="meta" data-cmeta></span></div><div class="cmp-diag" data-cdiag></div></section>
        <section><div class="sec-h"><span class="num">02</span><h3>${esc(R.t("home.sec.pipeline"))}</h3><span class="meta">${esc(R.t("cmp.pipeHint"))}</span></div><div class="cmp-pipe" data-cpipe></div></section>
        <div class="cmp-low">
          <section><div class="sec-h"><span class="num">03</span><h3>${esc(R.t("home.matrix"))}</h3></div><div class="cmp-mx" data-cmx></div></section>
          <section><div class="sec-h"><span class="num">04</span><h3>${esc(R.t("cmp.stream"))}</h3><span class="meta"><button class="btn xs ghost" data-cev>${esc(R.t("page.events.title"))}</button></span></div><div class="cmp-term" data-cterm aria-live="polite"></div></section>
        </div>
        <section><div class="sec-h"><span class="num">05</span><h3>${esc(R.t("cmp.center"))}</h3></div><div class="cmp-links" data-clinks></div></section>
      </div>`;
      $("[data-clab]", el).onclick = () => R.go("lab");
      $("[data-cev]", el).onclick = () => R.go("events");
      const cl = $("[data-clinks]", el);
      CENTER.forEach(([pg, ic]) => { const b = h(`<button class="cmp-link">${icon(ic)}<span>${esc(R.t("page." + pg + ".title"))}</span>${icon("arrow")}</button>`); b.onclick = () => R.go(pg); cl.append(b); });
      const tiles = [
        [R.t("home.tile.lab"), "lab", () => R.go("lab")],
        [R.t("home.tile.ida"), "ida", () => R.go("ida")],
        [R.t("home.tile.compile"), "capsule", () => { R.go("lab"); R.pages.lab.openEncrypt(); }],
        [R.t("home.tile.files"), "lua", () => R.go("files")],
      ];
      const tl = $("[data-tiles]", el);
      tiles.forEach(([t, fig, fn]) => {
        const b = h(`<button class="tile"><span class="fw">${R.figure(fig)}</span><b>${esc(t)}</b><svg class="i arrow"><use href="#i-arrow"/></svg></button>`);
        b.onclick = fn; tl.append(b);
      });
      CENTER.forEach(([pg, ic]) => {
        const b = h(`<button class="tile cc-tile" data-go="${pg}"><span class="fw">${icon(ic)}</span><b>${esc(R.t("page." + pg + ".title"))}</b><svg class="i arrow"><use href="#i-arrow"/></svg></button>`);
        b.onclick = () => R.go(pg); tl.append(b);
      });
      this.setMode(compact(), true);
      $("[data-clear]", el).onclick = () => { R.state.history = []; R.store.set("history", []); R.emit("history"); };
      const draw = () => this.draw();
      R.on("info", draw); R.on("history", draw); R.on("events", () => { if (R.cur === "home") this.drawCompact(); });
      // Paralaks: masa fareye (masaüstü) ya da cihaz eğimine (telefon) göre hafifçe 3B döner.
      // Tek sefer bağlanır; sade hareket / azaltılmış hareket açıkken düz kalır.
      if (!R._tilt) {
        R._tilt = true;
        const still = () => document.documentElement.classList.contains("calm") || matchMedia("(prefers-reduced-motion: reduce)").matches;
        let raf = 0, rx = 0, ry = 0;
        const apply = () => { raf = 0; const d = $("section.page.on .desk"); if (d) { d.style.setProperty("--tx", rx.toFixed(2) + "deg"); d.style.setProperty("--ty", ry.toFixed(2) + "deg"); } };
        const set = (x, y) => { if (still()) x = y = 0; rx = y; ry = x; if (!raf) raf = requestAnimationFrame(apply); };
        const clamp = v => Math.max(-1, Math.min(1, v));
        addEventListener("pointermove", e => { if (e.pointerType === "mouse") set((e.clientX / innerWidth - .5) * 5, -(e.clientY / innerHeight - .5) * 3.5); }, { passive: true });
        addEventListener("deviceorientation", e => { if (e.beta == null || e.gamma == null) return; set(clamp(e.beta / 25) * 3, clamp(e.gamma / 25) * -2.5); }, { passive: true });
      }
      this.draw();
    },
    draw() {
      const el = this.el; if (!el) return;   // dil değişiminde sayfa atıldıysa (eski "info" dinleyicisi) sessizce geç
      const I = R.state.info || {};
      const luaOk = !!I.lua;
      const luaV = I.lua ? (I.lua.luaShort || I.lua.lua || "5.3") : "—";
      $("[data-sys]", el).innerHTML =
        `<span class="${luaOk ? "ok" : "err"}"><i class="dot ${luaOk ? "ok" : "err"}"></i>${esc(luaOk ? R.t("home.engineReady") : R.t("home.engineMissing"))}</span>` +
        `<span><i class="dot ok"></i>AES-256-GCM</span><span><i class="dot ok"></i>${esc(R.t("home.capsuleLhc"))}</span>` +
        `<span class="blue">Lua ${esc(luaV)} · .lhc</span>`;
      const H = R.state.history;
      const okc = H.filter(x => x.ok).length;
      const cell = (k, v, s, art, ft, ftc, accent) => `<div class="c ${accent ? "accent" : ""}"><div class="art ${art}" aria-hidden="true">${ART[art]}</div><div class="k">${esc(k)}</div><div class="v">${esc(v)}</div><div class="s">${esc(s)}</div><div class="ft ${ftc || ""}">${esc(ft)}</div></div>`;
      $("[data-spec]", el).innerHTML =
        cell(R.t("home.spec.engine"), luaOk ? R.t("home.spec.ready") : R.t("home.spec.missing"), luaOk ? "shizuka" : "—", "pulse", R.t(luaOk ? "home.diag.engine" : "home.diag.engineBad"), luaOk ? "ok" : "err", !luaOk) +
        cell(R.t("home.diag.lua"), luaV, R.t("home.spec.version"), "nodes", R.t("home.diag.luaS")) +
        cell(R.t("home.spec.ops"), String(H.length), R.t("home.spec.opsOk", { n: okc }), "ring", R.t("home.diag.ops")) +
        cell(R.t("home.spec.capsule"), "AES-256", R.t("home.diag.cap"), "lock", R.t("home.diag.capS"));
      const row = (k, v, c) => `<div class="r"><span>${esc(k)}:</span><b class="${c || ""}">${esc(v)}</b></div>`;
      $("[data-matrix]", el).innerHTML =
        row(R.t("home.matrix.alg"), "AES-256-GCM") + row(R.t("home.matrix.kdf"), "PBKDF2") +
        row(R.t("home.matrix.status"), R.t(luaOk ? "home.matrix.ok" : "home.matrix.bad"), luaOk ? "ok" : "err");
      // Terminal: yalnızca gerçek durum (motor/şifre/kapsül); doğrulanamayan iddia yok.
      const tl = (tag, txt, w) => `<div class="${w ? "w" : ""}"><i>[${tag}]</i> ${esc(txt)}</div>`;
      $("[data-term]", el).innerHTML =
        tl("SYSTEM", luaOk ? `Lua ${luaV} engine active` : "Lua engine not found", !luaOk) +
        tl("CIPHER", "AES-256-GCM enabled") +
        tl("KDF", "PBKDF2 key derivation") +
        tl("STATUS", `${H.length} ops · ${okc} ok`) + `<div><i>&gt;</i><span class="cur"></span></div>`;
      // İş akışı: Yaz → Derle → İncele/Decompile → Koru(.lhc). Yönlendiricidir.
      const steps = [
        [R.t("home.step.write"), R.t("home.step.write.sub"), "braces", "code", R.t("home.cap.write"), () => R.go("lab")],
        [R.t("home.step.compile"), R.t("home.step.compile.sub"), "lock", "padlock", R.t("home.cap.compile"), () => { R.go("lab"); R.pages.lab.openEncrypt(); }],
        [R.t("home.step.inspect"), R.t("home.step.inspect.sub"), "cpu", "gears", R.t("home.cap.inspect"), () => R.go("ida")],
        [R.t("home.step.protect"), R.t("home.step.protect.sub"), "shield", "shield", R.t("home.cap.protect"), () => { R.go("lab"); R.pages.lab.openEncrypt(); }],
      ];
      const pipe = $("[data-pipe]", el); pipe.innerHTML = "";
      steps.forEach(([t, s, ic, art, cap, fn]) => {
        const b = h(`<button class="pstep"><span class="n">${icon(ic)}</span><b>${esc(t)}</b><span class="art" aria-hidden="true">${ART[art]}</span><span class="tag2">${esc(s)}</span><span class="cap">${esc(cap)}</span></button>`);
        b.onclick = fn; pipe.append(b);
      });
      $("[data-base]", el).innerHTML =
        `<span><i class="dot ${luaOk ? "ok" : "err"}"></i>${esc(R.t("home.foot.engine"))}: <b class="${luaOk ? "ok" : "err"}">${esc(R.t(luaOk ? "home.foot.ready" : "home.foot.missing"))}</b></span>` +
        `<span><i class="dot warn"></i>${esc(R.t("home.foot.capsule"))}: <b>${esc(R.t("home.foot.active"))}</b></span>` +
        `<span>${esc(R.t("home.foot.sec"))}: <b>${esc(R.t("home.foot.local"))}</b></span>`;
      const feed = $("[data-feed]", el);
      feed.innerHTML = H.slice(0, 8).map(x => `<div class="it ${x.ok ? "ok" : "err"}"><div class="ic">${icon(KICON[x.kind] || "zap")}</div><div class="tx"><b>${esc(x.title || kindLabel(x.kind))}</b><small>${esc(x.sub || "")}</small></div><time>${ago(x.t)}</time></div>`).join("") || `<div class="empty">${icon("spark")}<b>${esc(R.t("home.feed.empty.title"))}</b><div>${esc(R.t("home.feed.empty.body"))}</div><button class="btn sm primary" data-first>${icon("flask")}<span>${esc(R.t("home.feed.empty.cta"))}</span></button></div>`;
      const first = $("[data-first]", feed); if (first) first.onclick = () => R.go("lab");
      this.drawCompact();
    },
    // Kompakt görünüm: aynı gerçek veriler, düz ve yoğun yerleşim (masaüstü 3B masa varsayılan kalır).
    drawCompact() {
      const el = this.el; if (!el) return;
      const I = R.state.info || {}, luaOk = !!I.lua, H = R.state.history;
      const luaV = I.lua ? (I.lua.luaShort || "5.3") : "—", okc = H.filter(x => x.ok).length;
      $("[data-csys]", el).innerHTML = `<span class="${luaOk ? "ok" : "err"}">${esc(luaOk ? R.t("home.engineReady") : R.t("home.engineMissing"))}</span><span>${esc(R.t("home.capsuleLhc"))}</span>`;
      $("[data-cmeta]", el).textContent = R.t("home.sysMeta");
      const dc = (k, ic, v, s, cls) => `<div class="cmp-c ${cls || ""}"><div class="cmp-ch"><span>${esc(k)}</span>${icon(ic)}</div><b>${esc(v)}</b><small>${esc(s)}</small></div>`;
      $("[data-cdiag]", el).innerHTML =
        dc(R.t("home.spec.engine"), "pulse", luaOk ? R.t("home.spec.ready") : R.t("home.spec.missing"), `${(I.lua && I.lua.app) || "shizuka"} ${I.version || ""}`.trim(), luaOk ? "" : "bad") +
        dc(R.t("home.diag.lua"), "cpu", luaOk ? "Lua " + luaV : "—", I.lua ? (I.lua.lua || "") : R.t("home.spec.version")) +
        dc(R.t("home.spec.ops"), "zap", String(H.length), R.t("cmp.opsS", { ok: okc, err: H.length - okc })) +
        dc(R.t("home.spec.capsule"), "lock", "AES-256", R.t("cmp.capS"));
      const steps = [
        [R.t("home.step.write"), R.t("home.step.write.sub"), "braces", R.t("home.cap.write"), () => R.go("lab")],
        [R.t("home.step.compile"), R.t("home.step.compile.sub"), "lock", R.t("home.cap.compile"), () => { R.go("lab"); R.pages.lab.openEncrypt(); }],
        [R.t("home.step.inspect"), R.t("home.step.inspect.sub"), "cpu", R.t("home.cap.inspect"), () => R.go("ida")],
        [R.t("home.step.protect"), R.t("page.capset.title"), "shield", R.t("cmp.cap.protect"), () => R.go("capset")],
      ];
      const pipe = $("[data-cpipe]", el); pipe.innerHTML = "";
      steps.forEach(([t, s, ic, cap, fn], i) => {
        const b = h(`<button class="cmp-st"><span class="cmp-sh"><span>${String(i + 1).padStart(2, "0")} · ${esc(t)}</span>${icon(ic)}</span><b>${esc(s)}</b><small>${esc(cap)}</small></button>`);
        b.onclick = fn; pipe.append(b);
      });
      const row = (k, v, c) => `<div class="r"><span>${esc(k)}</span><b class="${c || ""}">${esc(v)}</b></div>`;
      $("[data-cmx]", el).innerHTML = row(R.t("home.matrix.alg"), "AES-256-GCM") + row(R.t("home.matrix.kdf"), "PBKDF2") +
        row(R.t("home.matrix.status"), R.t(luaOk ? "home.matrix.ok" : "home.matrix.bad"), luaOk ? "ok" : "err");
      const ev = R.events.list.slice(0, 6);
      $("[data-cterm]", el).innerHTML = (ev.length ? ev.map(e => { const k = "ev.op." + e.op, tt = R.t(k) === k ? e.op : R.t(k); return `<div class="${e.lvl === "err" ? "w" : ""}"><i>[${esc(R.t("ev.cat." + e.cat))}]</i> ${esc(tt)}${e.name ? " · " + esc(e.name) : ""}: ${esc(e.msg)}</div>`; }).join("")
        : `<div><i>[${esc(R.t("ev.cat.engine"))}]</i> ${esc(R.t("ev.empty.title"))}</div>`) + `<div><i>&gt;</i><span class="cur"></span></div>`;
    },
    setMode(on, quiet) {
      const el = this.el; if (!el) return;
      R.store.set("homeCompact", !!on);
      $("[data-deck]", el).hidden = !!on; $("[data-cmp]", el).hidden = !on;
      const b = $("#pactions [data-mode]");
      if (b && R.cur === "home") { b.setAttribute("aria-pressed", String(!!on)); b.title = R.t(on ? "cmp.toDeck" : "cmp.toCompact"); b.setAttribute("aria-label", b.title); b.innerHTML = icon(on ? "layers" : "grid"); }
      if (!quiet) el.scrollTop = 0;
    },
    actions(a) {
      const on = compact();
      const b = h(`<button class="btn icon sm ghost" data-mode aria-pressed="${on}" title="${esc(R.t(on ? "cmp.toDeck" : "cmp.toCompact"))}" aria-label="${esc(R.t(on ? "cmp.toDeck" : "cmp.toCompact"))}">${icon(on ? "layers" : "grid")}</button>`);
      b.onclick = () => this.setMode(!compact());
      a.append(b);
    },
    show() { this.draw(); },
  });

  /* ═════════ DOSYALAR ═════════ */
  R.page("files", {
    title: () => R.t("page.files.title"), icon: "folder", fill: true,
    sub: "",
    mount(el) {
      el.innerHTML = `<div class="card" style="flex:1;min-height:0;display:flex;flex-direction:column;padding:16px"><div data-b style="flex:1;min-height:0;display:flex;flex-direction:column"></div></div>`;
      this.br = new R.Browser($("[data-b]", el), {
        filters: true,
        onOpen: (p, ent) => this.fileMenu(p, ent, null),
        onContext: (p, ent, at) => this.fileMenu(p, ent, at),
      });
      this.br.el.addEventListener("cd", e => R.setSub(e.detail));
    },
    async fileMenu(p, ent, at) {
      let t = R.ftype(ent.name);
      // Uzantısı olmayan ikili dosyaları başlıktan tanı (Lua bytecode / ShizukaProtect kapsülü).
      if (!ent.dir && t !== "lua" && t !== "lhc" && ent.size > 0) {
        try {
          const r = await R.host.call("fs.read", { path: p, max: 16 });
          const head = r.b64 ? atob(r.b64) : r.text || "";
          if (head.startsWith("\x1bLua")) t = "lua";
          else if (head.startsWith("SHZCAPS")) t = "lhc";
        } catch (e) { }
      }
      const items = [];
      if (ent.dir) {
        items.push({ label: R.t("common.open"), icon: "folder", run: () => this.br.load(p) });
      } else {
        if (t === "lua") {
          items.push({ label: R.t("files.openInIda"), icon: "cpu", run: () => R.go("ida", { open: p }) });
          items.push({ label: R.t("files.openInLab"), icon: "flask", run: () => R.go("lab", { path: p }) });
        }
        if (t === "lhc") {
          items.push({ label: R.t("files.openInLab"), icon: "flask", run: () => R.go("lab", { path: p }) });
          items.push({ label: R.t("files.openInIda"), icon: "cpu", run: () => R.go("ida", { open: p }) });
        }
        items.push({ label: R.t("files.viewFile"), icon: "eye", run: () => R.viewFile(p) });
        if (R.host.android) items.push({ label: R.t("files.export"), icon: "down", run: () => R.exportFile(p) });
        items.push({ label: R.t("files.share"), icon: "share", run: () => R.share(p) });
      }
      items.push("-", { label: R.t("common.copyPath"), icon: "copy", run: () => R.copy(p) });
      R.menu(items, at, ent.name);
    },
    show(args) { this.br.load(args && args.path ? args.path : this.br.path || R.home()); },
    back() { if (this.br.parent && this.br.path !== R.home()) { this.br.load(this.br.parent); return true; } return false; },
  });
  R.pages.files.actions = function (a) {
    const b1 = h(`<button class="btn icon sm ghost" title="${esc(R.t("files.refresh"))}" aria-label="${esc(R.t("files.refresh"))}">${icon("refresh")}</button>`); b1.onclick = () => this.br.load(this.br.path);
    const b2 = h(`<button class="btn sm" title="${esc(R.t("files.projectFolder"))}" aria-label="${esc(R.t("files.projectFolder"))}">${icon("home")}<span>${esc(R.t("files.project"))}</span></button>`); b2.onclick = () => this.br.load(R.home());
    a.append(b1, b2);
    if (R.host.android) {
      const b3 = h(`<button class="btn sm primary" aria-label="${esc(R.t("common.import"))}">${icon("upl")}<span>${esc(R.t("common.import"))}</span></button>`);
      b3.onclick = async () => { const ps = await R.importFiles(true); if (ps.length) this.br.load(R.util.dirname(ps[0])); };
      a.append(b3);
    }
  };

  /* ═════════ KONSOL ═════════ */
  R.page("logs", {
    title: () => R.t("page.logs.title"), icon: "term", fill: true, dock: false,
    sub: "",
    mount(el) {
      this.flt = "all"; this.q = "";
      el.innerHTML = `<div class="card" style="flex:1;min-height:0;display:flex;flex-direction:column;overflow:hidden"><div class="wsbar logbar"><div data-seg></div><div class="searchbox" style="flex:1;min-width:140px">${icon("search")}<input placeholder="${esc(R.t("logs.search"))}" aria-label="${esc(R.t("logs.search"))}" type="search" enterkeyhint="search"></div><button class="btn icon sm ghost" data-copy title="${esc(R.t("logs.copyVisible"))}" aria-label="${esc(R.t("logs.copyVisible"))}">${icon("copy")}</button><button class="btn icon sm ghost" data-clr title="${esc(R.t("logs.clear"))}" aria-label="${esc(R.t("logs.clear"))}">${icon("x")}</button></div><div class="pane"><div data-logv></div><div class="logempty" data-lempty hidden></div></div><div class="status" data-lstat></div></div>`;
      this.segEl = R.seg([{ v: "all", label: R.t("logs.seg.all") }, { v: "l-ok", label: R.t("logs.seg.ok") }, { v: "l-err", label: R.t("logs.seg.err") }, { v: "l-warn", label: R.t("logs.seg.warn") }], "all", v => { this.flt = v; this.draw(); });
      $("[data-seg]", el).append(this.segEl);
      this.qInp = $("input", el);
      this.qInp.oninput = debounce(e => { this.q = e.target.value.toLocaleLowerCase("tr"); this.draw(); }, 120);
      $("[data-copy]", el).onclick = () => { if (!this.rows.length) return R.toast(R.t("logs.nothingToCopy"), "info"); R.copy(this.rows.map(x => x.t).join("\n")); };
      $("[data-clr]", el).onclick = async () => { if (R.log.lines.length > 200 && !(await R.confirm(R.t("logs.clear"), R.t("logs.clearConfirm", { n: R.log.lines.length }), R.t("home.clear"), "danger"))) return; R.log.clear(); };
      const v = $("[data-logv]", el); v.style.cssText = "position:absolute;inset:0";
      this.vl = new R.VList(v, {
        cls: "logv", render: i => { const x = this.rows[i]; return `<div class="ln ${x.c}" data-i="${i}">${esc(x.t) || " "}</div>`; },
        // Telefonda uzun satır ekrana sığmaz: dokununca tamamını göster.
        onClick: i => {
          const x = this.rows[i]; if (!x || !x.t.trim() || (window.getSelection && String(getSelection()).length)) return;
          R.modal({ title: R.t("logs.line"), body: `<pre class="logline ${x.c}">${esc(x.t)}</pre>`, actions: [{ label: R.t("common.copy"), icon: "copy", onClick: () => { R.copy(x.t); return false; } }, { label: R.t("common.close"), kind: "primary" }] });
        },
      });
      R.on("log", () => { if (R.cur === "logs") this.draw(true); });
      this.draw();
    },
    draw(stick) {
      if (!this.el) return;
      const all = R.log.lines, q = this.q, f = this.flt;
      this.rows = all.filter(x => (f === "all" || x.c === f || (f === "l-err" && x.c === "l-sep")) && (!q || x.t.toLocaleLowerCase("tr").includes(q)));
      const real = f === "l-err" ? this.rows.filter(x => x.c !== "l-sep").length : this.rows.length;
      const atEnd = this.vl.el.scrollTop + this.vl.el.clientHeight >= this.vl.el.scrollHeight - 40;
      this.vl.set(this.rows.length);
      if (stick === undefined || atEnd) this.vl.el.scrollTop = 1e9, this.vl.paint(true);
      const em = $("[data-lempty]", this.el);
      em.hidden = !!real;
      if (!real) {
        const title = !all.length ? R.t("logs.empty.none.title") : q ? R.t("logs.empty.noMatch.title") : f === "l-err" ? R.t("logs.empty.noErr.title") : R.t("logs.empty.other.title");
        const body = !all.length ? R.t("logs.empty.none.body") : q ? R.t("logs.empty.noMatch.body", { q: this.qInp.value }) : R.t("logs.empty.other.body");
        em.innerHTML = `<div class="empty">${icon(!all.length ? "term" : q ? "search" : f === "l-err" ? "check" : "search")}<b>${esc(title)}</b><div>${esc(body)}</div>${all.length && (q || f !== "all") ? `<button class="btn sm" data-lreset>${icon("list")}<span>${esc(R.t("logs.empty.showAll"))}</span></button>` : ""}</div>`;
      }
      const rb = $("[data-lreset]", em); if (rb) rb.onclick = () => this.show({ flt: "all", q: "" });
      $("[data-lstat]", this.el).textContent = R.t("logs.status", { real, all: all.length }) + (all.length >= R.log.max - 2000 ? R.t("logs.status.trimmed") : "");
    },
    show(args) {
      if (args && args.flt && ["all", "l-ok", "l-err", "l-warn"].includes(args.flt)) { this.flt = args.flt; this.segEl.set(args.flt); }
      if (args && args.q != null) { this.qInp.value = args.q; this.q = String(args.q).toLocaleLowerCase("tr"); }
      this.draw();
    },
  });

  /* ═════════ AYARLAR ═════════ */
  R.page("settings", {
    title: () => R.t("page.settings.title"), icon: "gear", dock: false,
    sub: "",
    mount(el) {
      el.innerHTML = `<div class="wrap stack" style="max-width:820px">
        <section class="card pad"><h3><span class="ico">${icon("folder")}</span>${esc(R.t("settings.projectFolder"))}</h3><div class="row"><span class="chip mono" style="flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis" data-home></span><button class="btn sm" data-chg>${icon("edit")}<span>${esc(R.t("settings.change"))}</span></button></div><div class="row" style="margin-top:12px" data-acc></div></section>
        <section class="card pad"><h3><span class="ico">${icon("contrast")}</span>${esc(R.t("settings.appearance"))}</h3>
          <div class="field" style="margin-bottom:16px"><label>${esc(R.t("settings.language"))}</label><div data-lang></div></div>
          <div class="field" style="margin-bottom:16px"><label>${esc(R.t("settings.theme"))}</label><div data-theme></div></div>
          <div data-calm></div>
          <div class="field" style="margin-top:6px"><label>${esc(R.t("settings.codeSize"))}</label><div data-fs></div></div></section>
        <section class="card pad"><h3><span class="ico">${icon("shield")}</span>${esc(R.t("settings.about"))}</h3>
          <div class="kv" data-about></div>
          <a class="ghlink" data-gh href="${GITHUB}" target="_blank" rel="noopener noreferrer">${icon("git")}<span>github.com/shizukaprotect</span><svg class="i" aria-hidden="true"><use href="#i-arrow"/></svg></a>
          <div class="hint" style="margin-top:16px">${icon("shield")}<div><b>${esc(R.t("settings.privacy.title"))}</b> ${esc(R.t("settings.privacy.body"))}</div></div>
          <p class="desc" style="margin:16px 0 0;font-size:12px">${esc(R.t("settings.license"))}</p>
        </section></div>`;
      // Dil seçici: Otomatik (telefon) + sağlanan diller. Seçim localStorage'da "sp.lang"
      // altında saklanır (R.setLang). "Otomatik" her yüklemede navigator.language'i yeniden okur.
      // Native <select>: dil sayısı arttıkça ölçeklenir, mevcut alan bileşenleriyle uyumlu görünür.
      const langWrap = h(`<div class="input lang-input">${icon("type")}<select data-langsel aria-label="${esc(R.t("settings.language"))}"></select>${icon("down")}</div>`);
      const sel = $("select", langWrap);
      const opts = [{ code: "auto", label: R.t("settings.lang.auto") }].concat(R.i18n.langs);
      sel.innerHTML = opts.map(o => `<option value="${esc(o.code)}">${esc(o.label)}</option>`).join("");
      sel.value = R.langPref;
      sel.onchange = () => R.setLang(sel.value);
      $("[data-lang]", el).append(langWrap);

      $("[data-chg]", el).onclick = async () => {
        const p = await R.pick({ mode: "dir", title: R.t("settings.pickFolder"), start: R.home() });
        if (!p) return;
        try {
          await R.host.call("setHome", { path: p });
          // İnceleme oturumu motorla birlikte kapandı: açık görünen dosyayı da kapat.
          if (R.pages.ida && R.pages.ida.file) R.pages.ida.forceClose();
          await refreshInfo(); R.toast(R.t("settings.folderChanged"), "ok");
          R.event({ cat: "engine", op: "home", name: p, msg: R.t("settings.folderChanged") });
        } catch (e) { R.toast(e.message, "err"); R.event({ cat: "engine", op: "home", lvl: "err", name: p, msg: e.message }); }
      };
      // GitHub bağlantısı: Android'de köprü ile aç (yeni sekme yok), masaüstünde düz bağlantı davranışı.
      $("[data-gh]", el).addEventListener("click", e => {
        if (R.host.android) { e.preventDefault(); R.openExternal(GITHUB); }
      });
      // Tema: tek bir nötr açık/koyu seçimi — tek vurgu rengi korunur, renkli tema seçici yok.
      $("[data-theme]", el).append(R.seg([{ v: "light", label: R.t("settings.theme.light"), icon: "home" }, { v: "dark", label: R.t("settings.theme.dark"), icon: "contrast" }], R.store.get("theme", "dark"), v => setTheme(v)));
      $("[data-calm]", el).append(R.toggle(R.t("settings.calm"), R.t("settings.calm.sub"), R.store.get("calm", false), v => { R.store.set("calm", v); document.documentElement.classList.toggle("calm", v); }));
      $("[data-fs]", el).append(R.seg([{ v: "11.5", label: R.t("settings.size.small") }, { v: "12.5", label: R.t("settings.size.medium") }, { v: "14", label: R.t("settings.size.large") }], R.store.get("fs", "12.5"), v => { R.store.set("fs", v); applyFs(); }));
      R.on("info", () => this.draw()); this.draw();
    },
    draw() {
      const el = this.el; if (!el) return;   // dil değişiminde sayfa atıldıysa sessizce geç
      const I = R.state.info || {};
      $("[data-home]", el).textContent = I.home || "—";
      $("[data-chg]", el).hidden = I.platform === "android" && !I.allFilesAccess;
      const acc = $("[data-acc]", el); acc.innerHTML = "";
      if (I.platform === "android") {
        acc.append(h(`<span class="chip"><span class="dot ${I.access ? "ok" : "warn"}"></span>${esc(I.access ? R.t("settings.access.on") : R.t("settings.access.off"))}</span>`));
        if (!I.access) { const b = h(`<button class="btn sm primary">${icon("key")}<span>${esc(R.t("settings.grant"))}</span></button>`); b.onclick = () => R.host.call("requestAccess"); acc.append(b); }
      }
      const kv = (k, v, w) => `<div class="c ${w ? "wide" : ""}"><span>${esc(k)}</span><b>${esc(v)}</b></div>`;
      $("[data-about]", el).innerHTML =
        kv(R.t("settings.about.app"), `${I.app || "ShizukaProtect"} ${I.version || ""}`, true) +
        kv(R.t("settings.about.platform"), I.platform === "android" ? R.t("settings.android", { sdk: I.sdk || "" }) : (I.platform || "?")) +
        kv(R.t("settings.about.lua"), I.lua ? (I.lua.lua || "—") : "—") +
        kv(R.t("settings.about.capsule"), "AES-256-GCM · PBKDF2", true);
    },
  });

  // Tema: iki varyant. Varsayılan koyu (derin uzay — Quantum Core).
  const themeOk = k => (k === "dark" ? "dark" : "light");
  function setTheme(k) { k = themeOk(k); document.documentElement.dataset.theme = k; R.store.set("theme", k); }
  // Kod yazısı büyük ekranlarda arayüzle birlikte büyür (--u ile aynı oran; küçük ekranda kullanıcının seçimi korunur).
  function codeScale() { return Math.min(1.75, Math.max(1, Math.min(innerWidth / 1280, innerHeight / 800))); }
  function applyFs() {
    const v = +R.store.get("fs", "12.5") * codeScale(), d = document.documentElement.style;
    d.setProperty("--fs-code", v.toFixed(2) + "px"); d.setProperty("--row", Math.round(v * 1.76) + "px");
    R.VList.all.forEach(l => l.remeasure());
  }
  if (!R._fsResize) { R._fsResize = true; let t; addEventListener("resize", () => { clearTimeout(t); t = setTimeout(applyFs, 120); }); }
  R.applyPrefs = () => { document.documentElement.dataset.theme = themeOk(R.store.get("theme", "dark")); document.documentElement.classList.toggle("calm", R.store.get("calm", false)); applyFs(); };

  /* paletten komutlar — etiket/ipucu işlev olarak verilir ki dil değişince canlı güncellensin. */
  const C = (key, ic, run, when) => R.cmd({ label: () => R.t(key), hint: () => R.t(key + ".hint"), icon: ic, run, when });
  C("cmd.home", "home", () => R.go("home"));
  C("cmd.lab", "flask", () => R.go("lab"));
  C("cmd.ida", "cpu", () => R.go("ida"));
  C("cmd.files", "folder", () => R.go("files"));
  C("cmd.logs", "term", () => R.go("logs"));
  C("cmd.settings", "gear", () => R.go("settings"));
  C("cmd.github", "git", () => R.openExternal(GITHUB));
  C("cmd.compact", "grid", () => { R.go("home"); R.pages.home.setMode(!compact()); });
  C("cmd.theme.light", "home", () => setTheme("light"));
  C("cmd.theme.dark", "contrast", () => setTheme("dark"));
})();
