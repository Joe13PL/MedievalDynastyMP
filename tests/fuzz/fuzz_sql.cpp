// A script's SQL on its way to MariaDB (server/db/dialect.h). What is let through is read again here, on its own and the
// way MariaDB reads it with the server's sql_mode (ANSI_QUOTES, NO_BACKSLASH_ESCAPES): it has to be one statement with
// no comment in it and none of what the sandbox refuses.
#include <algorithm>

#include "../../server/db/dialect.h"
#include "fuzz_common.h"

namespace dialect = mdmp::db::dialect;

namespace {

bool Space(unsigned char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
bool NamePart(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$' || c >= 0x80;
}

struct Piece {
    bool name = false;    // a word or a quoted name
    bool quoted = false;  // ... in quotes
    std::string low;      // a name in small letters, or one other character
};

std::vector<Piece> ReadAsMariaDb(const std::string& sql, const std::string& from) {
    std::vector<Piece> pieces;
    const size_t n = sql.size();
    auto bad = [&](const char* why) { fuzz::Finding(std::string(why) + "\n  asked: " + from + "\n  sent:  " + sql); };
    auto small = [](std::string text) {
        for (char& c : text)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        return text;
    };
    for (size_t i = 0; i < n;) {
        const unsigned char c = sql[i];
        const unsigned char next = i + 1 < n ? sql[i + 1] : 0;
        if (c == 0) bad("a zero byte goes to the server");
        if (Space(c)) {
            i++;
        } else if (c == '#' || (c == '/' && next == '*') ||
                   // "--" starts a comment when white space or a control character follows, or nothing does
                   (c == '-' && next == '-' && (i + 2 >= n || static_cast<unsigned char>(sql[i + 2]) <= ' '))) {
            bad("a comment goes to the server");
        } else if (c == '\'' || c == '"' || c == '`') {
            std::string inside;
            size_t at = i + 1;
            for (;;) {
                if (at >= n) bad("a quote without its end goes to the server");
                if (static_cast<unsigned char>(sql[at]) != c) {
                    inside += sql[at++];
                } else if (at + 1 < n && static_cast<unsigned char>(sql[at + 1]) == c) {
                    inside += static_cast<char>(c);
                    at += 2;
                } else {
                    break;
                }
            }
            // a text is a piece too: what stands before it and after it are not neighbours
            if (c == '\'') pieces.push_back({false, false, "'"});
            else pieces.push_back({true, true, small(inside)});
            i = at + 1;
        } else if (NamePart(c)) {
            // MariaDB: digits, then maybe a point and an exponent, are a number; anything else made of these characters,
            // digits first or not ("1e", "1abc"), is a name
            size_t at = i;
            auto digit = [&](size_t k) { return k < n && sql[k] >= '0' && sql[k] <= '9'; };
            while (digit(at)) at++;
            if (at > i) {
                if (at < n && sql[at] == '.') {
                    at++;
                    while (digit(at)) at++;
                }
                if (at < n && (sql[at] == 'e' || sql[at] == 'E')) {
                    size_t power = at + 1;
                    if (power < n && (sql[power] == '+' || sql[power] == '-')) power++;
                    if (digit(power)) {
                        at = power;
                        while (digit(at)) at++;
                    }
                }
                if (at >= n || !NamePart(sql[at])) {
                    i = at;
                    continue;
                }
            }
            while (at < n && NamePart(sql[at])) at++;
            pieces.push_back({true, false, small(sql.substr(i, at - i))});
            i = at;
        } else {
            if (c == ';') bad("a second statement can follow");
            if (c == '@') bad("a variable of the server");
            pieces.push_back({false, false, std::string(1, static_cast<char>(c))});
            i++;
        }
    }
    return pieces;
}

// What a script's statement, allowed and translated, must not hold.
void LookAtScripts(const std::vector<Piece>& pieces, const std::string& sql, const std::string& from) {
    auto bad = [&](const std::string& why) { fuzz::Finding(why + "\n  asked: " + from + "\n  sent:  " + sql); };
    if (pieces.empty()) return;
    static const char* const kFirst[] = {"select", "insert", "update", "delete", "replace", "with", "create", "alter", "drop"};
    if (pieces[0].quoted || std::none_of(std::begin(kFirst), std::end(kFirst), [&](const char* k) { return pieces[0].low == k; }))
        bad("a kind of statement scripts do not run");
    for (size_t i = 0; i < pieces.size(); i++) {
        const Piece& p = pieces[i];
        if (!p.name) continue;
        const bool called = i + 1 < pieces.size() && pieces[i + 1].low == "(";
        const bool of = i + 1 < pieces.size() && pieces[i + 1].low == ".";
        if (p.low.rfind("mdmp_", 0) == 0) bad("a table of the platform");
        if (p.low == "information_schema" || p.low == "performance_schema") bad("a schema of the server");
        if ((p.low == "mysql" || p.low == "sys") && of) bad("a schema of the server");
        if (!p.quoted && (p.low == "outfile" || p.low == "dumpfile" || p.low == "infile")) bad("a file");
        static const char* const kFunctions[] = {"load_file", "sleep", "benchmark", "get_lock", "release_lock",
                                                 "release_all_locks", "is_free_lock", "is_used_lock"};
        if (!p.quoted && called && std::any_of(std::begin(kFunctions), std::end(kFunctions), [&](const char* f) { return p.low == f; }))
            bad("a function scripts do not call");
    }
}

void Look(const std::string& sql) {
    const bool allowed = dialect::Forbidden(sql).empty();
    const dialect::Translated translated = dialect::Translate(sql);
    if (!translated.ok || translated.sql.empty()) return;
    const std::vector<Piece> pieces = ReadAsMariaDb(translated.sql, sql);
    if (allowed) LookAtScripts(pieces, translated.sql, sql);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string sql(reinterpret_cast<const char*>(data), size);
    Look(sql);
    // the statements of a migration's step are looked at one by one, as they were put together again
    std::vector<std::string> statements;
    std::string error;
    if (dialect::Split(sql, &statements, &error))
        for (const std::string& one : statements) Look(one);
    return 0;
}
