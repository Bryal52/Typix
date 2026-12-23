#include "Lockdown.h"

namespace typix::platform {

// A Windows program cannot give up the network by itself; a firewall rule needs an administrator.
Lockdown lockNetwork()
{
    return Lockdown::Unsupported;
}

bool networkRefused()
{
    return false;
}

}  // namespace typix::platform
