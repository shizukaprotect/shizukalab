// ShizukaProtect - Lua VM-virtualizer implementation (strongest obfuscation tier).
//
// The virtualizer is authored in Lua (see kVirtualizerLua below) and runs in a fresh,
// sandboxed Lua state with only base/string/table/math opened -- no io, os, debug,
// package or coroutine, so the transform cannot touch the host even if it had a bug.
// Every call gets its own state, closed before returning. An instruction budget bounds
// pathological inputs. Any error (compile failure, unsupported opcode, non-compiling
// output, raised error, OOM) is reported as a clean `false` so the engine falls back to a
// lower tier / the original source and never ships broken output.
//
// It takes Lua source and returns Lua SOURCE for an interpreter+data program (see the
// header for the design). The returned source is compiled to bytecode by the normal engine
// path (stripped), so the shipped chunk is the interpreter, not standard bytecode of the
// user's program.
#include "virtualize.hpp"

#include <string>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

namespace shz {

namespace {

// Bound the virtualizer so a hostile/huge input cannot spin forever. The transform is
// roughly O(program size); this only trips on pathological blow-ups.
constexpr int kInstructionBudget = 600 * 1000 * 1000;

void budgetHook(lua_State* L, lua_Debug*) {
    luaL_error(L, "virtualizer instruction budget exceeded");
}

// The embedded virtualizer module. Returns a function f(src, seed) that yields either
// (newsource, info_table) or (nil, errmessage). This embedded copy is the single source
// of truth for the transform.
const char kVirtualizerLua[] =
R"SHZVIRT(
-- ShizukaProtect VM-virtualizer (embedded, runs in a sandboxed lua_State).
--  virtualize(src, seed) -> newsource | nil, err
-- Compiles src to standard Lua 5.3 bytecode, re-encodes it into a custom instruction
-- format with a per-build randomized opcode map, encrypts string constants with a key
-- derived from a hash of the shipped image, and emits a Lua interpreter that runs it.
local sbyte, schar, ssub, sformat, srep = string.byte, string.char, string.sub, string.format, string.rep
local spack, sunpack = string.pack, string.unpack
local tconcat = table.concat

-- ---------------------------------------------------------------------------
-- SHA-256 / HMAC source text (shared: used at build time AND emitted verbatim).
-- ---------------------------------------------------------------------------
local SHA_SRC = [==[
local _sc,_sb,_sr,_su,_sp=string.char,string.byte,string.rep,string.unpack,string.pack
local _K={0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2}
local _M=0xffffffff
local function _rr(x,n) return ((x>>n)|(x<<(32-n)))&_M end
local function _h256(m)
 local a0,a1,a2,a3=0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a
 local a4,a5,a6,a7=0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19
 local L=#m
 m=m.._sc(0x80).._sr("\0",(56-(L+1)%64)%64).._sp(">I8",L*8)
 local w={}
 for base=1,#m,64 do
  for i=0,15 do w[i]=_su(">I4",m,base+i*4) end
  for i=16,63 do
   local x,y=w[i-15],w[i-2]
   local s0=_rr(x,7)~_rr(x,18)~(x>>3)
   local s1=_rr(y,17)~_rr(y,19)~(y>>10)
   w[i]=(w[i-16]+s0+w[i-7]+s1)&_M
  end
  local a,b,c,d,e,f,g,h=a0,a1,a2,a3,a4,a5,a6,a7
  for i=0,63 do
   local S1=_rr(e,6)~_rr(e,11)~_rr(e,25)
   local ch=(e&f)~((~e&_M)&g)
   local t1=(h+S1+ch+_K[i+1]+w[i])&_M
   local S0=_rr(a,2)~_rr(a,13)~_rr(a,22)
   local mj=(a&b)~(a&c)~(b&c)
   local t2=(S0+mj)&_M
   h=g;g=f;f=e;e=(d+t1)&_M;d=c;c=b;b=a;a=(t1+t2)&_M
  end
  a0=(a0+a)&_M;a1=(a1+b)&_M;a2=(a2+c)&_M;a3=(a3+d)&_M
  a4=(a4+e)&_M;a5=(a5+f)&_M;a6=(a6+g)&_M;a7=(a7+h)&_M
 end
 return _sp(">I4I4I4I4I4I4I4I4",a0,a1,a2,a3,a4,a5,a6,a7)
end
local function _hm(key,msg)
 if #key>64 then key=_h256(key) end
 key=key.._sr("\0",64-#key)
 local o,i={},{}
 for j=1,64 do local b=_sb(key,j) o[j]=_sc(b~0x5c) i[j]=_sc(b~0x36) end
 return _h256(table.concat(o).._h256(table.concat(i)..msg))
end
]==]

-- Load the SHA source for build-time use.
local function load_sha()
  local f = assert(load(SHA_SRC .. "\nreturn {h=_h256,m=_hm}", "=sha", "t"))
  return f()
end

-- ---------------------------------------------------------------------------
-- Bytecode parser (standard Lua 5.3 chunk -> proto tree)
-- ---------------------------------------------------------------------------
local T_NIL,T_BOOL,T_FLOAT,T_STR,T_INT,T_LSTR = 0,1,3,4,19,20

local function parse_bc(bc)
  if ssub(bc,1,4) ~= "\27Lua" then error("not a lua chunk") end
  if sbyte(bc,5) ~= 0x53 then error("not lua 5.3") end
  if #bc > (64 << 20) then error("chunk too large") end
  local p = 34
  local function u8() local b=sbyte(bc,p); if b==nil then error("eof") end; p=p+1; return b end
  local function i4() local v=sunpack("<i4",bc,p); p=p+4; return v end
  local function u4() local v=sunpack("<I4",bc,p); p=p+4; return v end
  local function i8() local v=sunpack("<i8",bc,p); p=p+8; return v end
  local function dbl() local v=sunpack("<d",bc,p); p=p+8; return v end
  -- a count must be non-negative and no larger than the bytes that remain (each
  -- element consumes >=1 byte), so a corrupt/huge count is rejected immediately.
  local function cnt(what)
    local v = i4()
    if v < 0 or v > (#bc - p + 1) then error("bad " .. what .. " count") end
    return v
  end
  local function st()
    local size=u8()
    if size==0xFF then size=sunpack("<I8",bc,p); p=p+8 end
    if size==0 then return nil end
    local len=size-1
    if len < 0 or len > (#bc - p + 1) then error("bad string length") end
    local out=ssub(bc,p,p+len-1); p=p+len; return out
  end
  u8() -- main closure upvalue count
  local depth = 0
  local function loadf()
    depth = depth + 1
    if depth > 200 then error("proto nesting too deep") end
    local f={}
    st() -- source
    i4(); i4() -- line defined
    f.np=u8(); f.va=u8(); f.ms=u8()
    local nc=cnt("code"); local code={}
    for i=1,nc do code[i]=u4() end
    f.code=code
    local nk=cnt("const"); local consts={}
    for i=1,nk do
      local t=u8(); local k
      if t==T_NIL then k={t="nil"}
      elseif t==T_BOOL then k={t="bool",v=(u8()~=0)}
      elseif t==T_FLOAT then k={t="float",v=dbl()}
      elseif t==T_INT then k={t="int",v=i8()}
      elseif t==T_STR or t==T_LSTR then k={t="str",v=st()}
      else error("bad const "..t) end
      consts[i]=k
    end
    f.consts=consts
    local nu=cnt("upval"); local ups={}
    for i=1,nu do ups[i]={instack=u8(),idx=u8()} end
    f.ups=ups
    local nprot=cnt("proto"); local protos={}
    for i=1,nprot do protos[i]=loadf() end
    f.protos=protos
    local nli=cnt("lineinfo"); p=p+nli*4
    local nlv=cnt("locvar"); for i=1,nlv do st(); i4(); i4() end
    local nun=cnt("upname"); for i=1,nun do st() end
    depth = depth - 1
    return f
  end
  return loadf()
end

-- ---------------------------------------------------------------------------
-- instruction decode (standard layout) and opcode formats
-- ---------------------------------------------------------------------------
local BIAS = 131071
-- std op -> format: 0=iABC 1=iABx 2=iAsBx 3=iAx
local FMT = {}
do
  local abx = {[1]=true,[2]=true,[44]=true}          -- LOADK, LOADKX*, CLOSURE (LOADKX is iABx w/o Bx use)
  -- Correct per Lua lopcodes.h:
  -- iABx: LOADK(1), CLOSURE(44)
  -- iAsBx: JMP(30), FORLOOP(39), FORPREP(40), TFORLOOP(42)
  -- iAx:  EXTRAARG(46)
  for op=0,46 do FMT[op]=0 end
  FMT[1]=1; FMT[44]=1
  FMT[30]=2; FMT[39]=2; FMT[40]=2; FMT[42]=2
  FMT[46]=3
  -- LOADKX(2) is iABx but Bx unused; keep as iABC-ish (we store A only); treat as 0 (reads Ax from next)
end

-- ---------------------------------------------------------------------------
-- varint writer
-- ---------------------------------------------------------------------------
local function wv(buf, v)
  v = v & 0xFFFFFFFFFFFFFFFF
  while v >= 128 do
    buf[#buf+1] = schar((v & 127) | 128)
    v = v >> 7
  end
  buf[#buf+1] = schar(v)
end

-- ---------------------------------------------------------------------------
-- virtualize
-- ---------------------------------------------------------------------------
local STD_COUNT = 47

local function virtualize_bc(bc, seed)
  local okp, main = pcall(parse_bc, bc)
  if not okp then return nil, "parse: " .. tostring(main) end

  -- deterministic PRNG for this build
  seed = (seed or 0) & 0x7fffffff
  if seed == 0 then seed = (#bc * 2654435761 + 1013904223) & 0x7fffffff end
  local rs = seed
  local function rng(n)
    rs = (rs * 1103515245 + 12345) & 0x7fffffff
    if n then return rs % n end
    return rs
  end

  -- random opcode map: std op (0..46) -> distinct custom byte (1..255)
  local pool = {}
  for i = 1, 255 do pool[i] = i end
  for i = 255, 2, -1 do local j = rng(i) + 1; pool[i], pool[j] = pool[j], pool[i] end
  local op2c = {}
  for op = 0, 46 do op2c[op] = pool[op + 1] end

  -- string interning: first-seen order
  local strings = {}       -- list of plaintext
  local strix = {}         -- plaintext -> index
  local function intern(s)
    local ix = strix[s]
    if ix then return ix end
    ix = #strings + 1
    strings[ix] = s
    strix[s] = ix
    return ix
  end

  -- serialize proto tree into STRUCT
  local out = {}
  local unsupported = nil

  local function ser_proto(pr)
    out[#out+1] = schar(pr.np & 255)
    out[#out+1] = schar(pr.va & 255)
    out[#out+1] = schar(pr.ms & 255)
    wv(out, #pr.code)
    for ci = 1, #pr.code do
      local inst = pr.code[ci]
      local op = inst & 0x3F
      if op > 46 then unsupported = "opcode " .. op; return end
      local A = (inst >> 6) & 0xFF
      local fmt = FMT[op]
      local n1, n2, n3 = 0, 0, 0
      if op == 2 then          -- LOADKX: A only; Ax lives in following EXTRAARG
        n1 = A
      elseif fmt == 0 then     -- iABC
        n1 = A; n2 = (inst >> 23) & 0x1FF; n3 = (inst >> 14) & 0x1FF
      elseif fmt == 1 then     -- iABx
        n1 = A; n2 = (inst >> 14) & 0x3FFFF
      elseif fmt == 2 then     -- iAsBx (store biased, non-negative)
        n1 = A; n2 = (inst >> 14) & 0x3FFFF   -- raw Bx (already biased by +BIAS in encoding)
      elseif fmt == 3 then     -- iAx (EXTRAARG)
        n1 = (inst >> 6) & 0x3FFFFFF
      end
      out[#out+1] = schar(op2c[op])
      wv(out, n1); wv(out, n2); wv(out, n3)
    end
    wv(out, #pr.consts)
    for ki = 1, #pr.consts do
      local k = pr.consts[ki]
      if k.t == "nil" then out[#out+1] = schar(0)
      elseif k.t == "bool" then out[#out+1] = schar(k.v and 2 or 1)
      elseif k.t == "int" then out[#out+1] = schar(3); out[#out+1] = spack("<i8", k.v)
      elseif k.t == "float" then out[#out+1] = schar(4); out[#out+1] = spack("<d", k.v)
      elseif k.t == "str" then out[#out+1] = schar(5); wv(out, intern(k.v))
      end
    end
    wv(out, #pr.ups)
    for ui = 1, #pr.ups do
      out[#out+1] = schar(pr.ups[ui].instack & 255)
      wv(out, pr.ups[ui].idx)
    end
    wv(out, #pr.protos)
    for pi = 1, #pr.protos do
      ser_proto(pr.protos[pi])
      if unsupported then return end
    end
  end

  ser_proto(main)
  if unsupported then return nil, "unsupported " .. unsupported end

  local STRUCT = tconcat(out)

  -- key derivation: digest over STRUCT; per-string keystream via HMAC(digest, LE(i)..LE(block))
  local sha = load_sha()
  local digest = sha.h(STRUCT)
  local function keystream(i, nbytes)
    local ks = {}
    local blk = 0
    while #tconcat(ks) < nbytes do
      ks[#ks+1] = sha.m(digest, spack("<I4I4", i, blk))
      blk = blk + 1
    end
    return ssub(tconcat(ks), 1, nbytes)
  end

  -- encrypt strings into SDATA (varint len + ciphertext per string)
  local sd = {}
  wv(sd, #strings)
  for i = 1, #strings do
    local pt = strings[i]
    local ks = keystream(i, #pt)
    local ct = {}
    for j = 1, #pt do ct[j] = schar(sbyte(pt, j) ~ sbyte(ks, j)) end
    wv(sd, #pt)
    sd[#sd+1] = tconcat(ct)
  end
  local SDATA = tconcat(sd)

  -- byte-string -> Lua literal using \ddd escapes
  local function lit(s)
    local parts = {}
    for i = 1, #s do parts[i] = sformat("\\%03d", sbyte(s, i)) end
    return '"' .. tconcat(parts) .. '"'
  end

  -- build dispatch: handler bodies keyed by std op, emitted in shuffled order
  -- Handler bodies reference MODULE-LEVEL helpers (_rk/_kget/_guv/_suv/_clos) with the
  -- frame state (R, kstr, kval, ouv) passed explicitly, so exec allocates NO per-instruction
  -- closures -- this keeps GC pressure low (heavy closure churn in the hot loop otherwise
  -- corrupts the VM) and is far faster.
  local HB = {}
  HB[0]  = "R[A]=R[cb[pc]]"
  HB[1]  = "R[A]=_kget(kstr,kval,cb[pc])"
  HB[2]  = "R[A]=_kget(kstr,kval,ca[pc+1]);npc=pc+2"
  HB[3]  = "R[A]=(cb[pc]~=0);if cc[pc]~=0 then npc=pc+2 end"
  HB[4]  = "for j=A,A+cb[pc] do R[j]=nil end"
  HB[5]  = "R[A]=_guv(U[cb[pc]+1])"
  HB[6]  = "R[A]=_guv(U[cb[pc]+1])[_rk(R,kstr,kval,cc[pc])]"
  HB[7]  = "R[A]=R[cb[pc]][_rk(R,kstr,kval,cc[pc])]"
  HB[8]  = "_guv(U[A+1])[_rk(R,kstr,kval,cb[pc])]=_rk(R,kstr,kval,cc[pc])"
  HB[9]  = "_suv(U[cb[pc]+1],R[A])"
  HB[10] = "R[A][_rk(R,kstr,kval,cb[pc])]=_rk(R,kstr,kval,cc[pc])"
  HB[11] = "R[A]={}"
  HB[12] = "local b=cb[pc];R[A+1]=R[b];R[A]=R[b][_rk(R,kstr,kval,cc[pc])]"
  HB[13] = "R[A]=_rk(R,kstr,kval,cb[pc])+_rk(R,kstr,kval,cc[pc])"
  HB[14] = "R[A]=_rk(R,kstr,kval,cb[pc])-_rk(R,kstr,kval,cc[pc])"
  HB[15] = "R[A]=_rk(R,kstr,kval,cb[pc])*_rk(R,kstr,kval,cc[pc])"
  HB[16] = "R[A]=_rk(R,kstr,kval,cb[pc])%_rk(R,kstr,kval,cc[pc])"
  HB[17] = "R[A]=_rk(R,kstr,kval,cb[pc])^_rk(R,kstr,kval,cc[pc])"
  HB[18] = "R[A]=_rk(R,kstr,kval,cb[pc])/_rk(R,kstr,kval,cc[pc])"
  HB[19] = "R[A]=_rk(R,kstr,kval,cb[pc])//_rk(R,kstr,kval,cc[pc])"
  HB[20] = "R[A]=_rk(R,kstr,kval,cb[pc])&_rk(R,kstr,kval,cc[pc])"
  HB[21] = "R[A]=_rk(R,kstr,kval,cb[pc])|_rk(R,kstr,kval,cc[pc])"
  HB[22] = "R[A]=_rk(R,kstr,kval,cb[pc])~_rk(R,kstr,kval,cc[pc])"
  HB[23] = "R[A]=_rk(R,kstr,kval,cb[pc])<<_rk(R,kstr,kval,cc[pc])"
  HB[24] = "R[A]=_rk(R,kstr,kval,cb[pc])>>_rk(R,kstr,kval,cc[pc])"
  HB[25] = "R[A]=-R[cb[pc]]"
  HB[26] = "R[A]=~R[cb[pc]]"
  HB[27] = "R[A]=not R[cb[pc]]"
  HB[28] = "R[A]=#R[cb[pc]]"
  HB[29] = "local b,c=cb[pc],cc[pc];local acc=R[c];for j=c-1,b,-1 do acc=R[j]..acc end;R[A]=acc"
  HB[30] = "if A~=0 then _clos(ouv,A-1) end;npc=pc+1+(cb[pc]-131071)"
  HB[31] = "if (_rk(R,kstr,kval,cb[pc])==_rk(R,kstr,kval,cc[pc]))~=(A~=0) then npc=pc+2 end"
  HB[32] = "if (_rk(R,kstr,kval,cb[pc])<_rk(R,kstr,kval,cc[pc]))~=(A~=0) then npc=pc+2 end"
  HB[33] = "if (_rk(R,kstr,kval,cb[pc])<=_rk(R,kstr,kval,cc[pc]))~=(A~=0) then npc=pc+2 end"
  HB[34] = "if (R[A] and true or false)~=(cc[pc]~=0) then npc=pc+2 end"
  HB[35] = "local b=cb[pc];if (R[b] and true or false)==(cc[pc]~=0) then R[A]=R[b] else npc=pc+2 end"
  HB[36] = "local B=cb[pc];local C=cc[pc];local na=(B==0) and (top-A-1) or (B-1);local t={};for j=1,na do t[j]=R[A+j] end;local res=tpack(R[A](tunpack(t,1,na)));local nr=(C==0) and res.n or (C-1);for j=1,nr do R[A+j-1]=res[j] end;if C==0 then top=A+res.n end"
  HB[37] = "local B=cb[pc];local na=(B==0) and (top-A-1) or (B-1);local t={};for j=1,na do t[j]=R[A+j] end;local f=R[A];_clos(ouv,0);return f(tunpack(t,1,na))"
  HB[38] = "local B=cb[pc];local nret=(B==0) and (top-A) or (B-1);local t={};for j=1,nret do t[j]=R[A+j-1] end;_clos(ouv,0);return tunpack(t,1,nret)"
  HB[39] = "local st=R[A+2];local ix=R[A]+st;local lm=R[A+1];local go;if st>0 then go=ix<=lm else go=lm<=ix end;if go then npc=pc+1+(cb[pc]-131071);R[A]=ix;R[A+3]=ix end"
  HB[40] = "local ini,lm,st=R[A],R[A+1],R[A+2];local ui=false;if mtype(ini)=='integer' and mtype(st)=='integer' then local il,sn=forlimit(lm,st);if il~=nil then ui=true;R[A+1]=il;local iv=sn and 0 or ini;R[A]=iv-st end end;if not ui then local nl=tonumber(lm);if nl==nil then error(\"'for' limit must be a number\") end;R[A+1]=nl+0.0;local ns=tonumber(st);if ns==nil then error(\"'for' step must be a number\") end;R[A+2]=ns+0.0;local ni=tonumber(ini);if ni==nil then error(\"'for' initial value must be a number\") end;R[A]=(ni+0.0)-(ns+0.0) end;npc=pc+1+(cb[pc]-131071)"
  HB[41] = "local C=cc[pc];local res=tpack(R[A](R[A+1],R[A+2]));for j=1,C do R[A+2+j]=res[j] end"
  HB[42] = "if R[A+1]~=nil then R[A]=R[A+1];npc=pc+1+(cb[pc]-131071) end"
  HB[43] = "local B=cb[pc];local C=cc[pc];if C==0 then C=ca[pc+1];npc=pc+2 end;local n=B;if n==0 then n=top-A-1 end;local tb=R[A];local base=(C-1)*50;for j=1,n do tb[base+j]=R[A+j] end"
  HB[44] = "local pr=PP[cb[pc]+1];local nu={};local ds=pr[12];for j=1,#ds do local d=ds[j];if d[1]~=0 then local rg=d[2];local uv=ouv[rg];if not uv then uv={stk=R,i=rg};ouv[rg]=uv end;nu[j]=uv else nu[j]=U[d[2]+1] end end;R[A]=mkcl(pr,nu)"
  HB[45] = "local B=cb[pc];if B==0 then for j=1,nvar do R[A+j-1]=va[j] end;top=A+nvar else for j=1,B-1 do R[A+j-1]=va[j] end end"
  HB[46] = ""  -- EXTRAARG: no-op

  -- shuffled dispatch order
  local order = {}
  for op = 0, 46 do order[op + 1] = op end
  for i = 47, 2, -1 do local j = rng(i) + 1; order[i], order[j] = order[j], order[i] end

  local disp = {}
  for idx = 1, 47 do
    local op = order[idx]
    local body = HB[op]
    local kw = (idx == 1) and "if" or "elseif"
    if body == "" then
      disp[#disp+1] = sformat("%s c==%d then", kw, op2c[op])
    else
      disp[#disp+1] = sformat("%s c==%d then %s", kw, op2c[op], body)
    end
  end
  disp[#disp+1] = 'else error("vm") end'
  local DISPATCH = tconcat(disp, "\n")

  -- JIT string decoders: two structural variants + lazy cache, key from image hash.
  -- (Honest: string.char remains a theoretical universal hook; this removes the single
  --  bulk-concat dump and the per-ciphertext co-located keys of the old scheme.)
  -- variant selection by (i % 2)

  local randname = function(tag) return "_" .. tag .. (rng(0xFFFFF)) end

  local INTERP = tconcat({
    "local _ENVREF=_ENV",
    "local string,table,math=string,table,math",
    "local sbyte,ssub,sunpack=string.byte,string.sub,string.unpack",
    "local schar,tconcat=string.char,table.concat",
    "local tpack,tunpack=table.pack,table.unpack",
    "local mtype,mfloor,mceil=math.type,math.floor,math.ceil",
    "local tonumber,select,error,pairs=tonumber,select,error,pairs",
    "local MAXI,MINI=math.maxinteger,math.mininteger",
    "local STRUCT=" .. lit(STRUCT),
    "local SDATA=" .. lit(SDATA),
    SHA_SRC,
    -- derive digest + keystream
    "local _DG=_h256(STRUCT)",
    -- parse SDATA into ciphertext list (lazily; store offsets)
    "local _ct={}",
    "do local p=1 local _N=#SDATA local function rvv() local r=0 local sh=0 while true do local b=sbyte(SDATA,p) if b==nil or sh>63 then error('corrupt') end p=p+1 r=r|((b&127)<<sh) if b<128 then break end sh=sh+7 end return r end",
    "  local ns=rvv() if ns>_N then error('corrupt') end for i=1,ns do local ln=rvv() if ln>_N then error('corrupt') end _ct[i]=ssub(SDATA,p,p+ln-1) p=p+ln end end",
    "local _kcache={}",
    "local function _ksb(i,nb) local out={} local blk=0 while #tconcat(out)<nb do out[#out+1]=_hm(_DG,string.pack('<I4I4',i,blk)) blk=blk+1 end return ssub(tconcat(out),1,nb) end",
    -- two decode variants
    "local function _dec1(i) local ct=_ct[i] local ks=_ksb(i,#ct) local r={} for j=1,#ct do r[j]=schar(sbyte(ct,j)~sbyte(ks,j)) end return tconcat(r) end",
    "local function _dec2(i) local ct=_ct[i] local ks=_ksb(i,#ct) local n=#ct local b={} for j=1,n do b[j]=sbyte(ct,j)~sbyte(ks,j) end return schar(tunpack(b,1,n)) end",
    "local function getstr(i) local v=_kcache[i] if v~=nil then return v end if (i&1)==1 and #_ct[i]<=240 then v=_dec2(i) else v=_dec1(i) end _kcache[i]=v return v end",
    -- varint reader over STRUCT
    "local _p=1 local _SN=#STRUCT",
    "local function _u8() local b=sbyte(STRUCT,_p) if b==nil then error('corrupt') end _p=_p+1 return b end",
    "local function _rv() local r=0 local sh=0 while true do local b=sbyte(STRUCT,_p) if b==nil or sh>63 then error('corrupt') end _p=_p+1 r=r|((b&127)<<sh) if b<128 then break end sh=sh+7 end return r end",
    "local function _ri8() local v=sunpack('<i8',STRUCT,_p) _p=_p+8 return v end",
    "local function _rd() local v=sunpack('<d',STRUCT,_p) _p=_p+8 return v end",
    -- deserialize proto: returns packed table
    -- layout index: [1]np [2]va [3]ms [4]cop [5]ca [6]cb [7]cc [8]kstr [9]kval [10]ups? ...
    -- We'll use named-ish positional: {np,va,ms,cop,ca,cb,cc,kstr,kval,protos,_,ups}
    "local function _rproto()",
    "  local np=_u8() local va=_u8() local ms=_u8()",
    "  local nc=_rv() if nc>_SN then error('corrupt') end local cop,ca,cb,cc={},{},{},{}",
    "  for i=1,nc do cop[i]=_u8() ca[i]=_rv() cb[i]=_rv() cc[i]=_rv() end",
    "  local nk=_rv() if nk>_SN then error('corrupt') end local kstr,kval={},{}",
    "  for i=1,nk do local t=_u8()",
    "    if t==0 then kval[i]=nil",
    "    elseif t==1 then kval[i]=false",
    "    elseif t==2 then kval[i]=true",
    "    elseif t==3 then kval[i]=_ri8()",
    "    elseif t==4 then kval[i]=_rd()",
    "    elseif t==5 then kstr[i]=_rv() end end",
    "  local nu=_rv() if nu>_SN then error('corrupt') end local ups={}",
    "  for i=1,nu do local ins=_u8() local idx=_rv() ups[i]={ins,idx} end",
    "  local nprot=_rv() if nprot>_SN then error('corrupt') end local protos={}",
    "  for i=1,nprot do protos[i]=_rproto() end",
    "  return {np,va,ms,cop,ca,cb,cc,kstr,kval,protos,nk,ups}",
    "end",
    "local MAIN=_rproto()",
    -- forlimit / toint
    "local function _toint(v,cl) local t=mtype(v) if t=='integer' then return v end if t=='float' then local f=cl and mceil(v) or mfloor(v) if mtype(f)=='integer' then return f end return nil end if type(v)=='string' then local n=tonumber(v) if n==nil then return nil end return _toint(n,cl) end return nil end",
    "local function forlimit(lm,st) local p=_toint(lm,st<0) if p~=nil then return p,false end local n=tonumber(lm) if n==nil then return nil,nil end if 0<n then if st<0 then return MAXI,true else return MAXI,false end else if st>=0 then return MINI,true else return MINI,false end end end",
    -- module-level frame helpers (state passed explicitly => no per-call closures)
    "local function _guv(u) if u.stk then return u.stk[u.i] else return u.v end end",
    "local function _suv(u,val) if u.stk then u.stk[u.i]=val else u.v=val end end",
    "local function _clos(ouv,lv) for idx,uv in pairs(ouv) do if idx>=lv then uv.v=uv.stk[uv.i] uv.stk=nil ouv[idx]=nil end end end",
    "local function _kget(kstr,kval,k0) local si=kstr[k0+1] if si then return getstr(si) else return kval[k0+1] end end",
    "local function _rk(R,kstr,kval,x) if x>=256 then return _kget(kstr,kval,x-256) else return R[x] end end",
    -- exec
    "local exec",
    "local function mkcl(pr,ups) return function(...) return exec(pr,ups,...) end end",
    "function exec(P,U,...)",
    "  local cop,ca,cb,cc=P[4],P[5],P[6],P[7]",
    "  local kstr,kval=P[8],P[9]",
    "  local PP=P[10]",
    "  local np=P[1]",
    "  local R={}",
    "  local args=tpack(...) local nargs=args.n",
    "  for i=0,np-1 do R[i]=args[i+1] end",
    "  local va,nvar",
    "  if P[2]~=0 then nvar=nargs-np if nvar<0 then nvar=0 end va={} for i=1,nvar do va[i]=args[np+i] end else nvar=0 end",
    "  local ouv={}",
    "  local top=0 local pc=1",
    "  while true do",
    "    local c=cop[pc] local A=ca[pc] local npc=pc+1",
    "    " .. DISPATCH,
    "    pc=npc",
    "  end",
    "end",
    "return exec(MAIN,{{v=_ENVREF}},...)",
  }, "\n")

  -- self-check: must compile
  local chk, cerr = load(INTERP, "=v", "t")
  if not chk then return nil, "emit did not compile: " .. tostring(cerr) end

  return INTERP, { strings = #strings, structbytes = #STRUCT }
end

local function virtualize(src, seed)
  local f, lerr = load(src, "=in", "t")
  if not f then return nil, "compile: " .. tostring(lerr) end
  local ok, bc = pcall(string.dump, f, true)
  if not ok then return nil, "dump: " .. tostring(bc) end
  return virtualize_bc(bc, seed)
end

-- module entry: C++ calls the returned function as f(src, seed) -> newsrc|nil, info|err.
-- Wrapped in pcall so no malformed input can raise across the C boundary.
return function(src, seed)
  local ok, a, b = pcall(virtualize, src, seed)
  if not ok then return nil, tostring(a) end
  return a, b
end
)SHZVIRT";

}  // namespace

bool virtualizeLua(const std::string& src, unsigned seed, std::string& out, std::string& err) {
    lua_State* L = luaL_newstate();
    if (!L) { err = "could not create Lua state for virtualization"; return false; }

    // Minimal, locked-down library set: the transform needs string/table/math and the base
    // library (load/pcall/tonumber/type/string.dump). Nothing that can reach the host.
    luaL_requiref(L, "_G", luaopen_base, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1); lua_pop(L, 1);

    lua_sethook(L, budgetHook, LUA_MASKCOUNT, kInstructionBudget);

    if (luaL_loadbufferx(L, kVirtualizerLua, sizeof(kVirtualizerLua) - 1, "=shz.virtualize", "t") != LUA_OK) {
        const char* m = lua_tostring(L, -1);
        err = std::string("virtualizer module failed to load: ") + (m ? m : "?");
        lua_close(L);
        return false;
    }
    if (lua_pcall(L, 0, 1, 0) != LUA_OK) {
        const char* m = lua_tostring(L, -1);
        err = std::string("virtualizer module failed to init: ") + (m ? m : "?");
        lua_close(L);
        return false;
    }
    if (!lua_isfunction(L, -1)) {
        err = "virtualizer module did not return a function";
        lua_close(L);
        return false;
    }

    lua_pushlstring(L, src.data(), src.size());
    lua_pushinteger(L, (lua_Integer)seed);
    if (lua_pcall(L, 2, 2, 0) != LUA_OK) {
        const char* m = lua_tostring(L, -1);
        err = std::string("virtualization failed: ") + (m ? m : "?");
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
    err = std::string("virtualization declined: ") + (m ? m : "unknown reason");
    lua_close(L);
    return false;
}

}  // namespace shz
