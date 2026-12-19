"use strict";
/* Lua sözdizimi vurgulama + IDE düzeyinde hafif kod düzenleyici
   (vurgulama, otomatik tamamlama/IntelliSense, imza ipuçları, parantez eşleme,
    sembol tarama, durum çubuğu, bul/değiştir) */
(() => {
  const { esc, h, $, icon } = R.util;
  const KW = new Set("and break do else elseif end false for function goto if in local nil not or repeat return then true until while".split(" "));
  const BI = new Set("print pairs ipairs type tostring tonumber require select next error assert pcall xpcall setmetatable getmetatable rawget rawset rawequal rawlen unpack table string math os io coroutine utf8 debug _ENV _G self".split(" "));
  const RE = /(--\[(=*)\[[\s\S]*?(?:\]\2\]|$))|(--[^\n]*)|(\[(=*)\[[\s\S]*?(?:\]\5\]|$))|("(?:[^"\\\n]|\\[\s\S])*"?|'(?:[^'\\\n]|\\[\s\S])*'?)|(0[xX][0-9a-fA-F.]+(?:[pP][+-]?\d+)?|\d+\.?\d*(?:[eE][+-]?\d+)?|\.\d+(?:[eE][+-]?\d+)?)|([A-Za-z_][A-Za-z0-9_]*)|(==|~=|<=|>=|\.\.\.|\.\.|::|[-+*/%^#&~|<>=(){}\[\];:,.])/g;

  // ---- IntelliSense database: global builtins and standard-library members, with signatures -----
  const GLOBALS = {
    print: "print(···)", type: "type(v)", tostring: "tostring(v)", tonumber: "tonumber(e [, base])",
    pairs: "pairs(t)", ipairs: "ipairs(t)", next: "next(table [, index])", select: "select(n, ···)",
    error: "error(message [, level])", assert: "assert(v [, message])",
    pcall: "pcall(f [, arg1, ···])", xpcall: "xpcall(f, msgh [, arg1, ···])",
    require: "require(modname)", collectgarbage: "collectgarbage([opt [, arg]])",
    setmetatable: "setmetatable(table, metatable)", getmetatable: "getmetatable(object)",
    rawget: "rawget(table, index)", rawset: "rawset(table, index, value)",
    rawequal: "rawequal(v1, v2)", rawlen: "rawlen(v)",
    load: "load(chunk [, chunkname [, mode [, env]]])", loadstring: "loadstring(text [, chunkname])",
    dofile: "dofile([filename])", loadfile: "loadfile([filename [, mode [, env]]])",
    unpack: "unpack(list [, i [, j]])",
  };
  const MODS = {
    string: {
      byte: "string.byte(s [, i [, j]])", char: "string.char(···)", dump: "string.dump(f [, strip])",
      find: "string.find(s, pattern [, init [, plain]])", format: "string.format(formatstring, ···)",
      gmatch: "string.gmatch(s, pattern)", gsub: "string.gsub(s, pattern, repl [, n])",
      len: "string.len(s)", lower: "string.lower(s)", match: "string.match(s, pattern [, init])",
      rep: "string.rep(s, n [, sep])", reverse: "string.reverse(s)", sub: "string.sub(s, i [, j])",
      upper: "string.upper(s)", pack: "string.pack(fmt, v1, ···)", unpack: "string.unpack(fmt, s [, pos])",
      packsize: "string.packsize(fmt)",
    },
    table: {
      concat: "table.concat(list [, sep [, i [, j]]])", insert: "table.insert(list, [pos,] value)",
      move: "table.move(a1, f, e, t [, a2])", pack: "table.pack(···)", remove: "table.remove(list [, pos])",
      sort: "table.sort(list [, comp])", unpack: "table.unpack(list [, i [, j]])",
    },
    math: {
      abs: "math.abs(x)", acos: "math.acos(x)", asin: "math.asin(x)", atan: "math.atan(y [, x])",
      ceil: "math.ceil(x)", cos: "math.cos(x)", deg: "math.deg(x)", exp: "math.exp(x)",
      floor: "math.floor(x)", fmod: "math.fmod(x, y)", huge: "math.huge", log: "math.log(x [, base])",
      max: "math.max(x, ···)", maxinteger: "math.maxinteger", min: "math.min(x, ···)",
      mininteger: "math.mininteger", modf: "math.modf(x)", pi: "math.pi", rad: "math.rad(x)",
      random: "math.random([m [, n]])", randomseed: "math.randomseed([x])", sin: "math.sin(x)",
      sqrt: "math.sqrt(x)", tan: "math.tan(x)", tointeger: "math.tointeger(x)", type: "math.type(x)",
    },
    os: {
      clock: "os.clock()", date: "os.date([format [, time]])", difftime: "os.difftime(t2, t1)",
      getenv: "os.getenv(varname)", time: "os.time([table])", tmpname: "os.tmpname()",
    },
    io: {
      read: "io.read(···)", write: "io.write(···)", lines: "io.lines([filename, ···])",
      open: "io.open(filename [, mode])", close: "io.close([file])",
    },
    coroutine: {
      create: "coroutine.create(f)", isyieldable: "coroutine.isyieldable()",
      resume: "coroutine.resume(co [, val1, ···])", running: "coroutine.running()",
      status: "coroutine.status(co)", wrap: "coroutine.wrap(f)", yield: "coroutine.yield(···)",
    },
    utf8: {
      char: "utf8.char(···)", charpattern: "utf8.charpattern", codes: "utf8.codes(s)",
      codepoint: "utf8.codepoint(s [, i [, j]])", len: "utf8.len(s [, i [, j]])", offset: "utf8.offset(s, n [, i])",
    },
  };
  const MODNAMES = Object.keys(MODS);

  // ---- Source scan: symbols for completion + a function outline (approximate, tokeniser based) ----
  function scanSymbols(src) {
    const names = new Set(), outline = [], defLine = {};
    if (!src) return { names, outline, defLine };
    const lineOf = idx => src.slice(0, idx).split("\n").length;
    // Function definitions (named) and function-valued assignments → outline.
    let m;
    const fn = /(^|[^\w.])(?:(local)\s+)?function\s+([A-Za-z_][\w]*(?:[.:][A-Za-z_][\w]*)*)\s*\(([^)]*)\)/g;
    while ((m = fn.exec(src))) {
      const name = m[3], line = lineOf(m.index + m[0].indexOf("function"));
      outline.push({ name, line, kind: "function" });
      const base = name.split(/[.:]/)[0]; names.add(base);
      if (defLine[base] == null) defLine[base] = line;
      (m[4] || "").split(",").forEach(p => { p = p.trim(); if (/^[A-Za-z_]\w*$/.test(p)) names.add(p); });
    }
    const asn = /(^|[^\w.])([A-Za-z_][\w]*)\s*=\s*function\s*\(([^)]*)\)/g;
    while ((m = asn.exec(src))) {
      const name = m[2], line = lineOf(m.index + m[0].indexOf(name));
      outline.push({ name, line, kind: "function" });
      names.add(name); if (defLine[name] == null) defLine[name] = line;
      (m[3] || "").split(",").forEach(p => { p = p.trim(); if (/^[A-Za-z_]\w*$/.test(p)) names.add(p); });
    }
    // local declarations, for-variables, bare assignments → completion names.
    const loc = /(^|[^\w.])local\s+(?!function\b)([A-Za-z_][\w]*(?:\s*,\s*[A-Za-z_][\w]*)*)/g;
    while ((m = loc.exec(src))) m[2].split(",").forEach(n => { n = n.trim(); if (n && !KW.has(n)) { names.add(n); if (defLine[n] == null) defLine[n] = lineOf(m.index); } });
    const forv = /(^|[^\w.])for\s+([A-Za-z_][\w]*(?:\s*,\s*[A-Za-z_][\w]*)*)/g;
    while ((m = forv.exec(src))) m[2].split(",").forEach(n => { n = n.trim(); if (n) names.add(n); });
    const glb = /(^|\n)\s*([A-Za-z_][\w]*)\s*=[^=]/g;
    while ((m = glb.exec(src))) { const n = m[2]; if (!KW.has(n)) { names.add(n); if (defLine[n] == null) defLine[n] = lineOf(m.index); } }
    outline.sort((a, b) => a.line - b.line);
    return { names, outline, defLine };
  }
  R.luaScan = scanSymbols;

  function highlight(src) {
    let out = "", last = 0, m, prevWord = "";
    RE.lastIndex = 0;
    while ((m = RE.exec(src))) {
      if (m.index > last) out += esc(src.slice(last, m.index));
      const t = m[0];
      if (m[1] || m[3]) out += `<span class="hc">${esc(t)}</span>`;
      else if (m[4] || m[6]) out += `<span class="hs">${esc(t)}</span>`;
      else if (m[7]) out += `<span class="hn">${esc(t)}</span>`;
      else if (m[8]) {
        if (KW.has(t)) out += `<span class="hk">${t}</span>`;
        else if (prevWord === "function" || src[RE.lastIndex] === "(") out += `<span class="hf">${t}</span>`;
        else if (BI.has(t)) out += `<span class="hb">${t}</span>`;
        else out += t;
        prevWord = t;
        last = RE.lastIndex; continue;
      }
      else if (m[9]) out += `<span class="hp">${esc(t)}</span>`;
      else out += esc(t);
      if (!/^\s*$/.test(t)) prevWord = "";
      last = RE.lastIndex;
    }
    return out + esc(src.slice(last));
  }
  R.highlight = highlight;

  const T = (k, d) => (R.t ? R.t(k) : d) || d;
  const PAIRS = { "(": ")", "[": "]", "{": "}", '"': '"', "'": "'" };
  const CLOSERS = new Set([")", "]", "}", '"', "'"]);
  const idChar = c => !!c && /[A-Za-z0-9_]/.test(c);

  class Editor {
    constructor(el, { onChange, onSave, onIdle, onCursor, readonly = false, intellisense = true, statusBar = true } = {}) {
      this.el = el; this.onChange = onChange; this.onSave = onSave; this.onIdle = onIdle; this.onCursor = onCursor;
      this.intellisense = intellisense && !readonly;
      el.classList.add("editor");
      el.innerHTML = `<div class="edwrap"><div class="gut"></div><div class="area"><pre aria-hidden="true"></pre><textarea spellcheck="false" autocapitalize="off" autocomplete="off" autocorrect="off" wrap="off"></textarea></div></div>${statusBar ? `<div class="edbar"><span class="eb-pos">Ln 1, Col 1</span><span class="eb-sel" hidden></span><span class="eb-sym" hidden></span><span class="eb-sp"></span><span class="eb-lang">Lua</span>${readonly ? "" : `<button class="eb-mm" type="button" title="Minimap" aria-label="Minimap" aria-pressed="false">${icon("grid")}</button>`}</div>` : ""}`;
      this.gut = $(".gut", el); this.pre = $("pre", el); this.ta = $("textarea", el); this.area = $(".area", el);
      this.bar = statusBar ? $(".edbar", el) : null;
      this.ta.readOnly = readonly;
      this.errLine = 0; this.lines = 0; this._syms = { names: new Set(), outline: [], defLine: {} };
      this.diags = []; this._diagByLine = new Map(); this._diagVer = 0;
      this.bookmarks = new Set(); this._bmVer = 0; this._gutBmVer = -1;
      const paint = () => this.paint();
      this.paintSoon = R.util.debounce(paint, 90);
      this.scanSoon = R.util.debounce(() => { this._syms = scanSymbols(this.ta.value); if (this.onCursor) this.emitCursor(); }, 300);
      this.idleSoon = onIdle ? R.util.debounce(() => { if (!this.ta.readOnly) this.onIdle(); }, 650) : null;
      this.ta.addEventListener("input", () => {
        this.errLine = 0; this.dirty = true;
        if (this.diags.length) this.clearDiagnostics();   // diagnostics go stale on edit
        this.paintSoon(); this.scanSoon();
        this.onChange && this.onChange(); if (this.idleSoon) this.idleSoon();
        if (this.intellisense) this.autoComplete();
      });
      this.ta.addEventListener("scroll", () => {
        this.pre.scrollTop = this.ta.scrollTop; this.pre.scrollLeft = this.ta.scrollLeft; this.gut.scrollTop = this.ta.scrollTop;
        this.hideComplete(); this.hideSig(); this.renderDiags(); this.updateMmView();
      });
      this.ta.addEventListener("keydown", e => this.key(e));
      this.ta.addEventListener("blur", () => setTimeout(() => { this.hideComplete(); this.hideSig(); }, 120));
      const cur = () => this.emitCursor();
      this.ta.addEventListener("keyup", cur);
      this.ta.addEventListener("click", e => {
        if (e.ctrlKey || e.metaKey || e.altKey) { e.preventDefault(); setTimeout(() => this.goToDefinition(), 0); return; }
        cur(); this.hideComplete(); if (this.intellisense) this.updateSig();
      });
      this.ta.addEventListener("select", cur);
      // Minimap: on by default for wide, non-readonly editors; toggle from the status bar.
      this.mmOn = false;
      if (this.bar) { const mm = $(".eb-mm", this.bar); if (mm) mm.onclick = () => this.toggleMinimap(); }
      if (!readonly && window.matchMedia && matchMedia("(min-width:980px)").matches) this.enableMinimap(true);
    }

    // ---- Minimap: zoomed-out code overview with a draggable viewport ---------------------------
    enableMinimap(on) {
      this.mmOn = !!on;
      if (this.bar) { const b = $(".eb-mm", this.bar); if (b) b.setAttribute("aria-pressed", String(this.mmOn)); }
      this.area.classList.toggle("has-mm", this.mmOn);
      if (this.mmOn) {
        if (!this.mmCanvas) {
          this.mmCanvas = h(`<canvas class="minimap" aria-hidden="true"></canvas>`);
          this.mmView = h(`<div class="mm-view" aria-hidden="true"></div>`);
          this.area.appendChild(this.mmCanvas); this.area.appendChild(this.mmView);
          const drag = e => { this.mmScrollTo(e); };
          this.mmCanvas.addEventListener("pointerdown", e => { this.mmCanvas.setPointerCapture(e.pointerId); this._mmDrag = true; drag(e); });
          this.mmCanvas.addEventListener("pointermove", e => { if (this._mmDrag) drag(e); });
          this.mmCanvas.addEventListener("pointerup", () => { this._mmDrag = false; });
        }
        this.mmCanvas.hidden = false; this.mmView.hidden = false;
        this.drawMinimap(); this.updateMmView();
      } else if (this.mmCanvas) { this.mmCanvas.hidden = true; this.mmView.hidden = true; }
    }
    toggleMinimap() { this.enableMinimap(!this.mmOn); }
    drawMinimap() {
      if (!this.mmOn || !this.mmCanvas) return;
      const W = 64, H = this.area.clientHeight || 1;
      const dpr = Math.min(2, window.devicePixelRatio || 1);
      const cv = this.mmCanvas;
      cv.width = W * dpr; cv.height = H * dpr; cv.style.width = W + "px"; cv.style.height = H + "px";
      const ctx = cv.getContext("2d"); ctx.setTransform(dpr, 0, 0, dpr, 0, 0); ctx.clearRect(0, 0, W, H);
      const lines = this.ta.value.split("\n"), n = lines.length || 1;
      const rowH = Math.max(1.2, Math.min(4, H / n));
      const charW = Math.max(0.5, Math.min(1.3, (W - 7) / 90));
      for (let i = 0; i < n; i++) {
        const t = lines[i]; const indent = (/^\s*/.exec(t)[0] || "").length;
        const len = Math.min(90, t.trimEnd().length - indent); if (len <= 0) continue;
        const y = i * rowH;
        ctx.fillStyle = /^\s*--/.test(t) ? "rgba(120,170,150,.34)" : "rgba(175,195,225,.46)";
        ctx.fillRect(3 + indent * charW, y, len * charW, Math.max(1, rowH - 0.6));
      }
    }
    updateMmView() {
      if (!this.mmOn || !this.mmView) return;
      const ta = this.ta, H = this.area.clientHeight, sh = ta.scrollHeight || 1;
      this.mmView.style.top = (ta.scrollTop / sh) * H + "px";
      this.mmView.style.height = Math.max(12, (ta.clientHeight / sh) * H) + "px";
    }
    mmScrollTo(e) {
      const r = this.mmCanvas.getBoundingClientRect();
      const frac = Math.min(1, Math.max(0, (e.clientY - r.top) / r.height));
      const ta = this.ta;
      ta.scrollTop = Math.max(0, frac * ta.scrollHeight - ta.clientHeight / 2);
    }

    // ---- caret measurement (mirror div) -----------------------------------------------------
    caretXY(index) {
      const ta = this.ta;
      let mir = this._mirror;
      if (!mir) {
        mir = this._mirror = document.createElement("div");
        mir.className = "ed-mirror";
        mir.setAttribute("aria-hidden", "true");
        this.area.appendChild(mir);
      }
      const cs = getComputedStyle(ta);
      ["fontFamily", "fontSize", "fontWeight", "fontStyle", "letterSpacing", "lineHeight",
        "paddingTop", "paddingRight", "paddingBottom", "paddingLeft", "tabSize", "textTransform", "wordSpacing"]
        .forEach(k => { mir.style[k] = cs[k]; });
      mir.style.width = ta.clientWidth + "px";
      const before = ta.value.slice(0, index);
      mir.textContent = before;
      const mark = document.createElement("span");
      mark.textContent = "\u200b";
      mir.appendChild(mark);
      const x = mark.offsetLeft - ta.scrollLeft;
      const y = mark.offsetTop - ta.scrollTop;
      const lineH = parseFloat(cs.lineHeight) || 18;
      return { x, y, lineH };
    }

    emitCursor() {
      if (!this.bar && !this.onCursor) return;
      const ta = this.ta, s = ta.selectionStart, e = ta.selectionEnd;
      const before = ta.value.slice(0, s);
      const line = before.split("\n").length;
      const col = s - before.lastIndexOf("\n");
      const selLen = e - s;
      const encl = this.enclosingSymbol(line);
      if (this.bar) {
        $(".eb-pos", this.bar).textContent = `Ln ${line}, Col ${col}`;
        const sel = $(".eb-sel", this.bar);
        if (selLen > 0) { const selLines = ta.value.slice(s, e).split("\n").length; sel.hidden = false; sel.textContent = selLines > 1 ? `(${selLen} · ${selLines})` : `(${selLen})`; }
        else sel.hidden = true;
        const sym = $(".eb-sym", this.bar);
        if (encl) { sym.hidden = false; sym.textContent = "ƒ " + encl.name; } else sym.hidden = true;
      }
      if (this.onCursor) this.onCursor({ line, col, sel: selLen, lines: ta.value.split("\n").length, symbol: encl ? encl.name : "" });
    }
    setLang(label) { if (this.bar) $(".eb-lang", this.bar).textContent = label; }

    key(e) {
      const ta = this.ta;
      // Completion popup owns the arrow/enter/tab/escape keys while open.
      if (this.acOpen && this.handleAcKey(e)) return;
      if (e.key === "F12" && !e.shiftKey && !e.altKey) { e.preventDefault(); this.goToDefinition(); return; }
      if ((e.ctrlKey || e.metaKey) && e.key === " ") { e.preventDefault(); this.autoComplete(true); return; }
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "s") { e.preventDefault(); e.stopPropagation(); this.onSave && this.onSave(); return; }
      if ((e.ctrlKey || e.metaKey) && !e.shiftKey && e.key.toLowerCase() === "f") { e.preventDefault(); e.stopPropagation(); this.openFind(false); return; }
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "h" && !ta.readOnly) { e.preventDefault(); e.stopPropagation(); this.openFind(true); return; }
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === "g") { e.preventDefault(); e.stopPropagation(); this.promptGoto(); return; }
      if (e.key === "Escape") { if (this.sigEl) { this.hideSig(); e.preventDefault(); return; } }
      if (ta.readOnly) return;
      // Line editing commands (VS-style).
      if ((e.ctrlKey || e.metaKey) && e.key === "/") { e.preventDefault(); this.toggleComment(); return; }
      if (e.altKey && !e.shiftKey && (e.key === "ArrowUp" || e.key === "ArrowDown")) { e.preventDefault(); this.moveLines(e.key === "ArrowUp" ? -1 : 1); return; }
      if (e.altKey && e.shiftKey && (e.key === "ArrowUp" || e.key === "ArrowDown")) { e.preventDefault(); this.duplicateLines(e.key === "ArrowUp" ? -1 : 1); return; }
      if ((e.ctrlKey || e.metaKey) && e.shiftKey && e.key.toLowerCase() === "k") { e.preventDefault(); this.deleteLines(); return; }
      if ((e.ctrlKey || e.metaKey) && e.shiftKey && e.key.toLowerCase() === "j") { e.preventDefault(); this.joinLines(); return; }
      if ((e.ctrlKey || e.metaKey) && e.key === "F2") { e.preventDefault(); this.toggleBookmark(); return; }

      const s = ta.selectionStart, en = ta.selectionEnd, v = ta.value;
      // Auto-close / wrap / skip-over for brackets and quotes.
      if (!e.ctrlKey && !e.metaKey && !e.altKey && PAIRS[e.key]) {
        const close = PAIRS[e.key];
        if (s !== en) { // wrap selection
          e.preventDefault();
          const sel = v.slice(s, en);
          ta.setRangeText(e.key + sel + close, s, en, "end");
          ta.setSelectionRange(s + 1, en + 1);
          ta.dispatchEvent(new Event("input"));
          return;
        }
        const nextCh = v[s] || "";
        // For quotes, skip over an immediately-following identical quote.
        if ((e.key === '"' || e.key === "'") && nextCh === e.key) { e.preventDefault(); ta.setSelectionRange(s + 1, s + 1); this.emitCursor(); return; }
        // Only auto-insert the closer when the next char won't glue onto an identifier.
        if (!idChar(nextCh)) {
          e.preventDefault();
          ta.setRangeText(e.key + close, s, en, "end");
          ta.setSelectionRange(s + 1, s + 1);
          ta.dispatchEvent(new Event("input"));
          return;
        }
      }
      // Type over an existing closing bracket.
      if (!e.ctrlKey && !e.metaKey && CLOSERS.has(e.key) && v[s] === e.key && s === en) {
        e.preventDefault(); ta.setSelectionRange(s + 1, s + 1); this.emitCursor(); return;
      }
      // Backspace deletes an empty pair.
      if (e.key === "Backspace" && s === en && s > 0) {
        const a = v[s - 1], b = v[s];
        if (PAIRS[a] && PAIRS[a] === b) { e.preventDefault(); ta.setRangeText("", s - 1, s + 1, "end"); ta.dispatchEvent(new Event("input")); return; }
      }
      if (e.key === "Tab") {
        e.preventDefault();
        if (s === en) { this.insert("  "); return; }
        const ls = v.lastIndexOf("\n", s - 1) + 1;
        const block = v.slice(ls, en);
        const nb = e.shiftKey ? block.replace(/^ {1,2}/gm, "") : block.replace(/^/gm, "  ");
        ta.setRangeText(nb, ls, en, "select");
        ta.dispatchEvent(new Event("input"));
      } else if (e.key === "Enter" && !e.ctrlKey && !e.isComposing) {
        e.preventDefault();
        const ls = v.lastIndexOf("\n", s - 1) + 1;
        const ind = /^[ \t]*/.exec(v.slice(ls, s))[0];
        const head = v.slice(ls, s);
        const opens = /\b(then|do|else|repeat|function\b.*\))\s*$|[{(]\s*$/.test(head);
        // If the caret sits between an open and its closer, split onto three lines.
        if (opens && /^(end|until|\}|\)|\])/.test(v.slice(s))) {
          const extra = "\n" + ind + "  ";
          ta.setRangeText(extra + "\n" + ind, s, en, "end");
          ta.setSelectionRange(s + extra.length, s + extra.length);
          ta.dispatchEvent(new Event("input"));
        } else {
          this.insert("\n" + ind + (opens ? "  " : ""));
        }
      }
    }
    insert(t) { this.ta.setRangeText(t, this.ta.selectionStart, this.ta.selectionEnd, "end"); this.ta.dispatchEvent(new Event("input")); }
    // The [firstLine, lastLine] 0-based line indices spanned by the current selection, plus array.
    _selLines() {
      const ta = this.ta, v = ta.value, lines = v.split("\n");
      const first = v.slice(0, ta.selectionStart).split("\n").length - 1;
      const last = v.slice(0, ta.selectionEnd).split("\n").length - 1;
      return { lines, first, last };
    }
    _lineOffset(lines, i) { let o = 0; for (let k = 0; k < i && k < lines.length; k++) o += lines[k].length + 1; return o; }
    _setAll(lines, selA, selB) {
      const ta = this.ta, t = lines.join("\n");
      ta.setRangeText(t, 0, ta.value.length, "end");
      if (selA != null) ta.setSelectionRange(selA, selB == null ? selA : selB);
      ta.dispatchEvent(new Event("input"));
    }
    toggleComment() {
      const { lines, first, last } = this._selLines();
      const seg = lines.slice(first, last + 1);
      const body = seg.filter(l => l.trim());
      const commented = body.length > 0 && body.every(l => /^\s*--/.test(l));
      let out;
      if (commented) out = seg.map(l => l.replace(/^(\s*)-- ?/, "$1"));
      else {
        const ind = Math.min(...body.map(l => /^\s*/.exec(l)[0].length));
        out = seg.map(l => (l.trim() ? l.slice(0, ind) + "-- " + l.slice(ind) : l));
      }
      for (let i = 0; i < out.length; i++) lines[first + i] = out[i];
      const a = this._lineOffset(lines, first);
      this._setAll(lines, a, a + out.join("\n").length);
    }
    moveLines(dir) {
      const { lines, first, last } = this._selLines();
      if (dir < 0 && first === 0) return;
      if (dir > 0 && last === lines.length - 1) return;
      const seg = lines.splice(first, last - first + 1);
      lines.splice(first + dir, 0, ...seg);
      const a = this._lineOffset(lines, first + dir);
      this._setAll(lines, a, a + seg.join("\n").length);
    }
    duplicateLines(dir) {
      const { lines, first, last } = this._selLines();
      const seg = lines.slice(first, last + 1);
      lines.splice(last + 1, 0, ...seg);
      const at = dir < 0 ? first : last + 1;         // caret lands on the copy (down) or original (up)
      const a = this._lineOffset(lines, at);
      this._setAll(lines, a, a + seg.join("\n").length);
    }
    deleteLines() {
      const { lines, first, last } = this._selLines();
      lines.splice(first, last - first + 1);
      if (!lines.length) lines.push("");
      const a = this._lineOffset(lines, Math.min(first, lines.length - 1));
      this._setAll(lines, a, a);
    }
    // ---- Line transforms (VS "Edit > Advanced" style) --------------------------------------
    // Sort the selected lines (or all lines if the selection is empty) alphabetically.
    sortLines(desc) {
      let { lines, first, last } = this._selLines();
      if (first === last) { first = 0; last = lines.length - 1; }
      const seg = lines.slice(first, last + 1);
      const trailing = seg.length && seg[seg.length - 1] === "" ? seg.pop() : null;
      seg.sort((a, b) => a.localeCompare(b, undefined, { numeric: true, sensitivity: "base" }));
      if (desc) seg.reverse();
      if (trailing != null) seg.push(trailing);
      for (let i = 0; i < seg.length; i++) lines[first + i] = seg[i];
      const a = this._lineOffset(lines, first);
      this._setAll(lines, a, a + seg.join("\n").length);
    }
    // Remove duplicate lines within the selection (or the whole document), keeping the first.
    dedupeLines() {
      let { lines, first, last } = this._selLines();
      if (first === last) { first = 0; last = lines.length - 1; }
      const seg = lines.slice(first, last + 1), seen = new Set(), out = [];
      for (const l of seg) { const k = l.trim(); if (k && seen.has(k)) continue; if (k) seen.add(k); out.push(l); }
      const rest = lines.slice(0, first).concat(out, lines.slice(last + 1));
      const a = this._lineOffset(rest, first);
      this._setAll(rest, a, a + out.join("\n").length);
    }
    // Upper/lower-case the current selection (no-op when nothing is selected).
    transformCase(mode) {
      const ta = this.ta, s = ta.selectionStart, en = ta.selectionEnd;
      if (s === en) return;
      const sel = ta.value.slice(s, en);
      const out = mode === "upper" ? sel.toUpperCase() : mode === "lower" ? sel.toLowerCase() : sel;
      ta.setRangeText(out, s, en, "select");
      ta.dispatchEvent(new Event("input"));
    }
    // Strip trailing whitespace from every line.
    trimTrailing() {
      const ta = this.ta, caret = ta.selectionStart;
      const lines = ta.value.split("\n").map(l => l.replace(/[ \t]+$/, ""));
      this._setAll(lines, Math.min(caret, lines.join("\n").length));
      if (R.toast) R.toast(R.t ? R.t("ed.trimmed") : "Trailing whitespace trimmed", "ok", 1200);
    }
    // Join the selected lines (or the current line and the next) into one, collapsing indent.
    joinLines() {
      let { lines, first, last } = this._selLines();
      if (first === last) last = Math.min(first + 1, lines.length - 1);
      if (first === last) return;
      const seg = lines.slice(first, last + 1);
      const joined = seg.map((l, i) => i === 0 ? l.replace(/\s+$/, "") : l.replace(/^\s+/, "")).join(" ");
      const rest = lines.slice(0, first).concat([joined], lines.slice(last + 1));
      const a = this._lineOffset(rest, first);
      this._setAll(rest, a + joined.length);
    }
    // ---- Bookmarks (toggle on a line, jump between them) ------------------------------------
    caretLine() { return this.ta.value.slice(0, this.ta.selectionStart).split("\n").length; }
    toggleBookmark(line) {
      const ln = line || this.caretLine();
      if (this.bookmarks.has(ln)) this.bookmarks.delete(ln); else this.bookmarks.add(ln);
      this._bmVer++; this.paint();
      return this.bookmarks.has(ln);
    }
    clearBookmarks() { if (!this.bookmarks.size) return; this.bookmarks.clear(); this._bmVer++; this.paint(); }
    bookmarkList() { return [...this.bookmarks].sort((a, b) => a - b); }
    nextBookmark(dir) {
      const list = this.bookmarkList();
      if (!list.length) return false;
      const cur = this.caretLine();
      let target;
      if (dir < 0) { target = [...list].reverse().find(l => l < cur); if (target == null) target = list[list.length - 1]; }
      else { target = list.find(l => l > cur); if (target == null) target = list[0]; }
      this.gotoLine(target); return true;
    }
    // ---- Task/TODO scan (VS Task List): TODO, FIXME, HACK, XXX, BUG, NOTE in comments -------
    tasks() {
      const v = this.ta.value, lines = v.split("\n"), out = [];
      const re = /--.*?\b(TODO|FIXME|HACK|XXX|BUG|NOTE)\b[:\s-]*(.*)$/;
      for (let i = 0; i < lines.length; i++) {
        const m = re.exec(lines[i]);
        if (m) out.push({ line: i + 1, tag: m[1], text: (m[2] || "").trim() });
      }
      return out;
    }
    promptGoto() {
      const n = this.ta.value.split("\n").length;
      if (!R.prompt) return;
      R.prompt(R.t ? R.t("ed.goto.title") : "Go to line", (R.t ? R.t("ed.goto.label", { n }) : "Line (1–" + n + ")"), "", {
        validate: v => { const x = parseInt(v, 10); if (!(x >= 1 && x <= n)) throw new Error(R.t ? R.t("ed.goto.bad", { n }) : "1–" + n); return true; },
      }).then(v => { if (v != null) this.gotoLine(parseInt(v, 10)); });
    }
    get value() { return this.ta.value; }
    set value(v) { this.ta.value = v || ""; this.dirty = false; this.errLine = 0; this.diags = []; this._diagByLine = new Map(); this._diagVer++; this.ta.scrollTop = 0; this.hideComplete(); this.hideSig(); this._syms = scanSymbols(this.ta.value); this.paint(); this.emitCursor(); }
    symbols() { return this._syms; }
    // Last function definition at or above `line` (approximate enclosing scope for the breadcrumb).
    enclosingSymbol(line) {
      const out = this._syms.outline;
      let best = null;
      for (const o of out) { if (o.line <= line) best = o; else break; }
      return best;
    }
    // The identifier under a character index, if any.
    wordAt(index) {
      const v = this.ta.value;
      if (index < 0 || index > v.length) return null;
      let a = index, b = index;
      while (a > 0 && idChar(v[a - 1])) a--;
      while (b < v.length && idChar(v[b])) b++;
      if (a === b) return null;
      const word = v.slice(a, b);
      if (!/^[A-Za-z_]/.test(word)) return null;
      return { word, start: a, end: b };
    }
    // The identifier under the caret right now (for refactoring commands), or null.
    currentWord() { return this.wordAt(this.ta.selectionStart); }
    // Jump to the definition of the symbol under the caret; returns true if it jumped.
    goToDefinition() {
      const w = this.wordAt(this.ta.selectionStart);
      if (!w) return false;
      const ln = this._syms.defLine[w.word];
      if (ln) { this.gotoLine(ln); if (R.toast) R.toast((R.t ? R.t("ed.jumpedDef", { name: w.word }) : "→ " + w.word) || ("→ " + w.word), "ok", 1400); return true; }
      if (R.toast) R.toast((R.t ? R.t("ed.noDef", { name: w.word }) : "No definition: " + w.word) || ("No definition: " + w.word), "info", 1800);
      return false;
    }
    // ---- Refactoring helpers (token-accurate: strings, comments and numbers are skipped) ----
    // Every identifier occurrence of `word`. Returns [{start,end,line,col}] in source order.
    occurrences(word) {
      const v = this.ta.value, out = [];
      if (!word || !/^[A-Za-z_]\w*$/.test(word)) return out;
      RE.lastIndex = 0;
      let m;
      while ((m = RE.exec(v))) {
        if (m[8] && m[8] === word) {
          const start = m.index, before = v.slice(0, start);
          const nl = before.lastIndexOf("\n");
          out.push({ start, end: RE.lastIndex, line: before.split("\n").length, col: start - nl });
        }
      }
      return out;
    }
    // The source line (1-based) text, for occurrence/reference previews.
    lineText(n) { return this.ta.value.split("\n")[n - 1] || ""; }
    // Replace the given ranges with `text` (back-to-front so offsets stay valid); repaints/rescans.
    replaceRanges(ranges, text) {
      if (!ranges || !ranges.length) return 0;
      const sorted = ranges.slice().sort((a, b) => b.start - a.start);
      let v = this.ta.value;
      for (const r of sorted) v = v.slice(0, r.start) + text + v.slice(r.end);
      this.value = v;
      return sorted.length;
    }
    // A snippet around a symbol's definition, for Peek definition. {line, lines:[{n,text}]} or null.
    peekDefinition(word) {
      const ln = this._syms.defLine[word];
      if (!ln) return null;
      const all = this.ta.value.split("\n");
      const a = Math.max(1, ln - 1), b = Math.min(all.length, ln + 3), lines = [];
      for (let i = a; i <= b; i++) lines.push({ n: i, text: all[i - 1] || "" });
      return { line: ln, lines };
    }
    paint() {
      const v = this.ta.value;
      this.pre.innerHTML = highlight(v) + "\n";
      const n = v.split("\n").length;
      if (n !== this.lines || this.errLine !== this._err || this._diagVer !== this._gutDiagVer || this._bmVer !== this._gutBmVer) {
        this.lines = n; this._err = this.errLine; this._gutDiagVer = this._diagVer; this._gutBmVer = this._bmVer;
        let g = "";
        for (let i = 1; i <= n; i++) {
          const bm = this.bookmarks.has(i) ? " bm" : "";
          if (i === this.errLine) { g += `<div class="err${bm}">${i}</div>`; continue; }
          const sev = this._diagByLine.get(i);
          g += sev ? `<div class="d-${sev}${bm}">${i}</div>` : `<div class="${bm.trim()}">${i}</div>`;
        }
        this.gut.innerHTML = g + "<div></div><div></div>";
      }
      this.renderDiags(); this.drawMinimap(); this.updateMmView();
    }
    markError(line) { this.errLine = line; this.paint(); this.gotoLine(line); }
    clearError() { if (this.errLine) { this.errLine = 0; this.paint(); } }

    // ---- Diagnostics: inline squiggles + gutter markers (fed by lint / syntax check) ----------
    setDiagnostics(list) {
      this.diags = (list || []).filter(d => d && d.line > 0).map(d => ({ line: +d.line, sev: d.sev === "warn" ? "warn" : "info", msg: d.msg || "" }));
      this._diagByLine = new Map();
      for (const d of this.diags) { const p = this._diagByLine.get(d.line); if (!p || (p === "info" && d.sev === "warn")) this._diagByLine.set(d.line, d.sev); }
      this._diagVer++;
      this.paint();
    }
    clearDiagnostics() { if (!this.diags.length) return; this.diags = []; this._diagByLine = new Map(); this._diagVer++; this.paint(); }
    renderDiags() {
      if (!this.diagLayer) {
        if (!this.diags.length) return;
        this.diagLayer = h(`<div class="diaglayer" aria-hidden="true"></div>`);
        this.area.appendChild(this.diagLayer);
      }
      if (!this.diags.length) { this.diagLayer.innerHTML = ""; return; }
      const v = this.ta.value, lines = v.split("\n");
      const areaH = this.area.clientHeight;
      let html = "";
      // start index per line (single pass)
      const lineStart = [0]; for (let i = 0; i < lines.length; i++) lineStart.push(lineStart[i] + lines[i].length + 1);
      for (const d of this.diags) {
        const li = d.line; if (li < 1 || li > lines.length) continue;
        const text = lines[li - 1]; const fnw = text.search(/\S/); const fs = fnw < 0 ? 0 : fnw;
        const a = lineStart[li - 1] + fs, b = lineStart[li - 1] + text.length;
        const pa = this.caretXY(a); if (pa.y + pa.lineH < 0 || pa.y > areaH) continue;
        const pb = this.caretXY(b); const w = Math.max(6, pb.x - pa.x);
        html += `<span class="sq sq-${d.sev}" style="left:${pa.x}px;top:${pa.y + pa.lineH - 3}px;width:${w}px"></span>`;
      }
      this.diagLayer.innerHTML = html;
    }

    // ---- IntelliSense: completion popup ------------------------------------------------------
    completionContext() {
      const ta = this.ta, s = ta.selectionStart;
      if (s !== ta.selectionEnd) return null;
      const before = ta.value.slice(0, s);
      let m = /([A-Za-z_][\w]*)\s*([.:])\s*([A-Za-z_]\w*|)$/.exec(before);
      if (m) return { kind: "member", base: m[1], sep: m[2], prefix: m[3], start: s - m[3].length };
      m = /([A-Za-z_][\w]*)$/.exec(before);
      if (m) {
        // Don't complete right after a dot-less field we can't resolve, or inside a number.
        const pc = before[before.length - m[1].length - 1];
        if (pc === "." || pc === ":") return null;
        return { kind: "word", prefix: m[1], start: s - m[1].length };
      }
      return null;
    }
    buildCompletions(ctx) {
      const out = [];
      const add = (label, kind, detail) => out.push({ label, kind, detail: detail || "" });
      if (ctx.kind === "member") {
        const mod = MODS[ctx.base];
        if (mod) for (const k of Object.keys(mod)) add(k, "field", mod[k]);
        // member completion on an unknown base: offer nothing (avoid noise)
      } else {
        const p = ctx.prefix.toLowerCase();
        for (const k of KW) if (k.startsWith(p)) add(k, "keyword", "");
        for (const k of MODNAMES) if (k.toLowerCase().startsWith(p)) add(k, "module", k + " library");
        for (const k of Object.keys(GLOBALS)) if (k.toLowerCase().startsWith(p)) add(k, "function", GLOBALS[k]);
        for (const k of this._syms.names) if (k.toLowerCase().startsWith(p) && k !== ctx.prefix) add(k, "variable", "");
      }
      // de-dup by label, keep first (richer) detail; sort: exact-prefix then alpha.
      const seen = new Map();
      for (const c of out) if (!seen.has(c.label)) seen.set(c.label, c);
      const list = [...seen.values()];
      const p = (ctx.prefix || "").toLowerCase();
      list.sort((a, b) => {
        const ap = a.label.toLowerCase().startsWith(p) ? 0 : 1, bp = b.label.toLowerCase().startsWith(p) ? 0 : 1;
        return ap - bp || a.label.localeCompare(b.label);
      });
      return list.slice(0, 50);
    }
    autoComplete(force) {
      if (!this.intellisense) return;
      const ctx = this.completionContext();
      if (!ctx || (!force && ctx.kind === "word" && ctx.prefix.length < 2)) { this.hideComplete(); if (this.intellisense) this.updateSig(); return; }
      const list = this.buildCompletions(ctx);
      if (!list.length) { this.hideComplete(); return; }
      this._ac = { ctx, list, sel: 0 };
      this.showComplete();
      this.updateSig();
    }
    showComplete() {
      const { list, sel, ctx } = this._ac;
      let pop = this.acEl;
      if (!pop) {
        pop = this.acEl = h(`<div class="acpop" role="listbox"></div>`);
        this.area.appendChild(pop);
        pop.addEventListener("mousedown", e => {
          const it = e.target.closest(".ac-it"); if (!it) return;
          e.preventDefault(); this._ac.sel = +it.dataset.i; this.acceptComplete();
        });
      }
      const KI = { keyword: "K", module: "M", function: "ƒ", field: "ƒ", variable: "x" };
      pop.innerHTML = list.map((c, i) =>
        `<div class="ac-it ${i === sel ? "sel" : ""}" role="option" aria-selected="${i === sel}" data-i="${i}"><span class="ac-k ac-${c.kind}">${KI[c.kind] || "•"}</span><span class="ac-l">${esc(c.label)}</span>${c.detail ? `<span class="ac-d">${esc(c.detail)}</span>` : ""}</div>`
      ).join("");
      const { x, y, lineH } = this.caretXY(ctx.start);
      const maxH = 240;
      pop.style.left = Math.max(0, x) + "px";
      // flip above if not enough room below
      const areaH = this.area.clientHeight;
      if (y + lineH + maxH > areaH && y > maxH) { pop.style.top = ""; pop.style.bottom = (areaH - y + 2) + "px"; }
      else { pop.style.bottom = ""; pop.style.top = (y + lineH + 2) + "px"; }
      pop.hidden = false; this.acOpen = true;
      this.scrollAcIntoView();
    }
    scrollAcIntoView() {
      if (!this.acEl) return;
      const it = this.acEl.children[this._ac.sel];
      if (it) it.scrollIntoView({ block: "nearest" });
    }
    handleAcKey(e) {
      if (e.key === "ArrowDown") { e.preventDefault(); this._ac.sel = (this._ac.sel + 1) % this._ac.list.length; this.showComplete(); return true; }
      if (e.key === "ArrowUp") { e.preventDefault(); this._ac.sel = (this._ac.sel - 1 + this._ac.list.length) % this._ac.list.length; this.showComplete(); return true; }
      if (e.key === "Enter" || e.key === "Tab") { e.preventDefault(); this.acceptComplete(); return true; }
      if (e.key === "Escape") { e.preventDefault(); this.hideComplete(); return true; }
      if (e.key === "ArrowLeft" || e.key === "ArrowRight" || e.key === "Home" || e.key === "End") { this.hideComplete(); return false; }
      return false;
    }
    acceptComplete() {
      const { ctx, list, sel } = this._ac;
      const choice = list[sel]; if (!choice) { this.hideComplete(); return; }
      const ta = this.ta;
      ta.setRangeText(choice.label, ctx.start, ta.selectionStart, "end");
      this.hideComplete();
      ta.dispatchEvent(new Event("input"));
      // Offer signature right away for a function/field.
      if (choice.kind === "function" || choice.kind === "field") this.updateSig();
      ta.focus();
    }
    hideComplete() { if (this.acEl) { this.acEl.hidden = true; } this.acOpen = false; this._ac = null; }

    // ---- IntelliSense: signature help --------------------------------------------------------
    signatureAt() {
      const ta = this.ta, s = ta.selectionStart;
      const v = ta.value.slice(0, s);
      // Walk back to the unmatched '(' that encloses the caret.
      let depth = 0, i = v.length - 1, inStr = 0;
      for (; i >= 0; i--) {
        const c = v[i];
        if (inStr) { if (c === inStr && v[i - 1] !== "\\") inStr = 0; continue; }
        if (c === '"' || c === "'") { inStr = c; continue; }
        if (c === ")" || c === "]" || c === "}") depth++;
        else if (c === "[" || c === "{") { if (depth) depth--; }
        else if (c === "(") { if (depth) depth--; else break; }
        if (i === 0) return null;
      }
      if (i < 0) return null;
      const head = v.slice(0, i);
      let m = /([A-Za-z_][\w]*)\s*([.:])\s*([A-Za-z_]\w*)$/.exec(head);
      if (m && MODS[m[1]] && MODS[m[1]][m[3]]) return MODS[m[1]][m[3]];
      m = /([A-Za-z_][\w]*)$/.exec(head);
      if (m && GLOBALS[m[1]]) return GLOBALS[m[1]];
      return null;
    }
    updateSig() {
      if (!this.intellisense) return;
      const sig = this.signatureAt();
      if (!sig) { this.hideSig(); return; }
      let el = this.sigEl;
      if (!el) { el = this.sigEl = h(`<div class="sighint" aria-hidden="true"></div>`); this.area.appendChild(el); }
      el.textContent = sig;
      const { x, y } = this.caretXY(this.ta.selectionStart);
      el.style.left = Math.max(0, x) + "px";
      el.style.bottom = (this.area.clientHeight - y + 4) + "px";
      el.hidden = false;
    }
    hideSig() { if (this.sigEl) this.sigEl.hidden = true; }

    // ---- Find / replace bar -----------------------------------------------------------------
    openFind(replace) {
      if (!this.findbar) this.buildFind();
      this.findbar.hidden = false;
      this.findbar.classList.toggle("repl", !!replace);
      const sel = this.ta.value.slice(this.ta.selectionStart, this.ta.selectionEnd);
      if (sel && !sel.includes("\n")) this.findInp.value = sel;
      this.findInp.focus(); this.findInp.select();
      this.runFind(false);
    }
    closeFind() { if (this.findbar) { this.findbar.hidden = true; } this.ta.focus(); }
    buildFind() {
      const bar = h(`<div class="findbar" hidden>
        <div class="fb-row">
          <input class="fb-find" type="text" placeholder="${esc(T("ed.find", "Find"))}" aria-label="${esc(T("ed.find", "Find"))}">
          <span class="fb-count" aria-live="polite"></span>
          <button class="btn icon xs ghost fb-nav" data-prev title="${esc(T("ed.prev", "Previous"))}" aria-label="${esc(T("ed.prev", "Previous"))}">↑</button>
          <button class="btn icon xs ghost fb-nav" data-next title="${esc(T("ed.next", "Next"))}" aria-label="${esc(T("ed.next", "Next"))}">↓</button>
          <button class="btn icon xs ghost" data-close title="${esc(T("common.close", "Close"))}" aria-label="${esc(T("common.close", "Close"))}">${icon("x")}</button>
        </div>
        <div class="fb-row fb-replrow">
          <input class="fb-repl" type="text" placeholder="${esc(T("ed.replace", "Replace"))}" aria-label="${esc(T("ed.replace", "Replace"))}">
          <button class="btn xs ghost" data-rep>${esc(T("ed.replaceOne", "Replace"))}</button>
          <button class="btn xs ghost" data-repall>${esc(T("ed.replaceAll", "All"))}</button>
        </div>
      </div>`);
      this.el.appendChild(bar);
      this.findbar = bar;
      this.findInp = $(".fb-find", bar); this.replInp = $(".fb-repl", bar); this.findCount = $(".fb-count", bar);
      this.findInp.addEventListener("input", () => this.runFind(false));
      this.findInp.addEventListener("keydown", e => {
        if (e.key === "Enter") { e.preventDefault(); this.runFind(!e.shiftKey, true); }
        else if (e.key === "Escape") { e.preventDefault(); this.closeFind(); }
      });
      this.replInp.addEventListener("keydown", e => { if (e.key === "Escape") { e.preventDefault(); this.closeFind(); } if (e.key === "Enter") { e.preventDefault(); this.replaceOne(); } });
      $("[data-next]", bar).onclick = () => this.runFind(true, true);
      $("[data-prev]", bar).onclick = () => this.runFind(false, true);
      $("[data-close]", bar).onclick = () => this.closeFind();
      $("[data-rep]", bar).onclick = () => this.replaceOne();
      $("[data-repall]", bar).onclick = () => this.replaceAll();
    }
    matchPositions(needle) {
      const out = []; if (!needle) return out;
      const hay = this.ta.value.toLowerCase(), n = needle.toLowerCase();
      let i = hay.indexOf(n);
      while (i !== -1) { out.push(i); i = hay.indexOf(n, i + Math.max(1, n.length)); }
      return out;
    }
    runFind(forward, move) {
      const needle = this.findInp.value;
      const pos = this.matchPositions(needle);
      if (!needle) { this.findCount.textContent = ""; return; }
      if (!pos.length) { this.findCount.textContent = T("ed.noMatch", "0/0"); this.findbar.classList.add("none"); return; }
      this.findbar.classList.remove("none");
      const from = move ? (forward ? this.ta.selectionEnd : this.ta.selectionStart - 1) : this.ta.selectionStart;
      let idx;
      if (forward) { idx = pos.findIndex(p => p >= from); if (idx === -1) idx = 0; }
      else { for (idx = pos.length - 1; idx > 0 && pos[idx] > from; idx--) {} if (pos[idx] > from) idx = pos.length - 1; }
      const at = pos[idx];
      this.ta.focus({ preventScroll: true });
      this.ta.setSelectionRange(at, at + needle.length);
      const line = this.ta.value.slice(0, at).split("\n").length;
      const rowH = parseFloat(getComputedStyle(this.ta).lineHeight) || 21;
      this.ta.scrollTop = Math.max(0, (line - 6) * rowH);
      this.findCount.textContent = (idx + 1) + "/" + pos.length;
    }
    replaceOne() {
      const needle = this.findInp.value; if (!needle || this.ta.readOnly) return;
      const sel = this.ta.value.slice(this.ta.selectionStart, this.ta.selectionEnd);
      if (sel.toLowerCase() === needle.toLowerCase()) {
        this.ta.setRangeText(this.replInp.value, this.ta.selectionStart, this.ta.selectionEnd, "end");
        this.ta.dispatchEvent(new Event("input"));
      }
      this.runFind(true, true);
    }
    replaceAll() {
      const needle = this.findInp.value; if (!needle || this.ta.readOnly) return;
      const pos = this.matchPositions(needle); if (!pos.length) return;
      const repl = this.replInp.value, v = this.ta.value; let out = "", last = 0;
      for (const p of pos) { out += v.slice(last, p) + repl; last = p + needle.length; }
      out += v.slice(last);
      this.ta.value = out; this.ta.dispatchEvent(new Event("input"));
      this.findCount.textContent = "0/0";
      if (R.toast) R.toast(T("ed.replacedN", "{n} replaced").replace("{n}", pos.length), "ok");
    }
    gotoLine(line) {
      const v = this.ta.value; let pos = 0;
      for (let i = 1; i < line && pos >= 0; i++) pos = v.indexOf("\n", pos) + 1;
      this.ta.focus({ preventScroll: true });
      this.ta.setSelectionRange(pos, pos);
      const rowH = parseFloat(getComputedStyle(this.ta).lineHeight) || 21;
      this.ta.scrollTop = Math.max(0, (line - 6) * rowH);
      this.emitCursor();
    }
    focus() { this.ta.focus(); }
  }
  R.Editor = Editor;
})();
