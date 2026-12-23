#pragma once
// Typix works on this computer only. The system itself is told to refuse it the network, so even a
// mistake in Typix, a flaw in a library or a command from a snippet has no way out.

namespace typix::platform {

enum class Lockdown {
    On,           // refused by the system, for Typix and every program it starts, until it quits
    Unsupported,  // this system has no such switch (Windows); Typix still has no network code
    Failed,       // should have worked and did not
};

// Called first thing in main(). There is no way to undo it.
Lockdown lockNetwork();
// Asks the system to reach an address and expects a refusal. Nothing is ever sent.
bool networkRefused();

}  // namespace typix::platform
