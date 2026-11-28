#include "dialect.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace mdmp::db::dialect {

namespace {

enum class Kind { Word, Name, String, Number, Param, Sign };  // Name: "quoted" or `quoted`

struct Token {
    Kind kind;
    std::string text;    // as written (a name with its quotes)
    bool space = false;  // white space or a comment stood before it
    // a word in small letters; for a name, what stands between the quotes, in small letters
    std::string low;
};

std::string Small(std::string text) {
    for (char& c : text)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return text;
}

bool Digit(char c) { return c >= '0' && c <= '9'; }
bool HexDigit(char c) { return Digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
bool WordStart(char c) {
    const auto u = static_cast<unsigned char>(c);
    return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || u == '_' || u >= 0x80;
}
bool WordPart(char c) { return WordStart(c) || Digit(c) || c == '$'; }

// Where the number that starts at `i` ends: digits with perhaps a point and an exponent that has digits, or 0x and hex
// digits. To MariaDB a word may start with digits ("1e", "2abc"), so a number with a letter right behind it would be read
// there as something else, and what follows it too ("1e-- " would be a name and a comment). npos for such a one.
size_t NumberEnd(const std::string& sql, size_t i) {
    const size_t n = sql.size();
    size_t at = i;
    auto digits = [&](bool (*one)(char)) {
        const size_t from = at;
        while (at < n && one(sql[at])) at++;
        return at > from;
    };
    if (sql[at] == '0' && at + 1 < n && sql[at + 1] == 'x') {
        at += 2;
        if (!digits(HexDigit)) return std::string::npos;
    } else {
        digits(Digit);
        if (at < n && sql[at] == '.') {
            at++;
            digits(Digit);
        }
        if (at < n && (sql[at] == 'e' || sql[at] == 'E')) {
            at++;
            if (at < n && (sql[at] == '+' || sql[at] == '-')) at++;
            if (!digits(Digit)) return std::string::npos;
        }
    }
    return at < n && (WordPart(sql[at]) || sql[at] == '.') ? std::string::npos : at;
}

// The tokens as SQLite reads them. What the two servers could read differently is refused, not guessed.
bool Read(const std::string& sql, std::vector<Token>* tokens, std::string* error) {
    size_t i = 0;
    bool space = false;
    const size_t n = sql.size();
    auto fail = [&](const char* why) {
        *error = why;
        return false;
    };
    auto add = [&](Kind kind, size_t from, size_t to, std::string low = {}) {
        tokens->push_back({kind, sql.substr(from, to - from), space, std::move(low)});
        space = false;
    };
    while (i < n) {
        const char c = sql[i];
        if (c == '\0') return fail("a zero byte in the statement");
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f') {
            space = true;
            i++;
        } else if (c == '-' && i + 1 < n && sql[i + 1] == '-') {
            while (i < n && sql[i] != '\n') i++;
            space = true;
        } else if (c == '/' && i + 1 < n && sql[i + 1] == '*') {
            const size_t end = sql.find("*/", i + 2);
            if (end == std::string::npos) return fail("a comment without its end");
            i = end + 2;
            space = true;
        } else if (c == '\'' || c == '"' || c == '`') {
            size_t at = i + 1;
            std::string inside;
            for (;;) {
                if (at >= n) return fail("a quote without its end");
                if (sql[at] == '\0') return fail("a zero byte in the statement");
                if (sql[at] != c) {
                    inside += sql[at++];
                } else if (at + 1 < n && sql[at + 1] == c) {
                    inside += c;
                    at += 2;
                } else {
                    break;
                }
            }
            add(c == '\'' ? Kind::String : Kind::Name, i, at + 1, c == '\'' ? std::string() : Small(inside));
            i = at + 1;
        } else if (Digit(c) || (c == '.' && i + 1 < n && Digit(sql[i + 1]) &&
                                // right of a name the point belongs to it: MariaDB reads "mysql.5e0" as a table of mysql
                                (tokens->empty() || (tokens->back().kind != Kind::Word && tokens->back().kind != Kind::Name)))) {
            const size_t at = NumberEnd(sql, i);
            if (at == std::string::npos) return fail("a number runs into letters: put a space between them");
            add(Kind::Number, i, at);
            i = at;
        } else if (WordStart(c)) {
            size_t at = i + 1;
            while (at < n && WordPart(sql[at])) at++;
            add(Kind::Word, i, at, Small(sql.substr(i, at - i)));
            i = at;
        } else if (c == '?') {
            if (i + 1 < n && Digit(sql[i + 1])) return fail("only plain ? parameters");
            add(Kind::Param, i, i + 1);
            i++;
        } else {
            static const char* const kTwo[] = {"||", "<=", ">=", "!=", "<>", "==", "<<", ">>"};
            size_t length = 1;
            for (const char* two : kTwo)
                if (sql.compare(i, 2, two) == 0) length = 2;
            if (length == 1 && !std::strchr("+-*/%=<>(),.;&|~!^", c))
                return fail(c == '#' ? "# is not a comment here" : "a character that has no place in this SQL");
            add(Kind::Sign, i, i + length);
            i += length;
        }
    }
    return true;
}

bool Is(const std::vector<Token>& t, size_t i, const char* word) { return i < t.size() && t[i].kind == Kind::Word && t[i].low == word; }
bool IsSign(const std::vector<Token>& t, size_t i, const char* sign) {
    return i < t.size() && t[i].kind == Kind::Sign && t[i].text == sign;
}
bool IsNamed(const std::vector<Token>& t, size_t i) { return i < t.size() && (t[i].kind == Kind::Word || t[i].kind == Kind::Name); }

// The statement without ";" at its end; false when something stands after one.
bool OneStatement(std::vector<Token>& tokens) {
    for (size_t i = 0; i < tokens.size(); i++) {
        if (!IsSign(tokens, i, ";")) continue;
        for (size_t j = i + 1; j < tokens.size(); j++)
            if (!IsSign(tokens, j, ";")) return false;
        tokens.resize(i);
        break;
    }
    return true;
}

std::string Written(const std::vector<Token>& tokens) {
    std::string out;
    for (const Token& token : tokens) {
        if (token.space && !out.empty()) out += ' ';
        out += token.text;
    }
    return out;
}

Token Word(const char* text, bool space = true) { return {Kind::Word, text, space, Small(text)}; }
Token Sign(const char* text, bool space = false) { return {Kind::Sign, text, space, {}}; }

// Whether the call at t[i] ( "name (" ) has more than one argument: a "," of its own between its brackets.
bool SeveralArguments(const std::vector<Token>& t, size_t i) {
    if (!IsSign(t, i + 1, "(")) return false;
    int depth = 0;
    for (size_t at = i + 1; at < t.size(); at++) {
        if (IsSign(t, at, "(")) depth++;
        else if (IsSign(t, at, ")") && --depth == 0) return false;
        else if (depth == 1 && IsSign(t, at, ",")) return true;
    }
    return false;
}

// The column list of "insert ... into T (a, b, ...)": where the table's name is and the first column; false = none.
bool InsertColumns(const std::vector<Token>& t, size_t into, size_t* table, size_t* column) {
    if (!Is(t, into, "into") || !IsNamed(t, into + 1) || !IsSign(t, into + 2, "(") || !IsNamed(t, into + 3)) return false;
    *table = into + 1;
    *column = into + 3;
    return true;
}

// "t.c = t.c" after ON DUPLICATE KEY UPDATE: the row stays as it is, and only a duplicate key is forgiven.
void KeepTheRow(std::vector<Token>& out, const Token& table, const Token& column) {
    for (const char* part : {"ON", "DUPLICATE", "KEY", "UPDATE"}) out.push_back(Word(part));
    for (int side = 0; side < 2; side++) {
        Token name = table;
        name.space = true;
        out.push_back(name);
        out.push_back(Sign("."));
        Token field = column;
        field.space = false;
        out.push_back(field);
        if (!side) out.push_back(Sign("=", true));
    }
}

}  // namespace

bool Split(const std::string& sql, std::vector<std::string>* statements, std::string* error) {
    std::vector<Token> tokens;
    if (!Read(sql, &tokens, error)) return false;
    statements->clear();
    std::vector<Token> one;
    for (const Token& token : tokens) {
        if (token.kind == Kind::Sign && token.text == ";") {
            if (!one.empty()) statements->push_back(Written(one));
            one.clear();
        } else {
            one.push_back(token);
        }
    }
    if (!one.empty()) statements->push_back(Written(one));
    return true;
}

Translated Translate(const std::string& sql) {
    Translated result;
    std::vector<Token> t;
    if (!Read(sql, &t, &result.error)) return result;
    if (!OneStatement(t)) {
        result.error = "one statement at a time";
        return result;
    }
    auto fail = [&](const char* why) {
        result.error = why;
        return result;
    };
    if (t.empty()) {
        result.ok = true;
        return result;
    }
    const std::string first = t[0].kind == Kind::Word ? t[0].low : std::string();
    result.schema = first == "create" || first == "alter" || first == "drop" || first == "truncate" || first == "rename";
    const bool columns = first == "create" || first == "alter";

    // what it writes to
    for (size_t i = 0; i < t.size() && i < 6; i++)
        if ((Is(t, i, "into") || (Is(t, i, "update") && i == 0) || (Is(t, i, "from") && first == "delete")) && IsNamed(t, i + 1)) {
            result.table = t[i + 1].kind == Kind::Name ? t[i + 1].low : t[i + 1].text;
            break;
        }

    // "insert or ignore": a row that is there already is left as it is
    bool ignore = false;
    size_t table = 0, column = 0;
    if (first == "insert" && Is(t, 1, "or")) {
        if (Is(t, 2, "ignore")) {
            if (!InsertColumns(t, 3, &table, &column)) return fail("INSERT OR IGNORE needs its table and columns written");
            ignore = true;
            t.erase(t.begin() + 1, t.begin() + 3);
            table -= 2;
            column -= 2;
        } else if (Is(t, 2, "replace")) {
            t.erase(t.begin(), t.begin() + 2);
            t[0] = Word("REPLACE", false);
        } else {
            return fail("only INSERT OR IGNORE and INSERT OR REPLACE");
        }
    }

    std::vector<Token> out;
    bool upsert = false;                 // after ON DUPLICATE KEY UPDATE: excluded.c is VALUES(c)
    std::vector<int> waiting;            // for each depth: a SELECT that has had neither FROM nor WHERE
    waiting.push_back(0);
    for (size_t i = 0; i < t.size(); i++) {
        const Token& token = t[i];
        if (IsSign(t, i, "(")) waiting.push_back(0);
        if (IsSign(t, i, ")")) {
            if (waiting.size() < 2) return fail("a bracket without its pair");
            waiting.pop_back();
        }
        if (Is(t, i, "select")) waiting.back() = 1;
        if (Is(t, i, "from") || Is(t, i, "union")) waiting.back() = 0;
        if (Is(t, i, "where") && waiting.back()) {
            // MariaDB takes no WHERE without a FROM
            out.push_back(Word("FROM"));
            out.push_back(Word("DUAL"));
            waiting.back() = 0;
        }

        if (columns && Is(t, i, "integer")) {
            Token type = Word("BIGINT", token.space);
            out.push_back(type);
            if (Is(t, i + 1, "primary") && Is(t, i + 2, "key")) {
                // SQLite numbers such a column by itself
                out.push_back(Word("PRIMARY"));
                out.push_back(Word("KEY"));
                out.push_back(Word("AUTO_INCREMENT"));
                i += Is(t, i + 3, "autoincrement") ? 3 : 2;
            }
        } else if (Is(t, i, "autoincrement")) {
            return fail("AUTOINCREMENT only after INTEGER PRIMARY KEY");
        } else if ((Is(t, i, "min") || Is(t, i, "max")) && SeveralArguments(t, i)) {
            // SQLite's MIN and MAX of several values; with one they are the sums over rows, the same on both
            out.push_back(Word(Is(t, i, "min") ? "LEAST" : "GREATEST", token.space));
        } else if (token.kind == Kind::Sign && token.text == "==") {
            out.push_back(Sign("=", token.space));
        } else if (Is(t, i, "on") && Is(t, i + 1, "conflict")) {
            if (first != "insert") return fail("ON CONFLICT only in an INSERT");
            size_t at = i + 2;
            if (IsSign(t, at, "(")) {
                while (at < t.size() && !IsSign(t, at, ")")) at++;
                at++;
            }
            if (Is(t, at, "do") && Is(t, at + 1, "update") && Is(t, at + 2, "set")) {
                for (const char* part : {"ON", "DUPLICATE", "KEY", "UPDATE"}) out.push_back(Word(part));
                upsert = true;
                i = at + 2;
            } else if (Is(t, at, "do") && Is(t, at + 1, "nothing")) {
                if (!InsertColumns(t, 1, &table, &column)) return fail("ON CONFLICT DO NOTHING needs the table and columns written");
                KeepTheRow(out, t[table], t[column]);
                i = at + 1;
            } else {
                return fail("only ON CONFLICT ... DO UPDATE SET and DO NOTHING");
            }
        } else if (upsert && Is(t, i, "excluded") && IsSign(t, i + 1, ".") && IsNamed(t, i + 2)) {
            out.push_back(Word("VALUES", token.space));
            out.push_back(Sign("("));
            Token name = t[i + 2];
            name.space = false;
            out.push_back(name);
            out.push_back(Sign(")"));
            i += 2;
        } else if (upsert && Is(t, i, "where") && waiting.size() == 1) {
            return fail("ON CONFLICT ... DO UPDATE takes no WHERE here");
        } else {
            out.push_back(token);
        }
    }
    if (ignore) KeepTheRow(out, t[table], t[column]);
    result.sql = Written(out);
    result.ok = true;
    return result;
}

std::string Forbidden(const std::string& sql) {
    std::vector<Token> t;
    std::string error;
    if (!Read(sql, &t, &error)) return error;
    if (!OneStatement(t)) return "one statement at a time";
    if (t.empty()) return {};

    // what a statement may be
    const std::string first = t[0].kind == Kind::Word ? t[0].low : std::string();
    static const char* const kKinds[] = {"select", "insert", "update", "delete", "replace", "with", "create", "alter", "drop"};
    if (std::none_of(std::begin(kKinds), std::end(kKinds), [&](const char* kind) { return first == kind; }))
        return "not authorized: only SELECT, INSERT, UPDATE, DELETE, REPLACE, WITH, CREATE, ALTER and DROP";
    const bool schema = first == "create" || first == "alter" || first == "drop";
    if (schema) {
        size_t at = 1;
        if (first == "create" && Is(t, at, "or") && Is(t, at + 1, "replace") && Is(t, at + 2, "view")) at += 2;
        else if (first == "create" && Is(t, at, "unique")) at++;
        if (!Is(t, at, "table") && !Is(t, at, "index") && !Is(t, at, "view"))
            return "not authorized: only tables, indexes and views";
    }

    for (size_t i = 0; i < t.size(); i++) {
        const Token& token = t[i];
        if (token.kind != Kind::Word && token.kind != Kind::Name) continue;
        const std::string& name = token.low;
        // two servers could take other letters than these for the same name
        if (std::any_of(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; }))
            return "not authorized: names of tables and columns are written in plain letters";
        if (name.rfind("mdmp_", 0) == 0) return "not authorized: names starting with mdmp_ are the platform's";
        if (name == "information_schema" || name == "performance_schema") return "not authorized: the server's own schemas";
        if ((name == "mysql" || name == "sys") && IsSign(t, i + 1, ".")) return "not authorized: the server's own schemas";
        if (token.kind != Kind::Word) continue;
        if (name == "outfile" || name == "dumpfile" || name == "infile") return "not authorized: files";
        if (schema && (name == "engine" || name == "connection" || name == "directory" || name == "tablespace" || name == "union"))
            return "not authorized: where and how a table is kept is the server's";
        static const char* const kFunctions[] = {"load_file",        "sleep",           "benchmark",         "get_lock",
                                                 "release_lock",     "release_all_locks", "is_free_lock",   "is_used_lock",
                                                 "master_pos_wait",  "master_gtid_wait", "source_pos_wait", "sys_exec",
                                                 "sys_eval",         "wait_for_executed_gtid_set"};
        if (IsSign(t, i + 1, "(") &&
            std::any_of(std::begin(kFunctions), std::end(kFunctions), [&](const char* one) { return name == one; }))
            return "not authorized: the function " + name;
    }
    return {};
}

}  // namespace mdmp::db::dialect
