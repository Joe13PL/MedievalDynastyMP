#include "json.h"

#include <charconv>
#include <cmath>
#include <set>

namespace mdmp::ui {

const Json* Json::Find(std::string_view key) const {
    for (size_t i = 0; i < keys.size(); i++)
        if (keys[i] == key) return &items[i];
    return nullptr;
}
Json* Json::Find(std::string_view key) { return const_cast<Json*>(static_cast<const Json*>(this)->Find(key)); }

void Json::Set(const std::string& key, Json value) {
    if (Json* old = Find(key)) {
        *old = std::move(value);
        return;
    }
    keys.push_back(key);
    items.push_back(std::move(value));
}

std::string ValidUtf8(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i]);
        size_t length = first < 0x80 ? 1 : first >= 0xC2 && first <= 0xDF ? 2 : (first & 0xF0) == 0xE0 ? 3
                        : first >= 0xF0 && first <= 0xF4 ? 4 : 0;
        bool good = length != 0 && length <= text.size() - i;
        for (size_t k = 1; good && k < length; k++) good = (static_cast<unsigned char>(text[i + k]) & 0xC0) == 0x80;
        if (good && length > 2) {  // not written longer than needed, no half of a surrogate pair, not past U+10FFFF
            const auto second = static_cast<unsigned char>(text[i + 1]);
            good = !(first == 0xE0 && second < 0xA0) && !(first == 0xED && second > 0x9F) && !(first == 0xF0 && second < 0x90) &&
                   !(first == 0xF4 && second > 0x8F);
        }
        if (good) {
            out.append(text.substr(i, length));
            i += length;
        } else {
            out += "\xEF\xBF\xBD";
            i++;
        }
    }
    return out;
}

namespace {
struct Parser {
    const char* at;
    const char* end;
    size_t values = 0;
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
    bool Word(std::string_view word) {
        if (static_cast<size_t>(end - at) < word.size() || std::string_view(at, word.size()) != word) return false;
        at += word.size();
        return true;
    }
    bool Hex(unsigned* out) {
        if (end - at < 4) return false;
        const auto result = std::from_chars(at, at + 4, *out, 16);
        if (result.ec != std::errc() || result.ptr != at + 4) return false;
        at += 4;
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
        out = ValidUtf8(out);
        return true;
    }
    bool Number(Json& out) {
        const char* start = at;
        bool whole = true;
        auto digits = [this] {
            const char* from = at;
            while (at < end && *at >= '0' && *at <= '9') at++;
            return at > from;
        };
        if (at < end && *at == '-') at++;
        if (at < end && *at == '0') at++;
        else if (!digits()) return Fail("a value expected");
        if (at < end && *at == '.') {
            whole = false;
            at++;
            if (!digits()) return Fail("a bad number");
        }
        if (at < end && (*at == 'e' || *at == 'E')) {
            whole = false;
            at++;
            if (at < end && (*at == '+' || *at == '-')) at++;
            if (!digits()) return Fail("a bad number");
        }
        if (whole) {
            const auto result = std::from_chars(start, at, out.integer);
            if (result.ec == std::errc() && result.ptr == at) {
                out.type = Json::Type::Integer;
                return true;
            }
        }
        const auto result = std::from_chars(start, at, out.number);
        if (result.ec != std::errc() || result.ptr != at || !std::isfinite(out.number)) return Fail("a number out of range");
        out.type = Json::Type::Number;
        return true;
    }
    bool Value(Json& out, int depth) {
        if (depth > kMaxJsonDepth) return Fail("nested too deep");
        if (++values > kMaxJsonValues) return Fail("too many values");
        Space();
        if (at >= end) return Fail("a value expected");
        if (*at == '{') {
            at++;
            out.type = Json::Type::Object;
            if (Take('}')) return true;
            std::set<std::string> seen;
            for (;;) {
                std::string key;
                Space();
                if (!String(key)) return false;
                if (!Take(':')) return Fail("':' expected");
                if (!seen.insert(key).second) return Fail("the same key twice");
                out.keys.push_back(std::move(key));
                out.items.emplace_back();
                if (!Value(out.items.back(), depth + 1)) return false;
                if (Take(',')) continue;
                return Take('}') || Fail("',' or '}' expected");
            }
        }
        if (*at == '[') {
            at++;
            out.type = Json::Type::Array;
            if (Take(']')) return true;
            for (;;) {
                out.items.emplace_back();
                if (!Value(out.items.back(), depth + 1)) return false;
                if (Take(',')) continue;
                return Take(']') || Fail("',' or ']' expected");
            }
        }
        if (*at == '"') {
            out.type = Json::Type::String;
            return String(out.text);
        }
        if (Word("true")) {
            out.type = Json::Type::Bool;
            out.boolean = true;
            return true;
        }
        if (Word("false")) {
            out.type = Json::Type::Bool;
            return true;
        }
        if (Word("null")) return true;
        return Number(out);
    }
};
}  // namespace

bool ParseJson(std::string_view text, Json* out, std::string* error) {
    Parser parser{text.data(), text.data() + text.size()};
    Json value;
    bool ok = parser.Value(value, 0);
    parser.Space();
    if (ok && parser.at != parser.end) ok = parser.Fail("something follows the value");
    if (!ok) {
        if (error)
            *error = std::string(parser.problem ? parser.problem : "not JSON") + " at byte " + std::to_string(parser.at - text.data() + 1);
        return false;
    }
    *out = std::move(value);
    return true;
}

}  // namespace mdmp::ui
