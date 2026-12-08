// Loads libmariadb.so.3 (server/db/mariadb_library.h). The library's own names are used here, not redirected.
#define MDMP_MARIADB_LIBRARY_SELF
#include "mariadb_library.h"

#include <dlfcn.h>

#include <mutex>

namespace mdmp::db::library {
namespace {

Functions functions;
std::string problem;  // why it could not be loaded; empty once it is

void LoadOnce() {
    // the soname of Connector/C 3.x; the bare name where only the development files put it there
    void* handle = dlopen("libmariadb.so.3", RTLD_NOW | RTLD_LOCAL);
    if (!handle) handle = dlopen("libmariadb.so", RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const char* why = dlerror();
        problem = std::string("MariaDB Connector/C is not installed (libmariadb.so.3: ") + (why ? why : "not found") +
                  "); on Debian or Ubuntu: sudo apt install libmariadb3";
        return;
    }
    std::string missing;
#define MDMP_MARIADB_FIND(name)                                                        \
    functions.name = reinterpret_cast<decltype(functions.name)>(dlsym(handle, #name)); \
    if (!functions.name) missing += std::string(missing.empty() ? "" : ", ") + #name;
    MDMP_MARIADB_FUNCTIONS(MDMP_MARIADB_FIND)
#undef MDMP_MARIADB_FIND
    if (!missing.empty()) {
        problem = "the MariaDB library found is too old or not Connector/C 3 (it lacks " + missing + ")";
        functions = Functions{};
        return;  // it stays loaded: unloading a library is never quite safe
    }
    problem.clear();
}

}  // namespace

bool Load(std::string* why) {
    static std::once_flag once;
    std::call_once(once, [] {
        problem = "not loaded";
        LoadOnce();
    });
    if (problem.empty()) return true;
    if (why) *why = problem;
    return false;
}

const Functions& Get() { return functions; }

}  // namespace mdmp::db::library
