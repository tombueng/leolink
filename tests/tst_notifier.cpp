// Notifications: what is said, when, and what a click on one does. Against a
// stand-in for the desktop's service, on a bus of its own.
#include <clocale>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVirtualObject>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>

#include "DetectionKind.h"
#include "EventLog.h"
#include "MainWindow.h"
#include "NoPainting.h"
#include "Notifier.h"
#include "PlaybackWindow.h"
#include "PrivateBus.h"
#include "VideoTile.h"

using namespace leolink;

namespace {

const QString kInterface = QStringLiteral("org.freedesktop.Notifications");
const QString kPath = QStringLiteral("/org/freedesktop/Notifications");

/// The desktop's side.
class Desktop : public QDBusVirtualObject
{
public:
    struct Shown {
        uint replaces;
        uint id;
        QString title;
        QString body;
    };
    QList<Shown> shown;
    QList<uint> closed;
    int delay = 0;   ///< before it answers, in ms

    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override
    {
        if (message.member() == QLatin1String("CloseNotification")) {
            closed.append(message.arguments().first().toUInt());
            return true;
        }
        if (message.member() != QLatin1String("Notify"))
            return false;
        const QVariantList a = message.arguments();
        const uint replaces = a.at(1).toUInt();
        const uint id = replaces ? replaces : ++m_last;
        shown.append({replaces, id, a.at(3).toString(), a.at(4).toString()});
        QDBusConnection bus = connection;
        const QDBusMessage reply = message.createReply(id);
        QTimer::singleShot(delay, this, [bus, reply]() mutable { bus.send(reply); });
        return true;
    }
    QString introspect(const QString &) const override { return {}; }

    void tell(const QString &signal, uint id, const QVariant &what)
    {
        QDBusMessage m = QDBusMessage::createSignal(kPath, kInterface, signal);
        m << id << what;
        QDBusConnection(QStringLiteral("desktop")).send(m);
    }

private:
    uint m_last = 0;
};

} // namespace

class TestNotifier : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Desktop m_desktop;

    void writeConfig(const QString &events, bool unreachable = true)
    {
        QJsonArray cameras;
        for (const char *id : {"a", "b"})
            cameras.append(QJsonObject{{QStringLiteral("id"), QLatin1String(id)},
                                       {QStringLiteral("name"), QStringLiteral("Cam <%1>").arg(QLatin1String(id))},
                                       {QStringLiteral("host"), QStringLiteral("127.0.0.1")},
                                       {QStringLiteral("transport"), QStringLiteral("custom")},
                                       {QStringLiteral("customUrl"), QStringLiteral("tcp://127.0.0.1:1")},
                                       {QStringLiteral("motionSource"), QStringLiteral("off")}});
        QFile f(qEnvironmentVariable("LEOLINK_CONFIG"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(QJsonObject{{QStringLiteral("cameras"), cameras},
                                          {QStringLiteral("recordDir"), m_dir.filePath(QStringLiteral("rec"))},
                                          {QStringLiteral("notifyEvents"), events},
                                          {QStringLiteral("notifyUnreachable"), unreachable}})
                    .toJson());
    }

    /// Everything on its way over the bus has arrived.
    static void settle() { QTest::qWait(150); }

    static void motion(MainWindow &window, const char *id)
    {
        window.raiseEvent(*window.cameraById(QLatin1String(id)), QStringLiteral("motion"),
                          QStringLiteral("Motion detected"), true);
    }

private slots:
    void initTestCase()
    {
        leaveWindowsUnpainted();
        if (qEnvironmentVariableIsEmpty("LEOLINK_TEST_BUS"))
            QSKIP("no private D-Bus (dbus-daemon missing)");
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(m_dir.isValid());
        qputenv("LEOLINK_CONFIG", m_dir.filePath(QStringLiteral("config.json")).toUtf8());
        std::setlocale(LC_NUMERIC, "C");   // libmpv refuses anything else
        QDBusConnection bus = QDBusConnection::connectToBus(qEnvironmentVariable("LEOLINK_TEST_BUS"),
                                                            QStringLiteral("desktop"));
        QVERIFY(bus.isConnected());
        QVERIFY(bus.registerService(kInterface));
        QVERIFY(bus.registerVirtualObject(kPath, &m_desktop));
    }

    void init()
    {
        m_desktop.shown.clear();
        m_desktop.closed.clear();
        m_desktop.delay = 0;
    }

    void theNextTakesTheLastOnesPlace()
    {
        Notifier notifier;
        QSignalSpy clicked(&notifier, &Notifier::clicked);
        notifier.show(QStringLiteral("k"), QStringLiteral("1"), QStringLiteral("<b> & co"));
        settle();
        notifier.show(QStringLiteral("k"), QStringLiteral("2"), {});
        notifier.show(QStringLiteral("other"), QStringLiteral("3"), {});
        settle();
        QCOMPARE(m_desktop.shown.size(), 3);
        QCOMPARE(m_desktop.shown.at(0).body, QStringLiteral("&lt;b&gt; &amp; co"));
        const uint id = m_desktop.shown.at(0).id;
        QCOMPARE(m_desktop.shown.at(1).replaces, id);
        QCOMPARE(m_desktop.shown.at(2).replaces, 0u);

        // Another program's is none of ours.
        m_desktop.tell(QStringLiteral("ActionInvoked"), 9999, QStringLiteral("default"));
        m_desktop.tell(QStringLiteral("ActivationToken"), 9999, QStringLiteral("theirs"));
        settle();
        QCOMPARE(clicked.count(), 0);
        QVERIFY(qEnvironmentVariableIsEmpty("XDG_ACTIVATION_TOKEN"));

        m_desktop.tell(QStringLiteral("ActivationToken"), id, QStringLiteral("ours"));
        m_desktop.tell(QStringLiteral("ActionInvoked"), id, QStringLiteral("default"));
        QTRY_COMPARE(clicked.count(), 1);
        QCOMPARE(clicked.first().first().toString(), QStringLiteral("k"));
        // Only Wayland has a use for it; elsewhere it would be left lying for
        // every program started from here.
        QVERIFY(qEnvironmentVariableIsEmpty("XDG_ACTIVATION_TOKEN"));

        // One can be clicked while its next version is on its way.
        m_desktop.delay = 300;
        notifier.show(QStringLiteral("k"), QStringLiteral("2a"), {});
        m_desktop.tell(QStringLiteral("ActionInvoked"), id, QStringLiteral("default"));
        QTest::qWait(150);
        QCOMPARE(clicked.count(), 2);
        QTest::qWait(400);
        m_desktop.delay = 0;

        // Once closed there is nothing to replace.
        m_desktop.tell(QStringLiteral("NotificationClosed"), id, 2u);
        settle();
        notifier.show(QStringLiteral("k"), QStringLiteral("4"), {});
        settle();
        QCOMPARE(m_desktop.shown.last().replaces, 0u);

        // Taken back.
        notifier.withdraw(QStringLiteral("k"));
        QTRY_COMPARE(m_desktop.closed, QList<uint>{m_desktop.shown.last().id});
        notifier.withdraw(QStringLiteral("k"));
        settle();
        QCOMPARE(m_desktop.closed.size(), 1);
    }

    /// The desktop's service was restarted and counts from 1 again: our old
    /// number is another program's.
    void aNewDesktopKnowsNothingOfTheOld()
    {
        Notifier notifier;
        QSignalSpy clicked(&notifier, &Notifier::clicked);
        notifier.show(QStringLiteral("k"), QStringLiteral("1"), {});
        settle();
        QDBusConnection bus(QStringLiteral("desktop"));
        QVERIFY(bus.unregisterService(kInterface));
        QVERIFY(bus.registerService(kInterface));
        settle();
        m_desktop.tell(QStringLiteral("ActionInvoked"), m_desktop.shown.last().id, QStringLiteral("default"));
        settle();
        QCOMPARE(clicked.count(), 0);
        notifier.show(QStringLiteral("k"), QStringLiteral("2"), {});
        settle();
        QCOMPARE(m_desktop.shown.last().replaces, 0u);
    }

    /// Several before the first is answered: one follows, the last.
    void aSlowDesktopGetsTheLastOne()
    {
        m_desktop.delay = 300;
        Notifier notifier;
        for (int i = 1; i <= 4; ++i)
            notifier.show(QStringLiteral("k"), QString::number(i), {});
        QTRY_COMPARE_WITH_TIMEOUT(m_desktop.shown.size(), 2, 3000);
        QTest::qWait(500);
        QCOMPARE(m_desktop.shown.size(), 2);
        QCOMPARE(m_desktop.shown.last().title, QStringLiteral("4"));
        QCOMPARE(m_desktop.shown.last().replaces, m_desktop.shown.first().id);
    }

    void eventsAreToldWhenNobodyIsLooking()
    {
        writeConfig(QStringLiteral("hidden"));
        MainWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        motion(window, "a");
        settle();
        QCOMPARE(m_desktop.shown.size(), 0);

        window.hide();
        motion(window, "a");
        motion(window, "a");   // at most one a minute
        motion(window, "b");
        settle();
        QCOMPARE(m_desktop.shown.size(), 2);
        QCOMPARE(m_desktop.shown.first().title, QStringLiteral("Motion detected"));
        QCOMPARE(m_desktop.shown.first().body, QStringLiteral("Cam &lt;a&gt;"));

        // Something recognised is news, the first time.
        const QString a = QStringLiteral("a"), person = QStringLiteral("person");
        window.onRecognised(a, {person});
        settle();
        QCOMPARE(m_desktop.shown.size(), 3);
        QCOMPARE(m_desktop.shown.last().replaces, m_desktop.shown.first().id);
        QCOMPARE(m_desktop.shown.last().title, detectionMessage({person}));
        motion(window, "a");
        window.onRecognised(a, {person});
        settle();
        QCOMPARE(m_desktop.shown.size(), 3);

        // A minute later.
        window.m_notified[a].at = QDateTime::currentDateTime().addSecs(-61);
        motion(window, "a");
        settle();
        QCOMPARE(m_desktop.shown.size(), 4);

        // The clock was set back since the last one.
        window.m_notified[a].at = QDateTime::currentDateTime().addSecs(3600);
        motion(window, "a");
        settle();
        QCOMPARE(m_desktop.shown.size(), 5);

        window.m_config.notifyEvents = QStringLiteral("never");
        window.m_notified.clear();
        motion(window, "a");
        settle();
        QCOMPARE(m_desktop.shown.size(), 5);

        // Open, with another program in front.
        window.show();
        window.m_config.notifyEvents = QStringLiteral("behind");
        QT_WARNING_PUSH
        QT_WARNING_DISABLE_DEPRECATED   // not left to a platform without a window manager
        QApplication::setActiveWindow(&window);
        motion(window, "a");
        settle();
        QCOMPARE(m_desktop.shown.size(), 5);
        QApplication::setActiveWindow(nullptr);
        QT_WARNING_POP
        QVERIFY(!QApplication::activeWindow());
        motion(window, "a");
        settle();
        QCOMPARE(m_desktop.shown.size(), 6);
    }

    void aClickShowsTheMoment()
    {
        writeConfig(QStringLiteral("hidden"));
        MainWindow window;
        window.hide();
        motion(window, "b");
        QTRY_COMPARE(m_desktop.shown.size(), 1);
        settle();
        QSignalSpy lastClosed(qApp, &QGuiApplication::lastWindowClosed);
        m_desktop.tell(QStringLiteral("ActionInvoked"), m_desktop.shown.first().id, QStringLiteral("default"));
        QTRY_VERIFY(window.m_playback && window.m_playback->isVisible());
        QCOMPARE(window.m_playback->findChildren<QComboBox *>().at(1)->currentText(), QStringLiteral("Cam <b>"));

        // Closing it with leolink in the tray is not the end of leolink.
        window.m_playback->close();
        QTest::qWait(200);
        QCOMPARE(lastClosed.count(), 0);

        // The camera was switched off in the settings: the window, then, and
        // not another camera's recordings.
        window.m_config.cameras.last().enabled = false;
        m_desktop.tell(QStringLiteral("ActionInvoked"), m_desktop.shown.first().id, QStringLiteral("default"));
        QTRY_VERIFY(window.isVisible());
        QVERIFY(!window.m_playback || !window.m_playback->isVisible());
    }

    /// From a camera to its own recordings, by its button and by the menu.
    void aCameraLeadsToItsRecordings()
    {
        writeConfig(QStringLiteral("never"));
        MainWindow window;
        window.show();
        QTRY_COMPARE(window.m_tiles.size(), 2);
        const auto press = [&](const QString &id) {
            for (QToolButton *b : window.m_tiles.value(id)->findChildren<QToolButton *>())
                if (b->accessibleName() == QLatin1String("Watch this camera's recordings"))
                    b->click();
            return window.m_playback ? window.m_playback->cameraId() : QString();
        };
        const QString a = QStringLiteral("a"), b = QStringLiteral("b");
        QCOMPARE(press(b), b);
        QVERIFY(window.m_playback->isVisible());
        QCOMPARE(press(a), a);
        // Without a camera, the one that is open stays at its own.
        window.showRecordings();
        QCOMPARE(window.m_playback->cameraId(), a);
        window.m_menuCamera = b;
        for (QAction *action : window.m_contextMenu->actions())
            if (action->text() == QStringLiteral("Recordings…"))
                action->trigger();
        QCOMPARE(window.m_playback->cameraId(), b);
    }

    void camerasThatGoAndComeBack()
    {
        writeConfig(QStringLiteral("never"));
        MainWindow window;
        window.hide();
        const QString a = QStringLiteral("a"), b = QStringLiteral("b");
        window.m_eventLog->clear();
        const auto now = [&] {
            QVERIFY(window.m_unreachableTimer.isActive());
            QVERIFY(window.m_unreachableTimer.remainingTime() <= 11000);
            window.m_unreachableTimer.stop();
            window.notifyUnreachable();
            settle();
        };

        // Gone and back while others are waited for: not worth a word.
        window.onReachable(a, false);
        window.onReachable(a, true);
        now();
        QCOMPARE(m_desktop.shown.size(), 0);
        QCOMPARE(window.m_eventLog->read(a).size(), 1);
        QVERIFY(window.m_eventLog->read(a).first().end.isValid());

        // Both, in one.
        window.onReachable(a, false);
        window.onReachable(a, false);
        now();
        QCOMPARE(m_desktop.shown.size(), 1);
        QCOMPARE(m_desktop.shown.last().body, QStringLiteral("Cam &lt;a&gt;"));
        window.onReachable(b, false);
        now();
        QCOMPARE(m_desktop.shown.size(), 2);
        QCOMPARE(m_desktop.shown.last().body, QStringLiteral("Cam &lt;a&gt;, Cam &lt;b&gt;"));
        QCOMPARE(window.m_eventLog->read(a).size(), 2);

        // One is back; the other is still said to be away.
        window.onReachable(a, true);
        now();
        QCOMPARE(m_desktop.shown.size(), 3);
        QCOMPARE(m_desktop.shown.last().title, window.tr("Cannot be reached"));
        QCOMPARE(m_desktop.shown.last().body,
                 QStringLiteral("Cam &lt;b&gt;\nCan be reached again: Cam &lt;a&gt;"));

        // Gone again soon: later, if it still is.
        window.onReachable(a, false);
        now();
        QCOMPARE(m_desktop.shown.size(), 3);
        QVERIFY(window.m_unreachableTimer.isActive());
        window.m_lastTold[a] = QDateTime::currentDateTime().addSecs(-601);
        window.notifyUnreachable();
        settle();
        QCOMPARE(m_desktop.shown.size(), 4);

        // Switched off in the settings: nothing is waited for.
        const Config before = window.m_config;
        window.m_config.cameras.first().enabled = false;
        window.reconcileGrid(before);
        QCOMPARE(window.m_unreachable, QSet<QString>{b});
        QVERIFY(!window.m_eventLog->open(QStringLiteral("unreachable"), a));

        // All back, and nobody to be told: the old word is taken back.
        QCOMPARE(m_desktop.closed.size(), 0);
        window.m_config.notifyUnreachable = false;
        window.onReachable(b, true);
        now();
        QCOMPARE(m_desktop.shown.size(), 4);
        QCOMPARE(m_desktop.closed.size(), 1);
    }
};

int main(int argc, char **argv)
{
    const PrivateBus bus;
    QApplication app(argc, argv);
    TestNotifier test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_notifier.moc"
