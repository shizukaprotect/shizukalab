"use strict";
/* ShizukaProtect — çekirdek: köprü, durum, gezinme, ortak bileşenler */
// i18n.js önce yüklenir ve window.R'ye t/setLang/lang ekler; onları koruyarak genişlet.
const R = window.R = Object.assign(window.R || {}, { pages: {}, order: [], cmds: [] });

/* ───────── yardımcılar ───────── */
const $ = (s, r = document) => r.querySelector(s);
const $$ = (s, r = document) => Array.from(r.querySelectorAll(s));
const esc = s => String(s ?? "").replace(/[&<>"']/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
// Güvenli zengin metin (yalnızca ipuçları için): ÖNCE tümüyle kaçışla, SONRA `tek tırnak`→mono
// ve **çift yıldız**→kalın'a çevir. Kaçış önce yapıldığından çevrilen metin markup enjekte edemez.
const rich = s => esc(s).replace(/`([^`]+)`/g, '<span class="mono">$1</span>').replace(/\*\*([^*]+)\*\*/g, "<b>$1</b>");
const human = n => n == null ? "" : n < 1024 ? n + " B" : n < 1048576 ? (n / 1024).toFixed(1) + " KB" : n < 1073741824 ? (n / 1048576).toFixed(1) + " MB" : (n / 1073741824).toFixed(2) + " GB";
const pad = (n, w = 4) => String(n).padStart(w, "0");
// Simge adı yalnızca harf/rakam/tire olabilir: motordan ya da depolamadan gelen değerler öznitelikten taşamaz.
const icon = (k, cls = "i") => `<svg class="${cls}" aria-hidden="true"><use href="#i-${String(k || "").replace(/[^a-z0-9-]/gi, "")}"/></svg>`;
const debounce = (fn, ms) => { let t; return (...a) => { clearTimeout(t); t = setTimeout(() => fn(...a), ms); }; };
const sleep = ms => new Promise(r => setTimeout(r, ms));
const base = p => String(p || "").replace(/[\\/]+$/, "").split(/[\\/]/).pop();
const dirname = p => { const s = String(p || "").replace(/[\\/]+$/, ""); const i = Math.max(s.lastIndexOf("/"), s.lastIndexOf("\\")); return i > 0 ? s.slice(0, i) : i === 0 ? "/" : ""; };
const joinp = (...a) => a.filter(Boolean).join("/").replace(/\/{2,}/g, "/");
const extOf = n => { const m = /\.([^./\\]+)$/.exec(n || ""); return m ? m[1].toLowerCase() : ""; };
const ago = t => { const s = (Date.now() - t) / 1000; return s < 50 ? R.t("time.now") : s < 3600 ? R.t("time.min", { n: Math.round(s / 60) }) : s < 86400 ? R.t("time.hour", { n: Math.round(s / 3600) }) : new Date(t).toLocaleDateString(R.locale()); };
function h(html) { const t = document.createElement("template"); t.innerHTML = html.trim(); return t.content.firstElementChild; }
// Sık gelen olayları (ör. her log satırı) seyrelt: debounce'un aksine sürekli akışta da düzenli çizer.
const throttle = (fn, ms) => { let t = 0, last = 0; return () => { if (t) return; t = setTimeout(() => { t = 0; last = Date.now(); fn(); }, Math.max(0, ms - (Date.now() - last))); }; };
const own = (o, k) => Object.prototype.hasOwnProperty.call(o, k);
R.util = { $, $$, esc, rich, human, pad, icon, debounce, throttle, own, sleep, base, dirname, joinp, extOf, ago, h };
R.rich = rich;

/* ───────── teknik çizimler (ana sayfa araçları) ─────────
   48×48, 1.5 px çizgi; .ac = sinyal rengi, .pf = kâğıt dolgusu, .hid = gizli kenar */
const FIG = {
  ida: `<rect class="pf" x="11" y="8" width="26" height="32"/><path d="M5 14h6M5 20h6M5 26h6M5 32h6M37 14h6M37 20h6M37 26h6M37 32h6"/><path d="M16 14h12M16 19h8M16 30h10M16 35h6"/><path class="ac" d="M14 24.5h20"/>`,
  lab: `<path d="M19 5h10"/><path class="pf" d="M21 5v13L10 37.5a3 3 0 0 0 2.6 4.5h22.8a3 3 0 0 0 2.6-4.5L27 18V5"/><path class="ac" d="M14.2 30.5h19.6"/><circle cx="21" cy="36" r="1.6"/><circle cx="27.5" cy="34" r="1"/><circle cx="24.5" cy="24.5" r="1.1"/>`,
  lua: `<rect class="pf" x="3" y="13" width="17" height="22"/><path d="M7 18h3M13 18h4M7 23h5M15 23h2M7 28h2M12 28h5"/><path class="ac" d="M23 24h7M27 20.5 30.5 24 27 27.5"/><path d="M38 13c-2 0-3 1-3 3v4.5c0 2-1 3.5-2.5 3.5 1.5 0 2.5 1.5 2.5 3.5V32c0 2 1 3 3 3M41 13c2 0 3 1 3 3v4.5c0 2 1 3.5 2.5 3.5-1.5 0-2.5 1.5-2.5 3.5V32c0 2-1 3-3 3"/>`,
  capsule: `<path class="pf" d="M24 4 8 11v13c0 10 7 16 16 20 9-4 16-10 16-20V11z"/><path class="ac" d="M17 23l5 5 10-11"/><path d="M24 4v40"/>`,
};
R.figure = k => `<svg class="fig" viewBox="0 0 48 48" aria-hidden="true">${(FIG[k] || "").replace(/<(path|rect|circle) /g, '<$1 pathLength="1" ')}</svg>`;

/* ───────── efektler ─────────
   Tasarım düz (International Typographic Style): arka plan parçacığı, ışıma ya da
   3B eğim yok. R.fx yalnızca uyumluluk için duran bir saplama; görsel bir iş yapmaz. */
R.fx = { run() { }, stop() { }, recolor() { } };

/* dokunma hissi: Android'de kısa titreşim */
document.addEventListener("pointerdown", e => {
  if (!R.host || !R.host.android || !navigator.vibrate || R.store.get("calm", false)) return;
  const t = e.target.closest && e.target.closest(".btn, .nav button, .tile, .seg button, .pstep, .filters button, .roots button, .menu button");
  if (t && !t.disabled) navigator.vibrate(7);
}, { passive: true, capture: true });

/* Son etkileşim klavyeyle mi? Dokunmatikte açılan menü/iletişim kutusunda odak halkası çıkmasın. */
let kbdMode = false;
document.addEventListener("keydown", e => { if (!e.ctrlKey && !e.metaKey && !e.altKey) kbdMode = true; }, { capture: true, passive: true });
document.addEventListener("pointerdown", () => { kbdMode = false; }, { capture: true, passive: true });
R.kbdMode = () => kbdMode;

const store = R.store = {
  get(k, d) { try { const v = localStorage.getItem("sp." + k); return v == null ? d : JSON.parse(v); } catch (e) { return d; } },
  set(k, v) { try { localStorage.setItem("sp." + k, JSON.stringify(v)); } catch (e) { } },
};

/* ───────── köprü ───────── */
R.host = (() => {
  const A = window.ShizukaHost;
  const wait = new Map(), subs = new Set();
  let seq = 0;
  const fire = ev => subs.forEach(f => { try { f(ev); } catch (e) { console.error(e); } });
  if (A) {
    window.__host = (id, ok, payload) => {
      const w = wait.get(id); if (!w) return;
      wait.delete(id);
      // Köprü başarılı yanıtları nesne olarak, hataları (ve bazı sonuçları) metin olarak verir.
      let v = payload;
      if (typeof payload === "string") { try { v = JSON.parse(payload); } catch (e) { } }
      ok ? w.res(v) : w.rej(new Error(typeof v === "string" ? v : (v && v.error) || R.t("common.error")));
    };
    window.__evt = json => fire(typeof json === "string" ? JSON.parse(json) : json);
    window.__evts = list => list.forEach(fire);
  } else if (location.protocol.startsWith("http")) {
    const connect = () => {
      const es = new EventSource("events");
      es.onmessage = e => fire(JSON.parse(e.data));
      es.onerror = () => { es.close(); setTimeout(connect, 1500); };
    };
    connect();
  }
  function call(method, params = {}) {
    if (A) return new Promise((res, rej) => {
      const id = ++seq; wait.set(id, { res, rej });
      try { A.call(id, method, JSON.stringify(params)); } catch (e) { wait.delete(id); rej(e); }
    });
    if (!location.protocol.startsWith("http")) return Promise.reject(new Error(R.t("bridge.none")));
    return fetch("api", { method: "POST", headers: { "content-type": "application/json" }, body: JSON.stringify({ method, params }) })
      .then(r => r.ok ? r.json() : Promise.reject(new Error(R.t("bridge.httpError", { status: r.status }))))
      .then(r => { if (!r.ok) throw new Error(r.error); return r.result; });
  }
  return { call, on: f => subs.add(f), android: !!A };
})();

/* ───────── durum ───────── */
R.state = {
  info: null,
  paths: store.get("paths", {}),
  history: store.get("history", []),
};
R.setPath = (k, v) => { R.state.paths[k] = v; store.set("paths", R.state.paths); R.emit("paths"); };
R.getPath = k => R.state.paths[k] || "";
const listeners = new Map();
R.on = (ev, f) => { if (!listeners.has(ev)) listeners.set(ev, new Set()); listeners.get(ev).add(f); };
R.emit = (ev, d) => (listeners.get(ev) || []).forEach(f => { try { f(d); } catch (e) { console.error(e); } });
R.home = () => (R.state.info && R.state.info.home) || "";
R.addHistory = item => {
  R.state.history.unshift({ ...item, t: Date.now() });
  R.state.history = R.state.history.slice(0, 40);
  store.set("history", R.state.history);
  R.emit("history");
};

/* ───────── olay günlüğü ─────────
   Uygulamanın GERÇEK olayları (Lua Lab / kapsül işlemleri, İnceleme, motor bilgisi, sağlık
   denetimi). Her kayıt motorun ya da köprünün döndürdüğü iletiyi taşır; uydurma olay yok.
   { t, cat: lab|capsule|inspect|engine, lvl: ok|err|warn, op, name, msg } — son 200 kayıt saklanır. */
R.events = {
  list: (() => { const v = store.get("events", []); return Array.isArray(v) ? v.filter(e => e && typeof e === "object") : []; })(),
  max: 200,
  add(e) {
    const ev = { t: Date.now(), cat: String(e.cat || "engine"), lvl: e.lvl === "err" || e.lvl === "warn" ? e.lvl : "ok", op: String(e.op || ""), name: String(e.name || ""), msg: String(e.msg || "").slice(0, 600) };
    this.list.unshift(ev);
    if (this.list.length > this.max) this.list.length = this.max;
    store.set("events", this.list);
    R.emit("events", ev);
    return ev;
  },
  clear() { this.list = []; store.set("events", []); R.emit("events"); },
};
R.event = e => R.events.add(e);

/* ───────── log ───────── */
R.log = {
  lines: [], max: 40000,
  cls(t) { return t.startsWith("[+]") ? "l-ok" : t.startsWith("[!]") ? "l-err" : t.startsWith("[~]") ? "l-warn" : t.startsWith("[*]") ? "l-info" : t.startsWith("──") ? "l-sep" : ""; },
  add(text, cls) {
    for (const t of String(text).split("\n")) this.lines.push({ t, c: cls || this.cls(t) });
    if (this.lines.length > this.max) this.lines.splice(0, this.lines.length - this.max + 2000);
    this.changed();
  },
  changed: throttle(() => R.emit("log"), 90),
  clear() { this.lines = []; R.emit("log"); },
};

/* ───────── toast ───────── */
R.toast = (msg, kind = "info", ms = 2600) => {
  const ic = kind === "ok" ? "check" : kind === "err" ? "alert" : "info";
  const t = h(`<div class="toast ${kind}" role="${kind === "err" ? "alert" : "status"}">${icon(ic)}<span>${esc(msg)}</span></div>`);
  $("#toasts").append(t);
  setTimeout(() => { t.classList.add("out"); setTimeout(() => t.remove(), 320); }, ms);
};

/* ───────── modal ───────── */
const modalStack = [];
R.modal = ({ title, body, actions = [], wide = false, onClose }) => new Promise(resolve => {
  const scrim = h(`<div class="scrim"><div class="modal ${wide ? "wide" : ""}" role="dialog" aria-modal="true" aria-label="${esc(title || "")}"><header><h2>${esc(title || "")}</h2><button class="btn icon sm ghost" data-x aria-label="${esc(R.t("common.close"))}" title="${esc(R.t("common.close"))}">${icon("x")}</button></header><div class="mb"></div>${actions.length ? "<footer></footer>" : ""}</div></div>`);
  const opener = document.activeElement;
  const mb = $(".mb", scrim);
  if (typeof body === "string") mb.innerHTML = body; else if (body) mb.append(body);
  let done = false;
  const close = v => {
    if (done) return; done = true;
    scrim.classList.remove("show");
    const i = modalStack.indexOf(entry); if (i >= 0) modalStack.splice(i, 1);
    setTimeout(() => scrim.remove(), 260);
    // Klavye kullanıcısı için odağı iletişim kutusunu açan öğeye geri ver.
    if (!modalStack.length && opener && opener.focus && document.contains(opener)) { try { opener.focus({ preventScroll: true }); } catch (e) { } }
    if (onClose) onClose(v);
    resolve(v);
  };
  const entry = { close };
  const foot = $("footer", scrim);
  actions.filter(Boolean).forEach(a => {
    const b = h(`<button class="btn ${a.kind || ""}">${a.icon ? icon(a.icon) : ""}<span>${esc(a.label)}</span></button>`);
    b.onclick = async () => {
      if (a.onClick) { const r = await a.onClick(close, b); if (r === false) return; if (r !== undefined) return close(r); }
      close(a.value);
    };
    foot.append(b);
  });
  $("[data-x]", scrim).onclick = () => close(null);
  scrim.addEventListener("pointerdown", e => { if (e.target === scrim) close(null); });
  document.body.append(scrim);
  modalStack.push(entry);
  requestAnimationFrame(() => scrim.classList.add("show"));
  const f = $("input,textarea", mb);
  setTimeout(() => { if (done) return; if (f) f.focus(); else if (kbdMode) { const b = $$("footer .btn", scrim).pop() || $("[data-x]", scrim); b && b.focus({ preventScroll: true }); } }, 80);
  entry.scrim = scrim;
});
R.closeTopModal = () => { const m = modalStack[modalStack.length - 1]; if (m) { m.close(null); return true; } return false; };
R.confirm = (title, text, ok, kind = "primary") => R.modal({ title, body: `<p>${esc(text)}</p>`, actions: [{ label: R.t("common.cancel"), value: false }, { label: ok || R.t("common.continue"), kind, value: true }] }).then(v => !!v);
R.prompt = (title, label, value = "", { mono = false, hint = "", validate } = {}) => {
  const body = h(`<div class="stack"><div class="field"><label>${esc(label)}</label><input class="plain ${mono ? "mono" : ""}" spellcheck="false" autocapitalize="off" autocomplete="off"></div>${hint ? `<div class="hint">${icon("info")}<div>${rich(hint)}</div></div>` : ""}<div class="perr" style="color:var(--err);font-size:12.5px"></div></div>`);
  const inp = $("input", body); inp.value = value;
  let submit;
  inp.addEventListener("keydown", e => { if (e.key === "Enter") { e.preventDefault(); submit && submit.click(); } });
  const p = R.modal({ title, body, actions: [{ label: R.t("common.cancel"), value: null }, {
    label: R.t("common.ok"), kind: "primary", onClick: async (close) => {
      if (validate) {
        try { const r = await validate(inp.value); if (r === false) return false; } catch (e) { $(".perr", body).textContent = e.message; return false; }
      }
      return inp.value;
    }
  }] });
  setTimeout(() => { submit = $$(".scrim footer .btn").pop(); inp.select(); }, 50);
  return p;
};

/* ───────── bağlam menüsü ───────── */
let openMenu = null;
R.menu = (items, at, title) => {
  R.closeMenu();
  const m = h(`<div class="menu" role="menu">${title ? `<div class="mh">${esc(title)}</div>` : ""}</div>`);
  items.forEach(it => {
    if (it === "-") return m.append(h("<hr>"));
    if (!it) return;
    const b = h(`<button role="menuitem" class="${it.danger ? "danger" : ""}">${icon(it.icon || "right")}<span>${esc(it.label)}</span>${it.kbd ? `<kbd>${esc(it.kbd)}</kbd>` : ""}</button>`);
    b.onclick = () => { R.closeMenu(); it.run(); };
    m.append(b);
  });
  document.body.append(m);
  const r = m.getBoundingClientRect(), W = innerWidth, H = innerHeight;
  let x = at ? at.x : (W - r.width) / 2, y = at ? at.y : (H - r.height) / 2;
  if (x + r.width > W - 8) x = W - r.width - 8;
  if (y + r.height > H - 8) y = Math.max(8, y - r.height);
  m.style.left = Math.max(8, x) + "px"; m.style.top = Math.max(8, y) + "px";
  openMenu = m;
  // Klavyeyle gezilebilsin: ilk öğeye odaklan, oklarla dolaş.
  const fb = $("button", m); if (fb && kbdMode) fb.focus({ preventScroll: true });
  m.addEventListener("keydown", e => {
    if (e.key !== "ArrowDown" && e.key !== "ArrowUp") return;
    e.preventDefault();
    const bs = $$("button", m), i = bs.indexOf(document.activeElement);
    const n = bs[(i + (e.key === "ArrowDown" ? 1 : bs.length - 1)) % bs.length]; if (n) n.focus();
  });
  setTimeout(() => document.addEventListener("pointerdown", outside, true), 0);
  return m;
};
function outside(e) { if (openMenu && !openMenu.contains(e.target)) R.closeMenu(); }
R.closeMenu = () => { if (openMenu) { openMenu.remove(); openMenu = null; document.removeEventListener("pointerdown", outside, true); return true; } return false; };

/* uzun basma + sağ tık */
R.onContext = (el, fn) => {
  el.addEventListener("contextmenu", e => { e.preventDefault(); fn(e, { x: e.clientX, y: e.clientY }); });
  let timer = null, sx = 0, sy = 0;
  el.addEventListener("touchstart", e => {
    const t = e.touches[0]; sx = t.clientX; sy = t.clientY;
    timer = setTimeout(() => { timer = null; navigator.vibrate && navigator.vibrate(12); fn(e, { x: sx, y: sy }); }, 480);
  }, { passive: true });
  const cancel = () => { if (timer) clearTimeout(timer); timer = null; };
  el.addEventListener("touchmove", e => { const t = e.touches[0]; if (Math.abs(t.clientX - sx) + Math.abs(t.clientY - sy) > 10) cancel(); }, { passive: true });
  el.addEventListener("touchend", cancel);
};

/* ───────── sanal liste ───────── */
class VList {
  constructor(el, { render, count = 0, onClick, onDbl, onContext, cls = "" }) {
    this.el = el; this.render = render; this.count = count; this.cur = -1;
    el.classList.add("vlist"); if (cls) el.classList.add(...cls.split(" "));
    el.innerHTML = `<div class="vin"><div class="vrows"></div></div>`;
    this.vin = el.firstChild; this.rows = this.vin.firstChild;
    this.rowH = parseFloat(getComputedStyle(document.documentElement).getPropertyValue("--row")) || 21;
    el.addEventListener("scroll", () => this.paint(), { passive: true });
    const idx = e => { const r = e.target.closest(".ln"); return r ? +r.dataset.i : -1; };
    if (onClick) this.rows.addEventListener("click", e => { const i = idx(e); if (i >= 0) onClick(i, e); });
    if (onDbl) this.rows.addEventListener("dblclick", e => { const i = idx(e); if (i >= 0) onDbl(i, e); });
    if (onContext) R.onContext(this.rows, (e, at) => { const i = idx(e); if (i >= 0) onContext(i, at, e); });
    new ResizeObserver(() => this.paint()).observe(el);
    VList.all.add(this);
  }
  // Kod yazı boyutu değişince satır yüksekliği de değişir: yeniden ölç (yoksa satırlar kayıyordu).
  remeasure() {
    const r = parseFloat(getComputedStyle(document.documentElement).getPropertyValue("--row")) || 21;
    if (r === this.rowH) return;
    const first = this.el.scrollTop / this.rowH;
    this.rowH = r; this.vin.style.height = this.count * r + "px"; this.el.scrollTop = first * r; this.paint(true);
  }
  set(count) { this.count = count; this.vin.style.height = count * this.rowH + "px"; this.paint(true); }
  refresh() { this.paint(true); }
  paint(force) {
    const top = this.el.scrollTop, H = this.el.clientHeight || 600;
    const a = Math.max(0, Math.floor(top / this.rowH) - 20), b = Math.min(this.count, Math.ceil((top + H) / this.rowH) + 20);
    if (!force && a === this.a && b === this.b) return;
    this.a = a; this.b = b;
    let html = "";
    for (let i = a; i < b; i++) html += this.render(i, i === this.cur);
    this.rows.style.transform = `translateY(${a * this.rowH}px)`;
    this.rows.innerHTML = html;
  }
  scrollTo(i, center = true) {
    const y = i * this.rowH, H = this.el.clientHeight;
    if (!center && y >= this.el.scrollTop && y + this.rowH <= this.el.scrollTop + H) return;
    this.el.scrollTop = Math.max(0, y - (center ? H / 2.6 : 0));
    this.paint(true);
  }
  setCur(i, scroll) { this.cur = i; if (scroll) this.scrollTo(i, false); this.paint(true); }
  flash(i) { requestAnimationFrame(() => { const r = this.rows.querySelector(`.ln[data-i="${i}"]`); if (r) r.classList.add("flash"); }); }
}
VList.all = new Set();
R.VList = VList;

/* ───────── segmentli seçici ───────── */
R.seg = (items, value, onChange) => {
  const el = h(`<div class="seg"><div class="thumb"></div></div>`);
  items.forEach(it => {
    const b = h(`<button data-v="${esc(it.v)}">${it.icon ? icon(it.icon) : ""}<span>${esc(it.label)}</span></button>`);
    b.onclick = () => { set(it.v); onChange && onChange(it.v); };
    el.append(b);
  });
  const thumb = $(".thumb", el);
  function set(v) {
    value = v;
    $$("button", el).forEach(b => b.classList.toggle("on", b.dataset.v === String(v)));
    const on = $(`button[data-v="${CSS.escape(String(v))}"]`, el);
    if (on) requestAnimationFrame(() => { thumb.style.left = on.offsetLeft + "px"; thumb.style.width = on.offsetWidth + "px"; });
  }
  new ResizeObserver(() => set(value)).observe(el);
  set(value);
  el.set = set;
  return el;
};

R.toggle = (label, sub, checked, onChange) => {
  const el = h(`<label class="toggle"><input type="checkbox"><span class="sw"></span><span class="tx"><b>${esc(label)}</b>${sub ? `<small>${esc(sub)}</small>` : ""}</span></label>`);
  const inp = $("input", el); inp.checked = !!checked;
  inp.onchange = () => onChange && onChange(inp.checked);
  el.input = inp;
  return el;
};

/* yol alanı + gözat */
R.pathField = ({ label, key, placeholder, pick, mono = true }) => {
  const el = h(`<div class="field"><label>${esc(label)}</label><div class="input">${icon(pick && pick.mode === "dir" ? "folder" : "file")}<input class="${mono ? "mono" : ""}" spellcheck="false" autocapitalize="off" autocomplete="off" placeholder="${esc(placeholder || "")}"><button class="btn sm" data-browse>${icon("search")}<span>${esc(R.t("common.browse"))}</span></button>${R.host.android && pick && pick.mode !== "dir" ? `<button class="btn sm icon" data-import title="${esc(R.t("common.importFromDevice"))}" aria-label="${esc(R.t("common.importFromDevice"))}">${icon("upl")}</button>` : ""}</div></div>`);
  const inp = $("input", el);
  const imp = $("[data-import]", el);
  if (imp) imp.onclick = async () => { const ps = await R.importFiles(false); if (ps[0]) { inp.value = ps[0]; R.setPath(key, ps[0]); } };
  inp.value = R.getPath(key);
  inp.addEventListener("change", () => R.setPath(key, inp.value.trim()));
  inp.addEventListener("input", debounce(() => R.setPath(key, inp.value.trim()), 300));
  R.on("paths", () => { if (document.activeElement !== inp) inp.value = R.getPath(key); });
  $("[data-browse]", el).onclick = async () => {
    const start = inp.value.trim() ? (pick.mode === "dir" ? inp.value.trim() : dirname(inp.value.trim())) : (pick.start ? pick.start() : "");
    const p = await R.pick({ ...pick, start, title: pick.title || label });
    if (p) { inp.value = p; R.setPath(key, p); }
  };
  el.value = () => inp.value.trim();
  return el;
};

/* ───────── gezinme ───────── */
R.page = (name, def) => { R.pages[name] = def; R.order.push(name); };
R.cur = null;
// Sayfayı göstermeden kur (ör. Hızlı İşlemler, Lua Lab belgelerine ve işlemlerine erişsin diye).
R.mountPage = name => {
  const p = R.pages[name]; if (!p) return null;
  if (!p.el) {
    p.el = h(`<section class="page ${p.fill ? "fill" : ""}" data-page="${name}"></section>`);
    $("#pages").append(p.el);
    p.mount(p.el);
  }
  return p;
};
R.go = (name, args) => {
  const p = R.mountPage(name); if (!p) return;
  // 3B geçiş: sıradaki konuma göre yön (ileri = sağdan, geri = soldan döner); eski sayfa derinliğe "leave" ile çekilir.
  if (R.cur && R.cur !== name) {
    const o = R.pages[R.cur];
    const dir = R.order.indexOf(name) >= R.order.indexOf(R.cur) ? 1 : -1;
    $("#pages").style.setProperty("--dir", dir);
    const oel = o.el;
    oel.classList.add("leave"); oel.classList.remove("on");
    clearTimeout(o._lv); o._lv = setTimeout(() => oel.classList.remove("leave"), 700);
    o.hide && o.hide();
  }
  clearTimeout(p._lv); p.el.classList.remove("leave");
  R.cur = name;
  store.set("page", name);
  // Aynı karede iki kez gezinilirse yalnızca son sayfa görünür kalsın.
  requestAnimationFrame(() => {
    if (R.cur !== name) return;
    $$("#pages > .page.on").forEach(x => { if (x !== p.el) x.classList.remove("on"); });
    p.el.classList.add("on");
  });
  $("#ptitle").textContent = R.tx(p.title);
  $("#psub").textContent = typeof p.sub === "function" ? p.sub() : (R.tx(p.sub) || "");
  const acts = $("#pactions"); acts.innerHTML = "";
  if (p.actions) p.actions(acts);
  $$("#nav button").forEach(b => { const on = b.dataset.p === name; b.classList.toggle("on", on); if (on) b.setAttribute("aria-current", "page"); else b.removeAttribute("aria-current"); });
  p.show && p.show(args);
};
R.setSub = t => { $("#psub").textContent = t; };
// Gezinme düğmeleri: masaüstünde tam etiket, telefonda sekme çubuğu için kısa etiket.
R.buildNav = () => {
  const nav = $("#nav");
  nav.innerHTML = "";
  R.order.forEach((name, i) => {
    const p = R.pages[name];
    if (p.nav === false) return;
    const full = R.tx(p.navLabel) || R.tx(p.title), short = R.tx(p.dockLabel) || full;
    const b = h(`<button data-p="${name}">${icon(p.icon)}<span class="lbl">${esc(full)}</span><span class="lbl-s">${esc(short)}</span>${i < 9 ? `<span class="kbd" aria-hidden="true">${String(i + 1).padStart(2, "0")}</span>` : ""}</button>`);
    b.onclick = () => R.go(name);
    nav.append(b);
  });
};

/* Telefon düzeni: dar, kısa ya da dikey tutulan (tablet dahil) ekranlarda kavisli başlık yerine
   ince üst çubuk ve sekme çubuğu kullanılır. Dikeyde sekmeler altta, yatayda solda. */
R.mobileQuery = matchMedia("(max-width: 640px), (max-height: 540px), (orientation: portrait) and (max-width: 1100px)");
R.isMobile = () => R.mobileQuery.matches;
function applyLayout() {
  const m = R.isMobile(), root = document.documentElement;
  root.classList.toggle("m", m);
  root.classList.toggle("m-l", m && innerWidth > innerHeight);
}
applyLayout();
R.mobileQuery.addEventListener("change", () => { applyLayout(); R.emit("layout"); });
addEventListener("resize", applyLayout);

/* Statik sohbet kabuğu metinleri (index.html'de sabit yazılmış): tepe çubuğu düğme
   başlıkları, gezinme aria etiketleri, ada başlığı. Açılışta ve her dil değişiminde uygulanır. */
R.applyChrome = () => {
  const set = (sel, attr, key) => { const el = $(sel); if (el) el.setAttribute(attr, R.t(key)); };
  const nav = $("#nav"); if (nav) nav.setAttribute("aria-label", R.t("chrome.navAria"));
  set("#btnPalette", "title", "chrome.palette"); set("#btnPalette", "aria-label", "chrome.palette");
  set("#btnMore", "title", "common.menu"); set("#btnMore", "aria-label", "common.menu");
  set("#island", "title", "chrome.openConsole");
  set("#islandStop", "title", "chrome.cancel"); set("#islandStop", "aria-label", "chrome.cancel");
  const txt = (sel, key) => { const el = $(sel); if (el) el.textContent = R.t(key); };
  txt("#brandSub", "brand.sub");
};

/* Başlık kavisi: pirinç kenarlı cam bant, başlığın canlı ölçüsünden hesaplanır.
   Uçlar yuvarlak kapakla ekranın İÇİNDE biter (kenardan taşmaz) ve alt kenar,
   sayfa çubuğunun içeriğine asla değmez. Boyut değişince yeniden çizilir. */
R.arc = (() => {
  const NS = "http://www.w3.org/2000/svg";
  let svg, glass, rail, raf = 0;
  const f = n => Math.round(n * 10) / 10;
  // kübik eğri: uçlar (x0,y) ve (x1,y), tepe noktası t=.5'te tam olarak yc'de
  const cub = (x0, x1, y, yc, k = .24) => { const c = (yc - .25 * y) / .75, w = x1 - x0; return `C${f(x0 + w * k)},${f(c)} ${f(x1 - w * k)},${f(c)} ${f(x1)},${f(y)}`; };
  // Sayfa çubuğu öğelerini alt kavise oturt: her öğe bulunduğu x'teki eğri yüksekliğine
  // kaldırılır ve eğrinin teğetine göre hafifçe döndürülür. İş adası gezinme plakasının
  // hemen altına, bandın ortasına yerleşir.
  function seat(sr, L, R_, yBe, yBc, navB) {
    const c = (yBc - .25 * yBe) / .75, w = R_ - L, x1 = L + w * .24, x2 = R_ - w * .24;
    const bx = t => { const u = 1 - t; return u * u * u * L + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * R_; };
    const by = t => { const u = 1 - t; return (u * u * u + t * t * t) * yBe + 3 * u * t * c; };
    const tAt = x => { let lo = 0, hi = 1; for (let i = 0; i < 22; i++) { const m = (lo + hi) / 2; if (bx(m) < x) lo = m; else hi = m; } return (lo + hi) / 2; };
    const items = [$("#ptitle"), $("#psub"), ...$$("#pactions > *"), $("#btnPalette"), $("#btnMore")].filter(Boolean);
    items.forEach(e => { e.style.translate = ""; e.style.rotate = ""; });
    const calm = document.documentElement.classList.contains("calm");
    const pos = items.map(e => { const r = e.getBoundingClientRect(); return r.width ? (r.left + r.right) / 2 - sr.left : null; });
    const rects = items.map(e => e.getBoundingClientRect());
    // engeller: gezinme plakası ve eğik kanatlar; kanadın alt kenarı eğimli bir doğru olarak ele alınır
    const obst = [$("#nav"), $(".rail .brand"), $("#railfoot")].filter(Boolean).map(e => ({ r: e.getBoundingClientRect(), k: Math.tan((parseFloat(e.style.rotate) || 0) * Math.PI / 180) })).filter(o => o.r.width);
    const lowAt = (o, x0, x1) => { const { r, k } = o; const a = Math.max(r.left, x0), b = Math.min(r.right, x1);
      return k >= 0 ? r.bottom - k * (r.right - b) : r.bottom + k * (a - r.left); };
    const yB = x => by(tAt(Math.min(R_, Math.max(L, x))));
    items.forEach((e, i) => {
      const x = pos[i]; if (x == null) return;
      const rc = rects[i], l = rc.left - sr.left, rr = rc.right - sr.left;
      let dy = 0; for (let j = 0; j <= 8; j++) dy = Math.min(dy, yB(l + (rr - l) * j / 8) - yBe);   // tüm genişlik boyunca alt kenarın altında kalsın
      for (const o of obst) if (rc.right > o.r.left && rc.left < o.r.right) dy = Math.max(dy, lowAt(o, rc.left, rc.right) + 2 - rc.top);  // gezinme plakasına / kanatlara değmesin
      const xc = Math.min(R_, Math.max(L, x)), t = tAt(xc);
      const t2 = Math.min(1, t + .002), t1 = Math.max(0, t - .002), ang = Math.atan2(by(t2) - by(t1), bx(t2) - bx(t1));
      if (Math.abs(dy) < .3) return;
      e.style.translate = `0 ${f(dy)}px`; if (!calm) e.style.rotate = `${(ang * 180 / Math.PI).toFixed(2)}deg`;
    });
    document.documentElement.style.setProperty("--island-top", `${f(sr.top + navB + 4)}px`);
  }
  // Üst eğri için: (L..R_) aralığında y(x). seatTop kanatları/gezinmeyi yerleştirir ve
  // gezinme plakasının ne kadar aşağı itildiğini döndürür (adanın yeri buna göre hesaplanır).
  function seatTop(sr, L, R_, yTe, yTc, gap, navB) {
    const c = (yTc - .25 * yTe) / .75, w = R_ - L, x1 = L + w * .24, x2 = R_ - w * .24;
    const bx = t => { const u = 1 - t; return u * u * u * L + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * R_; };
    const by = t => { const u = 1 - t; return (u * u * u + t * t * t) * yTe + 3 * u * t * c; };
    const tAt = x => { let lo = 0, hi = 1; for (let i = 0; i < 22; i++) { const m = (lo + hi) / 2; if (bx(m) < x) lo = m; else hi = m; } return (lo + hi) / 2; };
    const yAt = x => by(tAt(Math.min(R_, Math.max(L, x))));
    const slope = x => { const t = tAt(Math.min(R_, Math.max(L, x))), d = .002; const t1 = Math.max(0, t - d), t2 = Math.min(1, t + d); return (by(t2) - by(t1)) / ((bx(t2) - bx(t1)) || 1); };
    const els = [$(".rail .brand"), $("#railfoot"), $("#nav")];
    els.forEach(e => { if (e) { e.style.translate = ""; e.style.rotate = ""; e.style.scale = ""; } });
    const tbE = $(".topbar"), lim = tbE ? tbE.getBoundingClientRect().top - sr.top + 2 : Infinity;   // kanatlar sayfa çubuğu öğelerine inmez
    let navBottom = navB;
    els.forEach((e, i) => {
      if (!e) return; const r = e.getBoundingClientRect(); if (!r.width) return;
      const left = r.left - sr.left, right = r.right - sr.left, top = r.top - sr.top, cx = (left + right) / 2;
      const isNav = i === 2, k = isNav ? 0 : slope(cx), a = Math.atan(k);
      let need = -Infinity;
      for (let j = 0; j <= 12; j++) { const x = left + (right - left) * j / 12; need = Math.max(need, yAt(x) + gap - (top + k * (x - cx))); }
      if (isNav) { need = Math.max(0, need); navBottom = r.bottom - sr.top + need; }
      else {
        const h = r.height, half = (right - left) / 2;
        const low = top + need + Math.abs(k) * half + h;          // eğik kanadın en alt noktası
        if (low > lim) { const sc = Math.max(.7, 1 - (low - lim) / h); e.style.scale = String(sc.toFixed(3)); need -= h * (1 - sc) / 2; }
      }
      if (Math.abs(need) > .3) e.style.translate = `0 ${f(need)}px`;
      if (!isNav && Math.abs(a) > .002) e.style.rotate = `${(a * 180 / Math.PI).toFixed(2)}deg`;
    });
    return navBottom;
  }
  // Telefonda kavis çizilmez: yerleştirme sırasında verilen kaydırma/dönmeler geri alınır.
  function reset() {
    [".rail .brand", "#railfoot", "#nav", "#ptitle", "#psub", "#btnPalette", "#btnMore"].map(q => $(q)).concat($$("#pactions > *"))
      .forEach(e => { if (e) { e.style.translate = ""; e.style.rotate = ""; e.style.scale = ""; } });
    svg.innerHTML = ""; glass.style.clipPath = ""; svg.removeAttribute("data-band");
    ["--island-top", "--cap-pad"].forEach(v => document.documentElement.style.removeProperty(v));
  }
  function draw() {
    raf = 0;
    if (!svg || !rail.isConnected) return;
    if (R.isMobile()) return reset();
    const sr = svg.getBoundingClientRect(), W = sr.width, Hs = sr.height;
    if (W < 50 || Hs < 20) return;
    const H = rail.getBoundingClientRect().bottom - sr.top;        // başlık yüksekliği (--head-h)
    const cs = getComputedStyle(rail);
    const pl = parseFloat(cs.paddingLeft) || 16, pr = parseFloat(cs.paddingRight) || 16;
    // Bant, sayfa çubuğunu da içine alır: sayfa başlığı ve düğmeler kavisin alt dudağına oturur.
    const tb = $(".topbar"), nav = $("#nav");
    const tbB = tb ? tb.getBoundingClientRect().bottom - sr.top : Hs;
    let navB = nav ? nav.getBoundingClientRect().bottom - sr.top : H;
    const yTc = Math.max(1.5, H * .05), yTe = H * .34;           // üst kenar: tepe / uçlar
    let yBe = Math.max(tbB - 2, yTe + 10);                       // alt kenar uçlarda sayfa çubuğunun altı
    // Üst kanatlar (marka + çip paneli) ve gezinme plakası da kavise oturur: her biri
    // bandın üst çizgisinin hemen altına yerleştirilir ve kanatlar eğrinin teğetine göre döner.
    const gapT = Math.max(2.5, H * .03);
    const r = (yBe - yTe) / 2, rx = r * .5;                       // uç kapak: yarım elips
    const L = Math.max(3, pl * .42) + rx, R_ = W - Math.max(3, pr * .42) - rx;
    navB = seatTop(sr, L, R_, yTe, yTc, gapT, navB);
    const isl = $("#island"), ih = isl ? isl.offsetHeight : 0;  // iş adası bandın ortasına, gezinme plakasının altına oturur
    let yBc = Math.min(yBe - 2, Math.max(yBe - (yTe - yTc) * .46, navB + 4 + ih + 3));   // ortada yükselir ama adayı içine alır
    const top = `M${f(L)},${f(yTe)} ${cub(L, R_, yTe, yTc)}`;
    const band = `${top} A${f(rx)},${f(r)} 0 0 1 ${f(R_)},${f(yBe)} ${cub(R_, L, yBe, yBc)} A${f(rx)},${f(r)} 0 0 1 ${f(L)},${f(yTe)}Z`;
    const pin = (d) => `M${f(L)},${f(yTe + d)} ${cub(L, R_, yTe + d, yTc + d)}`;
    const pinB = `M${f(L)},${f(yBe - 3.5)} ${cub(L, R_, yBe - 3.5, yBc - 3.5)}`;
    const my = (yTe + yBe) / 2, rv = Math.max(2.2, Math.min(4, r * .14));
    const rivet = x => `<circle class="rivet" cx="${f(x)}" cy="${f(my)}" r="${f(rv)}"/><circle class="rivet-hi" cx="${f(x - rv * .35)}" cy="${f(my - rv * .35)}" r="${f(rv * .32)}"/>`;
    svg.setAttribute("viewBox", `0 0 ${f(W)} ${f(Hs)}`);
    svg.innerHTML =
      `<defs><linearGradient id="arcFill" x1="0" y1="0" x2="0" y2="1"><stop offset="0" class="f1"/><stop offset=".55" class="f2"/><stop offset="1" class="f3"/></linearGradient>` +
      `<linearGradient id="arcRim" x1="0" y1="0" x2="1" y2="0"><stop offset="0" class="r1"/><stop offset=".22" class="r2"/><stop offset=".5" class="r3"/><stop offset=".78" class="r4"/><stop offset="1" class="r5"/></linearGradient>` +
      `<radialGradient id="arcRivet" cx=".38" cy=".35" r=".75"><stop offset="0" class="v1"/><stop offset=".55" class="v2"/><stop offset="1" class="v3"/></radialGradient></defs>` +
      `<path class="band" d="${band}"/><path class="gloss" d="${pin(1.6)}"/><path class="pin" d="${pin(4.5)}"/><path class="pin" d="${pinB}"/>` +
      `<path class="rim" d="${band}"/><path class="sweep" pathLength="100" d="${top}"/>` + rivet(L) + rivet(R_);
    glass.style.clipPath = `path("${band}")`;
    svg.dataset.band = band;                                     // test/denetim için
    document.documentElement.style.setProperty("--cap-pad", `${f(Math.max(3, pl * .42) + rx * 1.05 + 4)}px`);
    seat(sr, L, R_, yBe, yBc, navB);
  }
  const sched = () => { if (!raf) raf = requestAnimationFrame(draw); };
  return {
    init() {
      rail = $(".rail"); svg = rail && $(".arc", rail); glass = rail && $(".arcglass", rail);
      if (!svg || !glass) return;
      const ro = new ResizeObserver(sched); ro.observe(rail); const tb = $(".topbar"); if (tb) ro.observe(tb);
      ["#ptitle", "#psub", "#pactions"].forEach(q => { const e = $(q); if (e) ro.observe(e); });
      new MutationObserver(sched).observe($("#pactions") || rail, { childList: true });
      addEventListener("resize", sched); R.on("layout", sched); sched();
    },
    redraw: sched,
  };
})();

/* Dili canlı değiştir: gezinme/dock yeniden çizilir, oluşturulmuş sayfalar atılır
   (geçerli olan hemen, diğerleri sonraki ziyarette yeniden çevrilir), geçerli sayfa
   yeniden kurulur. Toast/modal/menü/palet zaten R.t'yi çağırdığından bundan sonra
   otomatik olarak yeni dilde gelir. */
R.retranslate = () => {
  document.documentElement.lang = R.lang;
  if (!R.order.length) return;           // açılış öncesi çağrılırsa (sadece dil ayarı)
  R.buildNav();
  R.applyChrome();
  const cur = R.cur;
  // Durum taşıyan geçerli sayfa için yeniden açılış argümanları:
  let args;
  if (cur === "ida" && R.pages.ida && R.pages.ida.file) args = { open: R.pages.ida.file.path };
  // Lua Lab'in son düzenlemelerini kalıcılaştır ki yeniden kurulumda geri gelsin.
  if (R.pages.lab && R.pages.lab.el && typeof R.pages.lab.flush === "function") R.pages.lab.flush();
  R.order.forEach(name => { const p = R.pages[name]; if (p && p.el) { p.el.remove(); p.el = null; } });
  R.cur = null;
  R.go(cur || "home", args);
  R.emit("lang");
  R.emit("info");    // bilgi tabanlı parçaları (ray altlığı, ana sayfa, Hakkında) tazele
};

/* ───────── komut paleti ───────── */
R.cmd = c => R.cmds.push(c);
R.palette = () => {
  if ($(".palette")) return;
  const scrim = h(`<div class="scrim show" style="background:rgba(4,4,4,.45)"></div>`);
  const el = h(`<div class="palette"><div class="pin">${icon("search")}<input placeholder="${esc(R.t("palette.placeholder"))}" spellcheck="false" aria-label="${esc(R.t("palette.aria"))}"><kbd>Esc</kbd></div><div class="pl"></div></div>`);
  document.body.append(scrim, el);
  const inp = $("input", el), list = $(".pl", el);
  let sel = 0, shown = [];
  const close = () => { el.remove(); scrim.remove(); };
  scrim.onclick = close;
  const score = (q, s) => { s = s.toLocaleLowerCase("tr"); q = q.toLocaleLowerCase("tr"); if (!q) return 1; if (s.includes(q)) return 10 - s.indexOf(q) / 100; let i = 0; for (const c of s) if (c === q[i]) i++; return i === q.length ? 1 : 0; };
  const draw = () => {
    const q = inp.value.trim();
    const all = R.cmds.filter(c => !c.when || c.when());
    shown = all.map(c => ({ c, s: score(q, R.tx(c.label) + " " + (R.tx(c.hint) || "")) })).filter(x => x.s > 0).sort((a, b) => b.s - a.s).slice(0, 40).map(x => x.c);
    sel = Math.min(sel, Math.max(0, shown.length - 1));
    list.innerHTML = shown.map((c, i) => { const hint = R.tx(c.hint); return `<div class="pi ${i === sel ? "on" : ""}" data-i="${i}"><div class="pic">${icon(c.icon || "arrow")}</div><div><b>${esc(R.tx(c.label))}</b>${hint ? `<small>${esc(hint)}</small>` : ""}</div></div>`; }).join("") || `<div class="empty">${icon("search")}<div>${esc(R.t("palette.empty"))}</div></div>`;
  };
  const run = i => { const c = shown[i]; if (!c) return; close(); setTimeout(() => c.run(), 30); };
  list.onclick = e => { const it = e.target.closest(".pi"); if (it) run(+it.dataset.i); };
  inp.oninput = () => { sel = 0; draw(); };
  inp.onkeydown = e => {
    if (e.key === "ArrowDown") { sel = Math.min(shown.length - 1, sel + 1); draw(); e.preventDefault(); }
    else if (e.key === "ArrowUp") { sel = Math.max(0, sel - 1); draw(); e.preventDefault(); }
    else if (e.key === "Enter") run(sel);
    // Belge düzeyindeki Esc işleyicisine gitmesin: yoksa paletin altındaki iletişim kutusu da kapanıyordu.
    else if (e.key === "Escape") { e.stopPropagation(); close(); }
  };
  draw(); inp.focus();
  R._closePalette = close;
};

/* ───────── dosya seçici ───────── */
const FT = { lua: "lua", luac: "lua", luab: "lua", lub: "lua", lhc: "lhc", json: "json", txt: "file", log: "file" };
// "x.constructor" ya da "x.__proto__" gibi dosya adları Object.prototype'a ulaşmasın.
R.ftype = name => { const e = extOf(name); return own(FT, e) ? FT[e] : ""; };
const FICON = { lua: "code", lhc: "lock", json: "braces" };
R.ficon = (name, dir) => { if (dir) return "folder"; const t = R.ftype(name); return own(FICON, t) ? FICON[t] : "file"; };

class Browser {
  constructor(el, { mode = "any", exts, onPick, onOpen, onContext, filters = false }) {
    this.el = el; this.mode = mode; this.exts = exts; this.onPick = onPick; this.onOpen = onOpen; this.onContext = onContext;
    this.filter = "all"; this.sel = null; this.path = "";
    el.classList.add("browser");
    el.innerHTML = `<div class="roots"></div>${filters ? `<div class="filters" style="margin-bottom:10px"></div>` : ""}<div class="crumbs"></div><div class="flist"></div>`;
    this.list = $(".flist", el);
    if (filters) {
      const fl = $(".filters", el);
      [["all", R.t("browser.all")], ["lua", R.t("browser.lua")], ["lhc", R.t("browser.capsule")], ["json", R.t("browser.json")]].forEach(([v, l]) => {
        const b = h(`<button data-v="${v}" class="${v === "all" ? "on" : ""}">${l}</button>`);
        b.onclick = () => { this.filter = v; $$("button", fl).forEach(x => x.classList.toggle("on", x === b)); this.draw(); };
        fl.append(b);
      });
    }
    this.list.addEventListener("click", e => {
      const it = e.target.closest(".fi"); if (!it) return;
      const ent = this.shown[+it.dataset.i];
      if (e.target.closest(".more")) return this.ctx(ent, e);
      if (ent.up) return this.load(this.parent);
      if (ent.dir) return this.load(joinp(this.path, ent.name));
      this.sel = joinp(this.path, ent.name);
      $$(".fi", this.list).forEach(x => x.classList.toggle("sel", x === it));
      if (this.onOpen) this.onOpen(this.sel, ent);
    });
    // Klavye: odaklanan satırda Enter = dokunma, Shift+F10/menü tuşu = bağlam menüsü
    this.list.addEventListener("keydown", e => {
      const it = e.target.closest && e.target.closest(".fi"); if (!it) return;
      if (e.key === "Enter" || e.key === " ") { e.preventDefault(); it.click(); }
      else if (e.key === "ContextMenu" || (e.shiftKey && e.key === "F10")) { e.preventDefault(); const r = it.getBoundingClientRect(); this.ctx(this.shown[+it.dataset.i], { x: r.left + 40, y: r.bottom }); }
    });
    this.list.addEventListener("dblclick", e => {
      const it = e.target.closest(".fi"); if (!it) return;
      const ent = this.shown[+it.dataset.i];
      if (!ent.dir && !ent.up && this.onPick) this.onPick(joinp(this.path, ent.name));
    });
    R.onContext(this.list, (e, at) => { const it = e.target.closest(".fi"); if (it) this.ctx(this.shown[+it.dataset.i], at); });
    this.roots();
  }
  ctx(ent, at) {
    if (!ent || ent.up || !this.onContext) return;
    this.onContext(joinp(this.path, ent.name), ent, at.clientX != null ? { x: at.clientX, y: at.clientY } : at);
  }
  async roots() {
    try {
      const r = await R.host.call("fs.roots");
      const box = $(".roots", this.el); box.innerHTML = "";
      r.roots.forEach(x => { const b = h(`<button>${icon(x.icon || "folder")}<span>${esc(x.label)}</span></button>`); b.onclick = () => this.load(x.path); box.append(b); });
    } catch (e) { }
  }
  async load(p) {
    try {
      const r = await R.host.call("fs.list", { path: p || R.home() });
      this.path = r.path; this.parent = r.parent; this.entries = r.entries;
      this.draw();
      this.el.dispatchEvent(new CustomEvent("cd", { detail: this.path }));
    } catch (e) {
      this.list.innerHTML = `<div class="empty">${icon("alert")}<div>${esc(e.message)}</div>${!p || p === R.home() ? "" : `<button class="btn sm" data-home>${esc(R.t("browser.backToProject"))}</button>`}</div>`;
      const b = $("[data-home]", this.list); if (b) b.onclick = () => this.load(R.home());
    }
  }
  draw() {
    const cr = $(".crumbs", this.el); cr.innerHTML = "";
    const parts = this.path.split("/").filter(Boolean);
    const root = this.path.startsWith("/") ? "/" : "";
    const mk = (label, p) => { const b = h(`<button>${esc(label)}</button>`); b.onclick = () => this.load(p); return b; };
    cr.append(mk(root || parts[0] || "/", root || parts[0]));
    let acc = root;
    parts.forEach((pt, i) => { if (!root && i === 0) { acc = pt; return; } acc = joinp(acc, pt); cr.append(h(`<i>›</i>`), mk(pt, acc)); });
    setTimeout(() => cr.scrollLeft = 1e6, 0);
    let ents = (this.entries || []).slice().sort((a, b) => (b.dir - a.dir) || a.name.localeCompare(b.name, "tr", { numeric: true }));
    if (this.filter !== "all") ents = ents.filter(e => e.dir || R.ftype(e.name) === this.filter);
    if (this.exts) ents = ents.filter(e => e.dir || this.exts.some(x => e.name.toLowerCase().endsWith(x)));
    if (this.mode === "dir") ents = ents.filter(e => e.dir);
    this.shown = (this.parent ? [{ up: true, name: "..", dir: true }] : []).concat(ents);
    this.list.innerHTML = this.shown.map((e, i) => {
      const t = R.ftype(e.name);
      return `<div tabindex="0" class="fi ${e.dir ? "dir" : ""} ${t ? "t-" + t : ""}" data-i="${i}"><div class="fic">${icon(e.up ? "up" : R.ficon(e.name, e.dir))}</div><div class="fn"><b>${esc(e.up ? R.t("browser.parent") : e.name)}</b><small>${e.up ? esc(this.parent) : e.dir ? esc(R.t("browser.folder")) : human(e.size) + " · " + new Date(e.mtime).toLocaleString(R.locale(), { dateStyle: "short", timeStyle: "short" })}</small></div>${!e.up && this.onContext ? `<button class="btn icon xs ghost more" aria-label="${esc(e.name)}">${icon("more")}</button>` : ""}</div>`;
    }).join("") || `<div class="empty">${icon("folder")}<div>${esc(R.t("browser.empty"))}</div></div>`;
  }
}
R.Browser = Browser;

R.pick = ({ mode = "file", exts, title, start } = {}) => new Promise(resolve => {
  title = title || R.t("pick.title");
  const body = h(`<div style="height:min(56vh,520px);display:flex;flex-direction:column"></div>`);
  let chosen = null, resolved = false;
  const fin = v => { if (!resolved) { resolved = true; resolve(v); } };
  // Başka klasöre geçince önceki klasörde seçilen dosya "Seç" ile dönmesin.
  body.addEventListener("cd", () => { chosen = null; if (okBtn && mode === "file") okBtn.disabled = true; });
  const br = new Browser(body, {
    mode: mode === "dir" ? "dir" : "any", exts,
    onOpen: p => { chosen = p; okBtn && (okBtn.disabled = false); },
    onPick: p => { fin(p); R.closeTopModal(); },
  });
  let okBtn;
  R.modal({
    title, body, wide: true, actions: [
      R.host.android && mode !== "dir" ? { label: R.t("common.importFromDevice"), icon: "upl", onClick: async () => { const ps = await R.importFiles(false); return ps[0] || false; } } : null,
      { label: R.t("common.cancel"), value: null },
      { label: mode === "dir" ? R.t("pick.dir") : mode === "any" ? R.t("pick.any") : R.t("common.select"), kind: "primary", icon: "check", onClick: () => mode === "dir" ? br.path : mode === "any" ? (chosen || br.path) : (chosen || false) },
    ], onClose: v => fin(v || null),
  });
  setTimeout(() => { okBtn = $$(".scrim footer .btn").pop(); if (mode === "file" && okBtn) okBtn.disabled = true; }, 30);
  br.load(start || R.home());
});

/* ───────── metin / hex görüntüleyici ───────── */
R.viewFile = async path => {
  try {
    const r = await R.host.call("fs.read", { path, max: 1 << 20 });
    const box = h(`<div style="position:relative;height:min(62vh,600px);border:1px solid var(--rule);overflow:hidden"></div>`);
    let lines;
    if (r.binary) {
      const bin = atob(r.b64); lines = [];
      for (let o = 0; o < bin.length; o += 16) {
        let hx = "", asc = "";
        for (let i = 0; i < 16 && o + i < bin.length; i++) { const c = bin.charCodeAt(o + i); hx += (i ? " " : "") + c.toString(16).padStart(2, "0"); asc += c >= 32 && c < 127 ? bin[o + i] : "."; }
        lines.push(`<span class="ha">${o.toString(16).padStart(8, "0")}</span>  <span class="hx">${hx.padEnd(47)}</span>  <span class="hasc">${esc(asc)}</span>`);
      }
    } else {
      const ed = R.highlight ? R.highlight : esc;
      const isLua = /\.lua$/i.test(path);
      lines = r.text.split("\n").map(l => isLua ? ed(l) : esc(l));
    }
    const vl = new VList(box, { cls: r.binary ? "hexv" : "", render: i => `<div class="ln" data-i="${i}">${lines[i] || " "}</div>` });
    vl.set(lines.length);
    R.modal({ title: base(path), wide: true, body: box, actions: [
      { label: R.t("common.copyPath"), icon: "copy", onClick: () => { R.copy(path); return false; } },
      { label: R.t("common.close"), kind: "primary", value: true },
    ] });
    if (r.truncated) R.toast(R.t("view.truncated"), "info");
  } catch (e) { R.toast(e.message, "err"); }
};

R.copy = text => {
  R.host.call("copy", { text }).catch(() => { });
  if (!R.host.android && navigator.clipboard) navigator.clipboard.writeText(text).catch(() => { });
  R.toast(R.t("common.copied"), "ok", 1500);
};
R.share = path => {
  if (R.host.android) return R.host.call("share", { path }).catch(e => R.toast(e.message, "err"));
  const a = document.createElement("a"); a.href = "download?path=" + encodeURIComponent(path); a.download = base(path); a.click();
};

/* ───────── dinamik ada ile iş sarmalayıcı ─────────
   Lua motoru işlemleri (derle / incele / decompile) hızlıdır: çok süreçli, ilerlemeli bir iş
   makinesi yerine, tek bir söz (promise) etrafında dinamik adayı çalıştırırız.
   Çalışırken ada "indet" (belirsiz) döner, bitince başarı/başarısızlık gösterir. */
R.islandRun = (title, fn, { doneMsg } = {}) => {
  doneMsg = doneMsg || R.t("common.done");
  island.start(title);
  R.emit("busy", true);
  const done = (ok, msg) => { island.done(ok, msg); R.emit("busy", false); };
  let p;
  try { p = Promise.resolve(fn()); } catch (e) { done(false, e.message); return Promise.reject(e); }
  return p.then(
    v => { done(true, typeof v === "string" ? v : doneMsg); return v; },
    e => { done(false, (e && e.message) || R.t("common.error")); throw e; }
  );
};

/* Depolama Erişim Çerçevesi (Android): içe ve dışa aktarma */
R.importFiles = async (multiple = false) => {
  try {
    const r = await R.host.call("saf.import", { multiple });
    if (r.paths.length) R.toast(r.paths.length === 1 ? R.t("io.importedOne", { name: R.util.base(r.paths[0]) }) : R.t("io.importedMany", { n: r.paths.length }), "ok");
    return r.paths;
  } catch (e) { R.toast(e.message, "err"); return []; }
};
R.exportFile = async path => {
  try {
    const r = await R.host.call("saf.export", { path });
    if (r.saved) R.toast(R.t("io.saved", { name: R.util.base(path) }), "ok");
  } catch (e) { R.toast(e.message, "err"); }
};

/* Kenardan kenara: Android sistem çubuklarının boşlukları CSS değişkenlerine */
window.__insets = ins => {
  if (!ins) return;
  const st = document.documentElement.style;
  st.setProperty("--safe-t", (ins.t || 0) + "px"); st.setProperty("--safe-r", (ins.r || 0) + "px");
  st.setProperty("--safe-b", (ins.b || 0) + "px"); st.setProperty("--safe-l", (ins.l || 0) + "px");
  document.documentElement.classList.toggle("kb", !!ins.ime);
};

/* dinamik ada */
const island = R.island = {
  el: null, hideT: null,
  init() {
    this.el = $("#island");
    // Lua motoru işlemleri hızlı ve iptal edilemez: ada yalnızca durum gösterir, dokununca Konsol'u açar.
    $("#islandStop").hidden = true;
    this.el.addEventListener("click", () => { R.go("logs", this.el.classList.contains("err") ? { flt: "l-err" } : { flt: "all" }); });
  },
  set(title, sub, pct, cls) {
    const el = this.el;
    el.className = "island show " + (cls || "");
    $(".txt b", el).textContent = title; $(".txt small", el).textContent = sub || "";
    $(".pct", el).textContent = pct == null ? "" : pct + "%";
    if (pct != null) el.style.setProperty("--p", pct);
  },
  start(title) { clearTimeout(this.hideT); this.title = title; this.set(title, R.t("common.running"), null, "indet"); $("#islandStop").hidden = true; $(".ring use", this.el).setAttribute("href", "#i-zap"); },
  progress(n, total, stage, post) {
    const pct = total > 0 ? Math.floor(100 * n / total) : null;
    this.set(this.title + (stage ? " · " + stage : ""), post || (total ? `${n}/${total}` : ""), pct, pct == null ? "indet" : "");
  },
  done(ok, msg) {
    $("#islandStop").hidden = true;
    $(".ring use", this.el).setAttribute("href", ok ? "#i-check" : "#i-x");
    this.set(this.title, msg || "", null, ok ? "ok" : "err");
    this.hideT = setTimeout(() => this.el.classList.remove("show"), ok ? 3200 : 6000);
  },
};

/* ───────── klavye ───────── */
document.addEventListener("keydown", e => {
  const typing = /^(INPUT|TEXTAREA|SELECT)$/.test(document.activeElement.tagName);
  if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "k") { e.preventDefault(); R.palette(); return; }
  if (e.key === "Escape") { if ($(".palette")) return R._closePalette(); if (R.closeMenu()) return; if (R.closeTopModal()) return; }
  if (!typing && e.altKey && /^[1-9]$/.test(e.key)) { const navs = R.order.filter(n => R.pages[n].nav !== false); const n = navs[+e.key - 1]; if (n) { R.go(n); e.preventDefault(); } return; }
  if ($(".scrim") || $(".menu") || $(".palette")) return;  // açık iletişim kutusu/menü varken sayfa kısayolları çalışmasın
  const p = R.pages[R.cur]; if (p && p.key) p.key(e, typing);
});
/* Android geri tuşu */
window.__back = () => {
  if ($(".palette")) { R._closePalette(); return true; }
  if (R.closeMenu()) return true;
  if (R.closeTopModal()) return true;
  const p = R.pages[R.cur];
  if (p && typeof p.back === "function" && p.back()) return true;
  if (R.cur !== "home") { R.go("home"); return true; }
  return false;
};
