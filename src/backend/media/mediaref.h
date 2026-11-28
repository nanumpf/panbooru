#pragma once

#include <QByteArray>
#include <QString>
#include <QUrl>

namespace panbooru::backend
{

/// Opaque `mediaRef` strings passed through QML (`Api.image("/api/media/" + ref + "?recipe=thumb")`).
/// QML treats them as opaque; only the backend decodes them (docs/NATIVE-PLAN.md N5).
///   "i:<itemId>"             a saved item: derivative/original served from disk
///   "r:<base64url(url)>"     an unsaved remote post asset (preview/sample/file URL)
/// Remote refs are only ever resolved through SafeFetcher (policy-checked).
struct MediaRef {
    enum class Kind { Invalid, Item, Remote } kind = Kind::Invalid;
    QString itemId;
    QUrl url;

    static QString item(const QString &itemId) { return QStringLiteral("i:") + itemId; }
    static QString remote(const QUrl &url)
    {
        return QStringLiteral("r:") +
               QString::fromLatin1(url.toEncoded().toBase64(QByteArray::Base64UrlEncoding |
                                                            QByteArray::OmitTrailingEquals));
    }
    static MediaRef parse(const QString &ref)
    {
        MediaRef out;
        if (ref.startsWith(QLatin1String("i:")) && ref.size() > 2) {
            out.kind = Kind::Item;
            out.itemId = ref.mid(2);
        } else if (ref.startsWith(QLatin1String("r:")) && ref.size() > 2) {
            const QByteArray raw = QByteArray::fromBase64(
                ref.mid(2).toLatin1(), QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
            out.url = QUrl::fromEncoded(raw);
            if (out.url.isValid())
                out.kind = Kind::Remote;
        }
        return out;
    }
};

} // namespace panbooru::backend
