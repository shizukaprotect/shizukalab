// ShizukaProtect - Lua source->source obfuscator (defensive IP protection).
//
// Hardens the USER'S OWN Lua against reverse engineering: string-literal encryption,
// numeric/constant obfuscation, junk/opaque-predicate dead branches, and (level 3) a
// non-destructive anti-tamper integrity gate. The transform is SEMANTICS-PRESERVING:
// the obfuscated script runs identically to the original. It is confusion only -- the
// output never attacks, surveils or damages whoever analyses or runs it, never touches
// the network / files / OS, and anti-tamper only makes a modified script RETURN early.
//
// The transform itself is written in Lua (a real Lua 5.3 tokenizer) and embedded here as
// a string; it runs inside a fresh, locked-down Lua state (base/string/table/math only).
// On ANY failure the caller must fall back to the ORIGINAL source (never emit broken out).
#pragma once

#include <string>

namespace shz {

// Transform `src` (Lua source) into a hardened, equivalent Lua source.
// `level` is clamped to 1..3. On success returns true and fills `out`; on any failure
// returns false (and sets `err`), and the caller should compile the original source.
bool obfuscateLua(const std::string& src, int level, const std::string& target, std::string& out, std::string& err);

}
