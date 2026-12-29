#include "DetectionKind.h"

#include <QCoreApplication>
#include <QList>
#include <QPair>

namespace leolink {

const QStringList &detectionKinds()
{
    static const QStringList kinds{
        QStringLiteral("person"),  QStringLiteral("vehicle"), QStringLiteral("animal"),
        QStringLiteral("face"),    QStringLiteral("package"), QStringLiteral("visitor")};
    return kinds;
}

const QStringList &eventSorts()
{
    static const QStringList sorts =
        QStringList{QStringLiteral("motion"), QStringLiteral("sound")} + detectionKinds();
    return sorts;
}

QString detectionKind(const QString &reported)
{
    // Baichuan's whole word, or the rule's name inside an ONVIF topic, which
    // is a path: compared by its parts, so that a prefix or a namespace that
    // happens to hold one of these words is not taken for it.
    static const QList<QPair<QString, QString>> words{
        {QStringLiteral("people"), QStringLiteral("person")},
        {QStringLiteral("peopledetect"), QStringLiteral("person")},
        {QStringLiteral("vehicle"), QStringLiteral("vehicle")},
        {QStringLiteral("vehicledetect"), QStringLiteral("vehicle")},
        {QStringLiteral("dog_cat"), QStringLiteral("animal")},
        {QStringLiteral("dogcatdetect"), QStringLiteral("animal")},
        {QStringLiteral("face"), QStringLiteral("face")},
        {QStringLiteral("facedetect"), QStringLiteral("face")},
        {QStringLiteral("package"), QStringLiteral("package")},
        {QStringLiteral("packagedetect"), QStringLiteral("package")},
        {QStringLiteral("visitor"), QStringLiteral("visitor")},
    };
    const QStringList parts = reported.toLower().split(QLatin1Char('/'));
    for (const QString &part : parts) {
        for (const auto &[word, kind] : words) {
            if (part.trimmed() == word)
                return kind;
        }
    }
    return {};
}

QString detectionName(const QString &kind)
{
    const auto tr = [](const char *text) {
        return QCoreApplication::translate("Detection", text);
    };
    if (kind == QLatin1String("person"))
        return tr(QT_TRANSLATE_NOOP("Detection", "Person"));
    if (kind == QLatin1String("vehicle"))
        return tr(QT_TRANSLATE_NOOP("Detection", "Vehicle"));
    if (kind == QLatin1String("animal"))
        return tr(QT_TRANSLATE_NOOP("Detection", "Animal"));
    if (kind == QLatin1String("face"))
        return tr(QT_TRANSLATE_NOOP("Detection", "Face"));
    if (kind == QLatin1String("package"))
        return tr(QT_TRANSLATE_NOOP("Detection", "Package"));
    if (kind == QLatin1String("visitor"))
        return tr(QT_TRANSLATE_NOOP("Detection", "Visitor"));
    if (kind == QLatin1String("motion"))
        return tr(QT_TRANSLATE_NOOP("Detection", "Motion"));
    if (kind == QLatin1String("sound"))
        return tr(QT_TRANSLATE_NOOP("Detection", "Sound"));
    return kind;   // from a newer leolink's log
}

QString detectionMessage(const QStringList &kinds)
{
    if (kinds.isEmpty())
        return QCoreApplication::translate("Detection", "Motion detected");
    QStringList names;
    for (const QString &kind : kinds)
        names << detectionName(kind);
    return QCoreApplication::translate("Detection", "Detected: %1")
        .arg(names.join(QStringLiteral(", ")));
}

} // namespace leolink
