// ShizukaProtect - developer tools (formatter, linter) implemented in sandboxed Lua.
// See tools.hpp. These never run the user's code; the source is only ever DATA.
#include "tools.hpp"
#include "lint.hpp"

#include <string>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

namespace shz {

namespace {

constexpr int kInstructionBudget = 400 * 1000 * 1000;

void budgetHook(lua_State* L, lua_Debug*) {
    luaL_error(L, "tool instruction budget exceeded");
}

// A single embedded module with a shared Lua 5.3 scanner, returning
//   { format = f(src, indent, tabs) -> text|nil, err ,
//     lint   = f(src, more)        -> jsonArray|nil, err }
const char kToolsLua[] =
R"SHZTOOLS(
local sbyte, ssub, schar, sfmt, srep = string.byte, string.sub, string.char, string.format, string.rep
local sfind, tconcat, tinsert = string.find, table.concat, table.insert

local function is_space(c) return c == 32 or c == 9 or c == 11 or c == 12 or c == 13 end
local function is_digit(c) return c and c >= 48 and c <= 57 end
local function is_hex(c) return is_digit(c) or (c and ((c>=65 and c<=70) or (c>=97 and c<=102))) end
local function is_alpha(c) return c and (c == 95 or (c >= 65 and c <= 90) or (c >= 97 and c <= 122)) end
local function is_alnum(c) return is_alpha(c) or is_digit(c) end

-- Long-bracket helpers -----------------------------------------------------------
local function long_open_level(src, i)
  local j = i + 1; local level = 0
  while sbyte(src, j) == 61 do level = level + 1; j = j + 1 end
  if sbyte(src, j) == 91 then return level, j + 1 end
  return nil
end
local function long_close(src, from, level)
  local n = #src; local i = from
  while i <= n do
    if sbyte(src, i) == 93 then
      local j = i + 1; local e = 0
      while sbyte(src, j) == 61 do e = e + 1; j = j + 1 end
      if e == level and sbyte(src, j) == 93 then return j + 1 end
    end
    i = i + 1
  end
  return nil
end
-- Lua ends a line at \n, \r, \r\n and \n\r alike. `i` is at the first byte of one of these;
-- returns the position after it.
local function after_newline(src, i)
  local a, b = sbyte(src, i, i + 1)
  if (b == 10 or b == 13) and b ~= a then return i + 2 end
  return i + 1
end
local function count_newlines(src, from, to)
  local n = 0
  local i = sfind(src, "[\r\n]", from)
  while i and i <= to do
    n = n + 1
    i = sfind(src, "[\r\n]", after_newline(src, i))
  end
  return n
end
-- A quoted string may span lines: "\" before a line break puts the break into the string, and
-- "\z" skips all white space that follows, line breaks included.
local function short_string_end(src, i)
  local q = sbyte(src, i); local n = #src; local j = i + 1
  while j <= n do
    local c = sbyte(src, j)
    if c == q then return j + 1
    elseif c == 92 then
      local d = sbyte(src, j + 1)
      if d == nil then return nil end
      if d == 122 then j = select(2, sfind(src, "^%s*", j + 2)) + 1
      elseif d == 10 or d == 13 then j = after_newline(src, j + 1)
      else j = j + 2 end
    elseif c == 10 or c == 13 then return nil
    else j = j + 1 end
  end
  return nil
end

-- Full tokenizer with line numbers. Returns list of tokens or nil,err.
-- token = {t=kind, s=text, ln=startline, nl=number_of_internal_newlines}
-- kinds: name number string comment op
local function tokenize(src)
  local n = #src; local i = 1; local line = 1; local toks = {}
  while i <= n do
    local c = sbyte(src, i)
    if c == 10 or c == 13 then line = line + 1; i = after_newline(src, i)
    elseif is_space(c) then i = i + 1
    elseif c == 45 and sbyte(src, i + 1) == 45 then
      local start = i; local startln = line; i = i + 2
      local long = false
      if sbyte(src, i) == 91 then
        local level, content = long_open_level(src, i)
        if level then
          local e = long_close(src, content, level)
          if not e then return nil, "unterminated long comment (line " .. startln .. ")" end
          long = true
          local nl = count_newlines(src, start, e - 1)
          toks[#toks+1] = {t="comment", s=ssub(src, start, e-1), ln=startln, nl=nl}
          line = line + nl; i = e
        end
      end
      if not long then
        i = sfind(src, "[\r\n]", i) or n + 1
        toks[#toks+1] = {t="comment", s=ssub(src, start, i-1), ln=startln, nl=0}
      end
    elseif c == 91 then
      local level, content = long_open_level(src, i)
      if level then
        local e = long_close(src, content, level)
        if not e then return nil, "unterminated long string (line " .. line .. ")" end
        local nl = count_newlines(src, i, e - 1)
        toks[#toks+1] = {t="string", s=ssub(src, i, e-1), ln=line, nl=nl}
        line = line + nl; i = e
      else
        toks[#toks+1] = {t="op", s="[", ln=line, nl=0}; i = i + 1
      end
    elseif c == 34 or c == 39 then
      local e = short_string_end(src, i)
      if not e then return nil, "unterminated string (line " .. line .. ")" end
      local nl = count_newlines(src, i, e - 1)
      toks[#toks+1] = {t="string", s=ssub(src, i, e-1), ln=line, nl=nl}
      line = line + nl; i = e
    elseif is_digit(c) or (c == 46 and is_digit(sbyte(src, i + 1))) then
      local j = i
      if c == 48 and (sbyte(src, i+1) == 120 or sbyte(src, i+1) == 88) then
        j = i + 2
        while true do local d = sbyte(src, j)
          if d == nil then break end
          if is_hex(d) or d == 46 then j = j + 1
          elseif d == 112 or d == 80 then j = j + 1; if sbyte(src,j)==43 or sbyte(src,j)==45 then j=j+1 end
          else break end
        end
      else
        j = i
        while true do local d = sbyte(src, j)
          if d == nil then break end
          if is_digit(d) or d == 46 then j = j + 1
          elseif d == 101 or d == 69 then j = j + 1; if sbyte(src,j)==43 or sbyte(src,j)==45 then j=j+1 end
          else break end
        end
      end
      toks[#toks+1] = {t="number", s=ssub(src, i, j-1), ln=line, nl=0}; i = j
    elseif is_alpha(c) then
      local j = i + 1
      while is_alnum(sbyte(src, j)) do j = j + 1 end
      toks[#toks+1] = {t="name", s=ssub(src, i, j-1), ln=line, nl=0}; i = j
    else
      local three = ssub(src, i, i+2); local two = ssub(src, i, i+1)
      if three == "..." then toks[#toks+1] = {t="op", s="...", ln=line, nl=0}; i = i + 3
      elseif two==".." or two=="==" or two=="~=" or two=="<=" or two==">="
          or two=="<<" or two==">>" or two=="//" or two=="::" then
        toks[#toks+1] = {t="op", s=two, ln=line, nl=0}; i = i + 2
      else
        toks[#toks+1] = {t="op", s=ssub(src, i, i), ln=line, nl=0}; i = i + 1
      end
    end
  end
  return toks
end

local KW = {}
for w in ("and break do else elseif end false for function goto if in local nil not or repeat return then true until while"):gmatch("%S+") do KW[w] = true end

-- =========================== FORMATTER ==========================================
-- Re-indents by block depth. Only white space at the start and end of a line and runs of
-- blank lines are changed. What lies inside a string or comment that spans lines is left
-- byte-for-byte, because there it is content.
local OPEN_SELF = { ["then"]=1, ["do"]=1, ["function"]=1, ["repeat"]=1, ["{"]=1, ["("]=1, ["["]=1 }
local CLOSE_SELF = { ["end"]=1, ["until"]=1, ["}"]=1, [")"]=1, ["]"]=1 }
local DEDENT_FIRST = { ["end"]=1, ["until"]=1, ["else"]=1, ["elseif"]=1, ["}"]=1, [")"]=1, ["]"]=1 }

local function format(src, indent, tabs)
  local toks, err = tokenize(src)
  if not toks then return nil, err end
  local rawlines = {}
  for ln in (src .. "\n"):gmatch("(.-)\n") do rawlines[#rawlines+1] = ln end

  -- Frozen lines: any line whose first column sits inside a multiline string/comment. The
  -- end of a line is inside one if the next line is frozen.
  local frozen = {}
  for _, tk in ipairs(toks) do
    if tk.nl and tk.nl > 0 then
      for k = tk.ln + 1, tk.ln + tk.nl do frozen[k] = true end
    end
  end

  -- Per line: the ordered structural tokens (keywords/brackets) that START on that line.
  local perline = {}
  for _, tk in ipairs(toks) do
    if tk.nl == 0 and (tk.t == "name" and KW[tk.s] or tk.t == "op") then
      local L = tk.ln; perline[L] = perline[L] or {}; perline[L][#perline[L]+1] = tk.s
    end
  end

  local unit = tabs and "\t" or srep(" ", indent)
  local out = {}
  local depth = 0
  local blank = 0
  for L = 1, #rawlines do
    local content = rawlines[L]
    if not frozen[L + 1] then content = content:gsub("%s+$", "") end
    if not frozen[L] then content = content:gsub("^%s+", "") end
    if content == "" and not frozen[L] then
      blank = blank + 1
      if blank == 1 then out[#out+1] = "" end  -- a run of blank lines becomes one
    else
      blank = 0
      local toksOnLine = perline[L] or {}
      if not frozen[L] then
        local thisDepth = depth
        if DEDENT_FIRST[toksOnLine[1]] then thisDepth = depth - 1 end
        if thisDepth < 0 then thisDepth = 0 end
        content = srep(unit, thisDepth) .. content
      end
      out[#out+1] = content
      -- apply depth deltas for next line
      for _, s in ipairs(toksOnLine) do
        if s == "elseif" then depth = depth - 1
        elseif OPEN_SELF[s] then depth = depth + 1
        elseif CLOSE_SELF[s] then depth = depth - 1 end
      end
      if depth < 0 then depth = 0 end
    end
  end

  -- Trim leading/trailing blank lines; final newline.
  local text = tconcat(out, "\n"):gsub("^\n+", ""):gsub("\n+$", "")
  return text .. "\n"
end

-- =========================== LINTER =============================================
-- `more` holds the findings of lint.cpp, which parses the code; they are listed with these.
-- A single structural pass with a scope stack. Catches the real, common Lua bugs that
-- need no type system:
--   * implicit (accidental) global writes  -- the #1 "forgot local" bug
--   * reads of an unknown global           -- likely a typo / missing require
--   * unused locals                        -- dead bindings
-- plus a couple of smells. Approximate (no full parse) but conservative: it only flags
-- things it is confident about, and never rewrites code.
local STDGLOBALS = {}
for w in ([[_G _VERSION _ENV assert collectgarbage dofile error getmetatable ipairs load loadfile loadstring next pairs pcall print rawequal rawget rawlen rawset require select setmetatable tonumber tostring type unpack xpcall string table math io os coroutine utf8 debug package arg bit32 self]]):gmatch("%S+") do STDGLOBALS[w] = true end

local function lint(src, more)
  local toks, err = tokenize(src)
  if not toks then return nil, err end
  local code = {}
  for _, tk in ipairs(toks) do if tk.t ~= "comment" then code[#code+1] = tk end end
  local N = #code

  local function op(i, s) local t = code[i]; return t and t.t == "op" and t.s == s end
  local function name(i) local t = code[i]; return t and t.t == "name" and not KW[t.s] end
  local function isHead(i)
    local p = code[i-1]
    return not (p and p.t == "op" and (p.s == "." or p.s == ":"))
  end
  -- last token index of an lvalue whose head is at i (skips .field and [expr] suffixes)
  local function skipSuffix(i)
    local j = i
    while true do
      local u = code[j+1]
      if u and u.t == "op" and u.s == "." and code[j+2] and code[j+2].t == "name" then j = j + 2
      elseif u and u.t == "op" and u.s == "[" then
        local d = 1; local k = j + 2
        while k <= N and d > 0 do if op(k,"[") then d=d+1 elseif op(k,"]") then d=d-1 end; k = k + 1 end
        j = k - 1
      else break end
    end
    return j
  end
  -- true if the name at i is assigned itself (handles a, b.c = ...). In "a.b = 1" it is only
  -- read: that sets a field of a table that has to exist.
  local function assignTarget(i)
    local j = skipSuffix(i)
    if j ~= i then return false end
    local nx = code[j+1]
    if nx and nx.t == "op" and nx.s == "=" then return true end
    while nx and nx.t == "op" and nx.s == "," do
      local h = j + 2
      if not (code[h] and code[h].t == "name" and not KW[code[h].s]) then return false end
      j = skipSuffix(h); nx = code[j+1]
      if nx and nx.t == "op" and nx.s == "=" then return true end
    end
    return false
  end
  -- table-constructor key "name =" : previous token is '{' or ',' inside braces
  local function isTableKey(i, braceDepth)
    if braceDepth <= 0 then return false end
    local p = code[i-1]
    if not (p and p.t == "op" and (p.s == "{" or p.s == ",")) then return false end
    return op(i+1, "=")
  end

  -- ---- PASS 1: collect every global that is DEFINED somewhere (assignment target or
  -- function definition). Reads of these are then not reported as "undefined". -------
  local defined = {}
  do
    local i = 1; local bd = 0
    while i <= N do
      local t = code[i]
      if t.t == "op" and t.s == "{" then bd = bd + 1
      elseif t.t == "op" and t.s == "}" then bd = bd - 1
      elseif t.t == "name" and t.s == "function" then
        local j = i + 1
        if name(j) then defined[code[j].s] = true end
      elseif t.t == "name" and not KW[t.s] and isHead(i) and not isTableKey(i, bd) then
        if bd == 0 and assignTarget(i) then defined[t.s] = true end
      end
      i = i + 1
    end
  end

  local findings = more
  local reported = {}  -- dedupe implicit/unknown globals by "code:name"
  local function add(ln, sev, codeId, msg) findings[#findings+1] = {line=ln, sev=sev, code=codeId, msg=msg} end

  local scopes = { {} }
  local function push() scopes[#scopes+1] = {} end
  local function pop()
    local s = scopes[#scopes]
    for nm, info in pairs(s) do
      if not info.used and nm ~= "_" and nm ~= "self" and nm ~= "..." then
        add(info.line, "info", "unused-local", "local '" .. nm .. "' is never used")
      end
    end
    scopes[#scopes] = nil
  end
  local function declare(nm, ln) if nm == "..." then return end scopes[#scopes][nm] = {line=ln, used=false} end
  local function markUsed(nm)
    for k = #scopes, 1, -1 do if scopes[k][nm] ~= nil then scopes[k][nm].used = true; return true end end
    return false
  end
  local function kw(i, w) local t = code[i]; return t and t.t == "name" and t.s == w end
  -- index after the expression that starts at i
  local BINARY = {}
  for w in ("+ - * / % ^ .. == ~= < > <= >= // & | ~ << >> and or"):gmatch("%S+") do BINARY[w] = true end
  local function skipExpression(i)
    local depth = 0         -- open brackets and blocks of functions
    local operand = true    -- an operand has to come next
    while i <= N do
      local t = code[i]; local s = t.s
      local word = t.t == "name" and KW[s]
      if word and (s == "function" or s == "if" or s == "do" or s == "repeat")
          or t.t == "op" and (s == "(" or s == "[" or s == "{") then
        -- a call or index goes on with the operand; a block can only start inside one
        if depth == 0 and not operand and word then return i end
        depth = depth + 1
      elseif word and (s == "end" or s == "until") or t.t == "op" and (s == ")" or s == "]" or s == "}") then
        if depth == 0 then return i end
        depth = depth - 1
        if depth == 0 then operand = false end
      elseif depth > 0 then -- skipped with what it is in
      elseif operand then
        if not (word and s == "not" or t.t == "op" and (s == "-" or s == "#" or s == "~")) then operand = false end
      elseif (t.t == "op" or word) and BINARY[s] then operand = true
      elseif t.t == "op" and (s == "." or s == ":") then i = i + 1  -- and the name
      elseif t.t ~= "string" then return i end
      i = i + 1
    end
    return i
  end

  local i = 1; local bd = 0
  local untilEnds = {}  -- where the scopes of "repeat" close: their locals are visible in the condition
  while i <= N do
    while untilEnds[#untilEnds] and i >= untilEnds[#untilEnds] do untilEnds[#untilEnds] = nil; pop() end
    local t = code[i]
    if t.t == "op" and t.s == "{" then bd = bd + 1; i = i + 1
    elseif t.t == "op" and t.s == "}" then bd = bd - 1; i = i + 1
    elseif t.t == "name" and (t.s == "do" or t.s == "then" or t.s == "repeat") then push(); i = i + 1
    elseif t.t == "name" and t.s == "end" then pop(); i = i + 1
    elseif t.t == "name" and t.s == "until" then i = i + 1; untilEnds[#untilEnds+1] = skipExpression(i)
    elseif t.t == "name" and (t.s == "else" or t.s == "elseif") then pop(); push(); i = i + 1
    elseif t.t == "name" and t.s == "goto" and name(i+1) then i = i + 2  -- a label, not a variable
    elseif op(i, "::") and op(i+2, "::") then i = i + 3
    elseif t.t == "name" and t.s == "for" then
      push(); i = i + 1
      while name(i) do declare(code[i].s, code[i].ln); i = i + 1; if op(i, ",") then i = i + 1 else break end end
      local inner = 0  -- blocks of functions in the header, whose "do" does not open the loop
      while i <= N and not (inner <= 0 and kw(i, "do")) do
        if name(i) and isHead(i) then markUsed(code[i].s)
        elseif kw(i, "function") or kw(i, "if") or kw(i, "do") or kw(i, "repeat") then inner = inner + 1
        elseif kw(i, "end") or kw(i, "until") then inner = inner - 1 end
        i = i + 1
      end
      if code[i] and code[i].s == "do" then i = i + 1 end  -- scope already pushed
    elseif t.t == "name" and t.s == "function" then
      push(); i = i + 1
      while name(i) do
        markUsed(code[i].s); i = i + 1
        if op(i, ":") then declare("self", code[i].ln) end
        if op(i, ".") or op(i, ":") then i = i + 1 else break end
      end
      if op(i, "(") then
        i = i + 1
        while not op(i, ")") and i <= N do
          if name(i) then declare(code[i].s, code[i].ln) elseif op(i, "...") then end
          i = i + 1
        end
        if op(i, ")") then i = i + 1 end
      end
    elseif t.t == "name" and t.s == "local" then
      i = i + 1
      if kw(i, "function") then
        i = i + 1
        if name(i) then declare(code[i].s, code[i].ln); i = i + 1 end
        push()
        if op(i, "(") then
          i = i + 1
          while not op(i, ")") and i <= N do
            if name(i) then declare(code[i].s, code[i].ln) end
            i = i + 1
          end
          if op(i, ")") then i = i + 1 end
        end
      else
        -- local a, b <attrib> [= rhs] : collect decl names, then let the main loop
        -- process the RHS normally (so RHS reads are attributed correctly).
        local decls = {}
        while name(i) do
          decls[#decls+1] = {s=code[i].s, ln=code[i].ln}
          i = i + 1
          if op(i, "<") then while i <= N and not op(i, ">") do i = i + 1 end; if op(i, ">") then i = i + 1 end end
          if op(i, ",") then i = i + 1 else break end
        end
        for _, d in ipairs(decls) do declare(d.s, d.ln) end
        -- do NOT skip the RHS; fall through so '=' and the expression are processed below
      end
    elseif t.t == "name" and not KW[t.s] then
      local nm = t.s
      if isHead(i) then
        if isTableKey(i, bd) then
          i = i + 1  -- a table field key, not a variable
        elseif not markUsed(nm) then
          if bd == 0 and assignTarget(i) then
            if not reported["w:" .. nm] then
              reported["w:" .. nm] = true
              add(t.ln, "warn", "implicit-global", "assignment creates a global '" .. nm .. "' (did you mean 'local'?)")
            end
          elseif not STDGLOBALS[nm] and not defined[nm] then
            if not reported["r:" .. nm] then
              reported["r:" .. nm] = true
              add(t.ln, "info", "unknown-global", "reference to undefined global '" .. nm .. "'")
            end
          end
          i = i + 1
        else
          i = i + 1
        end
      else
        i = i + 1
      end
    else
      i = i + 1
    end
  end
  while #scopes > 0 do pop() end

  table.sort(findings, function(a,b) if a.line~=b.line then return a.line<b.line end return a.code<b.code end)

  -- emit JSON (values are controlled; still escape strings)
  local function esc(s)
    return (s:gsub('[%z\1-\31\\"]', function(ch)
      local b = sbyte(ch)
      if ch == '"' then return '\\"' elseif ch == '\\' then return '\\\\'
      elseif b == 10 then return '\\n' elseif b == 13 then return '\\r' elseif b == 9 then return '\\t'
      else return sfmt('\\u%04x', b) end
    end))
  end
  local parts = {}
  for _, f in ipairs(findings) do
    parts[#parts+1] = sfmt('{"line":%d,"sev":"%s","code":"%s","msg":"%s"}', f.line, f.sev, f.code, esc(f.msg))
  end
  return "[" .. tconcat(parts, ",") .. "]"
end

-- =========================== MINIFIER ===========================================
-- Drops comments and all non-significant whitespace, re-emitting the token stream with
-- the minimum spacing needed to keep it lexically identical. The caller re-compiles the
-- result as a safety net, so a wrong join can never ship. Strings/long strings are kept
-- byte-for-byte. This only shrinks whitespace; it does NOT rename or encrypt (that is the
-- separate obfuscate/virtualize protection).
local MERGE2 = { ["=="]=1,["~="]=1,["<="]=1,[">="]=1,[".."]=1,["::"]=1,["//"]=1,["<<"]=1,[">>"]=1,["--"]=1,["[["]=1 }
local function minify(src)
  local toks, err = tokenize(src)
  if not toks then return nil, err end
  local out = {}
  local prevs, prevk = nil, nil
  for _, tk in ipairs(toks) do
    if tk.t ~= "comment" then
      local s = tk.s
      if prevs then
        local la = sbyte(prevs, #prevs); local fb = sbyte(s, 1)
        local wordA = is_alnum(la); local wordB = is_alnum(fb)
        local space = false
        if wordA and wordB then space = true
        else
          if MERGE2[schar(la) .. schar(fb)] then space = true end
          if prevk == "number" and fb == 46 then space = true end        -- 1 .. 2  (avoid 1..)
          if prevk == "number" and wordB then space = true end           -- 1. and
        end
        if space then out[#out+1] = " " end
      end
      out[#out+1] = s
      prevs = s; prevk = tk.t
    end
  end
  return tconcat(out)
end

-- =========================== METRICS ============================================
-- Source-level code statistics (no execution, no bytecode). Returns a JSON object.
local OPEN_D = { ["then"]=1, ["do"]=1, ["function"]=1, ["repeat"]=1, ["{"]=1, ["("]=1, ["["]=1 }
local CLOSE_D = { ["end"]=1, ["until"]=1, ["}"]=1, [")"]=1, ["]"]=1 }
local DECISION = { ["if"]=1, ["elseif"]=1, ["for"]=1, ["while"]=1, ["and"]=1, ["or"]=1 }
local function metrics(src)
  local toks, err = tokenize(src)
  if not toks then return nil, err end
  local rawlines = {}
  for ln in (src .. "\n"):gmatch("(.-)\n") do rawlines[#rawlines+1] = ln end
  local total = #rawlines
  local longest = 0
  for _, ln in ipairs(rawlines) do if #ln > longest then longest = #ln end end

  local hasCode, hasComment = {}, {}
  for _, tk in ipairs(toks) do
    local tag = (tk.t == "comment") and hasComment or hasCode
    for L = tk.ln, tk.ln + (tk.nl or 0) do tag[L] = true end
  end
  local codeL, commentL, blankL = 0, 0, 0
  for L = 1, total do
    if hasCode[L] then codeL = codeL + 1
    elseif hasComment[L] then commentL = commentL + 1
    else blankL = blankL + 1 end
  end

  local ntok, nfunc, decisions, depth, maxDepth = 0, 0, 0, 0, 0
  for _, tk in ipairs(toks) do
    if tk.t ~= "comment" then
      ntok = ntok + 1
      local s = tk.s
      if tk.t == "name" and s == "function" then nfunc = nfunc + 1 end
      if tk.t == "name" and DECISION[s] then decisions = decisions + 1 end
      if tk.t == "name" and s == "elseif" then
        -- elseif closes+opens: net depth unchanged
      elseif OPEN_D[s] then depth = depth + 1; if depth > maxDepth then maxDepth = depth end
      elseif CLOSE_D[s] then depth = depth - 1; if depth < 0 then depth = 0 end end
    end
  end
  local chars = #src
  local avg = total > 0 and math.floor(chars / total + 0.5) or 0
  return sfmt('{"lines":%d,"code":%d,"comment":%d,"blank":%d,"chars":%d,"tokens":%d,"functions":%d,"maxDepth":%d,"decisions":%d,"complexity":%d,"longestLine":%d,"avgLineLen":%d}',
    total, codeL, commentL, blankL, chars, ntok, nfunc, maxDepth, decisions, decisions + 1, longest, avg)
end

-- =========================== STRINGS ============================================
-- Extracts every string literal (short and long) with its 1-based line and kind.
-- Returns a JSON array: [{"line":N,"kind":"short|long","len":N,"text":"<raw literal>"}]
-- The literal text is returned verbatim (including the surrounding quotes/brackets),
-- JSON-escaped; the source is never executed, so escape sequences are not interpreted.
local function json_escape(s)
  return (s:gsub('[%z\1-\31\\"]', function(c)
    local map = {['"']='\\"', ['\\']='\\\\', ['\n']='\\n', ['\r']='\\r', ['\t']='\\t', ['\b']='\\b', ['\f']='\\f'}
    return map[c] or sfmt('\\u%04x', sbyte(c))
  end))
end
local function strings(src)
  local toks, err = tokenize(src)
  if not toks then return nil, err end
  local out = {}
  for _, tk in ipairs(toks) do
    if tk.t == "string" then
      local kind = (sbyte(tk.s, 1) == 91) and "long" or "short"
      out[#out+1] = sfmt('{"line":%d,"kind":"%s","len":%d,"text":"%s"}', tk.ln, kind, #tk.s, json_escape(tk.s))
    end
  end
  return "[" .. tconcat(out, ",") .. "]"
end

return {
  format = function(src, indent, tabs)
    local ok, a, b = pcall(format, src, indent, tabs)
    if not ok then return nil, tostring(a) end
    return a, b
  end,
  lint = function(src, more)
    local ok, a, b = pcall(lint, src, more)
    if not ok then return nil, tostring(a) end
    return a, b
  end,
  minify = function(src)
    local ok, a, b = pcall(minify, src)
    if not ok then return nil, tostring(a) end
    return a, b
  end,
  metrics = function(src)
    local ok, a, b = pcall(metrics, src)
    if not ok then return nil, tostring(a) end
    return a, b
  end,
  strings = function(src)
    local ok, a, b = pcall(strings, src)
    if not ok then return nil, tostring(a) end
    return a, b
  end,
}
)SHZTOOLS";

// Load the module and leave the returned table on the stack top. Returns false+err on failure.
bool loadToolsModule(lua_State* L, std::string& err) {
    if (luaL_loadbufferx(L, kToolsLua, sizeof(kToolsLua) - 1, "=shz.tools", "t") != LUA_OK) {
        const char* m = lua_tostring(L, -1);
        err = std::string("tools module failed to load: ") + (m ? m : "?");
        return false;
    }
    if (lua_pcall(L, 0, 1, 0) != LUA_OK) {
        const char* m = lua_tostring(L, -1);
        err = std::string("tools module failed to init: ") + (m ? m : "?");
        return false;
    }
    if (!lua_istable(L, -1)) { err = "tools module did not return a table"; return false; }
    return true;
}

// Every line break (\n, \r, \r\n, \n\r) as \n, as Lua itself reads it, so that lines can be counted
// and split simply. It is the same program: Lua does this inside strings too.
std::string unixLines(const std::string& s) {
    if (s.find('\r') == std::string::npos) return s;
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        bool brk = s[i] == '\n' || s[i] == '\r';
        out += brk ? '\n' : s[i];
        if (brk && i + 1 < s.size() && s[i + 1] != s[i] && (s[i + 1] == '\n' || s[i + 1] == '\r')) i++;
    }
    return out;
}

lua_State* newToolState() {
    lua_State* L = luaL_newstate();
    if (!L) return nullptr;
    luaL_requiref(L, "_G", luaopen_base, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1); lua_pop(L, 1);
    lua_sethook(L, budgetHook, LUA_MASKCOUNT, kInstructionBudget);
    return L;
}

}  // namespace

bool formatLua(const std::string& source, int indentWidth, bool useTabs, std::string& out, std::string& err) {
    const std::string src = unixLines(source);
    if (indentWidth < 1) indentWidth = 2;
    if (indentWidth > 8) indentWidth = 8;
    lua_State* L = newToolState();
    if (!L) { err = "could not create Lua state"; return false; }
    if (!loadToolsModule(L, err)) { lua_close(L); return false; }
    lua_getfield(L, -1, "format");
    lua_pushlstring(L, src.data(), src.size());
    lua_pushinteger(L, indentWidth);
    lua_pushboolean(L, useTabs ? 1 : 0);
    if (lua_pcall(L, 3, 2, 0) != LUA_OK) {
        const char* m = lua_tostring(L, -1);
        err = std::string("format failed: ") + (m ? m : "?");
        lua_close(L); return false;
    }
    if (lua_isstring(L, -2)) {
        size_t n = 0; const char* s = lua_tolstring(L, -2, &n);
        out.assign(s, n); lua_close(L); return true;
    }
    const char* m = lua_tostring(L, -1);
    err = std::string("format declined: ") + (m ? m : "unknown reason");
    lua_close(L); return false;
}

bool lintLua(const std::string& source, std::string& out, std::string& err) {
    const std::string src = unixLines(source);
    lua_State* L = newToolState();
    if (!L) { err = "could not create Lua state"; return false; }
    if (!loadToolsModule(L, err)) { lua_close(L); return false; }
    std::vector<Finding> more = findMistakes(src);
    lua_getfield(L, -1, "lint");
    lua_pushlstring(L, src.data(), src.size());
    lua_createtable(L, int(more.size()), 0);
    for (size_t i = 0; i < more.size(); i++) {
        lua_createtable(L, 0, 4);
        lua_pushinteger(L, more[i].line);
        lua_setfield(L, -2, "line");
        lua_pushstring(L, more[i].warn ? "warn" : "info");
        lua_setfield(L, -2, "sev");
        lua_pushstring(L, more[i].code);
        lua_setfield(L, -2, "code");
        lua_pushlstring(L, more[i].message.data(), more[i].message.size());
        lua_setfield(L, -2, "msg");
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    if (lua_pcall(L, 2, 2, 0) != LUA_OK) {
        const char* m = lua_tostring(L, -1);
        err = std::string("lint failed: ") + (m ? m : "?");
        lua_close(L); return false;
    }
    if (lua_isstring(L, -2)) {
        size_t n = 0; const char* s = lua_tolstring(L, -2, &n);
        out.assign(s, n); lua_close(L); return true;
    }
    const char* m = lua_tostring(L, -1);
    err = std::string("lint declined: ") + (m ? m : "unknown reason");
    lua_close(L); return false;
}

// Shared single-string-return runner for the remaining tool functions.
static bool runToolString(const char* fn, const std::string& src, std::string& out, std::string& err) {
    lua_State* L = newToolState();
    if (!L) { err = "could not create Lua state"; return false; }
    if (!loadToolsModule(L, err)) { lua_close(L); return false; }
    lua_getfield(L, -1, fn);
    lua_pushlstring(L, src.data(), src.size());
    if (lua_pcall(L, 1, 2, 0) != LUA_OK) {
        const char* m = lua_tostring(L, -1);
        err = std::string(fn) + " failed: " + (m ? m : "?");
        lua_close(L); return false;
    }
    if (lua_isstring(L, -2)) {
        size_t n = 0; const char* s = lua_tolstring(L, -2, &n);
        out.assign(s, n); lua_close(L); return true;
    }
    const char* m = lua_tostring(L, -1);
    err = std::string(fn) + " declined: " + (m ? m : "unknown reason");
    lua_close(L); return false;
}

bool minifyLua(const std::string& src, std::string& out, std::string& err) { return runToolString("minify", src, out, err); }
bool metricsLua(const std::string& src, std::string& out, std::string& err) { return runToolString("metrics", unixLines(src), out, err); }
bool stringsLua(const std::string& src, std::string& out, std::string& err) { return runToolString("strings", src, out, err); }

}  // namespace shz
