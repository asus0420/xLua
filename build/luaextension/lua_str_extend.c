#include "lua.h"
#include "lauxlib.h"

/*
** string.fmt("hello {1}, count={2:%02d}", name, count)
** {index} 按 Lua tostring 转换，nil 输出空串；{{ / }} 输出花括号。
** {index:format} 将 format 和一个参数交给注册时的 string.format。
** format 必须以 % 开头且不含花括号；类型、宽度、精度和错误遵循原生 Lua。
** 不支持 .NET 数字格式或逗号对齐；无效占位符、越界索引原样保留。
*/
#ifndef XLUA_STR_FORMAT_INDEX_BASE
#define XLUA_STR_FORMAT_INDEX_BASE 1
#endif

#define FMT_INDEX_LIMIT 1000000

static int fmt_isdigit(char c)
{
    return c >= '0' && c <= '9';
}

#if LUA_VERSION_NUM >= 502
static void fmt_tolstring(lua_State* L, int idx)
{
    luaL_tolstring(L, idx, NULL);
}
#else
static void fmt_tolstring(lua_State* L, int idx)
{
    if (luaL_callmeta(L, idx, "__tostring")) {
        if (!lua_isstring(L, -1))
            luaL_error(L, "'__tostring' must return a string");
        return;
    }
    switch (lua_type(L, idx)) {
        case LUA_TNUMBER:
        case LUA_TSTRING:
            lua_pushvalue(L, idx);
            lua_tolstring(L, -1, NULL);
            break;
        case LUA_TBOOLEAN:
            lua_pushstring(L, lua_toboolean(L, idx) ? "true" : "false");
            break;
        case LUA_TNIL:
            lua_pushliteral(L, "nil");
            break;
        default:
            lua_pushfstring(L, "%s: %p", luaL_typename(L, idx), lua_topointer(L, idx));
            break;
    }
}
#endif

static const char* fmt_parse_item(const char* p, const char* end,
    int* index, const char** spec, size_t* speclen)
{
    int n = 0;
    ++p;
    if (p == end || !fmt_isdigit(*p))
        return NULL;
    while (p < end && fmt_isdigit(*p)) {
        n = n * 10 + (*p++ - '0');
        if (n >= FMT_INDEX_LIMIT)
            return NULL;
    }
    while (p < end && *p == ' ') ++p;
    *index = n;
    *spec = NULL;
    *speclen = 0;
    if (p < end && *p == ':') {
        const char* start = ++p;
        while (p < end && *p != '}') {
            if (*p == '{') return NULL;
            ++p;
        }
        *spec = start;
        *speclen = (size_t)(p - start);
    }
    return p < end && *p == '}' ? p + 1 : NULL;
}

static int xlua_str_format(lua_State* L)
{
    luaL_Buffer b;
    size_t len;
    const char* fmt = luaL_checklstring(L, 1, &len);
    const char* p = fmt;
    const char* end = fmt + len;
    int nargs = lua_gettop(L) - 1;

    luaL_checkstack(L, 4, "too many format arguments");
    luaL_buffinit(L, &b);
    while (p < end) {
        const char* q = p;
        while (q < end && *q != '{' && *q != '}') ++q;
        if (q > p) {
            luaL_addlstring(&b, p, (size_t)(q - p));
            p = q;
            continue;
        }
        if (end - p >= 2 && p[1] == *p) {
            luaL_addchar(&b, *p);
            p += 2;
            continue;
        }
        if (*p == '{') {
            int index;
            const char* spec;
            size_t speclen;
            const char* next = fmt_parse_item(p, end, &index, &spec, &speclen);
            if (next != NULL) {
                int arg = index - XLUA_STR_FORMAT_INDEX_BASE;
                if (arg < 0 || arg >= nargs || (speclen > 0 && *spec != '%')) {
                    luaL_addlstring(&b, p, (size_t)(next - p));
                }
                else if (speclen > 0) {
                    lua_pushvalue(L, lua_upvalueindex(1));
                    lua_pushlstring(L, spec, speclen);
                    lua_pushvalue(L, arg + 2);
                    lua_call(L, 2, 1);
                    luaL_addvalue(&b);
                }
                else if (!lua_isnil(L, arg + 2)) {
                    fmt_tolstring(L, arg + 2);
                    luaL_addvalue(&b);
                }
                p = next;
                continue;
            }
        }
        luaL_addchar(&b, *p++);
    }
    luaL_pushresult(&b);
    return 1;
}

static const luaL_Reg xlua_str_funcs[] = {
    {"fmt", xlua_str_format},
    {NULL, NULL}
};

static void inject_into_global(lua_State* L, const char* lib, const luaL_Reg* funcs)
{
    lua_getglobal(L, lib);
    if (lua_istable(L, -1)) {
        for (const luaL_Reg* f = funcs; f->name != NULL; f++) {
            if (f->func == xlua_str_format) {
                /* fmt 的上值 1 必须保留注册时的原生 string.format。 */
                lua_getfield(L, -1, "format");
                if (!lua_iscfunction(L, -1)) {
                    lua_pop(L, 1);
                    continue;
                }
                lua_pushcclosure(L, f->func, 1);
            }
            else {
                lua_pushcfunction(L, f->func);
            }
            lua_setfield(L, -2, f->name);
        }
    }
    lua_pop(L, 1);
}

/* 必须在 luaL_openlibs 之后调用。 */
void xlua_inject_str(lua_State* L)
{
    inject_into_global(L, "string", xlua_str_funcs);
}
