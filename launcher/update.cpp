#include "update.h"

#include <windows.h>

#include <bcrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>

#include "../shared/sha256.h"

namespace fs = std::filesystem;

namespace mdmp::update {
namespace {

constexpr char kHeader[] = "mdmp-release 1";
constexpr char kSignature[] = "signature ";
constexpr size_t kSignatureBytes = 64;  // r and s of ECDSA P-256

std::string Lower(std::string text) {
    for (char& c : text)
        if (c >= 'A' && c <= 'Z') c += 32;
    return text;
}

bool IsHex(const std::string& text, size_t length) {
    if (text.size() != length) return false;
    return std::all_of(text.begin(), text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

bool Number(const std::string& text, uint64_t* out) {
    if (text.empty() || text.size() > 15 || text.find_first_not_of("0123456789") != std::string::npos) return false;
    *out = std::stoull(text);
    return true;
}

bool IsVersion(const std::string& text) {
    return !text.empty() && text.size() <= 32 &&
           std::all_of(text.begin(), text.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '.' || c == '-';
           });
}

fs::path Native(const fs::path& home, const std::string& path) {
    return home / fs::path(std::u8string(path.begin(), path.end())).make_preferred();
}

bool ReadAll(const fs::path& path, uint64_t limit, std::string* out) {
    std::error_code ec;
    const uint64_t size = fs::file_size(path, ec);
    if (ec || size > limit) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out->resize(static_cast<size_t>(size));
    in.read(out->data(), static_cast<std::streamsize>(size));
    return static_cast<uint64_t>(in.gcount()) == size;
}

bool WriteAll(const fs::path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.flush();
    return static_cast<bool>(out);
}

std::string Hash(const std::string& bytes) { return crypto::ToHex(crypto::Sha256(bytes)); }

// ---- ECDSA P-256 with Windows' own cryptography ----
struct Algorithm {
    BCRYPT_ALG_HANDLE handle = nullptr;
    Algorithm() {
        if (BCryptOpenAlgorithmProvider(&handle, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) < 0) handle = nullptr;
    }
    ~Algorithm() {
        if (handle) BCryptCloseAlgorithmProvider(handle, 0);
    }
};
struct Key {
    BCRYPT_KEY_HANDLE handle = nullptr;
    ~Key() {
        if (handle) BCryptDestroyKey(handle);
    }
};

bool Import(const Algorithm& algorithm, const wchar_t* kind, const std::string& blob, Key* key) {
    return algorithm.handle &&
           BCryptImportKeyPair(algorithm.handle, nullptr, kind, &key->handle,
                               reinterpret_cast<PUCHAR>(const_cast<char*>(blob.data())), static_cast<ULONG>(blob.size()),
                               0) >= 0;
}

bool Export(BCRYPT_KEY_HANDLE key, const wchar_t* kind, std::string* out) {
    ULONG size = 0;
    if (BCryptExportKey(key, nullptr, kind, nullptr, 0, &size, 0) < 0) return false;
    out->resize(size);
    return BCryptExportKey(key, nullptr, kind, reinterpret_cast<PUCHAR>(out->data()), size, &size, 0) >= 0;
}

bool Verify(const std::string& text, const std::string& signature, const std::string& publicKey) {
    Algorithm algorithm;
    Key key;
    if (signature.size() != kSignatureBytes || !Import(algorithm, BCRYPT_ECCPUBLIC_BLOB, publicKey, &key)) return false;
    std::string digest = crypto::Sha256(text);
    std::string given = signature;
    return BCryptVerifySignature(key.handle, nullptr, reinterpret_cast<PUCHAR>(digest.data()),
                                 static_cast<ULONG>(digest.size()), reinterpret_cast<PUCHAR>(given.data()),
                                 static_cast<ULONG>(given.size()), 0) >= 0;
}

}  // namespace

bool IsReleasePath(const std::string& path) {
    if (path.empty() || path.size() > 200 || path.front() == '/' || path.back() == '/') return false;
    std::stringstream parts(path);
    std::string part;
    std::vector<std::string> list;
    while (std::getline(parts, part, '/')) list.push_back(part);
    for (const std::string& one : list) {
        if (one.empty() || one == "." || one == ".." || one.back() == '.' || one.back() == ' ' || one.front() == ' ')
            return false;
        for (const unsigned char c : one)
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
                  c == '-' || c == ' '))
                return false;
        const std::string stem = Lower(one.substr(0, one.find('.')));
        static const std::set<std::string> kKept = {"con",  "prn",  "aux",  "nul",  "com0", "com1", "com2", "com3",
                                                    "com4", "com5", "com6", "com7", "com8", "com9", "lpt0", "lpt1",
                                                    "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
        if (kKept.count(stem)) return false;
    }
    const std::string first = Lower(list.front()), whole = Lower(path);
    if (first == kStaging || whole == "launcher.ini" || whole == kStateFile) return false;
    return !whole.ends_with(kOldEnding);
}

std::string Format(const Release& release) {
    if (!IsVersion(release.version) || release.files.empty() || release.files.size() > kMaxFiles) return {};
    std::string out = std::string(kHeader) + "\nversion " + release.version + "\nbuild " + std::to_string(release.build) + "\n";
    std::set<std::string> seen;
    uint64_t total = 0;
    for (const File& file : release.files) {
        total += file.size;
        if (!IsHex(file.sha256, 64) || file.size > kMaxFileSize || total > kMaxTotalSize || !IsReleasePath(file.path) ||
            !seen.insert(Lower(file.path)).second)
            return {};
        out += "file " + file.sha256 + " " + std::to_string(file.size) + " " + file.path + "\n";
    }
    return out.size() <= kMaxReleaseText ? out : std::string();
}

bool Read(const std::string& text, const std::string& publicKey, Release* out, std::string* error) {
    const size_t at = text.rfind(std::string("\n") + kSignature);
    if (text.size() > kMaxReleaseText + 200 || at == std::string::npos) {
        *error = "not a release";
        return false;
    }
    const std::string body = text.substr(0, at + 1);
    std::string hex = text.substr(at + 1 + std::strlen(kSignature));
    while (!hex.empty() && (hex.back() == '\n' || hex.back() == '\r')) hex.pop_back();
    std::string signature;
    if (!IsHex(hex, kSignatureBytes * 2) || !crypto::FromHex(hex, &signature) || !Verify(body, signature, publicKey)) {
        *error = "the signature is not the owner's";
        return false;
    }
    std::istringstream lines(body);
    std::string line;
    Release release;
    int number = 0;
    while (std::getline(lines, line)) {
        std::istringstream in(line);
        std::string what;
        in >> what;
        if (number == 0 && line != kHeader) break;
        if (number == 1 && (what != "version" || !(in >> release.version))) break;
        if (number == 2) {
            std::string build;
            if (what != "build" || !(in >> build) || !Number(build, &release.build)) break;
        }
        if (number >= 3) {
            File file;
            std::string size;
            if (what != "file" || !(in >> file.sha256 >> size) || !Number(size, &file.size)) break;
            std::getline(in >> std::ws, file.path);
            release.files.push_back(std::move(file));
        }
        number++;
    }
    // what is read writes back as the same text: nothing was skipped, and every rule of Format holds
    if (number < 4 || Format(release) != body) {
        *error = "the release cannot be read";
        return false;
    }
    *out = std::move(release);
    return true;
}

bool NewKey(std::string* privateKey, std::string* publicKey, std::string* error) {
    Algorithm algorithm;
    Key key;
    if (!algorithm.handle || BCryptGenerateKeyPair(algorithm.handle, &key.handle, 256, 0) < 0 ||
        BCryptFinalizeKeyPair(key.handle, 0) < 0 || !Export(key.handle, BCRYPT_ECCPRIVATE_BLOB, privateKey) ||
        !Export(key.handle, BCRYPT_ECCPUBLIC_BLOB, publicKey)) {
        *error = "Windows could not make a key";
        return false;
    }
    return true;
}

bool Sign(const Release& release, const std::string& privateKey, std::string* out, std::string* error) {
    const std::string body = Format(release);
    if (body.empty()) {
        *error = "the release breaks a rule (a path, a size, a double file, no files or a bad version)";
        return false;
    }
    Algorithm algorithm;
    Key key;
    if (!Import(algorithm, BCRYPT_ECCPRIVATE_BLOB, privateKey, &key)) {
        *error = "not a private key";
        return false;
    }
    std::string digest = crypto::Sha256(body), signature(kSignatureBytes, '\0');
    ULONG size = 0;
    if (BCryptSignHash(key.handle, nullptr, reinterpret_cast<PUCHAR>(digest.data()), static_cast<ULONG>(digest.size()),
                       reinterpret_cast<PUCHAR>(signature.data()), static_cast<ULONG>(signature.size()), &size, 0) < 0 ||
        size != kSignatureBytes) {
        *error = "Windows could not sign";
        return false;
    }
    *out = body + kSignature + crypto::ToHex(signature) + "\n";
    return true;
}

bool FromFolder(const fs::path& folder, const std::string& version, uint64_t build, Release* out, std::string* error) {
    Release release;
    release.version = version;
    release.build = build;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(folder, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        if (!it->is_regular_file()) continue;
        const std::u8string relative = fs::relative(it->path(), folder).generic_u8string();
        const std::string path(relative.begin(), relative.end());
        if (!IsReleasePath(path)) continue;  // the player's own files are no part of a release
        std::string bytes;
        if (!ReadAll(it->path(), kMaxFileSize, &bytes)) {
            *error = "cannot read " + path;
            return false;
        }
        release.files.push_back({Hash(bytes), bytes.size(), path});
    }
    std::sort(release.files.begin(), release.files.end(), [](const File& a, const File& b) { return a.path < b.path; });
    if (ec || Format(release).empty()) {
        *error = ec ? "cannot read the folder" : "the folder breaks a rule of releases";
        return false;
    }
    *out = std::move(release);
    return true;
}

Fetch HttpFetch(const std::string& url) {
    return [url](const std::string& name, uint64_t limit, std::string* out, std::string* error) {
        const std::string full = url + name;
        const std::wstring wide(full.begin(), full.end());  // addresses are ASCII (FeedAddress)
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        wchar_t host[256]{}, path[1024]{};
        parts.lpszHostName = host;
        parts.dwHostNameLength = 256;
        parts.lpszUrlPath = path;
        parts.dwUrlPathLength = 1024;
        if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts)) {
            *error = "not an address: " + full;
            return false;
        }
        struct Handle {
            HINTERNET h;
            ~Handle() {
                if (h) WinHttpCloseHandle(h);
            }
        };
        const Handle session{WinHttpOpen(L"MDMP-Launcher", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)};
        if (session.h) WinHttpSetTimeouts(session.h, 5000, 5000, 15000, 30000);
        const Handle connection{session.h ? WinHttpConnect(session.h, host, parts.nPort, 0) : nullptr};
        const Handle request{connection.h ? WinHttpOpenRequest(connection.h, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                                               WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                               parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE
                                                                                                     : 0)
                                          : nullptr};
        DWORD status = 0, size = sizeof(status);
        if (!request.h ||
            !WinHttpSendRequest(request.h, L"Cache-Control: no-cache", static_cast<DWORD>(-1), nullptr, 0, 0, 0) ||
            !WinHttpReceiveResponse(request.h, nullptr) ||
            !WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status,
                                 &size, nullptr)) {
            *error = "no answer (Windows error " + std::to_string(GetLastError()) + ")";
            return false;
        }
        if (status != 200) {
            *error = "the server answered " + std::to_string(status);
            return false;
        }
        out->clear();
        char buffer[65536];
        for (;;) {
            DWORD got = 0;
            if (!WinHttpReadData(request.h, buffer, sizeof(buffer), &got)) {
                *error = "the download broke off";
                return false;
            }
            if (!got) return true;
            if (out->size() + got > limit) {
                *error = "more than expected";
                return false;
            }
            out->append(buffer, got);
        }
    };
}

Fetch FirstThatAnswers(std::vector<Fetch> fetches) {
    struct Shared {
        std::mutex mutex;
        size_t first = 0;  // the one that answered last
    };
    auto shared = std::make_shared<Shared>();
    return [fetches = std::move(fetches), shared](const std::string& name, uint64_t limit, std::string* out,
                                                 std::string* error) {
        size_t start = 0;
        {
            std::lock_guard<std::mutex> lock(shared->mutex);
            start = shared->first;
        }
        std::string said;
        for (size_t i = 0; i < fetches.size(); i++) {
            const size_t which = (start + i) % fetches.size();
            std::string why;
            if (fetches[which](name, limit, out, &why)) {
                std::lock_guard<std::mutex> lock(shared->mutex);
                shared->first = which;
                return true;
            }
            said += (said.empty() ? "" : "; ") + why;
        }
        *error = fetches.empty() ? "no address of the updates" : said;
        return false;
    };
}

Fetch HttpFetch(const std::vector<std::string>& urls) {
    std::vector<Fetch> fetches;
    for (const std::string& url : urls) fetches.push_back(HttpFetch(url));
    return FirstThatAnswers(std::move(fetches));
}

std::vector<std::string> FeedAddresses(const fs::path& home) {
    std::vector<std::string> out;
    std::ifstream in(home / kFeedFile, std::ios::binary);
    std::string line;
    bool first = true;
    while (out.size() < 4 && std::getline(in, line)) {
        if (first && line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
        first = false;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        if (!(line.starts_with("http://") || line.starts_with("https://")) || line.size() > 300) continue;
        bool clean = true;
        for (const unsigned char c : line)
            if (c <= ' ' || c >= 127 || c == '"' || c == '\\') clean = false;
        if (clean) out.push_back(line.back() == '/' ? line : line + "/");
    }
    return out;
}

std::string FeedAddress(const fs::path& home) {
    const std::vector<std::string> all = FeedAddresses(home);
    return all.empty() ? std::string() : all.front();
}

uint64_t InstalledBuild(const fs::path& home) {
    std::ifstream in(home / kStateFile);
    std::string what, number;
    uint64_t build = 0;
    while (in >> what >> number)
        if (what == "build" && Number(number, &build)) return build;
    return 0;
}

std::vector<File> Changed(const fs::path& home, const Release& release) {
    std::vector<File> changed;
    for (const File& file : release.files) {
        std::string bytes;
        if (!ReadAll(Native(home, file.path), kMaxFileSize, &bytes) || bytes.size() != file.size ||
            Hash(bytes) != file.sha256)
            changed.push_back(file);
    }
    return changed;
}

bool Install(const fs::path& home, const Release& release, const std::vector<File>& changed, const Fetch& fetch,
             const std::function<void(uint64_t, uint64_t)>& progress, std::string* error) {
    std::error_code ec;
    const fs::path staging = home / kStaging;
    fs::remove_all(staging, ec);
    fs::create_directories(staging, ec);
    if (ec) {
        *error = "cannot write beside the launcher (is it in a folder that needs the administrator?)";
        return false;
    }
    uint64_t total = 0, done = 0;
    for (const File& file : changed) total += file.size;
    // everything first, checked: nothing changes until all of it is here
    for (const File& file : changed) {
        std::string bytes, why;
        if (!fetch("files/" + file.sha256, file.size, &bytes, &why)) {
            *error = file.path + ": " + why;
            return false;
        }
        if (bytes.size() != file.size || Hash(bytes) != file.sha256) {
            *error = file.path + ": what came is not what the release says";
            return false;
        }
        if (!WriteAll(staging / file.sha256, bytes)) {
            *error = "cannot write " + file.path;
            return false;
        }
        done += file.size;
        if (progress) progress(done, total);
    }
    // then all in place; on any failure what was moved goes back
    struct Moved {
        fs::path target, old;
        bool existed;
    };
    std::vector<Moved> moved;
    const auto undo = [&] {
        for (auto it = moved.rbegin(); it != moved.rend(); ++it) {
            std::error_code one;
            fs::remove(it->target, one);
            if (it->existed) MoveFileExW(it->old.c_str(), it->target.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    };
    for (size_t i = 0; i < changed.size(); i++) {
        const File& file = changed[i];
        const fs::path target = Native(home, file.path);
        const fs::path old = fs::path(target.wstring() + std::wstring(kOldEnding, kOldEnding + std::strlen(kOldEnding)));
        fs::create_directories(target.parent_path(), ec);
        const bool existed = fs::exists(target, ec);
        if (existed && !MoveFileExW(target.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            *error = "cannot replace " + file.path + " (Windows error " + std::to_string(GetLastError()) + ")";
            undo();
            return false;
        }
        // two files of one content: the staged copy is copied, not moved
        if (!CopyFileW((staging / file.sha256).c_str(), target.c_str(), TRUE)) {
            *error = "cannot put " + file.path + " in place (Windows error " + std::to_string(GetLastError()) + ")";
            if (existed) MoveFileExW(old.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING);
            undo();
            return false;
        }
        moved.push_back({target, old, existed});
    }
    if (!WriteAll(home / kStateFile, "build " + std::to_string(release.build) + "\nversion " + release.version + "\n")) {
        *error = "cannot write the installed release's number";
        undo();
        return false;
    }
    fs::remove_all(staging, ec);
    CleanUp(home);
    return true;
}

void CleanUp(const fs::path& home) {
    std::error_code ec;
    fs::remove_all(home / kStaging, ec);
    std::vector<fs::path> old;
    const std::wstring ending(kOldEnding, kOldEnding + std::strlen(kOldEnding));
    for (auto it = fs::recursive_directory_iterator(home, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec))
        if (it->path().wstring().ends_with(ending)) old.push_back(it->path());
    for (const fs::path& one : old) fs::remove(one, ec);  // one still in use goes at a later start
}

}  // namespace mdmp::update
