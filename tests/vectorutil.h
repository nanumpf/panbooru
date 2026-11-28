#pragma once

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QtTest>

namespace vectors
{

inline QJsonObject load(const QString &name)
{
    QFile file(QStringLiteral(VECTORS_DIR "/") + name + QStringLiteral(".json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

inline QStringList strings(const QJsonValue &value)
{
    QStringList list;
    for (const QJsonValue &item : value.toArray())
        list.append(item.toString());
    return list;
}

/// Compare two JSON values and report both as compact text on mismatch.
inline bool same(const QJsonValue &actual, const QJsonValue &expected, QString *message = nullptr)
{
    const auto text = [](const QJsonValue &value) {
        QJsonDocument doc;
        if (value.isObject())
            doc = QJsonDocument(value.toObject());
        else if (value.isArray())
            doc = QJsonDocument(value.toArray());
        else
            return QString::fromUtf8(
                QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact));
        return QString::fromUtf8(doc.toJson(QJsonDocument::Compact));
    };
    if (actual == expected)
        return true;
    if (message)
        *message = QStringLiteral("actual:   %1\nexpected: %2").arg(text(actual), text(expected));
    return false;
}

} // namespace vectors

#define VERIFY_SAME(actual, expected)                                                              \
    do {                                                                                           \
        QString message_;                                                                          \
        if (!vectors::same((actual), (expected), &message_))                                       \
            QFAIL(qPrintable(message_));                                                           \
    } while (false)
