// The keyring answering after leolink has stopped waiting for it.
#include <QApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVirtualObject>
#include <QElapsedTimer>
#include <QtTest>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

#include "Keyring.h"

using namespace leolink;

namespace {

/// A Secret Service that answers every request a second late — a keyring
/// whose unlock prompt the user took a while over — and then only to refuse.
class LateKeyring : public QDBusVirtualObject
{
public:
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override
    {
        ++asked;
        QDBusConnection bus = connection;
        const QDBusMessage reply = message.createErrorReply(
            QStringLiteral("org.freedesktop.DBus.Error.Failed"), QStringLiteral("too late"));
        QTimer::singleShot(1000, [bus, reply]() mutable {
            bus.send(reply);
        });
        return true;
    }
    QString introspect(const QString &) const override { return {}; }
    int asked = 0;
};

} // namespace

class TestKeyring : public QObject
{
    Q_OBJECT

    LateKeyring m_keyring;

private slots:
    void initTestCase()
    {
        if (!Keyring::compiledIn())
            QSKIP("built without qtkeychain");
        if (qEnvironmentVariableIsEmpty("LEOLINK_TEST_BUS"))
            QSKIP("no private D-Bus (dbus-daemon missing)");
        QDBusConnection bus = QDBusConnection::connectToBus(
            qEnvironmentVariable("LEOLINK_TEST_BUS"), QStringLiteral("late-keyring"));
        QVERIFY(bus.isConnected());
        QVERIFY(bus.registerService(QStringLiteral("org.freedesktop.secrets")));
        QVERIFY(bus.registerVirtualObject(QStringLiteral("/org/freedesktop/secrets"), &m_keyring,
                                          QDBusConnection::SubPath));
    }

    /// leolink gives up waiting after a while; the keyring's answer comes
    /// later and goes to the job that asked. That job was on the stack and
    /// long gone: leolink crashed in qtkeychain.
    void anAnswerAfterTheWaitIsSafe()
    {
        Keyring::setTimeoutForTests(300);
        QElapsedTimer t;
        t.start();
        QString readError, writeError, removeError;
        QCOMPARE(Keyring::read(QStringLiteral("late-read"), &readError), QString());
        QVERIFY(!Keyring::write(QStringLiteral("late-write"), QStringLiteral("x"), &writeError));
        QVERIFY(!Keyring::remove(QStringLiteral("late-remove"), &removeError));
        QVERIFY(!Keyring::available());
        QVERIFY2(t.elapsed() < 10000, qPrintable(QString::number(t.elapsed())));
        // A qtkeychain built on libsecret (Ubuntu 24.04's) answers without
        // asking this stand-in over D-Bus: nothing here can be late, so there
        // is nothing to check.
        if (m_keyring.asked == 0)
            QSKIP("the keyring was never asked (qtkeychain does not use this bus)");
        QCOMPARE(readError, QStringLiteral("The keyring did not answer."));
        QCOMPARE(writeError, readError);
        QCOMPARE(removeError, readError);

        // The late answers arrive.
        QTest::qWait(3000);
        Keyring::setTimeoutForTests(0);
    }
};

int main(int argc, char **argv)
{
    // A bus of our own, before anything opens the session bus: the keyring
    // here must be the silent one, never the desktop's.
    qputenv("XDG_CURRENT_DESKTOP", "GNOME");   // qtkeychain's Secret Service path
    // --fork leaves the daemon behind if this test crashes, which is just what
    // it is here to catch; the daemon is told to end with us instead.
    long daemon = 0;
    if (FILE *f = popen("dbus-daemon --session --fork --print-address=1 --print-pid=1 2>/dev/null", "r")) {
        char address[512] = {0};
        if (fscanf(f, "%511s %ld", address, &daemon) == 2) {
            qputenv("DBUS_SESSION_BUS_ADDRESS", address);
            qputenv("LEOLINK_TEST_BUS", address);
        }
        pclose(f);
    }
    if (daemon > 0) {
        static long toKill = daemon;
        for (int sig : {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL}) {
            std::signal(sig, [](int s) {
                kill(static_cast<pid_t>(toKill), SIGTERM);
                std::signal(s, SIG_DFL);
                raise(s);
            });
        }
    }
    int result;
    {
        QApplication app(argc, argv);
        TestKeyring test;
        result = QTest::qExec(&test, argc, argv);
    }
    if (daemon > 0)
        kill(static_cast<pid_t>(daemon), SIGTERM);
    return result;
}

#include "tst_keyring.moc"
