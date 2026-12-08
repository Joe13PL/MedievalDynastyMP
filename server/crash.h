// What the dedicated server leaves behind when it crashes: a report in a folder of its own (crashes/ beside its
// databases), so that its owner can send it and the crash can be found. On Windows a minidump of the server itself
// (crash-<time>.dmp, for a debugger with mdmp_server.pdb) and a few lines of text; on Linux the stack of the thread that
// crashed (crash-<time>.txt). Only the server's own memory: no game and no player's computer is involved.
#pragma once

#include <string>
#include <vector>

namespace mdmp::crash {

// From now on a crash writes a report into `folder` (made when needed) and says its name on stderr; the process then
// ends as it would have. `version`: written at the top of each report.
void Install(const std::string& folder, const std::string& version);

// The reports in the folder, the newest first.
std::vector<std::string> Reports(const std::string& folder);

}  // namespace mdmp::crash
