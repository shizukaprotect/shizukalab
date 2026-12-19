// ShizukaProtect - Lua VM-virtualizer (defensive IP protection, strongest tier).
//
// Turns the USER'S OWN Lua into a program that is NOT standard Lua 5.3 bytecode: the
// script is compiled to stock bytecode, each function's instructions are re-encoded into
// a CUSTOM instruction format (per-build randomized opcode numbering + custom layout),
// and a small Lua-written interpreter that executes that format with Lua 5.3 VM semantics
// is emitted. The shipped chunk is the interpreter + the encoded program as opaque data,
// so a standard Lua 5.3 decompiler recovers the interpreter, not the user's logic.
//
// String constants are encrypted with a key derived from a SHA-256/HMAC schedule over the
// shipped program image (the integrity fingerprint): there is no per-ciphertext key to
// read off, static decode requires recomputing the whole-image hash, and tampering changes
// the hash so decryption yields garbage and the program breaks NON-DESTRUCTIVELY (it errors
// or produces wrong values from the wrong key -- it never retaliates, damages, or touches
// the network / files / OS). Strings are decoded just-in-time at point of use, not all
// through one bulk sink.
//
// The transform is SEMANTICS-PRESERVING and written in Lua, embedded here as a string, run
// inside a fresh locked-down Lua state (base/string/table/math only). On ANY failure the
// caller must fall back to a lower tier or the original source (never emit broken output).
// This is strong obfuscation, not unbreakable: an adversary who runs or traces the
// interpreter can still recover behavior.
#pragma once

#include <string>

namespace shz {

// Virtualize `src` (Lua source) into an equivalent Lua interpreter+data program.
// `seed` selects the per-build randomization (0 => derived from the input). On success
// returns true and fills `out` with Lua SOURCE (which the caller then compiles); on any
// failure returns false (and sets `err`), and the caller should fall back.
bool virtualizeLua(const std::string& src, unsigned seed, std::string& out, std::string& err);

}
