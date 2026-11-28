#pragma once

#include <QJsonValue>
#include <QString>

namespace panbooru::core
{

/// Decodes the flattened `devalue` format (npm `devalue`, `stringify`/`parse`), used by
/// SvelteKit page data (`__data.json`) and by the web client's workspace checkpoints.
///
/// `flat` is the top-level JSON array (or a bare negative-number sentinel).
/// Mapping to JSON: Date -> epoch milliseconds, Set -> array, Map -> object (keys stringified),
/// BigInt -> string, RegExp -> string, URL -> string, undefined/holes -> omitted from objects and
/// null in arrays, NaN/Infinity -> null. Returns `ok=false` on malformed input or cycles.
struct DevalueResult {
    bool ok = false;
    QJsonValue value;
    QString error;
};

DevalueResult devalueUnflatten(const QJsonValue &flat);
DevalueResult devalueParse(const QByteArray &text);

/// Encodes plain JSON-like data the way npm `devalue.stringify` does: a flat array where every
/// object, array and distinct primitive value gets one slot (indices are assigned depth first,
/// parents before children; equal strings, numbers, booleans and null share a slot; objects and
/// arrays never do). `undefined` is the sentinel -1, `-0` is -6. A bare sentinel is returned as
/// its number. Object keys are written in QJsonObject order (sorted), which matches JavaScript
/// only for keys that are not integer-like and were inserted in sorted order.
QByteArray devalueStringify(const QJsonValue &value);
} // namespace panbooru::core
