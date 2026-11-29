#include "sourcecontroller.h"

#include "backendaccess.h"
#include "core/posteddate.h"
#include "core/postedwindow.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

using panbooru::backend::Result;

namespace
{
constexpr int kRetryDelaysMs[] = {600, 1500};
} // namespace

SourceController::SourceController(QObject *parent) : QObject(parent)
{
    m_statusTimer.setInterval(1000);
    m_statusTimer.setSingleShot(true);
    connect(&m_statusTimer, &QTimer::timeout, this, &SourceController::refreshStatus);
}

int SourceController::begin()
{
    const int token = ++m_nextToken;
    m_active.insert(token);
    return token;
}

void SourceController::cancel(int token)
{
    m_active.remove(token);
    if (token == m_suggestToken)
        m_suggestToken = 0;
    if (token == m_matchToken)
        m_matchToken = 0;
}

// ---- search ---------------------------------------------------------------------------------

int SourceController::search(const QString &query, int page, const QVariant &ratings)
{
    const int token = begin();
    QJsonObject body{{"query", query}, {"page", page}};
    if (ratings.isValid() && !ratings.isNull()) {
        QJsonArray list;
        const QVariantList values = ratings.toList();
        for (const QVariant &r : values)
            list.append(r.toString().toLower());
        body.insert("ratings", list);
    }
    sendSearch(token, body, 0);
    return token;
}

void SourceController::sendSearch(int token, const QJsonObject &body, int attempt)
{
    panbooru::app::dispatch(
        this, "POST", "/api/source/gelbooru/search", body,
        [this, token, body, attempt](const Result &r) {
            if (!m_active.contains(token))
                return;
            const bool transient = !r.ok && (r.status == 0 || r.status >= 500);
            if (transient && attempt < int(std::size(kRetryDelaysMs))) {
                QTimer::singleShot(kRetryDelaysMs[attempt], this, [this, token, body, attempt]() {
                    if (m_active.contains(token))
                        sendSearch(token, body, attempt + 1);
                });
                return;
            }
            finish(token);
            if (!r.ok) {
                refreshStatus();
                emit searchFinished(token, false, {}, 0, r.message);
                return;
            }
            const QJsonObject data = r.data.toObject();
            emit searchFinished(token, true, data.value("posts").toArray().toVariantList(),
                                data.value("total").toDouble(0), QString());
        });
}

// ---- autocomplete ---------------------------------------------------------------------------

int SourceController::suggest(const QString &value)
{
    const int token = begin();
    m_suggestToken = token;
    QString last = value.section(QRegularExpression(QStringLiteral("\\s+")), -1);
    if (last.startsWith(QLatin1Char('-')))
        last.remove(0, 1);
    if (last.size() < 2) {
        // Answer asynchronously like every other call.
        QTimer::singleShot(0, this, [this, token]() {
            if (finish(token) && token == m_suggestToken)
                emit suggestionsReady(token, {});
        });
        return token;
    }
    panbooru::app::dispatch(
        this, "POST", "/api/source/gelbooru/autocomplete", QJsonObject{{"pattern", last}},
        [this, token](const Result &r) {
            if (!finish(token) || token != m_suggestToken || !r.ok)
                return;
            emit suggestionsReady(token, r.data.toObject().value("suggestions").toArray().toVariantList());
        });
    return token;
}

// ---- date bounds ----------------------------------------------------------------------------

int SourceController::dateBounds(const QString &from, const QString &to)
{
    const int token = begin();
    const QJsonObject body =
        QJsonDocument::fromJson(
            panbooru::core::dateBoundsRequestBody(from, to, panbooru::core::clientTimeZone()))
            .object();
    panbooru::app::dispatch(this, "POST", "/api/source/gelbooru/date-bounds", body,
                            [this, token](const Result &r) {
                                if (!finish(token))
                                    return;
                                QVariantMap bounds;
                                const QJsonObject d = r.data.toObject();
                                if (r.ok && d.value("fromId").isDouble())
                                    bounds.insert("fromId", d.value("fromId").toDouble());
                                if (r.ok && d.value("toId").isDouble())
                                    bounds.insert("toId", d.value("toId").toDouble());
                                emit dateBoundsFinished(token, r.ok && !r.data.isNull(), bounds);
                            });
    return token;
}

// ---- tags and posts -------------------------------------------------------------------------

int SourceController::lookupTags(const QStringList &names)
{
    const int token = begin();
    panbooru::app::dispatch(
        this, "POST", "/api/source/gelbooru/tags",
        QJsonObject{{"names", QJsonArray::fromStringList(names)}}, [this, token](const Result &r) {
            if (!finish(token))
                return;
            emit tagsFinished(token, r.ok, r.data.toObject().value("tags").toArray().toVariantList());
        });
    return token;
}

int SourceController::tagCategories(const QStringList &names, const QJSValue &callback)
{
    const int token = begin();
    QJSValue cb = callback;
    panbooru::app::dispatch(
        this, "POST", "/api/source/gelbooru/tags",
        QJsonObject{{"names", QJsonArray::fromStringList(names)}},
        [this, token, cb](const Result &r) mutable {
            if (!finish(token) || !cb.isCallable())
                return;
            QJSEngine *engine = qjsEngine(this);
            if (!engine)
                return;
            const QVariantList tags = r.data.toObject().value("tags").toArray().toVariantList();
            QVariantMap categories;
            for (const QVariant &t : tags) {
                const QVariantMap m = t.toMap();
                if (!m.value("name").toString().isEmpty() && !m.value("category").toString().isEmpty())
                    categories.insert(m.value("name").toString(), m.value("category"));
            }
            const QVariantMap out{{"ok", r.ok},
                                  {"status", r.status},
                                  {"categories", categories},
                                  {"tags", tags},
                                  {"data", QVariantMap{{"tags", tags}}}};
            const QJSValue result = cb.call({engine->toScriptValue(out)});
            if (result.isError())
                qWarning().noquote() << "tagCategories callback error:" << result.toString();
        });
    return token;
}

int SourceController::post(const QString &id)
{
    const int token = begin();
    panbooru::app::dispatch(
        this, "GET", "/api/source/gelbooru/posts/" + panbooru::app::encodeSegment(id),
        QJsonValue::Undefined, [this, token](const Result &r) {
            if (!finish(token))
                return;
            emit postFinished(token, r.ok, r.status,
                              r.ok ? r.data.toObject().value("post").toObject().toVariantMap()
                                   : QVariantMap());
        });
    return token;
}

// ---- rate limit -----------------------------------------------------------------------------

void SourceController::refreshStatus()
{
    if (m_statusInFlight)
        return;
    m_statusInFlight = true;
    panbooru::app::dispatch(this, "GET", "/api/source/gelbooru/status", QJsonValue::Undefined,
                            [this](const Result &r) {
                                m_statusInFlight = false;
                                if (!r.ok)
                                    return;
                                const QJsonObject o = r.data.toObject();
                                applyStatus(o.value("limited").toBool(),
                                            int(o.value("retryAfterMs").toDouble()),
                                            o.value("consecutiveFailures").toInt());
                            });
}

void SourceController::applyStatus(bool limited, int retryAfterMs, int failures)
{
    const bool changed =
        limited != m_limited || retryAfterMs != m_retryAfterMs || failures != m_failures;
    m_limited = limited;
    m_retryAfterMs = retryAfterMs;
    m_failures = failures;
    if (limited)
        m_statusTimer.start();
    else
        m_statusTimer.stop();
    if (changed)
        emit rateLimitChanged();
}

// ---- saved-search probe ---------------------------------------------------------------------

int SourceController::matchSaved(const QVariantMap &payload)
{
    const int token = begin();
    m_matchToken = token;
    panbooru::app::dispatch(
        this, "POST", "/api/library/saved-searches/match", QJsonObject::fromVariantMap(payload),
        [this, token](const Result &r) {
            if (!finish(token) || token != m_matchToken || !r.ok)
                return;
            const QJsonObject d = r.data.toObject();
            emit savedMatchFinished(token, true, r.data.isObject(), d.value("id").toString(),
                                    d.value("bookmarkLabel").toString());
        });
    return token;
}

void SourceController::saveSearch(const QVariantMap &payload)
{
    panbooru::app::dispatch(
        this, "POST", "/api/library/saved-searches", QJsonObject::fromVariantMap(payload),
        [this](const Result &r) {
            const QJsonObject d = r.data.toObject();
            emit saveSearchFinished(r.ok, r.status, r.status == 409, d.value("id").toString(),
                                    d.value("bookmarkLabel").toString());
        });
}

void SourceController::deleteSavedSearch(const QString &id)
{
    panbooru::app::dispatch(
        this, "DELETE", "/api/library/saved-searches/" + panbooru::app::encodeSegment(id),
        QJsonValue::Undefined, [this, id](const Result &r) { emit deleteSavedFinished(id, r.ok); });
}
