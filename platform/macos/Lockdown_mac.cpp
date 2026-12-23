#include "Lockdown.h"

#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <sandbox.h>
#include <sys/socket.h>
#include <unistd.h>

namespace typix::platform {

namespace {

// Everything stays allowed except the network: IP in both directions (this computer's own
// addresses too) and name lookups, which can carry data as well. The kernel applies the profile to
// child processes, so a shell command cannot get around it. The programs at the end could ask
// another, unrestricted program to do it instead (open a page in the browser, start a job).
const char kProfile[] = R"((version 1)
(allow default)
(deny network-outbound (remote ip))
(deny network-inbound (local ip))
(deny network-bind (local ip))
(deny network-outbound (literal "/private/var/run/mDNSResponder"))
(deny process-exec
    (literal "/usr/bin/open")
    (literal "/usr/bin/osascript")
    (literal "/usr/bin/shortcuts")
    (literal "/usr/bin/automator")
    (literal "/usr/bin/at")
    (literal "/usr/bin/crontab")
    (literal "/bin/launchctl"))
)";

}  // namespace

Lockdown lockNetwork()
{
    char* error = nullptr;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    // Marked deprecated in favour of the App Sandbox, which would also take away the keyboard.
    const int result = sandbox_init(kProfile, 0, &error);
    if (error)
        sandbox_free_error(error);
#pragma clang diagnostic pop
    return result == 0 && networkRefused() ? Lockdown::On : Lockdown::Failed;
}

bool networkRefused()
{
    // Connecting a UDP socket only sets its address: no packet leaves even without the ban.
    const int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0)
        return errno == EPERM;
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(9);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const bool refused = connect(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 && errno == EPERM;
    close(s);
    return refused;
}

}  // namespace typix::platform
