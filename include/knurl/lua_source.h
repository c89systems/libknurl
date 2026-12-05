#ifndef KNURL_LUA_SOURCE_H
#define KNURL_LUA_SOURCE_H

#include <knurl/common.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One Knurl-owned public Lua file. The path is relative to a Lua module
 * directory. The source is an exact byte view and may lack a trailing NUL. */
typedef struct knurl_lua_source {
    /* NUL-terminated source path relative to the Lua module directory. */
    const char *path;
    /* Exact source bytes. The view does not include a terminating NUL. */
    knurl_bytes source;
} knurl_lua_source;

/* Number of Knurl-owned Lua files available from this library. Dependency
 * providers distribute their own Lua sources. */
KNURL_API size_t knurl_lua_source_count(void);
/* Borrow a zero-based record in path order. The path and exact source bytes
 * stay valid for the lifetime of the loaded library. NULL means out of range.
 * No Lua runtime is required. */
KNURL_API const knurl_lua_source *knurl_lua_source_at(size_t index);

#ifdef __cplusplus
}
#endif

#endif
