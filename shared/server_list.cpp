#include "server_list.h"

#include <algorithm>
#include <chrono>
#include <thread>

#include "protocol.h"
#include "secure_transport.h"

namespace mdmp::list {

struct Exchange::State {
    ENetHost* host = nullptr;
    ENetPeer* peer = nullptr;
    bool enet = false, over = true, answered = false, connected = false;
    std::vector<uint8_t> question, answer;
    std::shared_ptr<std::string> shown = std::make_shared<std::string>();
    uint32_t started = 0, timeout = 0, asked = 0, ping = 0;
    std::string failure;

    void Finish(const std::string& why) {
        if (!answered && failure.empty()) failure = why;
        if (host) {
            if (peer && connected) {
                enet_peer_disconnect_now(peer, 0);  // a goodbye that is not waited for
                enet_host_flush(host);
            }
            enet_host_destroy(host);
        }
        host = nullptr;
        peer = nullptr;
        if (enet) enet_deinitialize();
        enet = false;
        over = true;
    }
};

Exchange::Exchange() : s_(std::make_unique<State>()) {}
Exchange::~Exchange() {
    if (!s_->over) s_->Finish("stopped");
}

bool Exchange::Start(const std::string& address, uint16_t port, std::vector<uint8_t> question, uint32_t timeoutMs,
                     std::string* error) {
    if (!s_->over) s_->Finish("started again");
    s_ = std::make_unique<State>();
    auto fail = [&](const std::string& why) {
        s_->Finish(why);
        if (error) *error = why;
        return false;
    };
    if (enet_initialize() != 0) return fail("ENet could not start");
    s_->enet = true;
    s_->over = false;
    ENetAddress to{};
    to.port = port;
    if (!net::SetHost(&to, address.c_str())) return fail("cannot find " + address);
    s_->host = enet_host_create(nullptr, 1, net::kChannelCount, 0, 0);
    if (!s_->host) return fail("cannot open a UDP port");
    std::string why;
    auto shown = s_->shown;
    if (!secure::AttachClient(s_->host, [shown](const std::string& key) {
            *shown = key;
            return true;
        }, &why))
        return fail("encryption cannot start: " + why);
    s_->peer = enet_host_connect(s_->host, &to, net::kChannelCount, 0);
    if (!s_->peer) return fail("cannot connect");
    s_->question = std::move(question);
    s_->timeout = timeoutMs;
    s_->started = enet_time_get();
    return true;
}

bool Exchange::Step() {
    State& s = *s_;
    if (s.over) return true;
    ENetEvent event{};
    while (s.host && enet_host_service(s.host, &event, 0) > 0) {
        if (event.type == ENET_EVENT_TYPE_CONNECT) {
            s.connected = true;
            net::Send(s.peer, net::kChanEvents, s.question);
            enet_host_flush(s.host);  // it leaves now: the time to its answer is measured from here
            s.asked = enet_time_get();
        } else if (event.type == ENET_EVENT_TYPE_RECEIVE) {
            s.answer.assign(event.packet->data, event.packet->data + event.packet->dataLength);
            enet_packet_destroy(event.packet);
            s.answered = true;
            s.ping = enet_time_get() - s.asked;
            s.Finish({});
            return true;
        } else if (event.type == ENET_EVENT_TYPE_DISCONNECT || event.type == ENET_EVENT_TYPE_DISCONNECT_TIMEOUT) {
            s.connected = false;
            const std::string why = secure::Failure(s.host);
            s.Finish(why.empty() ? "it closed the connection" : why);
            return true;
        }
    }
    if (enet_time_get() - s.started > s.timeout) {
        const std::string why = s.host ? secure::Failure(s.host) : std::string();
        s.Finish(why.empty() ? "no answer" : why);
    }
    return s.over;
}

bool Exchange::Over() const { return s_->over; }
bool Exchange::Answered() const { return s_->answered; }
const std::vector<uint8_t>& Exchange::Answer() const { return s_->answer; }
const std::string& Exchange::Fingerprint() const { return *s_->shown; }
uint32_t Exchange::PingMs() const { return s_->ping; }
std::string Exchange::Failure() const { return s_->failure; }

std::vector<uint8_t> AnnounceMessage(uint16_t gamePort) {
    Writer w(Msg::Announce);
    w.U32(kMagic);
    w.U16(kProtocolVersion);
    w.U16(gamePort);
    return w.Data();
}

bool ReadAnnounced(const std::vector<uint8_t>& answer, bool* listed, std::string* note) {
    Reader r(answer.data(), answer.size());
    if (static_cast<Msg>(r.U8()) != Msg::Announced) return false;
    *listed = r.U8() != 0;
    *note = CleanText(r.Str(300));
    return r.Done();
}

std::vector<uint8_t> ListQueryMessage() {
    Writer w(Msg::ListQuery);
    w.U32(kMagic);
    w.U16(kProtocolVersion);
    return w.Data();
}

std::vector<uint8_t> ServerListMessage(const std::vector<Entry>& entries) {
    Writer w(Msg::ServerList);
    const size_t count = std::min(entries.size(), kMaxServers);
    w.U16(static_cast<uint16_t>(count));
    for (size_t i = 0; i < count; i++) {
        const Entry& e = entries[i];
        w.Str(e.host);
        w.U16(e.port);
        w.Str(e.name);
        w.U16(e.players);
        w.U16(e.maxPlayers);
        w.U16(e.protocol);
    }
    return w.Data();
}

bool ReadServerList(const std::vector<uint8_t>& answer, std::vector<Entry>* out) {
    out->clear();
    Reader r(answer.data(), answer.size());
    if (static_cast<Msg>(r.U8()) != Msg::ServerList) return false;
    const uint16_t count = r.U16();
    if (count > kMaxServers) return false;
    for (uint16_t i = 0; i < count && r.Ok(); i++) {
        Entry e;
        e.host = r.Str(kMaxHost);
        e.port = r.U16();
        e.name = CleanText(r.Str(kMaxName * 4));
        e.players = r.U16();
        e.maxPlayers = r.U16();
        e.protocol = r.U16();
        bool good = !e.host.empty() && e.port != 0;
        for (const char c : e.host)  // an IP address, as the list writes it
            if (!((c >= '0' && c <= '9') || c == '.' || c == ':' || (c >= 'a' && c <= 'f'))) good = false;
        if (r.Ok() && good) out->push_back(std::move(e));
    }
    if (!r.Done()) {
        out->clear();
        return false;
    }
    return true;
}

bool ParseAddress(const std::string& text, std::string* host, uint16_t* port) {
    std::string t = text;
    while (!t.empty() && (t.back() == ' ' || t.back() == '\t' || t.back() == '\r')) t.pop_back();
    while (!t.empty() && (t.front() == ' ' || t.front() == '\t')) t.erase(0, 1);
    *port = kDefaultPort;
    const size_t colon = t.rfind(':');
    *host = t.substr(0, colon);
    if (host->empty() || host->size() > 253 || host->find_first_of(" \t") != std::string::npos) return false;
    if (colon == std::string::npos) return true;
    const std::string digits = t.substr(colon + 1);
    if (digits.empty() || digits.size() > 5 || digits.find_first_not_of("0123456789") != std::string::npos) return false;
    const unsigned long value = std::stoul(digits);
    if (!value || value > 65535) return false;
    *port = static_cast<uint16_t>(value);
    return true;
}

bool Announcer::Start(const std::string& list, uint16_t gamePort, std::string* error) {
    std::string name;
    if (!ParseAddress(list, &name, &port_)) {
        if (error) *error = "'" + list + "' is not host:port";
        return false;
    }
    if (enet_initialize() != 0) {
        if (error) *error = "ENet could not start";
        return false;
    }
    ENetAddress address{};
    const bool found = net::SetHost(&address, name.c_str());
    char ip[64] = {};
    if (found) enet_address_get_host_ip(&address, ip, sizeof(ip));
    enet_deinitialize();
    if (!found) {
        if (error) *error = "cannot find the list's address '" + name + "'";
        return false;
    }
    host_ = ip;
    gamePort_ = gamePort;
    started_ = true;
    next_ = 0;
    return true;
}

void Announcer::Tick(uint32_t nowMs, const std::function<void(const std::string&)>& say) {
    if (!started_) return;
    if (exchange_) {
        if (!exchange_->Step()) return;
        bool listed = false;
        std::string note;
        std::string line;
        if (exchange_->Answered() && ReadAnnounced(exchange_->Answer(), &listed, &note))
            line = (listed ? "[list] " : "[list] NOT listed: ") + note;
        else
            line = "[list] the list at " + host_ + ":" + std::to_string(port_) + " did not answer (" +
                   (exchange_->Answered() ? std::string("a wrong answer") : exchange_->Failure()) + "); trying again";
        if (!saidOnce_ || line != lastNote_) say(line);
        saidOnce_ = true;
        lastNote_ = line;
        exchange_.reset();
        next_ = nowMs + kAnnounceEveryMs;
        return;
    }
    if (next_ && static_cast<int32_t>(nowMs - next_) < 0) return;
    auto exchange = std::make_unique<Exchange>();
    std::string error;
    // the list asks this server back before it answers: it may take that long
    if (!exchange->Start(host_, port_, AnnounceMessage(gamePort_), 10000, &error)) {
        if (!saidOnce_ || error != lastNote_) say("[list] cannot tell the list: " + error);
        saidOnce_ = true;
        lastNote_ = error;
        next_ = nowMs + kAnnounceEveryMs;
        return;
    }
    next_ = nowMs + kAnnounceEveryMs;
    exchange_ = std::move(exchange);
}

bool Fetch(const std::string& list, uint32_t timeoutMs, std::vector<Entry>* out, std::string* error) {
    std::string host;
    uint16_t port = 0;
    if (!ParseAddress(list, &host, &port)) {
        if (error) *error = "'" + list + "' is not host:port";
        return false;
    }
    Exchange exchange;
    if (!exchange.Start(host, port, ListQueryMessage(), timeoutMs, error)) return false;
    while (!exchange.Step()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (!exchange.Answered()) {
        if (error) *error = exchange.Failure();
        return false;
    }
    if (!ReadServerList(exchange.Answer(), out)) {
        if (error) *error = "a wrong answer";
        return false;
    }
    return true;
}

}  // namespace mdmp::list
