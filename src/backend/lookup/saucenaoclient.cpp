#include "saucenaoclient.h"

#include "backend/backend.h"
#include "backend/net/destinationpolicy.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <algorithm>
#include <memory>

namespace panbooru::backend
{

namespace
{
constexpr qint64 kReplyCap = 1024 * 1024;
constexpr qint64 kShortWindowMs = 30'000;

/// Numbers come as numbers or as strings, differently per field.
double number(const QJsonValue &value, double fallback)
{
    if (value.isDouble())
        return value.toDouble();
    bool ok = false;
    const double n = value.toString().toDouble(&ok);
    return ok ? n : fallback;
}

QString postIdOf(const QJsonObject &data)
{
    const qint64 id = qint64(number(data.value(QLatin1String("gelbooru_id")), 0));
    if (id > 0)
        return QString::number(id);
    for (const QJsonValue &v : data.value(QLatin1String("ext_urls")).toArray()) {
        const QUrl url(v.toString());
        if (url.host() != QLatin1String("gelbooru.com"))
            continue;
        const QUrlQuery query(url);
        const qint64 linked = query.queryItemValue(QStringLiteral("id")).toLongLong();
        if (query.queryItemValue(QStringLiteral("page")) == QLatin1String("post") && linked > 0)
            return QString::number(linked);
    }
    return {};
}
} // namespace

SauceNaoReply parseSauceNao(int httpStatus, const QByteArray &body)
{
    using Outcome = SauceNaoReply::Outcome;
    SauceNaoReply out;
    const QJsonObject root = QJsonDocument::fromJson(body).object();
    if (!root.value(QLatin1String("header")).isObject())
        return out; // a bot check, an error page, a cut reply
    const QJsonObject header = root.value(QLatin1String("header")).toObject();
    const QString message = header.value(QLatin1String("message")).toString().toLower();
    const double status = number(header.value(QLatin1String("status")), 0);
    const double left = number(header.value(QLatin1String("long_remaining")), -1);
    out.dailyLeft = left >= 0 ? int(std::min(left, 1e9)) : -1;

    if (httpStatus == 429 || (status < 0 && (message.contains(QLatin1String("limit exceeded")) ||
                                             message.contains(QLatin1String("rate too high"))))) {
        const bool daily = message.contains(QLatin1String("daily")) ||
                           message.contains(QLatin1String("24 hour")) || out.dailyLeft == 0;
        out.outcome = daily ? Outcome::DailyLimit : Outcome::ShortLimit;
        if (daily)
            out.dailyLeft = 0;
        else
            out.waitMs = kShortWindowMs;
        return out;
    }
    if ((httpStatus == 401 || httpStatus == 403) && status < 0) {
        out.outcome = Outcome::KeyRefused;
        return out;
    }
    if (httpStatus != 200 || status < 0)
        return out;

    const double minimum = number(header.value(QLatin1String("minimum_similarity")), 0);
    const QJsonArray results = root.value(QLatin1String("results")).toArray();
    if (status > 0 && results.isEmpty())
        return out; // its index failed: this is no "nothing found"
    for (const QJsonValue &v : results) {
        const QJsonObject result = v.toObject();
        const double similarity = number(
            result.value(QLatin1String("header")).toObject().value(QLatin1String("similarity")), 0);
        const QString id = postIdOf(result.value(QLatin1String("data")).toObject());
        if (!id.isEmpty() && similarity >= minimum)
            out.matches.append({id, similarity});
    }
    std::stable_sort(out.matches.begin(), out.matches.end(),
                     [](const auto &a, const auto &b) { return a.similarity > b.similarity; });
    QStringList seen;
    out.matches.removeIf([&](const SauceNaoReply::Match &m) {
        if (seen.contains(m.postId))
            return true;
        seen.append(m.postId);
        return false;
    });
    out.outcome = Outcome::Ok;
    return out;
}

SauceNaoClient::SauceNaoClient(Backend &backend, QObject *parent)
    : QObject(parent), m_backend(backend)
{
}

bool SauceNaoClient::isKey(const QString &key)
{
    return !key.isEmpty() && key.size() <= 256 &&
           std::all_of(key.begin(), key.end(), [](QChar c) {
               return c.unicode() > 0x20 && c.unicode() < 0x7f;
           });
}

QByteArray SauceNaoClient::form(const QByteArray &jpeg, const QString &key,
                                const QByteArray &boundary)
{
    QByteArray out;
    const auto field = [&](const char *name, const QByteArray &value) {
        out += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + name +
               "\"\r\n\r\n" + value + "\r\n";
    };
    field("output_type", "2");
    field("api_key", key.toLatin1());
    field("dbmask", "16777216"); // index 25, Gelbooru
    field("numres", "4");
    field("hide", "0");
    out += "--" + boundary +
           "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"image.jpg\"\r\n"
           "Content-Type: image/jpeg\r\n\r\n" +
           jpeg + "\r\n--" + boundary + "--\r\n";
    return out;
}

std::function<void()> SauceNaoClient::search(const QByteArray &jpeg, const QString &key,
                                             QObject *context, Done done)
{
    auto stopped = std::make_shared<bool>(false);
    if (jpeg.isEmpty() || !isKey(key) || !m_backend.fetcher()) {
        QMetaObject::invokeMethod(context, [stopped, done] {
            if (!*stopped)
                done({});
        }, Qt::QueuedConnection);
        return [stopped] { *stopped = true; };
    }
    const QByteArray boundary = "----" + QUuid::createUuid().toByteArray(QUuid::Id128);
    const auto abort = m_backend.fetcher()->post(
        QUrl(kImageLookupUrl), FetchKind::ImageLookup, "multipart/form-data; boundary=" + boundary,
        form(jpeg, key, boundary), context,
        [self = QPointer<SauceNaoClient>(this), stopped, done](const FetchResult &r) {
            if (*stopped || !self)
                return;
            using Outcome = SauceNaoReply::Outcome;
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            if (r.errorCode == QLatin1String("RATE_LIMITED") && r.status < 500 &&
                r.body.isEmpty()) {
                SauceNaoReply again; // the fetcher still waits: nothing was sent
                again.outcome = self->m_refusal;
                if (again.outcome == Outcome::ShortLimit)
                    again.waitMs = std::max({r.retryAfterMs, self->m_shortUntilMs - now, qint64(1000)});
                if (again.outcome == Outcome::DailyLimit)
                    again.dailyLeft = 0;
                done(again);
                return;
            }
            // A failure without a reply has status 0 and no body: Unreachable.
            SauceNaoReply reply = parseSauceNao(r.status, r.body);
            if (reply.outcome == Outcome::ShortLimit) {
                reply.waitMs = std::max(reply.waitMs, r.retryAfterMs);
                self->m_shortUntilMs = now + reply.waitMs;
            }
            self->m_refusal = reply.outcome == Outcome::Ok ? Outcome::Unreachable : reply.outcome;
            done(reply);
        },
        kReplyCap);
    return [stopped, abort] {
        *stopped = true;
        abort();
    };
}

} // namespace panbooru::backend
