// The launcher's own updates. A release is a list of the client package's files with their SHA-256, signed with the
// owner's key (ECDSA P-256; the public half is built in, update_key.h, the private one never leaves the owner's PC).
// The feed is plain files over HTTPS or HTTP: <url>latest.txt (the release and its signature, replaced in one go) and
// <url>files/<sha256>. A server, or anybody between, can only offer what the owner has signed, and nothing older than
// what is installed.
//
// latest.txt:
//   mdmp-release 1
//   version 0.13.1
//   build 1795980000                   (a release's number; it only grows)
//   file <sha256> <size> <path>        (the path inside the launcher's folder, with '/')
//   signature <128 hex>                (over every byte before this line)
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace mdmp::update {

constexpr size_t kMaxFiles = 500;
constexpr uint64_t kMaxFileSize = 64ull << 20, kMaxTotalSize = 256ull << 20;
constexpr size_t kMaxReleaseText = 128 * 1024;
constexpr char kFeedFile[] = "aktualizacje.txt";   // beside the launcher: the feed's addresses, one a line, the first first
constexpr char kStateFile[] = "update_state.txt";  // beside the launcher: the installed build
constexpr char kStaging[] = ".update";             // beside the launcher: where what is downloaded waits
constexpr char kOldEnding[] = ".mdmp-old";         // a replaced file, deleted at the next start

struct File {
    std::string sha256;
    uint64_t size = 0;
    std::string path;  // with '/', relative to the launcher's folder
};
struct Release {
    std::string version;
    uint64_t build = 0;
    std::vector<File> files;
};

// A path a release may write: letters, digits, '.', '_', '-', ' ' in parts of '/', no part "." or "..", none ending in
// '.' or ' ', none a name Windows keeps (CON, NUL, COM1 ...), and never the player's own files (launcher.ini,
// update_state.txt, the staging folder).
bool IsReleasePath(const std::string& path);

// The release's text without its signature line; empty when it cannot be one.
std::string Format(const Release& release);
// The whole latest.txt: parses it, when its signature is the owner's. `publicKey` is a BCRYPT_ECCPUBLIC_BLOB.
bool Read(const std::string& text, const std::string& publicKey, Release* out, std::string* error);

// ---- signing (the owner's tool) ----
// A new key: the private one as a BCRYPT_ECCPRIVATE_BLOB, the public one as a BCRYPT_ECCPUBLIC_BLOB.
bool NewKey(std::string* privateKey, std::string* publicKey, std::string* error);
// latest.txt: the release's text and its signature line.
bool Sign(const Release& release, const std::string& privateKey, std::string* out, std::string* error);
// The release of a folder's files (the staged client package), without the player's own files.
bool FromFolder(const std::filesystem::path& folder, const std::string& version, uint64_t build, Release* out,
                std::string* error);

// ---- installing ----
// Gets <url><name> into `out`, at most `limit` bytes.
using Fetch = std::function<bool(const std::string& name, uint64_t limit, std::string* out, std::string* error)>;
Fetch HttpFetch(const std::string& url);
// The same from the first of the addresses that answers (HTTPS first, plain HTTP after it when HTTPS cannot be
// reached); the one that answered is asked first from then on. Every release is signed either way.
Fetch HttpFetch(const std::vector<std::string>& urls);
// Several fetches as one: each name is asked of the first, and of the next when that one fails.
Fetch FirstThatAnswers(std::vector<Fetch> fetches);
// "http(s)://host[:port]/path/" from the feed file beside the launcher, each line that is one (at most 4), in their
// order; none when there is no file or no address in it.
std::vector<std::string> FeedAddresses(const std::filesystem::path& home);
// the first of them; empty when there is none
std::string FeedAddress(const std::filesystem::path& home);
uint64_t InstalledBuild(const std::filesystem::path& home);
// The files of the release that differ from what stands in `home`.
std::vector<File> Changed(const std::filesystem::path& home, const Release& release);
// Downloads the changed files, checks every one, then puts them all in place: all or none. A file in use (this
// program) is renamed aside (kOldEnding) and the new one takes its place. `progress` (bytes done, bytes in all).
bool Install(const std::filesystem::path& home, const Release& release, const std::vector<File>& changed,
             const Fetch& fetch, const std::function<void(uint64_t, uint64_t)>& progress, std::string* error);
// Deletes what earlier installs left aside; call at a start.
void CleanUp(const std::filesystem::path& home);

}  // namespace mdmp::update
