#include "Keyring.h"

#include "Log.h"

#ifdef LEOLINK_HAVE_KEYCHAIN
#include <qt6keychain/keychain.h>

#include <QEventLoop>
#include <QTimer>
#endif

#include <QHash>
#include <QStringList>

namespace leolink {

namespace {

#ifdef LEOLINK_HAVE_KEYCHAIN
/// What the entries are filed under in the keyring.
const QString kService = QStringLiteral("leolink");

/// Long enough for a keyring that has to ask the user to unlock, short enough
/// that a broken one does not hold a stream start for ever.
constexpr int kTimeoutMs = 20000;

int &timeoutMs()
{
    static int ms = kTimeoutMs;
    return ms;
}

/// One job, owned here until the wait for it is given up. The keyring's answer
/// may still come after that — D-Bus itself waits 25 s, and an unlock prompt
/// as long as the user takes — and it is delivered to the job. A job on the
/// stack was gone by then, and leolink crashed in qtkeychain when the keyring
/// answered late; one given up on now deletes itself once it has its answer.
template <typename Job>
struct Pending
{
    explicit Pending(Job *j) : job(j) {}
    ~Pending()
    {
        if (!abandoned)
            delete job;
    }
    Pending(const Pending &) = delete;
    Pending &operator=(const Pending &) = delete;

    Job *job;
    bool abandoned = false;
};

/// Runs one job and waits for it. Returns false if it failed or timed out;
/// after a time-out `pending.abandoned` is set and the job must not be used.
template <typename Job>
bool runJob(Pending<Job> &pending, QString *error)
{
    Job *job = pending.job;
    QEventLoop loop;
    bool timedOut = false;

    QObject::connect(job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(timeoutMs(), &loop, [&loop, &timedOut] {
        timedOut = true;
        loop.quit();
    });

    job->setAutoDelete(false);
    job->start();
    loop.exec();

    if (timedOut) {
        job->setAutoDelete(true);
        pending.abandoned = true;
        if (error)
            *error = QObject::tr("The keyring did not answer.");
        return false;
    }
    if (job->error() != QKeychain::NoError) {
        if (error)
            *error = job->errorString();
        return false;
    }
    return true;
}
#endif

/// The stand-in a test can ask for: entries kept in memory, nothing sent to
/// the desktop. Null unless a test switched it on.
QHash<QString, QString> *&memory()
{
    static QHash<QString, QString> *store = nullptr;
    return store;
}

QStringList &refusedReads()
{
    static QStringList keys;
    return keys;
}

} // namespace

namespace Keyring {

void setTimeoutForTests(int ms)
{
#ifdef LEOLINK_HAVE_KEYCHAIN
    timeoutMs() = ms > 0 ? ms : kTimeoutMs;
#else
    Q_UNUSED(ms);
#endif
}

void useMemoryForTests(bool on)
{
    delete memory();
    memory() = on ? new QHash<QString, QString> : nullptr;
    refusedReads().clear();
}

void refuseReadForTests(const QString &key)
{
    refusedReads().append(key);
}

bool compiledIn()
{
#ifdef LEOLINK_HAVE_KEYCHAIN
    return true;
#else
    return false;
#endif
}

bool available()
{
#ifdef LEOLINK_HAVE_KEYCHAIN
    // Asked by reading an entry that is not expected to exist. A keyring that
    // is there answers "no such entry"; one that is not there, or is locked
    // with nobody to unlock it, says so differently — and that difference is
    // the whole question. One that does not answer at all is not available.
    Pending<QKeychain::ReadPasswordJob> pending(new QKeychain::ReadPasswordJob(kService));
    pending.job->setKey(QStringLiteral("leolink-probe"));
    QString why;
    const bool ok = runJob(pending, &why) ||
                    (!pending.abandoned && pending.job->error() == QKeychain::EntryNotFound);
    if (!ok) {
        LEO_DEBUG(App, QString(),
                  QStringLiteral("No keyring available: %1").arg(why));
    }
    return ok;
#else
    return false;
#endif
}

QString read(const QString &key, QString *error)
{
    if (memory()) {
        if (refusedReads().contains(key)) {
            if (error)
                *error = QStringLiteral("refused (test)");
            return {};
        }
        return memory()->value(key);
    }
#ifdef LEOLINK_HAVE_KEYCHAIN
    Pending<QKeychain::ReadPasswordJob> pending(new QKeychain::ReadPasswordJob(kService));
    pending.job->setKey(key);
    if (!runJob(pending, error)) {
        // An entry that is not there is not a failure to report: a camera that
        // has never had a password saved is an ordinary state.
        if (!pending.abandoned && pending.job->error() == QKeychain::EntryNotFound && error)
            error->clear();
        return {};
    }
    return pending.job->textData();
#else
    Q_UNUSED(key);
    if (error)
        *error = QObject::tr("This build has no keyring support.");
    return {};
#endif
}

bool write(const QString &key, const QString &secret, QString *error)
{
    if (memory()) {
        memory()->insert(key, secret);
        return true;
    }
#ifdef LEOLINK_HAVE_KEYCHAIN
    Pending<QKeychain::WritePasswordJob> pending(new QKeychain::WritePasswordJob(kService));
    pending.job->setKey(key);
    pending.job->setTextData(secret);
    return runJob(pending, error);
#else
    Q_UNUSED(key);
    Q_UNUSED(secret);
    if (error)
        *error = QObject::tr("This build has no keyring support.");
    return false;
#endif
}

bool remove(const QString &key, QString *error)
{
    if (memory()) {
        memory()->remove(key);
        return true;
    }
#ifdef LEOLINK_HAVE_KEYCHAIN
    Pending<QKeychain::DeletePasswordJob> pending(new QKeychain::DeletePasswordJob(kService));
    pending.job->setKey(key);
    if (runJob(pending, error))
        return true;
    if (!pending.abandoned && pending.job->error() == QKeychain::EntryNotFound) {
        if (error)
            error->clear();
        return true;
    }
    return false;
#else
    Q_UNUSED(key);
    if (error)
        *error = QObject::tr("This build has no keyring support.");
    return false;
#endif
}

QString keyForCamera(const QString &cameraId)
{
    return QStringLiteral("camera/%1").arg(cameraId);
}

} // namespace Keyring
} // namespace leolink
