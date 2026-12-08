// The owner's tool for the launcher's updates (launcher/update.h). It is not part of any package.
//   mdmp_update_tool keygen PRIVATE_KEY_FILE PUBLIC_HEADER
//       A new signing key, once. The private file stays on the owner's PC and is backed up: who has it can put any
//       program on the players' computers, and without it no installed launcher takes another update.
//   mdmp_update_tool release CLIENT_FOLDER VERSION BUILD PRIVATE_KEY_FILE FEED_FOLDER
//       The signed release of a client package's files: FEED_FOLDER/latest.txt and FEED_FOLDER/files/<sha256>.
//   mdmp_update_tool verify LATEST_FILE
//       Whether the launcher built from this source takes it.
//   mdmp_update_tool check URL...
//       Asks each feed address as the launcher does (WinHTTP, HTTPS certificates checked by Windows) for latest.txt
//       and one of its files, and checks the signature: whether players get the release from there.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "../launcher/update.h"
#include "../launcher/update_key.h"

namespace fs = std::filesystem;
namespace update = mdmp::update;

namespace {

bool Read(const fs::path& path, std::string* out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool Write(const fs::path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.flush();
    return static_cast<bool>(out);
}

int Fail(const std::string& why) {
    std::fprintf(stderr, "%s\n", why.c_str());
    return 1;
}

int KeyGen(const fs::path& file, const fs::path& header) {
    if (fs::exists(file)) return Fail("there is a key at " + file.string() + " already: it is never replaced");
    std::string secret, open, error;
    if (!update::NewKey(&secret, &open, &error)) return Fail(error);
    std::error_code ec;
    if (!file.parent_path().empty()) fs::create_directories(file.parent_path(), ec);
    if (!Write(file, secret)) return Fail("cannot write " + file.string());
    std::string text =
        "// The public half of the key releases are signed with (tools/update_tool.cpp keygen); the private half is the\n"
        "// owner's alone and is in no repository.\n#pragma once\n#include <string>\n\nnamespace mdmp::update {\n\n"
        "inline std::string PublicKey() {\n    static const unsigned char kBytes[] = {";
    for (size_t i = 0; i < open.size(); i++) {
        char byte[8];
        std::snprintf(byte, sizeof(byte), "0x%02x", static_cast<unsigned char>(open[i]));
        text += std::string(i % 12 ? " " : "\n        ") + byte + ",";
    }
    text += "\n    };\n    return std::string(reinterpret_cast<const char*>(kBytes), sizeof(kBytes));\n}\n\n}  // namespace mdmp::update\n";
    if (!Write(header, text)) return Fail("cannot write " + header.string());
    std::printf("the private key: %s\nits public half: %s\n", file.string().c_str(), header.string().c_str());
    return 0;
}

int Release(const fs::path& folder, const std::string& version, const std::string& number, const fs::path& keyFile,
            const fs::path& feed) {
    std::string secret, error, latest;
    if (!Read(keyFile, &secret)) return Fail("cannot read the key " + keyFile.string());
    update::Release release;
    if (!update::FromFolder(folder, version, std::strtoull(number.c_str(), nullptr, 10), &release, &error)) return Fail(error);
    if (!update::Sign(release, secret, &latest, &error)) return Fail(error);
    update::Release again;
    if (!update::Read(latest, update::PublicKey(), &again, &error))
        return Fail("signed with a key the launcher does not know: " + error);
    std::error_code ec;
    fs::create_directories(feed / "files", ec);
    uint64_t bytes = 0;
    for (const update::File& file : release.files) {
        std::string content;
        const std::u8string path(file.path.begin(), file.path.end());
        if (!Read(folder / fs::path(path), &content) || !Write(feed / "files" / file.sha256, content))
            return Fail("cannot copy " + file.path);
        bytes += file.size;
    }
    if (!Write(feed / "latest.txt", latest)) return Fail("cannot write latest.txt");
    std::printf("release %s, build %llu: %zu files, %.1f MB -> %s\n", version.c_str(),
                static_cast<unsigned long long>(release.build), release.files.size(), bytes / 1048576.0,
                feed.string().c_str());
    return 0;
}

int Check(int count, char** urls) {
    int failed = 0;
    for (int i = 0; i < count; i++) {
        std::string url = urls[i];
        if (!url.empty() && url.back() != '/') url += '/';
        const update::Fetch fetch = update::HttpFetch(url);
        std::string text, error, file;
        update::Release release;
        if (!fetch("latest.txt", update::kMaxReleaseText, &text, &error) ||
            !update::Read(text, update::PublicKey(), &release, &error)) {
            std::printf("%s: %s\n", url.c_str(), error.c_str());
            failed++;
            continue;
        }
        if (!release.files.empty() &&
            !fetch("files/" + release.files[0].sha256, release.files[0].size, &file, &error)) {
            std::printf("%s: release %s, but its file %s: %s\n", url.c_str(), release.version.c_str(),
                        release.files[0].path.c_str(), error.c_str());
            failed++;
            continue;
        }
        std::printf("%s: the owner's release %s, build %llu, %zu files\n", url.c_str(), release.version.c_str(),
                    static_cast<unsigned long long>(release.build), release.files.size());
    }
    return failed ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string what = argc > 1 ? argv[1] : "";
    if (what == "keygen" && argc == 4) return KeyGen(argv[2], argv[3]);
    if (what == "release" && argc == 7) return Release(argv[2], argv[3], argv[4], argv[5], argv[6]);
    if (what == "verify" && argc == 3) {
        std::string text, error;
        update::Release release;
        if (!Read(argv[2], &text)) return Fail("cannot read it");
        if (!update::Read(text, update::PublicKey(), &release, &error)) return Fail(error);
        std::printf("the owner's release %s, build %llu, %zu files\n", release.version.c_str(),
                    static_cast<unsigned long long>(release.build), release.files.size());
        return 0;
    }
    if (what == "check" && argc >= 3) return Check(argc - 2, argv + 2);
    return Fail("mdmp_update_tool keygen|release|verify|check ... (see tools/update_tool.cpp)");
}
