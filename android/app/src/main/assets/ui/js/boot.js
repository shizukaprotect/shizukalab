"use strict";
/* açılış */
(async () => {
  const { $, esc, h, sleep, icon } = R.util;
  R.applyPrefs();
  R.fx.recolor(); R.fx.run();
  R.island.init();
  // İlk altısı gezinme tuşları; sonrakiler (komuta merkezi sayfaları) tuşsuzdur ama 3B geçiş yönü için sırada.
  R.order = ["home", "lab", "ida", "files", "logs", "settings", "quick", "status", "events", "capset"].filter(n => R.pages[n]);
  R.buildNav();
  R.applyChrome();
  R.arc.init();
  // açılış logosu: sembolü satır içine kopyala ki çizim animasyonu çalışsın
  const logo = $("#boot .logo");
  logo.setAttribute("viewBox", "0 0 64 64");
  logo.innerHTML = $("#mark").innerHTML;
  $("#btnPalette").onclick = () => R.palette();
  $("#btnMore").onclick = e => R.menu([
    { label: R.t("more.palette"), icon: "cmd", kbd: "Ctrl+K", run: () => R.palette() },
    { label: R.t("more.console"), icon: "term", run: () => R.go("logs") },
    { label: R.t("more.settings"), icon: "gear", run: () => R.go("settings") },
    "-",
    { label: R.t("page.quick.title"), icon: "zap", run: () => R.go("quick") },
    { label: R.t("page.status.title"), icon: "pulse", run: () => R.go("status") },
    { label: R.t("page.events.title"), icon: "bell", run: () => R.go("events") },
    { label: R.t("page.capset.title"), icon: "sliders", run: () => R.go("capset") },
  ], { x: e.clientX - 200, y: e.clientY + 16 });

  const term = $("#bootTerm"), bar = $("#bootBar");
  const fast = R.store.get("booted", false) || R.store.get("calm", false);
  const line = (a, b, cls) => { const d = h(`<div><span>${esc(a)}</span><span class="${cls}">${esc(b)}</span></div>`); term.append(d); return d; };
  const step = async (pct, ms) => { bar.style.width = pct + "%"; if (!fast) await sleep(ms); };

  await step(18, 260);
  let info = null, err = null;
  try { info = await R.host.call("info"); } catch (e) { err = e; }
  R.state.info = info;
  R.bootMs = Math.round(performance.now());
  R.event(info ? { cat: "engine", op: "boot", lvl: info.lua ? "ok" : "err", name: info.lua ? (info.lua.lua || "") : "", msg: info.lua ? R.t("ev.msg.engineUp", { app: info.app || "ShizukaProtect", v: info.version || "", lua: info.lua.lua || "" }) : R.t("home.engineMissing") }
    : { cat: "engine", op: "boot", lvl: "err", msg: err ? err.message : R.t("boot.bridgeNone") });
  if (info) {
    line(R.t("boot.luaEngine"), info.lua ? R.t("boot.ready") : R.t("boot.missing"), info.lua ? "ok" : "err");
    await step(52, 200);
    line(R.t("boot.capsule"), R.t("boot.ready"), "ok");
    await step(78, 180);
    line(R.t("boot.project"), info.home.length > 28 ? "…" + info.home.slice(-28) : info.home, "");
  } else {
    line(R.t("boot.bridge"), "✗ " + (err ? err.message : R.t("boot.bridgeNone")), "err");
  }
  await step(100, 320);
  R.emit("info");
  R.store.set("booted", true);

  const start = R.store.get("page", "home");
  R.go(R.pages[start] ? start : "home");
  $("#boot").classList.add("gone");
  setTimeout(() => $("#boot").remove(), 700);
  if (!info) R.toast(err ? err.message : R.t("bridge.missing"), "err", 8000);

  // ray altlığı
  const foot = () => {
    const I = R.state.info || {};
    const lua = I.lua ? (I.lua.luaShort || "5.3") : "—";
    const chip = (cls, dot, k, v) => `<div class="row ${cls}"><span class="dot ${dot}"></span><span>${esc(R.t(k))}: <b>${esc(v)}</b></span></div>`;
    $("#railfoot").innerHTML =
      chip("", I.lua ? "ok" : "err", "rail.engine", R.t(I.lua ? "rail.online" : "rail.offline")) +
      chip("gold", "", "rail.cipher", "AES-256-GCM") +
      chip("gold", "", "rail.capsuleK", ".LHC") +
      chip("blue", "", "rail.lua", lua);
  };
  R.on("info", foot); foot();
  R.on("busy", b => { if (!b) R.refreshInfo(); });
})();
