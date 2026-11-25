#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>

#include "internal.h"

namespace mdmp::scripting {

namespace {
constexpr int kMaxCopyDepth = 32;
constexpr int kMaxCopied = 100000;  // values in one copy
constexpr int kMaxJsonDepth = 64;

// Only raw access: a metamethod must not run in the middle of a copy.
void Copy(lua_State* L, int index, int depth, std::set<const void*>& open, int& count) {
    index = lua_absindex(L, index);
    luaL_checkstack(L, 6, "copy");
    if (++count > kMaxCopied) luaL_error(L, "too much data to pass between resources");
    switch (lua_type(L, index)) {
    case LUA_TNIL:
    case LUA_TBOOLEAN:
    case LUA_TNUMBER:
    case LUA_TSTRING: lua_pushvalue(L, index); return;
    case LUA_TUSERDATA:
        if (luaL_testudata(L, index, kPlayerMeta)) {
            lua_pushvalue(L, index);  // players are the same value everywhere
            return;
        }
        break;
    case LUA_TTABLE: {
        if (lua_getmetatable(L, index)) luaL_error(L, "a table with a metatable cannot be passed between resources");
        if (depth >= kMaxCopyDepth) luaL_error(L, "the data is nested too deep to pass between resources");
        const void* table = lua_topointer(L, index);
        if (!open.insert(table).second) luaL_error(L, "a table that contains itself cannot be passed between resources");
        lua_newtable(L);
        const int target = lua_gettop(L);
        for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1)) {
            const int value = lua_gettop(L);
            const int keyType = lua_type(L, value - 1);
            if (keyType == LUA_TTABLE) luaL_error(L, "tables cannot be keys of data passed between resources");
            Copy(L, value - 1, depth + 1, open, count);
            Copy(L, value, depth + 1, open, count);
            lua_rawset(L, target);
        }
        open.erase(table);
        return;
    }
    default: break;
    }
    luaL_error(L, "a %s cannot be passed between resources", luaL_typename(L, index));
}

void Quote(const char* s, size_t n, std::string& out) {
    out += '"';
    for (size_t i = 0; i < n; i++) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", c); out += b; }
        else out += static_cast<char>(c);
    }
    out += '"';
}

void Encode(lua_State* L, int index, std::string& out, size_t limit, int depth) {
    if (depth > kMaxJsonDepth) luaL_error(L, "JSON: nested too deep (a table that contains itself?)");
    if (out.size() > limit) luaL_error(L, "JSON: larger than %d bytes", static_cast<int>(limit));
    index = lua_absindex(L, index);
    luaL_checkstack(L, 4, "JSON");
    switch (lua_type(L, index)) {
    case LUA_TNIL: out += "null"; break;
    case LUA_TBOOLEAN: out += lua_toboolean(L, index) ? "true" : "false"; break;
    case LUA_TNUMBER: {
        char b[40];
        if (lua_isinteger(L, index)) std::snprintf(b, sizeof(b), "%lld", static_cast<long long>(lua_tointeger(L, index)));
        else if (std::isfinite(lua_tonumber(L, index))) std::snprintf(b, sizeof(b), "%.14g", static_cast<double>(lua_tonumber(L, index)));
        else std::snprintf(b, sizeof(b), "null");
        out += b;
        break;
    }
    case LUA_TSTRING: {
        size_t n = 0;
        const char* s = lua_tolstring(L, index, &n);
        if (n > limit) luaL_error(L, "JSON: too large");
        Quote(s, n, out);
        break;
    }
    case LUA_TTABLE: {
        const auto length = static_cast<lua_Integer>(lua_rawlen(L, index));
        lua_Integer keys = 0;
        bool array = length > 0;
        for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1), keys++)
            if (!lua_isinteger(L, -2) || lua_tointeger(L, -2) < 1 || lua_tointeger(L, -2) > length) array = false;
        if (array && keys == length) {
            out += '[';
            for (lua_Integer i = 1; i <= length; i++) {
                if (i > 1) out += ',';
                lua_rawgeti(L, index, i);
                Encode(L, -1, out, limit, depth + 1);
                lua_pop(L, 1);
            }
            out += ']';
        } else {
            out += '{';
            bool first = true;
            for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1)) {
                if (!first) out += ',';
                first = false;
                if (lua_type(L, -2) != LUA_TSTRING && lua_type(L, -2) != LUA_TNUMBER) luaL_error(L, "JSON: keys must be strings or numbers");
                lua_pushvalue(L, -2);  // a copy: lua_tolstring must not change the key lua_next uses
                size_t n = 0;
                const char* key = lua_tolstring(L, -1, &n);
                Quote(key, n, out);
                lua_pop(L, 1);
                out += ':';
                Encode(L, -1, out, limit, depth + 1);
            }
            out += '}';
        }
        break;
    }
    default: luaL_error(L, "JSON cannot hold a %s", luaL_typename(L, index));
    }
}

// A strict reader of RFC 8259 JSON.
struct Parser {
    lua_State* L;
    const char* at;
    const char* end;
    const char* problem = nullptr;

    bool Fail(const char* why) {
        if (!problem) problem = why;
        return false;
    }
    void Space() {
        while (at < end && (*at == ' ' || *at == '\t' || *at == '\n' || *at == '\r')) at++;
    }
    bool Take(char c) {
        Space();
        if (at >= end || *at != c) return false;
        at++;
        return true;
    }
    bool Word(const char* word) {
        const size_t n = std::strlen(word);
        if (static_cast<size_t>(end - at) < n || std::memcmp(at, word, n) != 0) return false;
        at += n;
        return true;
    }
    bool Hex(unsigned* out) {
        if (end - at < 4) return false;
        unsigned value = 0;
        for (int i = 0; i < 4; i++) {
            const char c = *at++;
            value <<= 4;
            if (c >= '0' && c <= '9') value |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') value |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value |= static_cast<unsigned>(c - 'A' + 10);
            else return false;
        }
        *out = value;
        return true;
    }
    static void Utf8(unsigned c, std::string& out) {
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    bool String(std::string& out) {
        if (!Take('"')) return Fail("a string expected");
        while (at < end && *at != '"') {
            if (static_cast<unsigned char>(*at) < 0x20) return Fail("a control character in a string");
            if (*at != '\\') {
                out += *at++;
                continue;
            }
            if (++at >= end) break;
            const char c = *at++;
            if (c == '"' || c == '\\' || c == '/') out += c;
            else if (c == 'n') out += '\n';
            else if (c == 'r') out += '\r';
            else if (c == 't') out += '\t';
            else if (c == 'b') out += '\b';
            else if (c == 'f') out += '\f';
            else if (c == 'u') {
                unsigned code = 0, low = 0;
                if (!Hex(&code)) return Fail("a bad \\u escape");
                if (code >= 0xD800 && code <= 0xDBFF) {
                    if (!Word("\\u") || !Hex(&low) || low < 0xDC00 || low > 0xDFFF) return Fail("half of a surrogate pair");
                    code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                } else if (code >= 0xDC00 && code <= 0xDFFF) {
                    return Fail("half of a surrogate pair");
                }
                Utf8(code, out);
            } else {
                return Fail("a bad escape");
            }
        }
        if (at >= end) return Fail("a string without an end");
        at++;
        return true;
    }
    bool Number() {
        const char* start = at;
        auto digits = [this] {
            const char* from = at;
            while (at < end && *at >= '0' && *at <= '9') at++;
            return at > from;
        };
        if (at < end && *at == '-') at++;
        if (at < end && *at == '0') at++;
        else if (!digits()) return Fail("a value expected");
        if (at < end && *at == '.') {
            at++;
            if (!digits()) return Fail("a bad number");
        }
        if (at < end && (*at == 'e' || *at == 'E')) {
            at++;
            if (at < end && (*at == '+' || *at == '-')) at++;
            if (!digits()) return Fail("a bad number");
        }
        const std::string text(start, at);
        if (text.size() > 400) return Fail("a number that is too long");
        // Lua's own conversion: a whole number stays an integer when it fits, one with '.' or an exponent is a float
        if (!lua_stringtonumber(L, text.c_str())) return Fail("a bad number");
        return true;
    }
    bool Value(int depth) {
        if (depth > kMaxJsonDepth) return Fail("nested too deep");
        if (!lua_checkstack(L, 4)) return Fail("nested too deep");
        Space();
        if (at >= end) return Fail("a value expected");
        if (*at == '{') {
            at++;
            lua_newtable(L);
            if (Take('}')) return true;
            for (;;) {
                std::string key;
                Space();
                if (!String(key)) return false;
                if (!Take(':')) return Fail("':' expected");
                lua_pushlstring(L, key.data(), key.size());
                if (!Value(depth + 1)) return false;
                lua_rawset(L, -3);
                if (Take(',')) continue;
                return Take('}') || Fail("',' or '}' expected");
            }
        }
        if (*at == '[') {
            at++;
            lua_newtable(L);
            if (Take(']')) return true;
            for (lua_Integer n = 1;; n++) {
                if (!Value(depth + 1)) return false;
                lua_rawseti(L, -2, n);
                if (Take(',')) continue;
                return Take(']') || Fail("',' or ']' expected");
            }
        }
        if (*at == '"') {
            std::string text;
            if (!String(text)) return false;
            lua_pushlstring(L, text.data(), text.size());
            return true;
        }
        if (Word("true")) return lua_pushboolean(L, 1), true;
        if (Word("false")) return lua_pushboolean(L, 0), true;
        if (Word("null")) return lua_pushnil(L), true;
        return Number();
    }
};
}  // namespace

void PushCopy(lua_State* L, int index) {
    std::set<const void*> open;
    int count = 0;
    Copy(L, index, 0, open, count);
}

void EncodeJson(lua_State* L, int index, std::string& out, size_t limit) {
    Encode(L, index, out, limit, 0);
    if (out.size() > limit) luaL_error(L, "JSON: larger than %d bytes", static_cast<int>(limit));
}

bool DecodeJson(lua_State* L, const std::string& text, std::string* error) {
    const int top = lua_gettop(L);
    Parser parser{L, text.data(), text.data() + text.size()};
    bool ok = parser.Value(0);
    parser.Space();
    if (ok && parser.at != parser.end) ok = parser.Fail("something follows the value");
    if (ok) return true;
    lua_settop(L, top);
    if (error)
        *error = std::string(parser.problem ? parser.problem : "not JSON") + " at byte " + std::to_string(parser.at - text.data() + 1);
    return false;
}

}  // namespace mdmp::scripting
