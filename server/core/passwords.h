// Passwords are stored only as Argon2id hashes (RFC 9106, third_party/argon2) with a salt of their own. Each hash says
// how it was made, so the cost can be raised later and old ones still check.
#pragma once
#include <string>

namespace mdmp::core {

// Slow on purpose (tens of milliseconds and 19 MB of memory): never on the server's own thread.
bool HashPassword(const std::string& password, std::string* encoded);
bool VerifyPassword(const std::string& encoded, const std::string& password);
bool NeedsRehash(const std::string& encoded);  // made with other costs than today's
void Wipe(std::string& secret);                // overwrites the text, then empties it

}  // namespace mdmp::core
