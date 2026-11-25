#include "secure_transport.h"

#include <algorithm>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <memory>
#include <vector>

#include <mbedtls/error.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/ssl_ciphersuites.h>
#include <mbedtls/ssl_cookie.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

namespace mdmp::secure {

namespace {
constexpr uint32_t kHandshakeMs = 12000;   // a handshake that is not done by then is dropped
// retransmission: after 0.3 s, then twice as long each time (0.3, 0.9, 2.1, 4.5, 9.3 s after the first try)
constexpr uint32_t kRetryFirstMs = 300, kRetryLongestMs = 9600;
constexpr uint32_t kIdleMs = 40000;        // a server drops a silent connection (ENet gives up much sooner)
constexpr uint32_t kLingerMs = 2000;       // after Forget: ENet's last datagrams still go out
constexpr uint32_t kEvictAfterMs = 5000;   // an address at its limit loses a connection that has been silent this long
constexpr size_t kMaxQueued = 8;           // a client's datagrams waiting for the handshake
constexpr size_t kBuffer = 8192;
constexpr uint16_t kHandshakeMtu = 1400;

// forward secrecy and authenticated encryption only
const int kCiphersuites[] = {MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
                             MBEDTLS_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
                             MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384, 0};

std::string ErrorText(int code) {
    char text[200] = {};
    mbedtls_strerror(code, text, sizeof(text));
    char number[16];
    std::snprintf(number, sizeof(number), " (-0x%04X)", static_cast<unsigned>(-code));
    return std::string(text) + number;
}

bool CryptoReady(std::string* error) {
    static const psa_status_t status = psa_crypto_init();
    if (status == PSA_SUCCESS) return true;
    if (error) *error = "the cryptography library could not start (" + std::to_string(status) + ")";
    return false;
}

bool Fingerprint(const uint8_t* der, size_t size, std::string* out) {
    uint8_t hash[32];
    size_t length = 0;
    if (psa_hash_compute(PSA_ALG_SHA_256, der, size, hash, sizeof(hash), &length) != PSA_SUCCESS || length != sizeof(hash)) return false;
    static const char* const digits = "0123456789abcdef";
    out->clear();
    for (uint8_t byte : hash) {
        out->push_back(digits[byte >> 4]);
        out->push_back(digits[byte & 15]);
    }
    return true;
}

// Reads a certificate and a key and sees that they belong together.
struct Credentials {
    mbedtls_x509_crt certificate;
    mbedtls_pk_context key;
    Credentials() {
        mbedtls_x509_crt_init(&certificate);
        mbedtls_pk_init(&key);
    }
    ~Credentials() {
        mbedtls_x509_crt_free(&certificate);
        mbedtls_pk_free(&key);
    }
    Credentials(const Credentials&) = delete;
    Credentials& operator=(const Credentials&) = delete;
    bool Load(const Identity& identity, std::string* error) {
        // PEM parsers want the terminating zero counted
        int result = mbedtls_x509_crt_parse(&certificate, reinterpret_cast<const unsigned char*>(identity.certificate.c_str()),
                                            identity.certificate.size() + 1);
        if (result != 0) {
            *error = "the certificate cannot be read: " + ErrorText(result);
            return false;
        }
        result = mbedtls_pk_parse_key(&key, reinterpret_cast<const unsigned char*>(identity.key.c_str()), identity.key.size() + 1,
                                      nullptr, 0);
        if (result != 0) {
            *error = "the key cannot be read: " + ErrorText(result);
            return false;
        }
        result = mbedtls_pk_check_pair(&certificate.pk, &key);
        if (result != 0) {
            *error = "the key does not belong to the certificate";
            return false;
        }
        return true;
    }
};

bool ReadText(const std::filesystem::path& path, std::string* out) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return false;
    const auto size = static_cast<long long>(file.tellg());
    if (size <= 0 || size > 64 * 1024) return false;
    out->resize(static_cast<size_t>(size));
    file.seekg(0);
    return static_cast<bool>(file.read(out->data(), size));
}

bool WriteText(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::path partial = path;
    partial += ".new";
    {
        std::ofstream file(partial, std::ios::binary | std::ios::trunc);
        if (!file || !file.write(text.data(), static_cast<std::streamsize>(text.size())) || !file.flush()) return false;
    }
    std::error_code ec;
    std::filesystem::rename(partial, path, ec);
    return !ec;
}

struct Bucket {
    double tokens, burst, perSecond;
    uint32_t last = 0;
    Bucket(double rate, double max) : tokens(max), burst(max), perSecond(rate) {}
    bool Take(uint32_t now) {
        if (last) tokens = std::min(burst, tokens + (now - last) / 1000.0 * perSecond);
        last = now;
        if (tokens < 1) return false;
        tokens -= 1;
        return true;
    }
};

uint32_t AddressIp(const ENetAddress& address) {
    uint32_t ip = 0;
    static_assert(sizeof(address.host) == sizeof(ip), "IPv4 only (shared/net.h)");
    std::memcpy(&ip, &address.host, sizeof(ip));
    return ip;
}
uint64_t Key(const ENetAddress& address) { return (static_cast<uint64_t>(AddressIp(address)) << 16) | address.port; }

// The first message of a connection: a handshake record of epoch 0 that holds a ClientHello.
bool IsClientHello(const uint8_t* data, size_t size) {
    return size > 25 && data[0] == 22 && data[1] == 0xFE && data[3] == 0 && data[4] == 0 && data[13] == 1;
}

// Is the datagram what a real peer sends: whole DTLS records and nothing else, and nothing in the clear but what a
// handshake needs? Everything else is dropped here, before the library sees it. The library treats some of it as a fault
// of its own after which a connection cannot go on (found by test_secure: a good record with two stray bytes behind it),
// so one forged datagram could end somebody's connection.
bool IsWholeRecords(const uint8_t* data, size_t size) {
    constexpr size_t kHeader = 13;
    constexpr uint8_t kChangeCipher = 20, kHandshake = 22, kApplication = 23;
    for (size_t at = 0; at < size;) {
        if (size - at <= kHeader) return false;
        const uint8_t* record = data + at;
        const uint8_t type = record[0];
        const size_t length = (static_cast<size_t>(record[11]) << 8) | record[12];
        if (type < kChangeCipher || type > kApplication || record[1] != 0xFE || !length || length > size - at - kHeader) return false;
        const bool encrypted = record[3] || record[4];  // epoch 0 is in the clear
        if (encrypted ? length < 16 : type != kHandshake && type != kChangeCipher && type != 21) return false;
        at += kHeader + length;
    }
    return size > 0;
}

// An alert in the clear. It is part of a handshake that fails; on a working connection it can only be forged.
bool HoldsPlainAlert(const uint8_t* data, size_t size) {
    for (size_t at = 0; at + 13 < size; at += 13 + ((static_cast<size_t>(data[at + 11]) << 8) | data[at + 12]))
        if (data[at] == 21 && data[at + 3] == 0 && data[at + 4] == 0) return true;
    return false;
}

// Does any record in the datagram carry (part of) a ClientHello in the clear?
bool HoldsClientHello(const uint8_t* data, size_t size) {
    constexpr size_t kHeader = 13;  // type, version, epoch, sequence number, length
    for (size_t at = 0; at + kHeader < size;) {
        const uint8_t* record = data + at;
        if (record[0] == 22 && record[3] == 0 && record[4] == 0 && record[kHeader] == 1) return true;
        at += kHeader + ((static_cast<size_t>(record[11]) << 8) | record[12]);
    }
    return false;
}

// One DTLS connection, with one address.
struct Session {
    mbedtls_ssl_context ssl;
    ENetSocket socket{};
    ENetAddress address{};
    bool established = false;
    const uint8_t* incoming = nullptr;  // the datagram being worked on
    size_t incomingSize = 0;
    uint32_t timerStarted = 0, timerIntermediate = 0, timerFinal = 0;  // DTLS retransmission
    uint32_t created = 0, heard = 0, forgetAt = 0;
    std::deque<std::vector<uint8_t>> queued;
    Session() { mbedtls_ssl_init(&ssl); }
    ~Session() { mbedtls_ssl_free(&ssl); }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
};

int SendDatagram(void* context, const unsigned char* data, size_t size) {
    Session& s = *static_cast<Session*>(context);
    ENetBuffer buffer{};
    buffer.data = const_cast<unsigned char*>(data);
    buffer.dataLength = size;
    const int sent = enet_socket_send(s.socket, &s.address, &buffer, 1);
    if (sent > 0) return static_cast<int>(size);
    return sent == 0 ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

int TakeDatagram(void* context, unsigned char* out, size_t size) {
    Session& s = *static_cast<Session*>(context);
    if (!s.incoming) return MBEDTLS_ERR_SSL_WANT_READ;
    const size_t n = std::min(size, s.incomingSize);
    std::memcpy(out, s.incoming, n);
    s.incoming = nullptr;
    return static_cast<int>(n);
}

void SetTimer(void* context, uint32_t intermediate, uint32_t final) {
    Session& s = *static_cast<Session*>(context);
    s.timerStarted = enet_time_get();
    s.timerIntermediate = intermediate;
    s.timerFinal = final;
}

int GetTimer(void* context) {
    const Session& s = *static_cast<const Session*>(context);
    if (!s.timerFinal) return -1;
    const uint32_t passed = enet_time_get() - s.timerStarted;
    return passed >= s.timerFinal ? 2 : passed >= s.timerIntermediate ? 1 : 0;
}

class Transport {
public:
    explicit Transport(bool server) : server_(server) {
        mbedtls_ssl_config_init(&config_);
        mbedtls_ssl_cookie_init(&cookies_);
    }
    ~Transport() {
        sessions_.clear();  // before what their configuration points to
        mbedtls_ssl_config_free(&config_);
        mbedtls_ssl_cookie_free(&cookies_);
    }
    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;

    bool Configure(const Identity* identity, std::string* error) {
        if (!CryptoReady(error)) return false;
        int result = mbedtls_ssl_config_defaults(&config_, server_ ? MBEDTLS_SSL_IS_SERVER : MBEDTLS_SSL_IS_CLIENT,
                                                 MBEDTLS_SSL_TRANSPORT_DATAGRAM, MBEDTLS_SSL_PRESET_DEFAULT);
        if (result != 0) {
            *error = ErrorText(result);
            return false;
        }
        mbedtls_ssl_conf_min_tls_version(&config_, MBEDTLS_SSL_VERSION_TLS1_2);
        mbedtls_ssl_conf_max_tls_version(&config_, MBEDTLS_SSL_VERSION_TLS1_2);
        mbedtls_ssl_conf_ciphersuites(&config_, kCiphersuites);
        mbedtls_ssl_conf_handshake_timeout(&config_, kRetryFirstMs, kRetryLongestMs);
        if (!server_) {
            // There is no authority that could vouch for a game server: the certificate is judged by its fingerprint,
            // after the handshake (which proves the other side has its key) and before anything of ours is sent.
            mbedtls_ssl_conf_authmode(&config_, MBEDTLS_SSL_VERIFY_OPTIONAL);
            return true;
        }
        mbedtls_ssl_conf_authmode(&config_, MBEDTLS_SSL_VERIFY_NONE);  // players have no certificates
        if (!credentials_.Load(*identity, error)) return false;
        result = mbedtls_ssl_conf_own_cert(&config_, &credentials_.certificate, &credentials_.key);
        if (result == 0) result = mbedtls_ssl_cookie_setup(&cookies_);
        if (result != 0) {
            *error = ErrorText(result);
            return false;
        }
        // nothing is kept for an address until it has shown that it receives what is sent to it
        mbedtls_ssl_conf_dtls_cookies(&config_, mbedtls_ssl_cookie_write, mbedtls_ssl_cookie_check, &cookies_);
        return true;
    }

    void SetLimits(const Limits& limits) {
        limits_ = limits;
        hellos_ = Bucket(limits.hellosPerSecond, limits.hellosPerSecond);
    }
    void SetAccept(std::function<bool(const std::string&)> accept) { accept_ = std::move(accept); }
    const Statistics& Numbers() {
        statistics_.established = statistics_.pending = 0;
        for (const auto& [key, s] : sessions_) (s->established ? statistics_.established : statistics_.pending)++;
        return statistics_;
    }
    const std::string& FailureText() const { return failure_; }
    bool WasRefused() const { return refusedByUs_; }

    void Forget(const ENetAddress& address) {
        const auto found = sessions_.find(Key(address));
        if (found != sessions_.end() && !found->second->forgetAt) found->second->forgetAt = (enet_time_get() + kLingerMs) | 1;
    }

    // ---- ENet's side ----

    int Send(ENetSocket socket, const ENetAddress& address, const ENetBuffer* buffers, size_t count) {
        size_t total = 0;
        for (size_t i = 0; i < count; i++) total += buffers[i].dataLength;
        if (!total || total > kBuffer) return static_cast<int>(total);
        out_.clear();
        for (size_t i = 0; i < count; i++) {
            const auto* data = static_cast<const uint8_t*>(buffers[i].data);
            out_.insert(out_.end(), data, data + buffers[i].dataLength);
        }
        const int all = static_cast<int>(total);
        const uint64_t key = Key(address);
        const auto found = sessions_.find(key);
        Session* s = found == sessions_.end() ? nullptr : found->second.get();
        if (!s) {
            if (server_ || !failure_.empty()) return all;  // nobody to say it to; ENet takes it as lost
            std::unique_ptr<Session> created = Create(socket, address);
            if (!created) return -1;
            created->queued.push_back(out_);
            if (Handshake(*created)) sessions_[key] = std::move(created);
            return all;
        }
        if (!s->established) {
            if (!server_ && s->queued.size() < kMaxQueued) s->queued.push_back(out_);
            return all;
        }
        const int written = mbedtls_ssl_write(&s->ssl, out_.data(), out_.size());
        if (written == MBEDTLS_ERR_SSL_WANT_WRITE) return 0;
        if (written < 0) {
            if (!server_) failure_ = "the encrypted connection broke: " + ErrorText(written);
            sessions_.erase(key);
        }
        return all;
    }

    int Receive(ENetSocket socket, ENetAddress* address, ENetBuffer* buffer) {
        const uint32_t now = enet_time_get();
        if (now - lastTick_ >= 20) {
            lastTick_ = now;
            Tick(now);
        }
        // one datagram can hold several records, and ENet takes one at a time
        if (more_) {
            const uint64_t key = more_;
            more_ = 0;
            const auto found = sessions_.find(key);
            if (found != sessions_.end()) {
                *address = found->second->address;
                const int n = Read(key, *found->second, buffer);
                if (n > 0) return n;
            }
        }
        raw_.resize(kBuffer);
        ENetBuffer raw{};
        raw.data = raw_.data();
        raw.dataLength = raw_.size();
        const int got = enet_socket_receive(socket, address, &raw, 1);
        if (got <= 0) return got;
        if (!IsWholeRecords(raw_.data(), static_cast<size_t>(got))) {
            statistics_.ignored++;
            return -2;
        }

        const uint64_t key = Key(*address);
        auto found = sessions_.find(key);
        if (found == sessions_.end()) {
            if (server_) Greet(socket, *address, static_cast<size_t>(got), now);
            else statistics_.ignored++;  // a client talks only to those it called
            return -2;
        }
        Session& s = *found->second;
        // A hello for a working connection is not let near it. Anybody who saw the player's own hello can send it again,
        // cookie and all, and the library would take it for the same player starting over and throw the connection away
        // before anything shows that it is. (A player who really does start over from the same port gets in as soon as
        // the old connection is gone: ENet gives up on it within seconds.)
        if (s.established && (HoldsPlainAlert(raw_.data(), static_cast<size_t>(got)) ||
                              (server_ && HoldsClientHello(raw_.data(), static_cast<size_t>(got))))) {
            statistics_.ignored++;
            return -2;
        }
        s.heard = now;
        s.incoming = raw_.data();
        s.incomingSize = static_cast<size_t>(got);
        if (!s.established) {
            if (!Handshake(s)) {
                sessions_.erase(found);
                return -2;
            }
            if (!s.established) return -2;
        }
        const int n = Read(key, s, buffer);
        return n > 0 ? n : -2;
    }

    void Goodbye() {  // so that the other side does not have to wait for the silence
        for (auto& [key, s] : sessions_)
            if (s->established) mbedtls_ssl_close_notify(&s->ssl);
    }

private:
    std::unique_ptr<Session> Create(ENetSocket socket, const ENetAddress& address) {
        auto s = std::make_unique<Session>();
        s->socket = socket;
        s->address = address;
        s->created = s->heard = enet_time_get();
        if (mbedtls_ssl_setup(&s->ssl, &config_) != 0) return nullptr;
        mbedtls_ssl_set_bio(&s->ssl, s.get(), SendDatagram, TakeDatagram, nullptr);
        mbedtls_ssl_set_timer_cb(&s->ssl, s.get(), SetTimer, GetTimer);
        mbedtls_ssl_set_mtu(&s->ssl, kHandshakeMtu);
        if (!server_) {
            if (mbedtls_ssl_set_hostname(&s->ssl, nullptr) != 0) return nullptr;  // no name to match: see Configure
        } else {
            unsigned char id[6];
            const uint32_t ip = AddressIp(address);
            std::memcpy(id, &ip, 4);
            std::memcpy(id + 4, &address.port, 2);
            if (mbedtls_ssl_set_client_transport_id(&s->ssl, id, sizeof(id)) != 0) return nullptr;
        }
        return s;
    }

    // A server hears from an address it holds nothing for.
    void Greet(ENetSocket socket, const ENetAddress& address, size_t size, uint32_t now) {
        if (!IsClientHello(raw_.data(), size)) {
            statistics_.ignored++;
            return;
        }
        const uint32_t ip = AddressIp(address);
        if (perAddressHellos_.size() > 4096) perAddressHellos_.clear();
        const auto bucket = perAddressHellos_.try_emplace(ip, limits_.hellosPerAddress, limits_.hellosPerAddress).first;
        if (!bucket->second.Take(now) || !hellos_.Take(now) || !RoomFor(ip, now)) {
            statistics_.refused++;
            return;
        }
        std::unique_ptr<Session> s = Create(socket, address);
        if (!s) return;
        s->incoming = raw_.data();
        s->incomingSize = size;
        // The first hello is answered with a cookie and forgotten; one that brings the cookie back goes on.
        if (Handshake(*s)) sessions_[Key(address)] = std::move(s);
    }

    bool RoomFor(uint32_t ip, uint32_t now) {
        size_t established = 0, pending = 0, own = 0;
        uint64_t quietest = 0;
        uint32_t quietestFor = 0;
        for (const auto& [key, s] : sessions_) {
            (s->established ? established : pending)++;
            if (AddressIp(s->address) != ip) continue;
            own++;
            if (s->established && now - s->heard > std::max(quietestFor, kEvictAfterMs)) {
                quietest = key;
                quietestFor = now - s->heard;
            }
        }
        if (pending >= limits_.handshakes || established >= limits_.sessions) return false;
        if (own < limits_.perAddress) return true;
        if (!quietest) return false;
        sessions_.erase(quietest);  // an old connection of the same address that has gone silent
        return true;
    }

    // Moves a handshake on. False: this session is finished with.
    bool Handshake(Session& s) {
        const int result = mbedtls_ssl_handshake(&s.ssl);
        if (result == MBEDTLS_ERR_SSL_WANT_READ || result == MBEDTLS_ERR_SSL_WANT_WRITE) return true;
        if (result == MBEDTLS_ERR_SSL_HELLO_VERIFY_REQUIRED) return false;  // the cookie went out; nothing is kept
        if (result != 0) {
            statistics_.failed++;
            if (!server_ && failure_.empty()) failure_ = "the encrypted handshake failed: " + ErrorText(result);
            return false;
        }
        if (!server_) {
            const mbedtls_x509_crt* certificate = mbedtls_ssl_get_peer_cert(&s.ssl);
            std::string fingerprint;
            if (!certificate || !Fingerprint(certificate->raw.p, certificate->raw.len, &fingerprint) || !accept_ || !accept_(fingerprint)) {
                statistics_.failed++;
                refusedByUs_ = true;
                failure_ = "the server's key is not the one expected";
                return false;
            }
        }
        s.established = true;
        statistics_.handshakes++;
        for (const auto& datagram : s.queued) mbedtls_ssl_write(&s.ssl, datagram.data(), datagram.size());
        s.queued.clear();
        return true;
    }

    // The next datagram of an established session, if the one just taken held any.
    int Read(uint64_t key, Session& s, ENetBuffer* buffer) {
        plain_.resize(kBuffer);
        for (int tries = 0; tries < 8; tries++) {
            const int result = mbedtls_ssl_read(&s.ssl, plain_.data(), plain_.size());
            if (result > 0) {
                if (static_cast<size_t>(result) > buffer->dataLength) continue;  // larger than ENet takes
                std::memcpy(buffer->data, plain_.data(), static_cast<size_t>(result));
                if (mbedtls_ssl_check_pending(&s.ssl)) more_ = key;
                return result;
            }
            if (result == MBEDTLS_ERR_SSL_WANT_READ || result == MBEDTLS_ERR_SSL_WANT_WRITE) return 0;
            // the other side said goodbye, or something that cannot be repaired
            if (!server_ && result != MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY && failure_.empty())
                failure_ = "the encrypted connection broke: " + ErrorText(result);
            sessions_.erase(key);
            return 0;
        }
        return 0;
    }

    void Tick(uint32_t now) {
        for (auto it = sessions_.begin(); it != sessions_.end();) {
            Session& s = *it->second;
            bool keep = true;
            if (s.forgetAt && static_cast<int32_t>(now - s.forgetAt) >= 0) {
                keep = false;
            } else if (!s.established) {
                if (now - s.created > kHandshakeMs) {
                    statistics_.failed++;
                    if (!server_ && failure_.empty()) failure_ = "the server did not complete the encrypted handshake";
                    keep = false;
                } else if (GetTimer(&s) == 2) {
                    keep = Handshake(s);  // sends the last flight again
                }
            } else if (server_ && now - s.heard > kIdleMs) {
                keep = false;
            }
            it = keep ? std::next(it) : sessions_.erase(it);
        }
    }

    const bool server_;
    mbedtls_ssl_config config_;
    mbedtls_ssl_cookie_ctx cookies_;
    Credentials credentials_;
    Limits limits_;
    Statistics statistics_;
    std::function<bool(const std::string&)> accept_;
    std::string failure_;
    bool refusedByUs_ = false;
    std::map<uint64_t, std::unique_ptr<Session>> sessions_;
    std::map<uint32_t, Bucket> perAddressHellos_;
    Bucket hellos_{400, 400};
    std::vector<uint8_t> raw_, plain_, out_;
    uint64_t more_ = 0;
    uint32_t lastTick_ = 0;
};

int SendHook(void* context, ENetSocket socket, const ENetAddress* address, const ENetBuffer* buffers, size_t count) {
    return static_cast<Transport*>(context)->Send(socket, *address, buffers, count);
}
int ReceiveHook(void* context, ENetSocket socket, ENetAddress* address, ENetBuffer* buffer) {
    return static_cast<Transport*>(context)->Receive(socket, address, buffer);
}
void DestroyHook(void* context) {
    auto* transport = static_cast<Transport*>(context);
    transport->Goodbye();
    delete transport;
}

Transport* TransportOf(const ENetHost* host) {
    return host && host->transport.destroy == DestroyHook ? static_cast<Transport*>(host->transport.context) : nullptr;
}

void Attach(ENetHost* host, std::unique_ptr<Transport> transport) {
    host->mtu = kPlainMtu;  // taken by every connection made from now on
    host->transport.context = transport.release();
    host->transport.send = SendHook;
    host->transport.receive = ReceiveHook;
    host->transport.destroy = DestroyHook;
}

}  // namespace

bool RandomBytes(void* out, size_t size) {
    return CryptoReady(nullptr) && psa_generate_random(static_cast<uint8_t*>(out), size) == PSA_SUCCESS;
}

bool CreateIdentity(Identity* out, std::string* error) {
    if (!CryptoReady(error)) return false;
    auto fail = [error](const std::string& why) {
        *error = why;
        return false;
    };
    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_HASH | PSA_KEY_USAGE_VERIFY_HASH | PSA_KEY_USAGE_EXPORT);
    psa_set_key_algorithm(&attributes, PSA_ALG_ECDSA(PSA_ALG_ANY_HASH));
    psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&attributes, 256);
    mbedtls_svc_key_id_t id = MBEDTLS_SVC_KEY_ID_INIT;
    if (psa_generate_key(&attributes, &id) != PSA_SUCCESS) return fail("cannot make a key");

    struct Writing {
        mbedtls_pk_context key;
        mbedtls_x509write_cert certificate;
        Writing() {
            mbedtls_pk_init(&key);
            mbedtls_x509write_crt_init(&certificate);
        }
        ~Writing() {
            mbedtls_x509write_crt_free(&certificate);
            mbedtls_pk_free(&key);
        }
    } w;
    int result = mbedtls_pk_copy_from_psa(id, &w.key);
    psa_destroy_key(id);
    if (result != 0) return fail(ErrorText(result));
    unsigned char serial[16];
    if (psa_generate_random(serial, sizeof(serial)) != PSA_SUCCESS) return fail("no random numbers");
    serial[0] = static_cast<unsigned char>((serial[0] & 0x7F) | 0x40);  // a positive number of full length
    mbedtls_x509write_crt_set_version(&w.certificate, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_subject_key(&w.certificate, &w.key);
    mbedtls_x509write_crt_set_issuer_key(&w.certificate, &w.key);
    mbedtls_x509write_crt_set_md_alg(&w.certificate, MBEDTLS_MD_SHA256);
    // the dates mean nothing here: the certificate is only a wrapper for the key a client knows by fingerprint
    result = mbedtls_x509write_crt_set_serial_raw(&w.certificate, serial, sizeof(serial));
    if (result == 0) result = mbedtls_x509write_crt_set_validity(&w.certificate, "20250101000000", "20991231235959");
    if (result == 0) result = mbedtls_x509write_crt_set_subject_name(&w.certificate, "CN=MDMP server");
    if (result == 0) result = mbedtls_x509write_crt_set_issuer_name(&w.certificate, "CN=MDMP server");
    if (result != 0) return fail(ErrorText(result));
    unsigned char pem[4096] = {};
    result = mbedtls_x509write_crt_pem(&w.certificate, pem, sizeof(pem));
    if (result != 0) return fail(ErrorText(result));
    out->certificate = reinterpret_cast<const char*>(pem);
    std::memset(pem, 0, sizeof(pem));
    result = mbedtls_pk_write_key_pem(&w.key, pem, sizeof(pem));
    if (result != 0) return fail(ErrorText(result));
    out->key = reinterpret_cast<const char*>(pem);
    std::memset(pem, 0, sizeof(pem));
    Credentials check;
    if (!check.Load(*out, error)) return false;
    return Fingerprint(check.certificate.raw.p, check.certificate.raw.len, &out->fingerprint) || fail("no fingerprint");
}

bool LoadOrCreateIdentity(const std::filesystem::path& folder, Identity* out, bool* created, std::string* error) {
    const auto certificatePath = folder / "server.crt", keyPath = folder / "server.key";
    std::error_code ec;
    const bool hasCertificate = std::filesystem::exists(certificatePath, ec), hasKey = std::filesystem::exists(keyPath, ec);
    *created = false;
    if (hasCertificate != hasKey) {
        *error = "the server's identity in " + folder.string() +
                 " is incomplete (server.crt and server.key belong together). Restore the missing file, or delete both to make a "
                 "new identity: players will then have to accept the server again";
        return false;
    }
    if (!hasKey) {
        if (!CreateIdentity(out, error)) return false;
        std::filesystem::create_directories(folder, ec);
        if (!WriteText(keyPath, out->key) || !WriteText(certificatePath, out->certificate)) {
            *error = "cannot write the server's identity into " + folder.string();
            return false;
        }
        *created = true;
        return true;
    }
    if (!CryptoReady(error)) return false;
    if (!ReadText(certificatePath, &out->certificate) || !ReadText(keyPath, &out->key)) {
        *error = "cannot read the server's identity in " + folder.string();
        return false;
    }
    Credentials check;
    if (!check.Load(*out, error)) {
        *error = "the server's identity in " + folder.string() + " is damaged: " + *error;
        return false;
    }
    if (!Fingerprint(check.certificate.raw.p, check.certificate.raw.len, &out->fingerprint)) {
        *error = "no fingerprint";
        return false;
    }
    return true;
}

bool AttachServer(ENetHost* host, const Identity& identity, const Limits& limits, std::string* error) {
    auto transport = std::make_unique<Transport>(true);
    if (!transport->Configure(&identity, error)) return false;
    transport->SetLimits(limits);
    Attach(host, std::move(transport));
    return true;
}

bool AttachClient(ENetHost* host, std::function<bool(const std::string& fingerprint)> accept, std::string* error) {
    auto transport = std::make_unique<Transport>(false);
    if (!transport->Configure(nullptr, error)) return false;
    transport->SetAccept(std::move(accept));
    Attach(host, std::move(transport));
    return true;
}

const Statistics* StatisticsOf(const ENetHost* host) {
    Transport* transport = TransportOf(host);
    return transport ? &transport->Numbers() : nullptr;
}
std::string Failure(const ENetHost* host) {
    const Transport* transport = TransportOf(host);
    return transport ? transport->FailureText() : std::string();
}
bool Refused(const ENetHost* host) {
    const Transport* transport = TransportOf(host);
    return transport && transport->WasRefused();
}
void Forget(ENetHost* host, const ENetAddress& address) {
    if (Transport* transport = TransportOf(host)) transport->Forget(address);
}

}  // namespace mdmp::secure
