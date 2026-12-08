// The public server list: a small program (mdmp_list, server/list_main.cpp) that keeps the servers whose owners want
// them seen, so that a launcher can show them without anybody typing addresses.
//
//   a server with "public 1"  --Announce (its port)-->  the list  --Query-->  that server's address and port
//                             <--Announced (listed?)--            <--Info--
//   a launcher                --ListQuery-->            the list
//                             <--ServerList--
//
// The list shows only what it has reached itself: the address a server speaks from (never one it names) with the port
// it names, and the name and players the server gave the list's own question. A server is forgotten when it stops
// saying it is there. Everything goes over the same encrypted connections as a game (secure_transport.h).
//
// Nothing here blocks and nothing uses a thread: Mbed TLS is built without threads, and a server or the list does all
// of it in its own loop (Exchange::Step). Fetch is the one call that waits, for a launcher's thread of its own.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "net.h"

namespace mdmp::list {

constexpr uint16_t kDefaultPort = 7782;
constexpr uint32_t kAnnounceEveryMs = 60 * 1000;   // a listed server says it is there this often ...
constexpr uint32_t kForgetAfterMs = 200 * 1000;    // ... and is taken off when it has not been reached for this long
constexpr size_t kMaxServers = 500;
constexpr size_t kMaxName = 64;                   // of a server's name as the list shows it
constexpr size_t kMaxHost = 64;

struct Entry {
    std::string host;  // the address the list reached it at
    uint16_t port = 0;
    std::string name;
    uint16_t players = 0, maxPlayers = 0, protocol = 0;
};

// One question to an MDMP host over an encrypted connection of its own, and its first answer. Any key is accepted:
// nothing that matters is sent, and the key is shown (`Fingerprint`), never remembered.
class Exchange {
public:
    Exchange();
    ~Exchange();
    Exchange(const Exchange&) = delete;
    Exchange& operator=(const Exchange&) = delete;

    // Starts it; false (and `error`) when it cannot even begin. `address` is an IP address or a host name (a name is
    // looked up now, which may take a moment).
    bool Start(const std::string& address, uint16_t port, std::vector<uint8_t> question, uint32_t timeoutMs,
               std::string* error);
    // Moves it on without waiting; true once it is over (answered, refused, or out of time).
    bool Step();
    bool Over() const;
    bool Answered() const;
    const std::vector<uint8_t>& Answer() const;  // the whole first message that came back
    const std::string& Fingerprint() const;
    uint32_t PingMs() const;  // from the question leaving to the answer
    std::string Failure() const;

private:
    struct State;
    std::unique_ptr<State> s_;
};

// The message that tells the list a server is there, and the answer read back.
std::vector<uint8_t> AnnounceMessage(uint16_t gamePort);
bool ReadAnnounced(const std::vector<uint8_t>& answer, bool* listed, std::string* note);
// The question for the servers, and the list read back (wrong entries are left out, at most kMaxServers).
std::vector<uint8_t> ListQueryMessage();
bool ReadServerList(const std::vector<uint8_t>& answer, std::vector<Entry>* out);
std::vector<uint8_t> ServerListMessage(const std::vector<Entry>& entries);

// "host:port" (port kDefaultPort when not given) into its parts; false when it is not one.
bool ParseAddress(const std::string& text, std::string* host, uint16_t* port);

// A game server telling the list it is there, every kAnnounceEveryMs, from its own loop. What the list says is handed to
// `say` when it changes (and the first time), so that the owner sees whether the server can be reached from outside.
class Announcer {
public:
    // `list`: "host:port"; a host name is looked up here, once, not in the loop
    bool Start(const std::string& list, uint16_t gamePort, std::string* error);
    void Tick(uint32_t nowMs, const std::function<void(const std::string&)>& say);

private:
    std::string host_;  // the list's IP address
    uint16_t port_ = 0, gamePort_ = 0;
    bool started_ = false, saidOnce_ = false;
    uint32_t next_ = 0;
    std::string lastNote_;
    std::unique_ptr<Exchange> exchange_;
};

// Waits for the list (for a thread of its own, as the launcher's): true when it answered.
bool Fetch(const std::string& list, uint32_t timeoutMs, std::vector<Entry>* out, std::string* error);

}  // namespace mdmp::list
