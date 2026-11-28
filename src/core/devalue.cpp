#include "core/devalue.h"

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <cmath>

#include "core/numberformat.h"

namespace panbooru::core
{

namespace
{

constexpr int kUndefined = -1;
constexpr int kHole = -2;

struct Decoder {
    QJsonArray values;
    QSet<int> active;
    QString error;

    bool isUndefined(int index) const { return index == kUndefined || index == kHole; }

    QJsonValue hydrate(int index)
    {
        if (index < 0)
            return QJsonValue(QJsonValue::Null); // undefined, hole, NaN, +-Infinity, -0 -> null
        if (index >= values.size()) {
            error = QStringLiteral("index %1 out of range").arg(index);
            return {};
        }
        if (active.contains(index)) {
            error = QStringLiteral("cycle at %1").arg(index);
            return {};
        }
        const QJsonValue raw = values.at(index);
        if (!raw.isArray() && !raw.isObject())
            return raw;
        active.insert(index);
        QJsonValue out = raw.isObject() ? object(raw.toObject()) : array(raw.toArray());
        active.remove(index);
        return out;
    }

    QJsonValue object(const QJsonObject &raw)
    {
        QJsonObject out;
        for (auto it = raw.begin(); it != raw.end(); ++it) {
            const int child = it.value().toInt();
            if (isUndefined(child))
                continue;
            out.insert(it.key(), hydrate(child));
        }
        return out;
    }

    QJsonValue array(const QJsonArray &raw)
    {
        if (!raw.isEmpty() && raw.first().isString()) {
            const QString type = raw.first().toString();
            if (type == QLatin1String("Date")) {
                const auto date = QDateTime::fromString(raw.at(1).toString(), Qt::ISODateWithMs);
                return date.isValid() ? QJsonValue(double(date.toMSecsSinceEpoch()))
                                      : QJsonValue(QJsonValue::Null);
            }
            if (type == QLatin1String("Set")) {
                QJsonArray out;
                for (qsizetype i = 1; i < raw.size(); ++i)
                    out.append(hydrate(raw.at(i).toInt()));
                return out;
            }
            if (type == QLatin1String("Map")) {
                QJsonObject out;
                for (qsizetype i = 1; i + 1 < raw.size(); i += 2) {
                    const QJsonValue key = hydrate(raw.at(i).toInt());
                    const QString name =
                        key.isString() ? key.toString() : QString::number(key.toDouble(), 'g', 17);
                    out.insert(name, hydrate(raw.at(i + 1).toInt()));
                }
                return out;
            }
            if (type == QLatin1String("null")) { // null-prototype object: key, value pairs
                QJsonObject out;
                for (qsizetype i = 1; i + 1 < raw.size(); i += 2)
                    if (!isUndefined(raw.at(i + 1).toInt()))
                        out.insert(raw.at(i).toString(), hydrate(raw.at(i + 1).toInt()));
                return out;
            }
            if (type == QLatin1String("Object"))
                return raw.at(1);
            if (type == QLatin1String("RegExp") || type == QLatin1String("BigInt") ||
                type == QLatin1String("URL") || type == QLatin1String("URLSearchParams"))
                return raw.at(1).toString();
            error = QStringLiteral("unsupported devalue type %1").arg(type);
            return {};
        }
        QJsonArray out;
        for (const auto &child : raw)
            out.append(hydrate(child.toInt()));
        return out;
    }
};

} // namespace

DevalueResult devalueUnflatten(const QJsonValue &flat)
{
    DevalueResult result;
    if (flat.isDouble()) { // bare sentinel such as -1 (undefined)
        result.ok = true;
        result.value = QJsonValue(QJsonValue::Null);
        return result;
    }
    if (!flat.isArray() || flat.toArray().isEmpty()) {
        result.error = QStringLiteral("expected a non-empty array");
        return result;
    }
    Decoder decoder;
    decoder.values = flat.toArray();
    result.value = decoder.hydrate(0);
    result.error = decoder.error;
    result.ok = decoder.error.isEmpty();
    return result;
}

DevalueResult devalueParse(const QByteArray &text)
{
    QJsonParseError error{};
    // QJsonDocument only accepts objects/arrays at top level, which devalue always produces
    // except for bare sentinels.
    const QByteArray trimmed = text.trimmed();
    bool isNumber = false;
    const int sentinel = trimmed.toInt(&isNumber);
    if (isNumber)
        return devalueUnflatten(QJsonValue(sentinel));
    const QJsonDocument doc = QJsonDocument::fromJson(trimmed, &error);
    if (error.error != QJsonParseError::NoError) {
        DevalueResult result;
        result.error = error.errorString();
        return result;
    }
    return devalueUnflatten(doc.array());
}

namespace
{

constexpr int kNegativeZero = -6;

QByteArray stringifyString(const QString &text)
{
    QString out;
    out.reserve(text.size() + 2);
    out += QLatin1Char('"');
    for (const QChar ch : text) {
        switch (ch.unicode()) {
        case '"':
            out += QStringLiteral("\\\"");
            break;
        case '<':
            out += QStringLiteral("\\u003C");
            break;
        case '\\':
            out += QStringLiteral("\\\\");
            break;
        case '\n':
            out += QStringLiteral("\\n");
            break;
        case '\r':
            out += QStringLiteral("\\r");
            break;
        case '\t':
            out += QStringLiteral("\\t");
            break;
        case '\b':
            out += QStringLiteral("\\b");
            break;
        case '\f':
            out += QStringLiteral("\\f");
            break;
        case 0x2028:
            out += QStringLiteral("\\u2028");
            break;
        case 0x2029:
            out += QStringLiteral("\\u2029");
            break;
        default:
            if (ch.unicode() < 0x20)
                out += QStringLiteral("\\u%1").arg(int(ch.unicode()), 4, 16, QLatin1Char('0'));
            else
                out += ch;
        }
    }
    out += QLatin1Char('"');
    return out.toUtf8();
}

struct Encoder {
    QList<QByteArray> entries;
    QHash<QString, int> primitives;

    int flatten(const QJsonValue &thing)
    {
        if (thing.isUndefined())
            return -1;
        QString key;
        QByteArray primitive;
        if (thing.isDouble()) {
            const double number = thing.toDouble();
            if (std::isnan(number))
                return -3;
            if (std::isinf(number))
                return number > 0 ? -4 : -5;
            if (number == 0 && std::signbit(number))
                return kNegativeZero;
            primitive = jsNumberString(number).toLatin1();
            key = QStringLiteral("n:") + QString::fromLatin1(primitive);
        } else if (thing.isString()) {
            key = QStringLiteral("s:") + thing.toString();
            primitive = stringifyString(thing.toString());
        } else if (thing.isBool()) {
            primitive = thing.toBool() ? "true" : "false";
            key = QStringLiteral("b:") + QString::fromLatin1(primitive);
        } else if (thing.isNull()) {
            primitive = "null";
            key = QStringLiteral("null");
        }
        if (!key.isEmpty()) {
            const auto found = primitives.constFind(key);
            if (found != primitives.constEnd())
                return found.value();
            const int index = int(entries.size());
            entries.append(primitive);
            primitives.insert(key, index);
            return index;
        }
        const int index = int(entries.size());
        entries.append(QByteArray());
        QByteArray text;
        if (thing.isArray()) {
            text = "[";
            const QJsonArray array = thing.toArray();
            for (qsizetype i = 0; i < array.size(); ++i) {
                if (i > 0)
                    text += ',';
                text += QByteArray::number(flatten(array.at(i)));
            }
            text += ']';
        } else {
            text = "{";
            const QJsonObject object = thing.toObject();
            bool started = false;
            for (auto it = object.begin(); it != object.end(); ++it) {
                if (started)
                    text += ',';
                started = true;
                text += stringifyString(it.key()) + ':' + QByteArray::number(flatten(it.value()));
            }
            text += '}';
        }
        entries[index] = text;
        return index;
    }
};

} // namespace

QByteArray devalueStringify(const QJsonValue &value)
{
    Encoder encoder;
    const int index = encoder.flatten(value);
    if (index < 0)
        return QByteArray::number(index);
    return "[" + encoder.entries.join(',') + "]";
}

} // namespace panbooru::core
