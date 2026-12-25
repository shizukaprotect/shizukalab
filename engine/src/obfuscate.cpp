// ShizukaProtect - Lua source->source obfuscator implementation.
//
// The obfuscator is authored in Lua (see the embedded kObfuscatorLua below) and runs in
// a fresh, sandboxed Lua state with only base/string/table/math opened -- no io, os,
// debug, package or coroutine, so the transform cannot touch the host even if it had a
// bug. Every call gets its own state, which is closed before returning. An instruction
// budget bounds pathological inputs. Any error (tokenize failure, non-compiling output,
// raised error, OOM) is reported as a clean `false` so the engine falls back to the
// original source and never ships broken output.
#include "obfuscate.hpp"

#include <string>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

namespace shz {

namespace {

// Bound the obfuscator so a hostile/huge input cannot spin forever (the transform is
// O(n), so this is generous: it only trips on pathological blow-ups).
constexpr int kInstructionBudget = 400 * 1000 * 1000;

void budgetHook(lua_State* L, lua_Debug*) {
    luaL_error(L, "obfuscator instruction budget exceeded");
}

// The embedded obfuscator module. It returns a function `f(src, level)` that yields
// either (newsource, info_table) or (nil, errmessage). This embedded copy is the single
// source of truth for the transform.
const char kObfuscatorLua[] =
R"SHZOBF(
-- ShizukaProtect obfuscator: Lua 5.3 source -> source transform.
-- Semantics-preserving. Pure Lua (base/string/table/math only). Returns new source.
-- On ANY internal error the C++ caller falls back to the original source, but we also
-- guard here and return the original on failure.

local sbyte, schar, ssub, sfmt = string.byte, string.char, string.sub, string.format
local tconcat = table.concat

-- ---- deterministic tiny PRNG (stable output; no reliance on math.random state) ----
local function new_rng(seed)
  local s = seed & 0x7fffffff
  if s == 0 then s = 0x1234567 end
  return function(n)
    s = (s * 1103515245 + 12345) & 0x7fffffff
    if n and n > 0 then return s % n end
    return s
  end
end

-- =================================================================================
-- Tokenizer (real Lua 5.3 lexer: skips comments, long strings/comments, escapes).
-- Each token: {t=kind, s=rawtext}. kinds: name number string op  (eof is implicit).
-- =================================================================================
local function is_space(c) return c == 32 or (c >= 9 and c <= 13) end
local function is_digit(c) return c >= 48 and c <= 57 end
local function is_hex(c)
  return is_digit(c) or (c >= 65 and c <= 70) or (c >= 97 and c <= 102)
end
local function is_alpha(c)
  return c == 95 or (c >= 65 and c <= 90) or (c >= 97 and c <= 122)
end
local function is_alnum(c) return is_alpha(c) or is_digit(c) end

-- Scan a long bracket opener at position i (byte of '['). Returns level (>=0) or nil.
local function long_open_level(src, i)
  -- src[i] == '['
  local j = i + 1
  local level = 0
  while sbyte(src, j) == 61 do -- '='
    level = level + 1
    j = j + 1
  end
  if sbyte(src, j) == 91 then -- '['
    return level, j + 1 -- content starts at j+1
  end
  return nil
end

-- Find end of a long bracket content opened with 'level' '=' starting at 'from'.
-- Returns index just past the closing bracket, or nil if unterminated.
local function long_close(src, from, level)
  local n = #src
  local i = from
  while i <= n do
    if sbyte(src, i) == 93 then -- ']'
      local j = i + 1
      local e = 0
      while sbyte(src, j) == 61 do e = e + 1; j = j + 1 end
      if e == level and sbyte(src, j) == 93 then
        return j + 1
      end
    end
    i = i + 1
  end
  return nil
end

-- Scan a short string starting at quote position i. Returns index past closing quote,
-- or nil on malformed (unterminated / raw newline).
local function short_string_end(src, i)
  local q = sbyte(src, i)
  local n = #src
  local j = i + 1
  while j <= n do
    local c = sbyte(src, j)
    if c == q then
      return j + 1
    elseif c == 92 then -- backslash: skip the escape
      local d = sbyte(src, j + 1)
      if d == nil then return nil end
      if d == 122 then -- '\z' : skips following whitespace (incl. newlines)
        j = j + 2
        while is_space(sbyte(src, j) or 0) do j = j + 1 end
      elseif (d == 13 and sbyte(src, j + 2) == 10) or (d == 10 and sbyte(src, j + 2) == 13) then
        j = j + 3 -- '\<newline>' where the line break is two bytes long
      else
        -- \ddd, \xXX, \u{...}, escaped quote/backslash, and the '\<newline>' line
        -- continuation are all covered by skipping exactly one char after '\'.
        j = j + 2
      end
    elseif c == 10 or c == 13 then -- raw newline in short string => malformed
      return nil
    else
      j = j + 1
    end
  end
  return nil
end

-- Returns a list of tokens, or nil,err.
local function tokenize(src)
  local n = #src
  local i = 1
  local toks = {}
  while i <= n do
    local c = sbyte(src, i)
    if is_space(c) then
      i = i + 1
    elseif c == 45 and sbyte(src, i + 1) == 45 then -- comment "--"
      i = i + 2
      if sbyte(src, i) == 91 then -- maybe long comment
        local level, content = long_open_level(src, i)
        if level then
          local e = long_close(src, content, level)
          if not e then return nil, "unterminated long comment" end
          i = e
        else
          -- line comment
          while i <= n and sbyte(src, i) ~= 10 do i = i + 1 end
        end
      else
        while i <= n and sbyte(src, i) ~= 10 do i = i + 1 end
      end
    elseif c == 91 then -- '[': long string or '[' punctuation
      local level, content = long_open_level(src, i)
      if level then
        local e = long_close(src, content, level)
        if not e then return nil, "unterminated long string" end
        toks[#toks + 1] = { t = "string", s = ssub(src, i, e - 1) }
        i = e
      else
        toks[#toks + 1] = { t = "op", s = "[" }
        i = i + 1
      end
    elseif c == 34 or c == 39 then -- '"' or "'"
      local e = short_string_end(src, i)
      if not e then return nil, "unterminated string" end
      toks[#toks + 1] = { t = "string", s = ssub(src, i, e - 1) }
      i = e
    elseif is_digit(c) or (c == 46 and is_digit(sbyte(src, i + 1))) then
      -- number (hex or decimal, int or float)
      local j = i
      if c == 48 and (sbyte(src, i + 1) == 120 or sbyte(src, i + 1) == 88) then -- 0x / 0X
        j = i + 2
        while true do
          local d = sbyte(src, j)
          if d == nil then break end
          if is_hex(d) or d == 46 then
            j = j + 1
          elseif d == 112 or d == 80 then -- p/P exponent
            j = j + 1
            if sbyte(src, j) == 43 or sbyte(src, j) == 45 then j = j + 1 end
          else
            break
          end
        end
      else
        while true do
          local d = sbyte(src, j)
          if d == nil then break end
          if is_digit(d) or d == 46 then
            j = j + 1
          elseif d == 101 or d == 69 then -- e/E exponent
            j = j + 1
            if sbyte(src, j) == 43 or sbyte(src, j) == 45 then j = j + 1 end
          else
            break
          end
        end
      end
      toks[#toks + 1] = { t = "number", s = ssub(src, i, j - 1) }
      i = j
    elseif is_alpha(c) then
      local j = i + 1
      while is_alnum(sbyte(src, j) or 0) do j = j + 1 end
      toks[#toks + 1] = { t = "name", s = ssub(src, i, j - 1) }
      i = j
    else
      -- operators / punctuation, longest match first
      local three = ssub(src, i, i + 2)
      local two = ssub(src, i, i + 1)
      if three == "..." then
        toks[#toks + 1] = { t = "op", s = "..." }; i = i + 3
      elseif two == ".." or two == "==" or two == "~=" or two == "<=" or two == ">="
          or two == "<<" or two == ">>" or two == "//" or two == "::" then
        toks[#toks + 1] = { t = "op", s = two }; i = i + 2
      else
        local ch = ssub(src, i, i)
        -- recognise single-char ops; anything else is still passed through verbatim
        toks[#toks + 1] = { t = "op", s = ch }; i = i + 1
      end
    end
  end
  return toks
end

-- =================================================================================
-- Helpers
-- =================================================================================

-- Decode a string literal's runtime value using Lua itself (correct by construction).
-- Returns the byte-string value, or nil on failure.
local function literal_value(raw)
  local f = load("return " .. raw, "=lit", "t")
  if not f then return nil end
  local ok, v = pcall(f)
  if ok and type(v) == "string" then return v end
  return nil
end

-- Emit a Lua string literal of arbitrary bytes using zero-padded \ddd escapes.
local function bytes_to_literal(bytes)
  local parts = {}
  for k = 1, #bytes do
    parts[k] = sfmt("\\%03d", sbyte(bytes, k))
  end
  return '"' .. tconcat(parts) .. '"'
end

-- Parse an integer literal text. Returns value if it is a *safe* non-negative integer
-- (decimal or hex) in [0, 2^31), else nil (floats / huge / negative skipped).
local function safe_int(text)
  if text:find("[%.eEpP]") then return nil end -- float forms
  local v
  if text:match("^0[xX]") then
    v = tonumber(text)
  else
    v = tonumber(text)
  end
  if type(v) ~= "number" then return nil end
  if math.type(v) ~= "integer" then return nil end
  if v < 0 or v >= 0x80000000 then return nil end
  return v
end

-- =================================================================================
-- Main transform
-- =================================================================================
local function obfuscate(src, level, target)
  -- `target` is the Lua version the OUTPUT must run on. 5.1 lacks integer bitwise
  -- operators, so for it we emit pure-arithmetic equivalents instead.
  local bitwise = (target ~= "5.1")
  level = tonumber(level) or 2
  if level < 1 then level = 1 end
  if level > 3 then level = 3 end

  local toks, err = tokenize(src)
  if not toks then return nil, err end

  local rng = new_rng(#src * 2654435761 + 97)

  -- unique-ish private identifiers (will be stripped at compile time anyway)
  local tag = sfmt("_shz%d", (rng() % 90000) + 10000)
  local DEC = tag .. "d"

  -- ---- Pass 2: string-literal encryption -------------------------------------
  local want_strings = (level >= 1)
  local n_strings = 0
  -- key schedule MUST match the emitted decoder exactly.
  local function keybyte(seed, idx) return (seed + idx * 167) & 255 end

  -- ---- Pass 3: numeric obfuscation -------------------------------------------
  local want_numbers = (level >= 2)
  local n_numbers = 0

  -- Build output token-by-token.
  local out = {}
  local function emit(s) out[#out + 1] = s end

  -- Decoder prelude (only if we actually encrypt at least one string). We decide by
  -- doing a first pass over tokens to see if any string decodes; but simpler: always
  -- try, and prepend prelude only if used.
  local used_decoder = false

  -- ---- Pass 4: junk / opaque-predicate injection ------------------------------
  -- Injected after block-opening keywords (then/else/do/repeat) and at chunk start.
  -- Each injected unit is a self-contained `do ... end` whose inner branch is a
  -- provably-false opaque predicate, so the junk body never executes.
  local want_junk = (level >= 2)
  local junk_budget = 0
  if level == 2 then junk_budget = 24 end
  if level == 3 then junk_budget = 64 end

  local function make_junk()
    if junk_budget <= 0 then return nil end
    junk_budget = junk_budget - 1
    local v = tag .. "j" .. tostring(rng() % 100000)
    local w = tag .. "k" .. tostring(rng() % 100000)
    local a = rng() % 100000
    local b = (rng() % 90000) + 1
    -- opaque-false: v*(v+1) is always even => (... )%2==1 is impossible.
    local forms = {
      sfmt("do local %s=%d if (%s*(%s+1))%%2==1 then local %s=%s+%d end end", v, a, v, v, w, v, b),
      sfmt("do local %s=%d if (%s*%s-%s)%%2~=0 then local %s=%s*%d end end", v, a, v, v, v, w, v, b),
      sfmt("do local %s=%d if (%s*%s+%s)%%2==1 then local %s=%s-%d end end", v, a, v, v, v, w, v, b),
    }
    return forms[(rng() % #forms) + 1]
  end

  -- Chunk-start junk:
  local pending_start_junk = {}
  if want_junk then
    local j = make_junk()
    if j then pending_start_junk[#pending_start_junk + 1] = j end
  end

  local function transform_token(tk)
    if tk.t == "string" and want_strings then
      local val = literal_value(tk.s)
      if val ~= nil then
        n_strings = n_strings + 1
        used_decoder = true
        local seed = (rng() % 250) + 3
        local enc = {}
        for k = 1, #val do
          enc[k] = schar((sbyte(val, k) ~ keybyte(seed, k)) & 255)
        end
        local lit = bytes_to_literal(tconcat(enc))
        return "(" .. DEC .. "(" .. lit .. "," .. tostring(seed) .. "))"
      end
      return tk.s
    elseif tk.t == "number" and want_numbers then
      local v = safe_int(tk.s)
      if v ~= nil then
        n_numbers = n_numbers + 1
        if bitwise then
          local mask = rng() % 0x80000000
          local other = v ~ mask
          return "(" .. tostring(mask) .. "~" .. tostring(other) .. ")"
        else
          -- 5.1 has no integer bitwise: reversible additive split (A - B == v), stays exact.
          local b = (rng() % 90000) + 1
          return "(" .. tostring(v + b) .. "-" .. tostring(b) .. ")"
        end
      end
      return tk.s
    else
      return tk.s
    end
  end

  -- Serialize. Space-separate every token (always safe given multi-char ops are single
  -- tokens). Insert periodic newlines to avoid monster lines. Inject junk after block
  -- openers.
  -- Lua 5.1 forbids a newline between a prefix-expression and a following '(' ("ambiguous
  -- syntax"); 5.2+ dropped that rule. When targeting 5.1 we separate tokens with spaces only
  -- (no cosmetic line breaks), which is always unambiguous.
  local nl = bitwise and "\n" or " "
  local count = 0
  for _, j in ipairs(pending_start_junk) do emit(j); emit(nl) end

  for idx = 1, #toks do
    local tk = toks[idx]
    emit(transform_token(tk))
    emit(" ")
    count = count + 1
    if bitwise and count % 16 == 0 then emit("\n") end
    -- junk injection after block-opener keywords
    if want_junk and tk.t == "name"
       and (tk.s == "then" or tk.s == "else" or tk.s == "do" or tk.s == "repeat") then
      local j = make_junk()
      if j then emit(j); emit(nl) end
    end
  end

  local body = tconcat(out)

  local prelude = ""
  if used_decoder then
    if bitwise then
      prelude = tconcat({
        "local ", DEC, "; do local b,c,t=string.byte,string.char,table.concat; ",
        DEC, "=function(s,k) local r={} for i=1,#s do r[i]=c((b(s,i)~((k+i*167)&255))&255) end return t(r) end end\n",
      })
    else
      -- Pure-arithmetic byte XOR (no bitwise operators): valid on Lua 5.1 through 5.4.
      prelude = tconcat({
        "local ", DEC, "; do local b,c,t=string.byte,string.char,table.concat;",
        " local function x(m,n) local r,p=0,1 for _=1,8 do local u,v=m%2,n%2 if u~=v then r=r+p end m=(m-u)/2 n=(n-v)/2 p=p*2 end return r end;",
        " ", DEC, "=function(s,k) local r={} for i=1,#s do r[i]=c(x(b(s,i),(k+i*167)%256)) end return t(r) end end\n",
      })
    end
  end

  local result = prelude .. body

  -- ---- Pass 5 (level 3): non-destructive anti-tamper integrity check ----------
  -- A fingerprint blob is embedded in the script. At load time the script recomputes an
  -- FNV-1a hash of that blob and compares it to the embedded expected value. If either
  -- the blob or the expected value has been altered, the hashes diverge and the chunk
  -- RETURNS immediately -- it refuses to run, gracefully, with no error and no side
  -- effects. This never retaliates, never damages anything, never touches the OS, files
  -- or network. It raises the bar for naive byte-patchers; it is not strong anti-tamper.
  if level >= 3 then
    local blob_parts = {}
    local seedh = (#result + n_strings * 131 + n_numbers * 17) & 0x7fffffff
    local r2 = new_rng(seedh + 1)
    for k = 1, 24 do blob_parts[k] = schar(r2() % 256) end
    local blob = tconcat(blob_parts)
    local guard
    if bitwise then
      local h = 2166136261
      for k = 1, #blob do
        h = (h ~ sbyte(blob, k)) & 0xffffffff
        h = (h * 16777619) & 0xffffffff
      end
      guard = tconcat({
        "do local s=", bytes_to_literal(blob),
        " local h=2166136261 for i=1,#s do h=(h~string.byte(s,i))&0xffffffff h=(h*16777619)&0xffffffff end",
        " if h~=", tostring(h), " then return end end\n",
      })
    else
      -- 5.1-safe rolling checksum: modular, stays exact in doubles (h<P, h*257+255 < 2^53).
      local P = 2147483647
      local h = 5381
      for k = 1, #blob do h = (h * 257 + sbyte(blob, k)) % P end
      guard = tconcat({
        "do local s=", bytes_to_literal(blob),
        " local h=5381 for i=1,#s do h=(h*257+string.byte(s,i))%2147483647 end",
        " if h~=", tostring(h), " then return end end\n",
      })
    end
    result = guard .. result
  end

  -- Self-check: the transformed source MUST compile. If it does not (should never
  -- happen for valid input, but we never want to emit broken code), signal failure so
  -- the caller falls back to the original source.
  local chk = load(result, "=chk", "t")
  if not chk then
    return nil, "obfuscated output did not compile"
  end

  return result, { strings = n_strings, numbers = n_numbers }
end

-- module entry: C++ calls the returned function as obfuscate(src, level) -> newsrc|nil, info|err
-- Wrap in pcall so a malformed input that trips the tokenizer can never raise across the
-- C boundary; a raised error becomes a graceful (nil, message) fallback signal.
return function(src, level, target)
  local ok, a, b = pcall(obfuscate, src, level, target)
  if not ok then return nil, tostring(a) end
  return a, b
end
)SHZOBF";

}  // namespace

bool obfuscateLua(const std::string& src, int level, const std::string& target, std::string& out, std::string& err) {
    if (level < 1) level = 1;
    if (level > 3) level = 3;

    lua_State* L = luaL_newstate();
    if (!L) { err = "could not create Lua state for obfuscation"; return false; }

    // Minimal, locked-down library set: the transform needs string/table/math and the
    // base library (load/pcall/tonumber/type). Nothing that can reach the host.
    luaL_requiref(L, "_G", luaopen_base, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1); lua_pop(L, 1);

    lua_sethook(L, budgetHook, LUA_MASKCOUNT, kInstructionBudget);

    if (luaL_loadbufferx(L, kObfuscatorLua, sizeof(kObfuscatorLua) - 1, "=shz.obfuscate", "t") != LUA_OK) {
        const char* m = lua_tostring(L, -1);
        err = std::string("obfuscator module failed to load: ") + (m ? m : "?");
        lua_close(L);
        return false;
    }
    if (lua_pcall(L, 0, 1, 0) != LUA_OK) {
        const char* m = lua_tostring(L, -1);
        err = std::string("obfuscator module failed to init: ") + (m ? m : "?");
        lua_close(L);
        return false;
    }
    if (!lua_isfunction(L, -1)) {
        err = "obfuscator module did not return a function";
        lua_close(L);
        return false;
    }

    lua_pushlstring(L, src.data(), src.size());
    lua_pushinteger(L, level);
    lua_pushlstring(L, target.data(), target.size());
    if (lua_pcall(L, 3, 2, 0) != LUA_OK) {
        const char* m = lua_tostring(L, -1);
        err = std::string("obfuscation failed: ") + (m ? m : "?");
        lua_close(L);
        return false;
    }

    // Returns: (string, info) on success, or (nil, message) on graceful failure.
    if (lua_isstring(L, -2)) {
        size_t n = 0;
        const char* s = lua_tolstring(L, -2, &n);
        out.assign(s, n);
        lua_close(L);
        return true;
    }

    const char* m = lua_tostring(L, -1);
    err = std::string("obfuscation declined: ") + (m ? m : "unknown reason");
    lua_close(L);
    return false;
}

}  // namespace shz
