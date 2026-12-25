#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <functional>

namespace panbooru::backend
{

class Backend;

/// What SauceNAO answered. Everything known about its reply format is in this file; what was seen
/// on the real service and what is only documented stands in
/// docs/superpowers/specs/2026-12-22-find-on-gelbooru-design.md.
struct SauceNaoReply {
    enum class Outcome {
        Ok,
        KeyRefused,
        ShortLimit, ///< the 30 second limit
        DailyLimit,
        Unreachable ///< network, a bot check, an unreadable reply
    };
    struct Match {
        QString postId; ///< on Gelbooru
        double similarity = 0;
    };
    Outcome outcome = Outcome::Unreachable;
    QList<Match> matches; ///< best first; none under the similarity the reply calls its minimum
    int dailyLeft = -1;   ///< searches left today, -1 when the reply doesn't say
    qint64 waitMs = 0;    ///< ShortLimit: how long until the next search
};

SauceNaoReply parseSauceNao(int httpStatus, const QByteArray &body);

/// Asks SauceNAO about its Gelbooru index, through `Backend::fetcher()`. Never repeats a request
/// on its own. Logs nothing of the key, the image or the reply.
class SauceNaoClient : public QObject
{
    Q_OBJECT
public:
    explicit SauceNaoClient(Backend &backend, QObject *parent = nullptr);

    /// Printable ASCII without spaces, at most 256 characters: it can stand in the form.
    static bool isKey(const QString &key);

    using Done = std::function<void(SauceNaoReply)>;
    /// Sends one search. `done` runs on `context`'s thread; not after the returned function was
    /// called, which also stops the upload.
    std::function<void()> search(const QByteArray &jpeg, const QString &key, QObject *context,
                                 Done done);

    /// The multipart form: the fields and the image under a fixed name.
    static QByteArray form(const QByteArray &jpeg, const QString &key, const QByteArray &boundary);

private:
    Backend &m_backend;
    /// The last limit or failure and its end: the fetcher answers by itself for a while after
    /// one, without a body that says which it was.
    SauceNaoReply::Outcome m_refusal = SauceNaoReply::Outcome::Unreachable;
    qint64 m_shortUntilMs = 0;
};

} // namespace panbooru::backend
