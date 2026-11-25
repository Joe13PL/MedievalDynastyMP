#include "passwords.h"

#include <cstring>
#include <vector>

#include "../../shared/secure_transport.h"
#include "../../third_party/argon2/include/argon2.h"

namespace mdmp::core {

namespace {
// OWASP's recommended minimum for Argon2id: 19 MiB, 2 passes, 1 lane
constexpr uint32_t kMemoryKiB = 19456, kPasses = 2, kLanes = 1;
constexpr size_t kSalt = 16, kHash = 32;
constexpr const char* kPrefix = "$argon2id$v=19$m=19456,t=2,p=1$";
}  // namespace

bool HashPassword(const std::string& password, std::string* encoded) {
    unsigned char salt[kSalt];
    if (!secure::RandomBytes(salt, sizeof(salt))) return false;
    std::vector<char> out(argon2_encodedlen(kPasses, kMemoryKiB, kLanes, kSalt, kHash, Argon2_id));
    if (argon2id_hash_encoded(kPasses, kMemoryKiB, kLanes, password.data(), password.size(), salt, sizeof(salt), kHash, out.data(),
                              out.size()) != ARGON2_OK)
        return false;
    *encoded = out.data();
    return true;
}

bool VerifyPassword(const std::string& encoded, const std::string& password) {
    return encoded.rfind("$argon2id$", 0) == 0 && argon2id_verify(encoded.c_str(), password.data(), password.size()) == ARGON2_OK;
}

bool NeedsRehash(const std::string& encoded) { return encoded.rfind(kPrefix, 0) != 0; }

void Wipe(std::string& secret) {
    volatile char* data = secret.data();  // volatile: the writes must not be optimised away
    for (size_t i = 0; i < secret.size(); i++) data[i] = 0;
    secret.clear();
}

}  // namespace mdmp::core
