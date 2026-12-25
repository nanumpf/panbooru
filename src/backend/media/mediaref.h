#pragma once

#include <QByteArray>
#include "core/sha.h"
#include <QCryptographicHash>
#include <QString>
#include <QUrl>

namespace panbooru::backend
{

/// Opaque `mediaRef` strings passed through QML (`Api.image("/api/media/" + ref + "?recipe=thumb")`).
/// QML treats them as opaque; only the backend resolves them (docs/NATIVE-PLAN.md N5).
///   "i:<itemId>"   a saved item: derivative/original served from disk
///   "c:<itemId>"   the small cover preview kept for an item that may have left the library
///   "r:<hash>"     an unsaved remote post asset: 32 hex digits of SHA-256 over the URL. The URL
///                  lives in RemoteMedia (backend/media/remotemedia.h), never in QML.
/// Older checkpoints may still hold "r:<base64url(url)>"; those parse with `url` set.
/// Remote refs are only ever fetched through SafeFetcher (policy-checked).
struct MediaRef {
    enum class Kind { Invalid, Item, Cover, Remote } kind = Kind::Invalid;
    QString itemId;
    QUrl url; ///< Only for legacy remote refs; otherwise ask RemoteMedia.

    static QString item(const QString &itemId) { return QStringLiteral("i:") + itemId; }
    static QString cover(const QString &itemId) { return QStringLiteral("c:") + itemId; }
    static QString remote(const QUrl &url)
    {
        return QStringLiteral("r:") +
               QString::fromLatin1(
                   panbooru::core::sha256(url.toEncoded()).toHex().left(32));
    }
    static bool isHash(QStringView s)
    {
        if (s.size() != 32)
            return false;
        for (QChar c : s)
            if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) ||
                  (c >= QLatin1Char('a') && c <= QLatin1Char('f'))))
                return false;
        return true;
    }
    static MediaRef parse(const QString &ref)
    {
        MediaRef out;
        if (ref.startsWith(QLatin1String("i:")) && ref.size() > 2) {
            out.kind = Kind::Item;
            out.itemId = ref.mid(2);
        } else if (ref.startsWith(QLatin1String("c:")) && ref.size() > 2) {
            out.kind = Kind::Cover;
            out.itemId = ref.mid(2);
        } else if (ref.startsWith(QLatin1String("r:")) && isHash(QStringView(ref).mid(2))) {
            out.kind = Kind::Remote; // URL in RemoteMedia
        } else if (ref.startsWith(QLatin1String("r:")) && ref.size() > 2) {
            const QByteArray raw = QByteArray::fromBase64(
                ref.mid(2).toLatin1(), QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
            out.url = QUrl::fromEncoded(raw);
            if (out.url.isValid() && out.url.scheme() == QLatin1String("https"))
                out.kind = Kind::Remote;
            else
                out.url.clear();
        }
        return out;
    }
};

} // namespace panbooru::backend
