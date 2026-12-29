#include "EventLog.h"

#include "DetectionKind.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextStream>
#include <QUuid>

namespace leolink {

namespace {

/// With the offset from UTC: in autumn there is an hour that comes twice.
QString written(const QDateTime &when)
{
    return when.toOffsetFromUtc(when.offsetFromUtc()).toString(Qt::ISODate);
}

/// Lines from before that have no offset, and are in local time.
QDateTime readTime(const QJsonValue &value)
{
    return QDateTime::fromString(value.toString(), Qt::ISODate).toLocalTime();
}

QJsonObject toJson(const EventEntry &e)
{
    QJsonObject o;
    o[QStringLiteral("time")] = written(e.time);
    if (e.end.isValid())
        o[QStringLiteral("end")] = written(e.end);
    o[QStringLiteral("cameraId")] = e.cameraId;
    o[QStringLiteral("cameraName")] = e.cameraName;
    o[QStringLiteral("type")] = e.type;
    o[QStringLiteral("message")] = e.message;
    o[QStringLiteral("videoPath")] = e.videoPath;
    o[QStringLiteral("imagePath")] = e.imagePath;
    if (!e.id.isEmpty())
        o[QStringLiteral("id")] = e.id;
    if (!e.kinds.isEmpty())
        o[QStringLiteral("kinds")] = QJsonArray::fromStringList(e.kinds);
    return o;
}

EventEntry fromJson(const QJsonObject &o)
{
    EventEntry e;
    e.time = readTime(o.value(QStringLiteral("time")));
    e.end = readTime(o.value(QStringLiteral("end")));
    e.cameraId = o.value(QStringLiteral("cameraId")).toString();
    e.cameraName = o.value(QStringLiteral("cameraName")).toString();
    e.type = o.value(QStringLiteral("type")).toString();
    e.message = o.value(QStringLiteral("message")).toString();
    e.videoPath = o.value(QStringLiteral("videoPath")).toString();
    e.imagePath = o.value(QStringLiteral("imagePath")).toString();
    e.id = o.value(QStringLiteral("id")).toString();
    const QJsonArray kinds = o.value(QStringLiteral("kinds")).toArray();
    for (const QJsonValue &kind : kinds)
        e.kinds << kind.toString();
    return e;
}

} // namespace

EventLog::EventLog(QObject *parent) : QObject(parent) {}

EventLog::~EventLog()
{
    const QDateTime now = QDateTime::currentDateTime();
    for (EventEntry &entry : m_open) {
        entry.end = now;
        write(entry);
    }
}

QString EventLog::key(const QString &type, const QString &cameraId)
{
    return type + QLatin1Char('/') + cameraId;
}

void EventLog::note(const QString &type, const QString &cameraId, const QString &cameraName,
                    const QString &message, const QString &videoPath)
{
    EventEntry entry;
    entry.time = QDateTime::currentDateTime();
    entry.type = type;
    entry.cameraId = cameraId;
    entry.cameraName = cameraName;
    entry.message = message;
    entry.videoPath = videoPath;
    append(entry);
}

void EventLog::begin(EventEntry entry)
{
    finish(entry.type, entry.cameraId);   // never two; not expected
    if (!entry.time.isValid())
        entry.time = QDateTime::currentDateTime();
    entry.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_open.insert(key(entry.type, entry.cameraId), entry);
    append(entry);
}

bool EventLog::recognise(const QString &cameraId, const QStringList &kinds)
{
    const auto it = m_open.find(key(QStringLiteral("motion"), cameraId));
    if (it == m_open.end())
        return false;
    bool more = false;
    for (const QString &kind : kinds) {
        if (!it->kinds.contains(kind)) {
            it->kinds << kind;
            more = true;
        }
    }
    if (more) {
        it->message = detectionMessage(it->kinds);
        update(EventEntry(*it));   // a copy: a listener may end the event
    }
    return more;
}

void EventLog::finish(const QString &type, const QString &cameraId)
{
    const auto it = m_open.find(key(type, cameraId));
    if (it == m_open.end())
        return;
    EventEntry entry = *it;
    m_open.erase(it);
    entry.end = QDateTime::currentDateTime();
    update(entry);
}

const EventEntry *EventLog::open(const QString &type, const QString &cameraId) const
{
    const auto it = m_open.constFind(key(type, cameraId));
    return it == m_open.constEnd() ? nullptr : &*it;
}

QString EventLog::path()
{
    const QString dir =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return dir + QStringLiteral("/events.jsonl");
}

void EventLog::append(const EventEntry &entry)
{
    if (write(entry))
        emit appended(entry);
}

void EventLog::update(const EventEntry &entry)
{
    if (write(entry))
        emit updated(entry);
}

bool EventLog::write(const EventEntry &entry)
{
    const QString file = path();
    QDir().mkpath(QFileInfo(file).absolutePath());

    QFile out(file);
    if (!out.open(QIODevice::ReadWrite | QIODevice::Append | QIODevice::Text))
        return false;
    // After a line cut short by a crash, on a line of its own: joined to the
    // half one, this event would be lost with it.
    if (out.size() > 0 && out.seek(out.size() - 1) && out.read(1) != "\n")
        out.write("\n");
    out.write(QJsonDocument(toJson(entry)).toJson(QJsonDocument::Compact));
    out.write("\n");
    out.close();
    return true;
}

QList<EventEntry> EventLog::read(const QString &cameraId, int limit) const
{
    QList<EventEntry> entries;

    QFile in(path());
    if (!in.open(QIODevice::ReadOnly | QIODevice::Text))
        return entries;

    QHash<QString, qsizetype> places;   // where each id is in the list
    QTextStream stream(&in);
    while (!stream.atEnd()) {
        const QString line = stream.readLine().trimmed();
        // Another camera's: seen without taking it apart, there are many.
        if (line.isEmpty() || !line.contains(cameraId))
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(line.toUtf8());
        if (!doc.isObject())
            continue;   // a partially written last line is not fatal
        const EventEntry e = fromJson(doc.object());
        if (!cameraId.isEmpty() && e.cameraId != cameraId)
            continue;
        if (!e.id.isEmpty()) {
            if (const auto known = places.constFind(e.id); known != places.constEnd()) {
                entries[*known] = e;
                continue;
            }
            places.insert(e.id, entries.size());
        }
        entries.append(e);
    }

    // Newest first, and only as many as asked for.
    std::reverse(entries.begin(), entries.end());
    if (limit > 0 && entries.size() > limit)
        entries = entries.mid(0, limit);
    return entries;
}

int EventLog::prune(int days)
{
    if (days <= 0)
        return 0;

    const QDateTime cutoff = QDateTime::currentDateTime().addDays(-days);
    QFile in(path());
    if (!in.open(QIODevice::ReadOnly | QIODevice::Text))
        return 0;

    QStringList keep;
    int removed = 0;
    QTextStream stream(&in);
    while (!stream.atEnd()) {
        const QString line = stream.readLine();
        const QJsonDocument doc = QJsonDocument::fromJson(line.trimmed().toUtf8());
        if (!doc.isObject())
            continue;
        if (fromJson(doc.object()).time >= cutoff)
            keep.append(line);
        else
            ++removed;
    }
    in.close();

    if (removed == 0)
        return 0;

    QSaveFile out(path());
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text))
        return 0;
    for (const QString &line : std::as_const(keep)) {
        out.write(line.toUtf8());
        out.write("\n");
    }
    out.commit();
    return removed;
}

void EventLog::clear()
{
    QFile::remove(path());
}

} // namespace leolink
