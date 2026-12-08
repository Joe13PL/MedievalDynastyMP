// A crash of the dedicated server leaves a report (server/crash.h): the server is started with --crash-selftest, which
// installs the handler and then crashes on purpose, and the report has to be there afterwards.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;

namespace {
int g_checks = 0, g_failures = 0;
#define CHECK(x)                                               \
    do {                                                       \
        g_checks++;                                            \
        if (!(x)) {                                            \
            g_failures++;                                      \
            std::printf("FAILED line %d: %s\n", __LINE__, #x); \
        }                                                      \
    } while (0)
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::puts("test_crash <mdmp_server>");
        return 2;
    }
    const fs::path folder = fs::temp_directory_path() /
                            ("mdmp-crash-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::string command = "\"" + std::string(argv[1]) + "\" --crash-selftest \"" + folder.string() + "\"";
#ifdef _WIN32
    command = "\"" + command + "\"";  // cmd /c takes the whole line in quotes
#endif
    const int code = std::system(command.c_str());
    CHECK(code != 0);  // it crashed: no ordinary ending

    std::string text;
    bool dump = false;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path& p = it->path();
        if (p.filename().string().rfind("crash-", 0) != 0) continue;
        if (p.extension() == ".txt") {
            std::ifstream in(p);
            std::stringstream all;
            all << in.rdbuf();
            text = all.str();
        }
        if (p.extension() == ".dmp" && fs::file_size(p, ec) > 1000) dump = true;
    }
    CHECK(text.find("MDMP server crash report") != std::string::npos);
    CHECK(text.find("version: 0.") != std::string::npos);
#ifdef _WIN32
    CHECK(text.find("exception 0xC0000005") != std::string::npos);  // writing to nowhere
    CHECK(dump);
#else
    CHECK(text.find("signal 11") != std::string::npos);
    CHECK(text.find("the stack") != std::string::npos);
#endif
    if (g_failures) std::printf("report:\n%s\n", text.c_str());
    fs::remove_all(folder, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
