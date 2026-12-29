// What a camera says it recognised, in one vocabulary for every protocol.
#pragma once

#include <QString>
#include <QStringList>

namespace leolink {

/// The kinds leolink tells apart: "person", "vehicle", "animal", "face",
/// "package" and "visitor" (a doorbell pressed). These words are stored in the
/// event log and sent to webhooks, so they are not translated and not changed.
const QStringList &detectionKinds();

/// The kind behind a protocol's own word for what it saw — Baichuan's
/// "people", ONVIF's "tns1:RuleEngine/MyRuleDetector/PeopleDetect/State" — or
/// empty for plain motion and for anything not known here.
QString detectionKind(const QString &reported);

/// What events are told apart by: "motion", "sound", then detectionKinds().
const QStringList &eventSorts();

/// One of eventSorts() for a person to read: "Person".
QString detectionName(const QString &kind);

/// What to say about an event: "Motion detected", or with `kinds` known,
/// "Detected: Person, Vehicle".
QString detectionMessage(const QStringList &kinds);

} // namespace leolink
