// The launcher's updates (launcher/update.h): what a release may say, that only the owner's is taken, and that
// installing it is all or nothing and never touches the player's own files.
#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

#include "../launcher/report.h"
#include "../launcher/update.h"
#include "../shared/sha256.h"

namespace fs = std::filesystem;
namespace update = mdmp::update;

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

void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}
std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return "(none)";
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
size_t Files(const fs::path& folder) {
    size_t n = 0;
    for (const auto& one : fs::recursive_directory_iterator(folder))
        if (one.is_regular_file()) n++;
    return n;
}

std::map<std::string, std::string> g_feed;  // what the feed serves
update::Fetch Feed() {
    return [](const std::string& name, uint64_t limit, std::string* out, std::string* error) {
        const auto found = g_feed.find(name);
        if (found == g_feed.end() || found->second.size() > limit) {
            *error = "the server answered 404";
            return false;
        }
        *out = found->second;
        return true;
    };
}
// the release of a folder, published into the feed
update::Release Publish(const fs::path& folder, uint64_t build) {
    update::Release release;
    std::string error;
    CHECK(update::FromFolder(folder, "0.13." + std::to_string(build), build, &release, &error));
    g_feed.clear();
    for (const update::File& file : release.files) g_feed["files/" + file.sha256] = Read(folder / file.path);
    return release;
}

void TestPaths() {
    for (const char* good : {"mdmp_client.dll", "launcher_ui/rp_theme/kit/atlas/ui-atlas-2x.png", "CZYTAJ.md",
                             "a b/c.txt", "aktualizacje.txt", "servers.txt"})
        CHECK(update::IsReleasePath(good));
    for (const char* bad : {"", "/etc/passwd", "../x", "a/../../x", "a/./b", "a//b", "C:/x", "a\\b", "a/b.", "a/b ",
                            " a", "nul", "NUL.txt", "dir/com1.dll", "launcher.ini", "Launcher.INI",
                            "update_state.txt", ".update/x", "x.mdmp-old", "a/", "zażółć.txt", "a\tb"})
        CHECK(!update::IsReleasePath(bad));
    CHECK(!update::IsReleasePath(std::string(201, 'a')));
}

void TestSigning() {
    std::string secret, open, other, otherOpen, error;
    CHECK(update::NewKey(&secret, &open, &error) && update::NewKey(&other, &otherOpen, &error));
    CHECK(open != otherOpen && open.size() == 72);
    update::Release release{"0.13.1", 5, {{std::string(64, 'a'), 3, "mdmp_client.dll"}}};
    std::string latest;
    CHECK(update::Sign(release, secret, &latest, &error));
    update::Release read;
    CHECK(update::Read(latest, open, &read, &error) && read.version == "0.13.1" && read.build == 5 &&
          read.files.size() == 1 && read.files[0].path == "mdmp_client.dll" && read.files[0].size == 3);
    // anything changed, or another's key: refused
    CHECK(!update::Read(latest, otherOpen, &read, &error));
    std::string changed = latest;
    changed.replace(changed.find("build 5"), 7, "build 9");
    CHECK(!update::Read(changed, open, &read, &error));
    changed = latest;
    changed.replace(changed.find(std::string(64, 'a')), 1, "b");
    CHECK(!update::Read(changed, open, &read, &error));
    CHECK(!update::Read(update::Format(release), open, &read, &error));      // no signature
    CHECK(!update::Read(latest + "file x 1 a\n", open, &read, &error));      // something after it
    CHECK(!update::Read("", open, &read, &error) && !update::Read(latest, "junk", &read, &error));
    // what breaks a rule is not signed
    for (const update::Release& broken :
         {update::Release{"0.13.1", 5, {{std::string(64, 'a'), 3, "../evil.dll"}}},
          update::Release{"0.13.1", 5, {{std::string(64, 'a'), 3, "a"}, {std::string(64, 'b'), 3, "A"}}},
          update::Release{"0.13.1", 5, {{"nothex", 3, "a"}}},
          update::Release{"0.13.1", 5, {{std::string(64, 'a'), update::kMaxFileSize + 1, "a"}}},
          update::Release{"bad version", 5, {{std::string(64, 'a'), 3, "a"}}}, update::Release{"1", 5, {}}})
        CHECK(!update::Sign(broken, secret, &latest, &error));
    CHECK(!update::Sign(release, "not a key", &latest, &error));
}

void TestInstalling(const fs::path& root) {
    const fs::path home = root / "player", next = root / "next";
    Write(home / "mdmp_client.dll", "old client");
    Write(home / "ui" / "window.rml", "old window");
    Write(home / "same.txt", "same");
    Write(home / "launcher.ini", "name=Jan");
    Write(next / "mdmp_client.dll", "new client");
    Write(next / "ui" / "window.rml", "new window");
    Write(next / "ui" / "copy.rml", "new window");  // two files of one content
    Write(next / "same.txt", "same");
    Write(next / "launcher.ini", "name=the builder's");  // never part of a release
    const update::Release release = Publish(next, 7);
    CHECK(release.files.size() == 4);
    CHECK(update::InstalledBuild(home) == 0);
    auto changed = update::Changed(home, release);
    CHECK(changed.size() == 3);
    std::string error;
    uint64_t last = 0, total = 0;
    // a file that comes wrong: nothing changes at all
    const auto good = g_feed;
    for (auto& [name, content] : g_feed)
        if (content == "new window") content = "evil!!!!!!";
    CHECK(!update::Install(home, release, changed, Feed(), nullptr, &error));
    CHECK(Read(home / "mdmp_client.dll") == "old client" && Read(home / "ui" / "window.rml") == "old window");
    g_feed = good;
    // a file held so that it cannot be replaced: what was replaced before it comes back
    HANDLE held = CreateFileW((home / "ui" / "window.rml").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, 0, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    CHECK(!update::Install(home, release, changed, Feed(), nullptr, &error));
    CloseHandle(held);
    CHECK(Read(home / "mdmp_client.dll") == "old client" && !fs::exists(home / "ui" / "copy.rml") &&
          update::InstalledBuild(home) == 0);
    // all well
    CHECK(update::Install(home, release, changed, Feed(), [&](uint64_t done, uint64_t all) { last = done; total = all; },
                          &error));
    CHECK(Read(home / "mdmp_client.dll") == "new client" && Read(home / "ui" / "window.rml") == "new window" &&
          Read(home / "ui" / "copy.rml") == "new window");
    CHECK(Read(home / "launcher.ini") == "name=Jan" && update::InstalledBuild(home) == 7 && last == total && total > 0);
    CHECK(update::Changed(home, release).empty());
    CHECK(Files(home) == 6);  // the release's four, launcher.ini and the installed number: nothing left aside
}

void TestFeedAddress(const fs::path& root) {
    const fs::path home = root / "address";
    fs::create_directories(home);
    CHECK(update::FeedAddress(home).empty());
    Write(home / update::kFeedFile, "\xEF\xBB\xBF# the feed\r\nhttp://example.test:7782/mdmp\r\n");
    CHECK(update::FeedAddress(home) == "http://example.test:7782/mdmp/");
    for (const char* bad : {"ftp://x/", "example.test", "http://a b/", "http://\"x\"/"}) {
        Write(home / update::kFeedFile, bad);
        CHECK(update::FeedAddress(home).empty());
        CHECK(update::FeedAddresses(home).empty());
    }
    // several: in their order, what is no address left out, at most four
    Write(home / update::kFeedFile, "# feed\nhttps://example.test/\nftp://x/\nhttp://example.test:7780/mdmp\n"
                                    "http://b.test/\nhttp://c.test/\nhttp://d.test/\n");
    const std::vector<std::string> all = update::FeedAddresses(home);
    CHECK(all.size() == 4 && all[0] == "https://example.test/" && all[1] == "http://example.test:7780/mdmp/" &&
          all[3] == "http://c.test/");
    CHECK(update::FeedAddress(home) == "https://example.test/");

    // the first that answers; the one that answered is asked first after that
    int askedFirst = 0, askedSecond = 0;
    bool firstUp = false;
    const update::Fetch fetch = update::FirstThatAnswers(
        {[&](const std::string& name, uint64_t, std::string* out, std::string* error) {
             askedFirst++;
             if (!firstUp) {
                 *error = "no answer";
                 return false;
             }
             *out = "1:" + name;
             return true;
         },
         [&](const std::string& name, uint64_t, std::string* out, std::string*) {
             askedSecond++;
             *out = "2:" + name;
             return true;
         }});
    std::string got, error;
    CHECK(fetch("latest.txt", 100, &got, &error) && got == "2:latest.txt" && askedFirst == 1 && askedSecond == 1);
    firstUp = true;
    CHECK(fetch("files/a", 100, &got, &error) && got == "2:files/a" && askedFirst == 1 && askedSecond == 2);
    const update::Fetch none = update::FirstThatAnswers(
        {[](const std::string&, uint64_t, std::string*, std::string* why) {
             *why = "first down";
             return false;
         },
         [](const std::string&, uint64_t, std::string*, std::string* why) {
             *why = "second down";
             return false;
         }});
    CHECK(!none("latest.txt", 100, &got, &error) && error == "first down; second down");
}

void TestReport(const fs::path& root) {
    namespace report = mdmp::report;
    const std::string profile = "C:\\Users\\Jan Kowalski";
    CHECK(report::Redacted("log c:\\users\\jan kowalski\\AppData and C:/Users/Jan Kowalski/x "
                           "{\"p\":\"C:\\\\Users\\\\Jan Kowalski\\\\y\"}",
                           profile) ==
          "log %USERPROFILE%\\AppData and %USERPROFILE%/x {\"p\":\"%USERPROFILE%\\\\y\"}");
    CHECK(report::Redacted("nothing here", profile) == "nothing here" && report::Redacted("x C: y", "C:") == "x C: y");
    Write(root / "long.log", std::string(100, 'a') + "END");
    CHECK(report::Tail(root / "long.log", 5) == "aaEND" && report::Tail(root / "no.log", 5).empty());
    std::string error;
    const fs::path zip = root / "report.zip";
    CHECK(report::WriteZip(zip, {{"info.txt", "MDMP"}, {"client.log", "line\n"}}, &error));
    const std::string bytes = Read(zip);
    CHECK(bytes.starts_with("PK\x03\x04") && bytes.find("info.txtMDMP") != std::string::npos &&
          bytes.find("client.logline\n") != std::string::npos && bytes.find("PK\x05\x06") == bytes.size() - 22);
    CHECK(!report::WriteZip(zip, {{"x", "y"}}, &error));  // never over a file
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const fs::path root = fs::temp_directory_path() / ("mdmp_update_" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root);
    TestPaths();
    TestSigning();
    TestInstalling(root);
    TestFeedAddress(root);
    TestReport(root);
    fs::remove_all(root, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
