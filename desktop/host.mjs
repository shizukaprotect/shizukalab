#!/usr/bin/env node
// ShizukaProtect — masaüstü köprüsü.
// Android uygulamasıyla aynı arayüzü (android/app/src/main/assets/ui) tarayıcıda açar ve
// yerel `shizuka` motorunu çalıştırır: engine ops (Lua Lab) ve `serve` (İnceleme).
// Bağımlılık yok: Node 18+.
//
//   node desktop/host.mjs [--port 7791] [--home ~/ShizukaProtect] [--engine yol] [--open]

import http from "node:http";
import fs from "node:fs";
import fsp from "node:fs/promises";
import path from "node:path";
import os from "node:os";
import { spawn, execFile } from "node:child_process";
import { fileURLToPath } from "node:url";
import readline from "node:readline";

const HERE = path.dirname(fileURLToPath(import.meta.url));
const ROOT = path.resolve(HERE, "..");
const UI = path.join(ROOT, "android/app/src/main/assets/ui");

const argv = process.argv.slice(2);
const opt = (k, d) => { const i = argv.indexOf(k); return i >= 0 && argv[i + 1] ? argv[i + 1] : d; };
const PORT = +opt("--port", process.env.PORT || 7791);
let HOME = path.resolve(opt("--home", process.env.SHIZUKA_HOME || path.join(os.homedir(), "ShizukaProtect")));

function findEngine() {
  const given = opt("--engine");
  if (given) return path.resolve(given);
  const names = ["shizuka", "shizuka.exe"];
  const cands = [];
  for (const n of names) {
    for (const b of ["build", "build/Release", "dist"]) cands.push(path.join(ROOT, b, n));
    cands.push(path.join(HERE, n));
  }
  return cands.find(p => fs.existsSync(p)) || path.join(ROOT, "build", "shizuka");
}
const ENGINE = findEngine();

fs.mkdirSync(HOME, { recursive: true });

// ---------- olaylar (SSE) ----------
const clients = new Set();
function emit(ev) {
  const s = `data: ${JSON.stringify(ev)}\n\n`;
  for (const c of clients) c.write(s);
}

// ---------- engine op çağrısı (string-in / JSON-out) ----------
// shizuka <op> <name> <optsJson>  (dosya baytları stdin'de, JSON sonucu stdout'ta)
function engineCall(op, name, data, opts) {
  return new Promise((res, rej) => {
    const p = execFile(ENGINE, [op, name || "", JSON.stringify(opts || {})],
      { maxBuffer: 256 << 20, encoding: "buffer" }, (err, out) => {
        if (err && !out?.length) return rej(new Error("Motor çalıştırılamadı: " + err.message));
        try { res(JSON.parse(out.toString("utf8"))); } catch (e) { rej(new Error("Motor yanıtı okunamadı")); }
      });
    p.stdin.on("error", () => { });
    p.stdin.end(op === "status" ? undefined : (data || Buffer.alloc(0)));
  });
}

// ---------- İnceleme oturumu (shizuka serve) ----------
// Kalıcı alt süreç; satır başına bir JSON istek/yanıt.
let serve = null;
function ensureServe() {
  if (serve && !serve.dead) return serve;
  const p = spawn(ENGINE, ["serve"], { env: { ...process.env, NO_COLOR: "1", SHIZUKA_HOME: HOME }, stdio: ["pipe", "pipe", "ignore"] });
  const s = { p, next: 1, wait: new Map(), dead: false };
  readline.createInterface({ input: p.stdout }).on("line", line => {
    if (!line.trim()) return;
    let r; try { r = JSON.parse(line); } catch { return; }
    const w = s.wait.get(r.id); if (!w) return;
    s.wait.delete(r.id);
    r.ok ? w.res(r.result || {}) : w.rej(new Error(r.error || "hata"));
  });
  p.on("close", () => { s.dead = true; for (const w of s.wait.values()) w.rej(new Error("motor beklenmedik şekilde kapandı")); s.wait.clear(); });
  p.on("error", () => { s.dead = true; });
  serve = s;
  return s;
}
function ida(params) {
  const s = ensureServe();
  const id = s.next++;
  return new Promise((res, rej) => {
    s.wait.set(id, { res, rej });
    try { s.p.stdin.write(JSON.stringify({ ...params, id }) + "\n"); }
    catch (e) { s.wait.delete(id); rej(new Error("motor yazılamadı")); }
  });
}

// ---------- Lua Lab (engine ops + çıktı dosyalarını yaz) ----------
function cleanRel(n) {
  return String(n).replace(/\\/g, "/").split("/").filter(p => p && p !== "." && p !== ".." && !p.includes(":")).join("/") || "dosya";
}
async function uniquePath(p) {
  if (!fs.existsSync(p)) return p;
  const ext = path.extname(p), base = p.slice(0, p.length - ext.length);
  for (let i = 1; ; i++) { const c = `${base} (${i})${ext}`; if (!fs.existsSync(c)) return c; }
}
async function lua(params) {
  let data = Buffer.alloc(0), name = params.name || "";
  if (params.path) { data = await fsp.readFile(params.path); name = name || path.basename(params.path); }
  else if (params.text != null) data = Buffer.from(params.text, "utf8");
  else if (params.b64) data = Buffer.from(params.b64, "base64");
  const r = await engineCall(params.op, name, data, params.opts);
  if (Array.isArray(r.outputs)) {
    const saved = [];
    for (const o of r.outputs) {
      const rel = cleanRel(o.name);
      // Alt klasör adı da motordan gelir: "../" ile lualab/ dışına yazılamasın.
      const sub = o.sub ? cleanRel(o.sub) : "";
      const dst = await uniquePath(path.join(HOME, "lualab", sub, rel));
      await fsp.mkdir(path.dirname(dst), { recursive: true });
      const buf = Buffer.from(o.data, "base64");
      await fsp.writeFile(dst, buf);
      saved.push({ name: path.basename(dst), sub, path: dst, size: buf.length });
    }
    r.outputs = saved;
  }
  return r;
}

// ---------- dosya sistemi ----------
async function list(p) {
  const dir = path.resolve(p || HOME);
  const ents = await fsp.readdir(dir, { withFileTypes: true });
  const out = [];
  for (const e of ents) {
    if (e.name === "." || e.name === "..") continue;
    let st = null; try { st = await fsp.stat(path.join(dir, e.name)); } catch { continue; }
    out.push({ name: e.name, dir: st.isDirectory(), size: st.size, mtime: st.mtimeMs });
  }
  return { path: dir, parent: path.dirname(dir) === dir ? null : path.dirname(dir), entries: out };
}
function roots() {
  return [
    { label: "Proje", path: HOME, icon: "home" },
    { label: "Ev klasörü", path: os.homedir(), icon: "user" },
    { label: "İndirilenler", path: path.join(os.homedir(), "Downloads"), icon: "download" },
    { label: "Kök", path: path.parse(HOME).root, icon: "drive" },
  ].filter(r => fs.existsSync(r.path));
}
// Metni çöz: UTF-16 (BOM), UTF-8 (BOM'lu ya da değil), geçersiz UTF-8 ise Windows-1254 (Türkçe).
function decodeText(buf, truncated) {
  if (buf.length >= 2 && ((buf[0] === 0xff && buf[1] === 0xfe) || (buf[0] === 0xfe && buf[1] === 0xff))) {
    const enc = buf[0] === 0xff ? "utf-16le" : "utf-16be";
    let body = buf.subarray(2); if (body.length % 2) body = body.subarray(0, body.length - 1);
    return { text: new TextDecoder(enc).decode(body), encoding: enc };
  }
  let body = buf, bom = false;
  if (buf.length >= 3 && buf[0] === 0xef && buf[1] === 0xbb && buf[2] === 0xbf) { body = buf.subarray(3); bom = true; }
  // Kesilmiş dosyada son karakter yarım kalmış olabilir: sondaki eksik baytları at.
  if (truncated) { let e = body.length, k = 0; while (k < 3 && e - k - 1 >= 0 && (body[e - k - 1] & 0xc0) === 0x80) k++; if (e - k - 1 >= 0 && body[e - k - 1] >= 0xc0) body = body.subarray(0, e - k - 1); }
  try { return { text: new TextDecoder("utf-8", { fatal: true }).decode(body), encoding: bom ? "utf-8-bom" : "utf-8" }; }
  catch { }
  try { return { text: new TextDecoder("windows-1254").decode(body), encoding: "windows-1254" }; }
  catch { return { text: new TextDecoder("latin1").decode(body), encoding: "latin1" }; }
}
function isUtf16(buf) { return buf.length >= 2 && ((buf[0] === 0xff && buf[1] === 0xfe) || (buf[0] === 0xfe && buf[1] === 0xff)); }
async function readFile(p, max = 2 << 20) {
  if (!p) throw new Error("Dosya yolu verilmedi");
  let st;
  try { st = await fsp.stat(p); } catch { throw new Error("Dosya bulunamadı: " + p); }
  if (st.isDirectory()) throw new Error("Bu bir klasör, dosya değil: " + p);
  const len = Math.min(st.size, Math.max(0, +max || 0) || (2 << 20));
  const buf = Buffer.alloc(len);
  const fd = await fsp.open(p, "r");
  try { let off = 0; while (off < len) { const { bytesRead } = await fd.read(buf, off, len - off, off); if (!bytesRead) break; off += bytesRead; } }
  finally { await fd.close(); }
  const truncated = st.size > len;
  const lua = buf.subarray(0, 4).toString("latin1") === "\x1bLua";
  const capsule = buf.subarray(0, 7).toString("latin1") === "SHZCAPS";
  const binary = lua || capsule || (!isUtf16(buf) && buf.includes(0));
  const t = binary ? null : decodeText(buf, truncated);
  return { path: p, size: st.size, truncated, binary, text: t ? t.text : null, encoding: t ? t.encoding : null, b64: binary ? buf.toString("base64") : null };
}
const MAX_WRITE = 64 << 20;  // fs.write guard: a Lua source over 64 MB is a mistake or an attack
async function writeFile(p, text, backup) {
  if (typeof text !== "string" || Buffer.byteLength(text) > MAX_WRITE) throw new Error("yazılacak içerik geçersiz ya da çok büyük");
  if (backup && fs.existsSync(p)) {
    const bdir = path.join(HOME, "backup");
    await fsp.mkdir(bdir, { recursive: true });
    const stamp = new Date().toISOString().replace(/[-:]/g, "").replace("T", "_").slice(0, 15);
    await fsp.copyFile(p, path.join(bdir, `${stamp}_${path.basename(p)}`));
  }
  await fsp.mkdir(path.dirname(p), { recursive: true });
  await fsp.writeFile(p, text, "utf8");
  return { path: p, size: Buffer.byteLength(text) };
}

// ---------- yöntemler ----------
let VERSION = "1.0.0";
const methods = {
  async info() {
    let luaStatus = null; try { luaStatus = await engineCall("status", "", null, {}); } catch { }
    if (luaStatus && luaStatus.version) VERSION = luaStatus.version;
    return {
      app: "ShizukaProtect", version: VERSION, platform: "desktop", home: HOME, access: true,
      engine: { ok: !!luaStatus, path: ENGINE }, lua: luaStatus,
    };
  },
  async setHome({ path: p }) {
    if (!p) throw new Error("Klasör yolu verilmedi");
    const next = path.resolve(p);
    fs.mkdirSync(next, { recursive: true });
    if (!fs.statSync(next).isDirectory()) throw new Error("Bu bir klasör değil: " + next);
    HOME = next;  // yalnızca başarılı olursa değiştir
    if (serve) { serve.p.kill(); serve = null; }  // İnceleme oturumu yeni home ile yeniden kurulur
    emit({ type: "home", home: HOME });
    return { home: HOME };
  },
  async requestAccess() { return { access: true }; },
  "fs.list": ({ path: p }) => list(p),
  "fs.roots": async () => ({ roots: roots() }),
  "fs.read": ({ path: p, max }) => readFile(p, max),
  "fs.write": ({ path: p, text, backup }) => writeFile(p, text, backup),
  "fs.exists": async ({ path: p }) => ({ exists: fs.existsSync(p), dir: fs.existsSync(p) && fs.statSync(p).isDirectory() }),
  ida: params => ida(params),
  lua: params => lua(params),
  // Masaüstünde pano/paylaşım tarayıcı tarafında; köprü tarafı sessiz başarı döner.
  async copy() { return {}; },
  async share({ path: p }) { return { path: p }; },
  async reveal({ path: p, url }) { return { path: p, url }; },
};

// ---------- HTTP ----------
const MIME = { ".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".css": "text/css; charset=utf-8",
  ".svg": "image/svg+xml", ".png": "image/png", ".woff": "font/woff", ".woff2": "font/woff2", ".json": "application/json", ".mp4": "video/mp4", ".jpg": "image/jpeg", ".txt": "text/plain; charset=utf-8" };

// Yalnızca bu makinedeki kendi arayüzümüz konuşabilsin: başka bir web sitesi (CSRF) ya da DNS rebinding
// ile gelen istekler reddedilir.
function trusted(req) {
  const host = String(req.headers.host || "").toLowerCase();
  const okHost = host === `127.0.0.1:${PORT}` || host === `localhost:${PORT}`;
  const o = req.headers.origin;
  const okOrigin = !o || o === `http://127.0.0.1:${PORT}` || o === `http://localhost:${PORT}`;
  // Tarayıcı başka bir siteden gelen gezinmeyi/gömmeyi bildirir: Origin göndermeyen GET isteklerini de
  // yalnızca kendi arayüzümüzden (ya da adres çubuğundan) kabul et.
  const site = req.headers["sec-fetch-site"];
  const okSite = !site || site === "same-origin" || site === "none";
  return okHost && okOrigin && okSite;
}
const MAX_BODY = 256 << 20;  // Lua Lab 16 MB dosyayı base64 ile yollar; bunun çok üstü bir hata ya da saldırıdır
const SEC = { "x-content-type-options": "nosniff", "referrer-policy": "no-referrer", "x-frame-options": "DENY", "cross-origin-resource-policy": "same-origin" };
function asciiName(n) { return n.replace(/[^\x20-\x7e]|["\\]/g, "_"); }

async function handle(req, res) {
  for (const [k, v] of Object.entries(SEC)) res.setHeader(k, v);
  if (!trusted(req)) { res.writeHead(403, { "content-type": "text/plain; charset=utf-8" }); return res.end("yasak"); }
  const url = new URL(req.url, "http://x");
  if (url.pathname === "/api") {
    if (req.method !== "POST") { res.writeHead(405, { allow: "POST" }); return res.end(); }
    // Parçaları bayt olarak topla: UTF-8 karakteri iki parçaya bölünürse metin bozulmasın.
    const chunks = []; let size = 0;
    for await (const ch of req) {
      size += ch.length;
      if (size > MAX_BODY) { res.writeHead(413, { "content-type": "text/plain; charset=utf-8", connection: "close" }); res.end("istek çok büyük"); req.destroy(); return; }
      chunks.push(ch);
    }
    let out;
    try {
      const msg = JSON.parse(Buffer.concat(chunks).toString("utf8"));
      const method = msg && msg.method, params = msg && msg.params;
      if (typeof method !== "string" || !Object.hasOwn(methods, method)) throw new Error("bilinmeyen yöntem: " + String(method).slice(0, 60));
      if (params != null && (typeof params !== "object" || Array.isArray(params))) throw new Error("geçersiz parametreler");
      out = { ok: true, result: await methods[method](params || {}) };
    } catch (e) { out = { ok: false, error: (e && e.message) || String(e) }; }
    res.writeHead(200, { "content-type": "application/json; charset=utf-8", "cache-control": "no-store" });
    return res.end(JSON.stringify(out));
  }
  if (url.pathname === "/events") {
    res.writeHead(200, { "content-type": "text/event-stream", "cache-control": "no-cache", connection: "keep-alive" });
    res.write(": hi\n\n"); clients.add(res);
    // Uyku/ağ değişiminde ölü bağlantılar fark edilsin diye ara sıra boş yorum gönder.
    const ka = setInterval(() => res.write(": k\n\n"), 25000);
    req.on("close", () => { clearInterval(ka); clients.delete(res); });
    return;
  }
  if (url.pathname === "/download") {
    const p = url.searchParams.get("path");
    let st = null; try { st = p && path.isAbsolute(p) && fs.statSync(p); } catch { }
    if (!st || !st.isFile()) { res.writeHead(404, { "content-type": "text/plain; charset=utf-8" }); return res.end("dosya yok"); }
    const n = path.basename(p);
    res.writeHead(200, { "content-type": "application/octet-stream", "content-length": st.size,
      "content-disposition": `attachment; filename="${asciiName(n)}"; filename*=UTF-8''${encodeURIComponent(n)}` });
    const rs = fs.createReadStream(p); rs.on("error", () => res.destroy()); return rs.pipe(res);
  }
  let rel;
  try { rel = decodeURIComponent(url.pathname === "/" ? "/index.html" : url.pathname); }
  catch { res.writeHead(400); return res.end("bozuk adres"); }
  const safe = path.normalize(rel).replace(/^(\.\.[/\\])+/, "");
  const file = path.join(UI, safe);
  // Strict containment: compare against UI + separator so a sibling like ".../ui-evil" can't prefix-match.
  if (!((file === UI || file.startsWith(UI + path.sep)) && fs.existsSync(file) && !fs.statSync(file).isDirectory())) { res.writeHead(404); return res.end("yok"); }
  const type = MIME[path.extname(file)] || "application/octet-stream", fsize = fs.statSync(file).size;
  const range = /^bytes=(\d*)-(\d*)$/.exec(req.headers.range || "");
  if (range && (range[1] || range[2])) {
    let a, b;
    if (!range[1]) { a = Math.max(0, fsize - +range[2]); b = fsize - 1; }  // son N bayt
    else { a = +range[1]; b = range[2] ? Math.min(+range[2], fsize - 1) : fsize - 1; }
    if (!(a <= b && a < fsize)) { res.writeHead(416, { "content-range": `bytes */${fsize}` }); return res.end(); }
    res.writeHead(206, { "content-type": type, "accept-ranges": "bytes", "content-range": `bytes ${a}-${b}/${fsize}`, "content-length": b - a + 1 });
    const rs = fs.createReadStream(file, { start: a, end: b }); rs.on("error", () => res.destroy()); return rs.pipe(res);
  }
  res.writeHead(200, { "content-type": type, "content-length": fsize, "accept-ranges": "bytes", "cache-control": "no-store" });
  const rs = fs.createReadStream(file); rs.on("error", () => res.destroy()); rs.pipe(res);
}

const server = http.createServer((req, res) => {
  handle(req, res).catch(e => {
    console.error("[!] " + (e && e.stack || e));
    if (!res.headersSent) { res.writeHead(500, { "content-type": "text/plain; charset=utf-8" }); res.end("sunucu hatası"); }
    else res.destroy();
  });
});

server.listen(PORT, "127.0.0.1", () => {
  console.log(`ShizukaProtect  →  http://127.0.0.1:${PORT}`);
  console.log(`  proje : ${HOME}\n  motor : ${ENGINE}`);
  if (!fs.existsSync(ENGINE)) console.error(`[!] motor bulunamadı: ${ENGINE}  (önce ./build.sh çalıştır)`);
  if (argv.includes("--open")) {
    const u = `http://127.0.0.1:${PORT}`;
    const cmd = process.platform === "win32" ? "cmd" : process.platform === "darwin" ? "open" : "xdg-open";
    spawn(cmd, process.platform === "win32" ? ["/c", "start", u] : [u], { detached: true, stdio: "ignore" }).on("error", () => {});
  }
});
process.on("uncaughtException", e => console.error("[!] " + (e && e.stack || e)));
process.on("SIGINT", () => { if (serve) serve.p.kill(); process.exit(0); });
process.on("SIGTERM", () => { if (serve) serve.p.kill(); process.exit(0); });
