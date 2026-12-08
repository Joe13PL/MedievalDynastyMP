// mdmp_list: the public server list (shared/server_list.h). It needs no game, no database and no files but its key.
//
//   mdmp_list [--port 7782] [--bind ADDRESS] [--identity FOLDER] [--allow-local]
//   mdmp_list --show HOST:PORT      what a list shows (to check it from outside), then ends
//
// It writes what it does on stdout (the service's journal) and stops on Ctrl+C or SIGTERM.
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <vector>

#include "../shared/protocol.h"
#include "list_service.h"

namespace {
std::atomic<bool> g_quit{false};
void OnSignal(int) { g_quit = true; }
}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::signal(SIGINT, OnSignal);
    std::signal(SIGTERM, OnSignal);
    mdmp::list::ServiceOptions options;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        const bool more = i + 1 < argc;
        if (a == "--port" && more) {
            const long n = std::strtol(argv[++i], nullptr, 10);
            if (n < 0 || n > 65535) return std::puts("--port: 0 to 65535"), 2;
            options.port = static_cast<uint16_t>(n);
        } else if (a == "--bind" && more) options.bind = argv[++i];
        else if (a == "--identity" && more) options.identity = argv[++i];
        else if (a == "--allow-local") options.allowLocal = true;
        else if (a == "--show" && more) {
            std::vector<mdmp::list::Entry> servers;
            std::string error;
            if (!mdmp::list::Fetch(argv[++i], 5000, &servers, &error)) {
                std::printf("no answer from the list: %s\n", error.c_str());
                return 1;
            }
            std::printf("%zu server(s)\n", servers.size());
            for (const auto& e : servers)
                std::printf("%s:%u  %u/%u  protocol %u  %s\n", e.host.c_str(), e.port, e.players, e.maxPlayers,
                            e.protocol, e.name.c_str());
            return 0;
        } else {
            std::puts("mdmp_list [--port 7782] [--bind ADDRESS] [--identity FOLDER] [--allow-local] | --show HOST:PORT");
            return 2;
        }
    }
    const auto log = [](const std::string& text) {
        const std::time_t t = std::time(nullptr);
        char stamp[16];
        std::strftime(stamp, sizeof(stamp), "%H:%M:%S", std::localtime(&t));
        std::printf("%s %s\n", stamp, text.c_str());
    };
    mdmp::list::Service service(log);
    std::string error;
    if (!service.Start(options, &error)) {
        log("cannot start: " + error);
        return 1;
    }
    log(std::string("MDMP ") + mdmp::kClientVersion + (options.allowLocal ? ", private addresses listed too" : ""));
    while (!g_quit) service.Poll(20);
    log("stopping");
    service.Stop();
    return 0;
}
