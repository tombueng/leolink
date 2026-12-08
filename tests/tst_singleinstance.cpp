// A second start of leolink finds the first and asks it for its window.
#include "SingleInstance.h"

#include <QFile>
#include <QLocalServer>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using leolink::SingleInstance;

class TestSingleInstance : public QObject {
    Q_OBJECT
private slots:
    void aSecondStartShowsTheFirst()
    {
        QTemporaryDir dir;
        SingleInstance first(QStringLiteral("k"), dir.path());
        QVERIFY(first.claim());
        QSignalSpy shown(&first, &SingleInstance::activationRequested);

        SingleInstance second(QStringLiteral("k"), dir.path());
        QVERIFY(!second.claim());
        QVERIFY(shown.wait(3000));
        QCOMPARE(shown.count(), 1);

        // And again: the first keeps listening.
        SingleInstance third(QStringLiteral("k"), dir.path());
        QVERIFY(!third.claim());
        QTRY_COMPARE(shown.count(), 2);
    }

    void anotherConfigurationRunsBesideIt()
    {
        QTemporaryDir dir;
        const QString a = SingleInstance::keyFor(QStringLiteral("/home/u/.config/leolink/config.json"));
        const QString b = SingleInstance::keyFor(QStringLiteral("/srv/wall/config.json"));
        QVERIFY(a != b);
        QCOMPARE(a, SingleInstance::keyFor(QStringLiteral("/home/u/.config/leolink/config.json")));
        SingleInstance one(a, dir.path());
        SingleInstance two(b, dir.path());
        QVERIFY(one.claim());
        QVERIFY(two.claim());
    }

    void theKeyIsFreeOnceTheFirstHasGone()
    {
        QTemporaryDir dir;
        {
            SingleInstance first(QStringLiteral("k"), dir.path());
            QVERIFY(first.claim());
        }
        SingleInstance next(QStringLiteral("k"), dir.path());
        QVERIFY(next.claim());
    }

    void aCopyThatDiedDoesNotLockLeolinkOut()
    {
        // What a crash leaves: a lock file naming a process that is gone, and
        // the socket file. A child that has exited gives a pid that is free.
        QTemporaryDir dir;
        QProcess child;
        child.start(QStringLiteral("true"), {});
        QVERIFY(child.waitForStarted(5000));
        const qint64 deadPid = child.processId();
        QVERIFY(child.waitForFinished(5000));
        QFile lock(dir.filePath(QStringLiteral("k.lock")));
        QVERIFY(lock.open(QIODevice::WriteOnly));
        lock.write(QByteArray::number(deadPid) + "\nleolink\n" + QSysInfo::machineHostName().toUtf8() + "\n");
        lock.close();
        QFile sock(dir.filePath(QStringLiteral("k.sock")));
        QVERIFY(sock.open(QIODevice::WriteOnly));
        sock.close();

        SingleInstance next(QStringLiteral("k"), dir.path());
        QVERIFY(next.claim());
        QSignalSpy shown(&next, &SingleInstance::activationRequested);
        SingleInstance second(QStringLiteral("k"), dir.path());
        QVERIFY(!second.claim());
        QVERIFY(shown.wait(3000));
    }
};

QTEST_MAIN(TestSingleInstance)
#include "tst_singleinstance.moc"
