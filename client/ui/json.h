// A strict reader of the JSON a server sends to a window (showUI / setUIData). It never trusts the text: depth and size are
// limited, and anything that is not RFC 8259 JSON is refused as a whole.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mdmp::ui {

struct Json {
    enum class Type { Null, Bool, Integer, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    int64_t integer = 0;
    double number = 0;
    std::string text;
    std::vector<std::string> keys;  // Object: keys[i] names items[i]
    std::vector<Json> items;        // Array and Object

    const Json* Find(std::string_view key) const;
    Json* Find(std::string_view key);
    // Object: puts a value under a key, in place of the one that was there.
    void Set(const std::string& key, Json value);
};

constexpr int kMaxJsonDepth = 64;
constexpr size_t kMaxJsonValues = 100000;

bool ParseJson(std::string_view text, Json* out, std::string* error);

// The text with every byte that is not part of a well formed UTF-8 character replaced by U+FFFD. RmlUi trusts its text
// to be UTF-8: on other bytes it reads before the start of a string (found by fuzz_ui). So everything a server says
// goes through this on its way there; ParseJson does it for its strings and keys.
std::string ValidUtf8(std::string_view text);

}  // namespace mdmp::ui
