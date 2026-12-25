#include "sourcecontroller.h"
#include "appcontext.h"

#include "backendaccess.h"
#include "core/posteddate.h"
#include "core/postedwindow.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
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

SourceController::SourceController(panbooru::backend::Backend *backend, QObject *parent) : SourceController(parent)
{
    setBackend(backend);
}

SourceController *SourceController::create(QQmlEngine *engine, QJSEngine *)
{
    return new SourceController(panbooru::app::AppContext::backendOf(engine));
}

void SourceController::backendChanged()
{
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

namespace
{
QStringList lowerRatings(const QVariant &ratings)
{
    QStringList out;
    if (ratings.isValid() && !ratings.isNull())
        for (const QVariant &r : ratings.toList())
            out.append(r.toString().toLower());
    return out;
}
} // namespace

int SourceController::search(const QString &query, int page, const QVariant &ratings,
                             const QString &booru)
{
    const int token = begin();
    sendSearch(token,
               SearchArgs{panbooru::core::booruOrGelbooru(booru), query, lowerRatings(ratings),
                          page, {}, false, {}},
               0);
    return token;
}

int SourceController::search(const QString &query, int page, const QVariant &ratings,
                             const panbooru::core::BlacklistList &blacklist, const QString &booru)
{
    const int token = begin();
    sendSearch(token,
               SearchArgs{panbooru::core::booruOrGelbooru(booru), query, lowerRatings(ratings),
                          page, blacklist, false, {}},
               0);
    return token;
}

int SourceController::searchMatched(const QString &query, int page, const QVariant &ratings,
                                    const panbooru::core::BlacklistList &blacklist,
                                    const QString &booru, const QVariantMap &matched)
{
    const int token = begin();
    sendSearch(token,
               SearchArgs{panbooru::core::booruOrGelbooru(booru), query, lowerRatings(ratings),
                          page, blacklist, true, QJsonObject::fromVariantMap(matched)},
               0);
    return token;
}

int SourceController::setTagMatch(const QString &booru, const QString &name, const QString &match)
{
    const int token = begin();
    source()->tagMatcher().setUserMatch(
        booru, name, match,
        panbooru::app::replyOn(this, [this, token](const Result &r) {
            if (finish(token))
                emit tagMatchSaved(token, r.ok);
        }));
    return token;
}

void SourceController::learnFromCopies(const QVariantMap &reference, const QVariantList &others)
{
    using panbooru::backend::TagMatcher;
    const auto copyOf = [](const QVariantMap &map) {
        return TagMatcher::Copy{map.value("booru").toString(), map.value("md5").toString(),
                                map.value("tags").toStringList()};
    };
    QList<TagMatcher::Copy> copies;
    for (const QVariant &other : others)
        copies.append(copyOf(other.toMap()));
    source()->tagMatcher().learn(copyOf(reference), copies);
}

int SourceController::countPosts(const QString &query, const QVariant &ratings,
                                 const QString &booru)
{
    const int token = begin();
    source()->countOn(panbooru::core::booruOrGelbooru(booru), query, lowerRatings(ratings),
                      panbooru::app::replyOn(this, [this, token](const Result &r) {
                        if (!finish(token))
                            return;
                        emit countFinished(token, r.ok,
                                           r.ok ? r.data.toObject().value("total").toDouble() : 0);
                    }));
    return token;
}

bool SourceController::isTransient(const Result &r)
{
    // BOORU_UNAVAILABLE, BOORU_UNSUPPORTED and BOORU_MISSING_TAG: asking again changes nothing.
    if (r.code.startsWith(QLatin1String("BOORU_")))
        return false;
    return !r.ok && (r.code == QLatin1String("UPSTREAM_UNAVAILABLE")
                     || r.code == QLatin1String("UPSTREAM_INVALID")
                     || r.code == QLatin1String("INTERNAL") || r.code == QLatin1String("TIMEOUT"));
}

void SourceController::sendSearch(int token, const SearchArgs &args, int attempt)
{
    const panbooru::backend::Reply reply =
        panbooru::app::replyOn(this, [this, token, args, attempt](const Result &r) {
            if (!m_active.contains(token))
                return;
            if (isTransient(r) && attempt < int(std::size(kRetryDelaysMs))) {
                QTimer::singleShot(kRetryDelaysMs[attempt], this, [this, token, args, attempt]() {
                    if (m_active.contains(token))
                        sendSearch(token, args, attempt + 1);
                });
                return;
            }
            finish(token);
            if (!r.ok) {
                refreshStatus();
                QVariantMap extra;
                for (const QString &key : {QStringLiteral("tagsUsed"), QStringLiteral("missing"),
                                           QStringLiteral("retryAfterMs")})
                    if (r.extra.contains(key))
                        extra.insert(key, r.extra.value(key).toVariant());
                emit searchFinished(token, false, {}, 0, r.message, r.code, -1, extra);
                return;
            }
            const QJsonObject data = r.data.toObject();
            QVariantMap extra{{"dropped", data.value("dropped").toArray().toVariantList()}};
            for (const QString &key : {QStringLiteral("tagsUsed"), QStringLiteral("matched")})
                if (data.contains(key))
                    extra.insert(key, data.value(key).toVariant());
            emit searchFinished(token, true, data.value("posts").toArray().toVariantList(),
                                data.value("total").toDouble(0), QString(), QString(),
                                data.value("fetched").toInt(-1), extra);
        });
    if (args.matchTags)
        source()->searchMatchedOn(args.booru, args.query, args.ratings, args.page, args.blacklist,
                                  reply, args.matched,
                                  [self = QPointer<SourceController>(this), token] {
                                      return self && self->m_active.contains(token);
                                  });
    else
        source()->searchOn(args.booru, args.query, args.ratings, args.page, args.blacklist, reply);
}

// ---- autocomplete ---------------------------------------------------------------------------

int SourceController::suggest(const QString &value, const QString &booru)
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
    source()->autocompleteOn(panbooru::core::booruOrGelbooru(booru), last,
                             panbooru::app::replyOn(this, [this, token](const Result &r) {
        if (!finish(token) || token != m_suggestToken || !r.ok)
            return;
        emit suggestionsReady(token, r.data.toObject().value("suggestions").toArray().toVariantList());
    }));
    return token;
}

// ---- date bounds ----------------------------------------------------------------------------

int SourceController::dateBounds(const QString &from, const QString &to, const QString &booru)
{
    const int token = begin();
    const QJsonObject body =
        QJsonDocument::fromJson(
            panbooru::core::dateBoundsRequestBody(from, to, panbooru::core::clientTimeZone()))
            .object();
    source()->dateBoundsOn(panbooru::core::booruOrGelbooru(booru), body.value("from").toString(),
                           body.value("to").toString(),
                         body.value("timeZone").toString(),
                         panbooru::app::replyOn(this, [this, token](const Result &r) {
                                if (!finish(token))
                                    return;
                                QVariantMap bounds;
                                const QJsonObject d = r.data.toObject();
                                if (r.ok && d.value("fromId").isDouble())
                                    bounds.insert("fromId", d.value("fromId").toDouble());
                                if (r.ok && d.value("toId").isDouble())
                                    bounds.insert("toId", d.value("toId").toDouble());
                                if (r.extra.contains("retryAfterMs"))
                                    bounds.insert("retryAfterMs",
                                                  r.extra.value("retryAfterMs").toDouble());
                                emit dateBoundsFinished(token, r.ok && !r.data.isNull(), bounds,
                                                        r.code);
                            }));
    return token;
}

// ---- tags and posts -------------------------------------------------------------------------

int SourceController::lookupTags(const QStringList &names, const QString &booru)
{
    const int token = begin();
    source()->tagsOn(panbooru::core::booruOrGelbooru(booru), names,
                     panbooru::app::replyOn(this, [this, token](const Result &r) {
        if (!finish(token))
            return;
        emit tagsFinished(token, r.ok, r.data.toObject().value("tags").toArray().toVariantList());
    }));
    return token;
}

int SourceController::tagCategories(const QStringList &names, const QJSValue &callback,
                                    const QString &booru)
{
    const int token = begin();
    QJSValue cb = callback;
    source()->tagsOn(panbooru::core::booruOrGelbooru(booru), names, panbooru::app::replyOn(this,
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
                                  {"code", r.code},
                                  {"categories", categories},
                                  {"tags", tags},
                                  {"unanswered", r.data.toObject().value("unanswered").toArray().toVariantList()},
                                  {"data", QVariantMap{{"tags", tags}}}};
            const QJSValue result = cb.call({engine->toScriptValue(out)});
            if (result.isError())
                qWarning().noquote() << "tagCategories callback error:" << result.toString();
        }));
    return token;
}

int SourceController::post(const QString &id)
{
    const int token = begin();
    source()->postById(id, panbooru::app::replyOn(this, [this, token](const Result &r) {
        if (!finish(token))
            return;
        emit postFinished(token, r.ok, r.code,
                          r.ok ? r.data.toObject().value("post").toObject().toVariantMap()
                               : QVariantMap());
    }));
    return token;
}

// ---- rate limit -----------------------------------------------------------------------------

void SourceController::refreshStatus()
{
    if (m_statusInFlight)
        return;
    m_statusInFlight = true;
    source()->status(panbooru::app::replyOn(this, [this](const Result &r) {
                                m_statusInFlight = false;
                                if (!r.ok)
                                    return;
                                const QJsonObject o = r.data.toObject();
                                applyStatus(o.value("limited").toBool(),
                                            int(o.value("retryAfterMs").toDouble()),
                                            o.value("consecutiveFailures").toInt());
                            }));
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
    albums()->matchSavedSearch(
        QJsonObject::fromVariantMap(payload),
        panbooru::app::replyOn(this, [this, token](const Result &r) {
            if (!finish(token) || token != m_matchToken || !r.ok)
                return;
            const QJsonObject d = r.data.toObject();
            emit savedMatchFinished(token, true, r.data.isObject(), d.value("id").toString(),
                                    d.value("bookmarkLabel").toString());
        }));
    return token;
}

void SourceController::saveSearch(const QVariantMap &payload)
{
    const auto field = [&](const char *key) {
        const QVariant v = payload.value(QLatin1String(key));
        return v.isValid() && !v.isNull() ? v.toString() : QString();
    };
    albums()->createSavedSearch(
        QJsonObject::fromVariantMap(payload), field("type"), field("name"),
        panbooru::app::replyOn(this, [this](const Result &r) {
            const QJsonObject d = r.data.toObject();
            const bool conflict = r.code == QLatin1String("CONFLICT");
            emit saveSearchFinished(r.ok, r.code, conflict,
                                    (conflict ? r.extra.value("matchId") : d.value("id")).toString(),
                                    d.value("bookmarkLabel").toString());
        }));
}

void SourceController::deleteSavedSearch(const QString &id)
{
    albums()->deleteSavedSearch(id, panbooru::app::replyOn(this, [this, id](const Result &r) {
        emit deleteSavedFinished(id, r.ok);
    }));
}
