// A session bus for one test alone, so that nothing of the desktop's answers
// and nothing of the test's shows there.
#pragma once

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

#include <QByteArray>

/// To be made in main(), before anything opens the session bus. Without
/// dbus-daemon there is none, and LEOLINK_TEST_BUS is not set.
class PrivateBus {
public:
    PrivateBus()
    {
        qputenv("DBUS_SESSION_BUS_ADDRESS", "disabled:");
        // --fork leaves the daemon behind if this test crashes, which is just what
        // it is here to catch; the daemon is told to end with us instead.
        if (FILE *f = popen("dbus-daemon --session --fork --print-address=1 --print-pid=1 2>/dev/null", "r")) {
            char address[512] = {0};
            if (fscanf(f, "%511s %ld", address, &m_daemon) == 2) {
                qputenv("DBUS_SESSION_BUS_ADDRESS", address);
                qputenv("LEOLINK_TEST_BUS", address);
            }
            pclose(f);
        }
        if (m_daemon > 0) {
            static long toKill = m_daemon;
            for (int sig : {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL}) {
                std::signal(sig, [](int s) {
                    kill(static_cast<pid_t>(toKill), SIGTERM);
                    std::signal(s, SIG_DFL);
                    raise(s);
                });
            }
        }
    }
    ~PrivateBus()
    {
        if (m_daemon > 0)
            kill(static_cast<pid_t>(m_daemon), SIGTERM);
    }

private:
    long m_daemon = 0;
};
