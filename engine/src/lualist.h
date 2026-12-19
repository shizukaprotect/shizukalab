// ShizukaProtect - standard Lua 5.3 bytecode disassembly listing (hardened).
#ifndef SHIZUKA_LUALIST_H
#define SHIZUKA_LUALIST_H

#include <stddef.h>

#include "lua.h"

#ifdef __cplusplus
extern "C" {
#endif

char* shz_list_top(lua_State* L, size_t* len);
/* At most 'limit' bytes (0 = unlimited); sets *truncated = 1 if cut. Free the result with free(). */
char* shz_list_top_max(lua_State* L, size_t* len, size_t limit, int* truncated);

#ifdef __cplusplus
}
#endif

#endif
