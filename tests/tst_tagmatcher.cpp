#include "backend/net/gelboorufetcher.h"
#include "backend/source/booruregistry.h"
#include "backend/source/sourceservice.h"
#include "backend/source/tagmatcher.h"
#include "backendtestutil.h"
#include "core/booruprofile.h"
#include "fakehttpserver.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSqlQuery>
#include <QUrlQuery>
#include <algorithm>
#include <QtTest>
#include <optional>

using namespace panbooru;
using namespace panbooru::backend;
using How = core::TagMatch::How;

namespace
{

const QString kBooru = QStringLiteral("safebooru.org");

struct SiteTag {
    int type = 0;
    qint64 count = 0;
};

/// A booru's tag API: `name=` (XML) and `autocomplete.php`; Gelbooru's (JSON: `name=`, `names=`,
/// `name_pattern=`) at the same address.
struct TagSite {
    QHash<QString, SiteTag> tags;
    QHash<QString, SiteTag> gelbooru;
    int tagStatus = 200, suggestStatus = 200, gelbooruStatus = 200;
    QSet<QString> failing; ///< names whose lookup fails
    qsizetype suggestLimit = 10;
    QByteArray tagBody, gelbooruBody; ///< sent instead of the tags when set
    bool hold = false;
    FakeHttpServer server{[this](const FakeRequest &r) { return answer(r); }};

    static QUrlQuery query(const FakeRequest &r)
    {
        return QUrlQuery(QUrl(QString::fromUtf8(r.target)).query());
    }
    /// The names starting with `prefix` (in any case), most posts first.
    static QStringList startingWith(const QHash<QString, SiteTag> &tags, const QString &prefix)
    {
        QStringList names;
        for (auto it = tags.cbegin(); it != tags.cend(); ++it)
            if (it.key().startsWith(prefix, Qt::CaseInsensitive))
                names << it.key();
        std::sort(names.begin(), names.end(), [&](const QString &a, const QString &b) {
            return tags[a].count > tags[b].count;
        });
        return names;
    }
    FakeResponse answer(const FakeRequest &r)
    {
        const QUrlQuery q = query(r);
        const QString name = q.queryItemValue("name", QUrl::FullyDecoded);
        FakeResponse out;
        if (r.target.startsWith("/autocomplete.php")) {
            QJsonArray found;
            for (const QString &n :
                 startingWith(tags, q.queryItemValue("q", QUrl::FullyDecoded)).mid(0, suggestLimit))
                found.append(QJsonObject{
                    {"label", QStringLiteral("%1 (%2)").arg(n).arg(tags[n].count)}, {"value", n}});
            out = FakeResponse::json(suggestStatus, QJsonDocument(found).toJson());
        } else if (q.hasQueryItem("json")) {
            QStringList names{name + q.queryItemValue("names", QUrl::FullyDecoded)};
            if (q.hasQueryItem("name_pattern")) {
                QString pattern = q.queryItemValue("name_pattern", QUrl::FullyDecoded);
                pattern.chop(1);
                names = startingWith(gelbooru, pattern.remove('\\'))
                            .mid(0, q.queryItemValue("limit").toInt());
            }
            QJsonArray found;
            for (const QString &n : names)
                if (gelbooru.contains(n))
                    found.append(QJsonObject{
                        {"name", n}, {"type", gelbooru[n].type}, {"count", gelbooru[n].count}});
            QJsonObject body{{"@attributes", QJsonObject{{"count", found.size()}}}};
            if (!found.isEmpty())
                body.insert("tag", found);
            out = FakeResponse::json(gelbooruStatus, gelbooruBody.isEmpty()
                                                         ? QJsonDocument(body).toJson()
                                                         : gelbooruBody);
        } else {
            QString body = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><tags type=\"array\">";
            if (tags.contains(name))
                body += QStringLiteral("<tag type=\"%1\" count=\"%2\" name=\"%3\" id=\"1\"/>")
                            .arg(tags[name].type)
                            .arg(tags[name].count)
                            .arg(name);
            out.status = failing.contains(name) ? 404 : tagStatus;
            out.add("Content-Type", "text/xml");
            out.body = tagBody.isEmpty() ? (body + "</tags>").toUtf8() : tagBody;
        }
        out.hold = hold;
        return out;
    }
    /// What was asked: the name, "q:<prefix>" or "gelbooru:<name>".
    QStringList asked() const
    {
        QStringList out;
        for (const FakeRequest &r : server.requests()) {
            const QUrlQuery q = query(r);
            if (q.hasQueryItem("q") && r.target.startsWith("/autocomplete.php"))
                out << "q:" + q.queryItemValue("q", QUrl::FullyDecoded);
            else if (q.hasQueryItem("names"))
                out << "gelbooru:" + q.queryItemValue("names", QUrl::FullyDecoded);
            else
                out << q.queryItemValue("name", QUrl::FullyDecoded);
        }
        return out;
    }
};

struct Answer {
    bool ok = false;
    TagMatcher::Matches matches;
};

} // namespace

class TstTagMatcher : public QObject
{
    Q_OBJECT

    static void join(TestBackend &tb, TagSite &site)
    {
        for (const auto &profile : core::knownBoorus()) {
            if (profile.id != kBooru)
                continue;
            const Result r = runOn(*tb.backend, &BooruRegistry::add, profile, QByteArray());
            QVERIFY2(r.ok, qPrintable(r.message));
            auto *fetcher = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
            fetcher->setTestHostOverride(profile.apiHost, QUrl(site.server.baseUrl()));
            fetcher->setTestHostOverride("gelbooru.com", QUrl(site.server.baseUrl()));
        }
    }
    static TagMatcher &matcher(TestBackend &tb) { return tb.svc<SourceService>()->tagMatcher(); }
    static Answer resolve(TestBackend &tb, const QStringList &names, const QString &booru = kBooru)
    {
        std::optional<Answer> out;
        matcher(tb).resolve(booru, names, nullptr, [&](bool ok, const TagMatcher::Matches &m) {
            out = Answer{ok, m};
        });
        if (!QTest::qWaitFor([&] { return out.has_value(); }, 30'000)) // hundreds of names in one test
            qFatal("resolve never answered");
        return *out;
    }
    static Result correct(TestBackend &tb, const QString &name, const QString &match)
    {
        return awaitReply([&](Reply reply) {
            matcher(tb).setUserMatch(kBooru, name, match, std::move(reply));
        });
    }
    static void exec(TestBackend &tb, const QString &sql)
    {
        tb.backend->db().runBlocking(
            [&](QSqlDatabase &db) { QVERIFY2(QSqlQuery(db).exec(sql), qPrintable(sql)); });
    }
    /// "how match" of every stored row, by name.
    static QStringList rows(TestBackend &tb)
    {
        QStringList out;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("select name, how, coalesce(match, 'NULL') from tag_matches order by name"));
            while (q.next())
                out << QStringList{q.value(0).toString(), q.value(1).toString(),
                                   q.value(2).toString()}
                           .join(' ');
        });
        return out;
    }
    /// "name candidate posts against" of every evidence row; "name  posts against" counts files.
    /// Without the booru's own rows (see `baseline`).
    static QStringList evidence(TestBackend &tb)
    {
        QStringList out;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("select name, candidate, posts, against from tag_evidence "
                           "where name <> '' order by name, candidate"));
            while (q.next())
                out << QStringList{q.value(0).toString(), q.value(1).toString(),
                                   q.value(2).toString(), q.value(3).toString()}
                           .join(' ');
        });
        return out;
    }
    /// "candidate posts": the files that have each tag of the booru, whatever the typed tags.
    static QStringList baseline(TestBackend &tb)
    {
        QStringList out;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("select candidate, posts from tag_evidence where name = '' "
                           "order by candidate"));
            while (q.next())
                out << q.value(0).toString() + ' ' + q.value(1).toString();
        });
        return out;
    }
    /// The md5s counted, as "source md5".
    static QStringList evidencePosts(TestBackend &tb)
    {
        QStringList out;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("select source, md5 from tag_evidence_posts order by source, md5"));
            while (q.next())
                out << q.value(0).toString() + ' ' + q.value(1).toString();
        });
        return out;
    }
    static void store(TestBackend &tb, const QString &name, const QString &how,
                      const QString &match = {})
    {
        exec(tb, QStringLiteral("insert or replace into tag_matches values "
                                "('safebooru.org', '%1', %2, '%3', %4)")
                     .arg(name, match.isEmpty() ? QStringLiteral("NULL") : '\'' + match + '\'', how)
                     .arg(QDateTime::currentMSecsSinceEpoch()));
    }
    /// One file on Gelbooru and on kBooru.
    static void learn(TestBackend &tb, const QString &md5, const QStringList &tags,
                      const QStringList &there)
    {
        matcher(tb).learn({"gelbooru", md5, tags}, {{kBooru, md5, there}});
    }
    /// `count` files tagged `tags` on Gelbooru and `there` on kBooru, each with a tag of its own.
    static void learnMany(TestBackend &tb, const QString &prefix, int count,
                          const QStringList &tags, const QStringList &there)
    {
        for (int i = 0; i < count; ++i) {
            const QString md5 = prefix + QString::number(i);
            learn(tb, md5, QStringList{"shared"} + tags,
                  QStringList{"shared", "only_" + md5} + there);
        }
    }
    static void age(TestBackend &tb, qint64 ms)
    {
        for (const QString &sql : {QStringLiteral("update tag_matches set checked_at = checked_at - %1"),
                                   QStringLiteral("update source_tags set fetched_at = fetched_at - %1")})
            exec(tb, sql.arg(ms));
    }

private slots:
    void sameNameTakesOneRequest()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"sky", {0, 5}}};
        join(tb, site);
        for (int i = 0; i < 2; ++i) { // the second time from the stored row
            const Answer a = resolve(tb, {"sky", "sky", ""});
            QVERIFY(a.ok);
            QCOMPARE(a.matches.size(), 1);
            QCOMPARE(a.matches.value("sky"), (core::TagMatch{How::Same, "sky"}));
            QCOMPARE(site.asked(), QStringList{"sky"});
        }
        QCOMPARE(rows(tb), QStringList{"sky same sky"});
        age(tb, TagMatcher::kMatchTtlMs + 1000);
        QVERIFY(resolve(tb, {"sky"}).ok);
        QCOMPARE(site.asked().size(), 2);
    }

    // Gelbooru's category, stored for this booru with count -1, is no proof of the tag.
    void borrowedCategoryIsNoMatch()
    {
        TestBackend tb;
        TagSite site;
        join(tb, site);
        exec(tb, QStringLiteral("insert into source_tags (source, name, category, count, fetched_at) "
                                "values ('gelbooru', 'sky', 'general', 5, %1), "
                                "('safebooru.org', 'sky', 'general', -1, %1)")
                     .arg(QDateTime::currentMSecsSinceEpoch()));
        const Answer a = resolve(tb, {"sky"});
        QVERIFY(a.ok);
        QCOMPARE(a.matches.value("sky").how, How::Missing);
        QCOMPARE(site.asked(), (QStringList{"sky", "q:sky", "q:sky_("}));
    }

    void spellingsAreAskedWithoutSuggestions()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"hatsune_miku", {4, 50}}, {"hatsunemiku", {0, 2}}};
        join(tb, site);
        const Answer a = resolve(tb, {"hatsune-miku"});
        QVERIFY(a.ok);
        QCOMPARE(a.matches.value("hatsune-miku"), (core::TagMatch{How::Folded, "hatsune_miku"}));
        QStringList asked = site.asked();
        QCOMPARE(asked.takeFirst(), QString("hatsune-miku"));
        asked.sort();
        QCOMPARE(asked, (QStringList{"hatsune_miku", "hatsunemiku"}));
        QCOMPARE(rows(tb), QStringList{"hatsune-miku folded hatsune_miku"});
    }

    // A spelling only the suggestions know; a tag without posts is no match.
    void foldedNameFromSuggestions()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"ab", {0, 0}}, {"ab_", {0, 7}}, {"ab_c", {0, 90}}};
        join(tb, site);
        const Answer a = resolve(tb, {"ab"});
        QVERIFY(a.ok);
        QCOMPARE(a.matches.value("ab"), (core::TagMatch{How::Folded, "ab_"}));
        QCOMPARE(site.asked(), (QStringList{"ab", "q:ab", "ab_"}));
    }

    void qualifierWithOneCategoryMatch()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"saber_(fate)", {4, 50}}, {"saber_(weapon)", {0, 80}}, {"saber_alter", {4, 9}}};
        site.gelbooru = {{"saber", {4, 100}}};
        join(tb, site);
        const Answer a = resolve(tb, {"saber"});
        QVERIFY(a.ok);
        QCOMPARE(a.matches.value("saber"), (core::TagMatch{How::Qualifier, "saber_(fate)"}));
        QVERIFY(!site.asked().contains("saber_alter"));
        QCOMPARE(rows(tb), QStringList{"saber qualifier saber_(fate)"});
    }

    void twoCandidatesAreAMiss()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"saber_(fate)", {4, 50}}, {"saber_(other)", {4, 8}}};
        site.gelbooru = {{"saber", {4, 100}}};
        join(tb, site);
        const Answer a = resolve(tb, {"saber"});
        QVERIFY(a.ok);
        QCOMPARE(a.matches.value("saber"), core::TagMatch{});
        QCOMPARE(rows(tb), QStringList{"saber missing NULL"});
    }

    // A typed qualifier may go, but never become another one.
    void typedQualifierMatchesOnlyTheBareName()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"saber", {4, 50}}, {"saber_(other)", {4, 80}}};
        site.gelbooru = {{"saber_(fate)", {4, 100}}};
        join(tb, site);
        const Answer a = resolve(tb, {"saber_(fate)"});
        QVERIFY(a.ok);
        QCOMPARE(a.matches.value("saber_(fate)"), (core::TagMatch{How::Qualifier, "saber"}));
        QVERIFY(!site.asked().contains("saber_(other)"));
    }

    // The bare name is asked for itself: more popular names may crowd it out of the suggestions.
    void bareNameIsAskedDirectly()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"rin", {4, 1}}};
        for (int i = 0; i < 20; ++i)
            site.tags.insert(QStringLiteral("rin%1").arg(i), {4, 100 + i});
        site.gelbooru = {{"rin_(x)", {4, 100}}};
        join(tb, site);
        QCOMPARE(resolve(tb, {"rin_(x)"}).matches.value("rin_(x)"),
                 (core::TagMatch{How::Qualifier, "rin"}));
        QVERIFY(!site.asked().contains("q:rin"));
    }

    // G29: a name typed with a capital letter is the booru's lower-case tag, also when more popular
    // names crowd that one out of the suggestions.
    void caseIsIgnoredWithoutSuggestions()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"blue", {0, 5}}};
        for (int i = 0; i < 12; ++i)
            site.tags.insert(QStringLiteral("blue_%1").arg(i), {0, 100 + i});
        join(tb, site);
        const Answer a = resolve(tb, {"Blue"});
        QVERIFY(a.ok);
        QCOMPARE(a.matches.value("Blue").name, QString("blue"));
    }

    // The same for a name with a qualifier more or less, and for the category Gelbooru knows.
    void caseIsIgnoredWithQualifiers()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"saber_(fate)", {4, 50}}, {"rin", {4, 1}}};
        site.gelbooru = {{"saber", {4, 100}}, {"rin_(x)", {4, 100}}};
        join(tb, site);
        const Answer a = resolve(tb, {"Saber", "Rin_(X)"});
        QVERIFY(a.ok);
        QCOMPARE(a.matches.value("Saber"), (core::TagMatch{How::Qualifier, "saber_(fate)"}));
        QCOMPARE(a.matches.value("Rin_(X)"), (core::TagMatch{How::Qualifier, "rin"}));
    }

    void unrelatedNamesDoNotCrowdTheCandidates()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"saber_(fate)", {4, 1}}};
        for (int i = 0; i < 20; ++i)
            site.tags.insert(QStringLiteral("saber_%1").arg(i), {4, 100 + i});
        site.gelbooru = {{"saber", {4, 100}}};
        join(tb, site);
        QCOMPARE(resolve(tb, {"saber"}).matches.value("saber"),
                 (core::TagMatch{How::Qualifier, "saber_(fate)"}));
    }

    // "Exactly one" needs every candidate: the first and the last (least popular) one are
    // characters, the others are not.
    void aCutListNeverDecides_data()
    {
        QTest::addColumn<QString>("booru");
        QTest::addColumn<int>("candidates");
        QTest::addColumn<int>("listed");
        QTest::addColumn<bool>("lastIsCharacter");
        QTest::addColumn<bool>("matches");
        QTest::newRow("more than are asked") << kBooru << 12 << 100 << true << false;
        QTest::newRow("list at its limit") << kBooru << 11 << 10 << true << false;
        QTest::newRow("Gelbooru's list at its limit") << "gelbooru" << 21 << 20 << true << false;
        QTest::newRow("all seen, two fit") << kBooru << 9 << 10 << true << false;
        QTest::newRow("all seen, one fits") << kBooru << 9 << 10 << false << true;
    }
    void aCutListNeverDecides()
    {
        QFETCH(QString, booru);
        QFETCH(int, candidates);
        QFETCH(int, listed);
        QFETCH(bool, lastIsCharacter);
        QFETCH(bool, matches);
        TestBackend tb;
        TagSite site;
        site.suggestLimit = listed;
        QHash<QString, SiteTag> tags;
        for (int i = 0; i < candidates; ++i)
            tags.insert(QStringLiteral("saber_(%1)").arg(i),
                        {i == 0 || (lastIsCharacter && i == candidates - 1) ? 4 : 0, 500 - i});
        if (booru == kBooru)
            site.tags = tags;
        else
            site.gelbooru = tags;
        site.gelbooru.insert("saber", {4, 0});
        join(tb, site);
        const Answer a = resolve(tb, {"saber"}, booru);
        QVERIFY(a.ok);
        QCOMPARE(a.matches.value("saber"),
                 (matches ? core::TagMatch{How::Qualifier, "saber_(0)"} : core::TagMatch{}));
        QCOMPARE(rows(tb), QStringList{matches ? "saber qualifier saber_(0)" : "saber missing NULL"});
    }

    // An answer of another shape doesn't say that the booru lacks the tag.
    void unexpectedTagReplyIsAFailure_data()
    {
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("error object") << QByteArray(R"({"success":false})");
        QTest::newRow("empty array") << QByteArray("[]");
        QTest::newRow("posts") << QByteArray("<posts count=\"0\" offset=\"0\"></posts>");
    }
    void unexpectedTagReplyIsAFailure()
    {
        QFETCH(QByteArray, body);
        TestBackend tb;
        TagSite site;
        site.tagBody = body;
        join(tb, site);
        matcher(tb).setPauseMs(0);
        QVERIFY(!resolve(tb, {"sky"}).ok);
        QCOMPARE(rows(tb), QStringList());
        // A plain lookup stores no miss either, which would later be taken for the answer.
        QVERIFY(!tb.run(&SourceService::tagsOn, kBooru, QStringList{"sky"}).ok);
        site.tagBody.clear();
        site.tags = {{"sky", {0, 5}}};
        QCOMPARE(resolve(tb, {"sky"}).matches.value("sky").how, How::Same);
    }

    void unexpectedCategoryReplyStoresNoMiss()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"saber_(fate)", {4, 50}}};
        site.gelbooruBody = R"({"success":false})";
        join(tb, site);
        QCOMPARE(resolve(tb, {"saber"}).matches.value("saber"), core::TagMatch{});
        QCOMPARE(rows(tb), QStringList());
    }

    void aMissIsStoredForADay()
    {
        TestBackend tb;
        TagSite site;
        join(tb, site);
        for (int i = 0; i < 2; ++i) {
            const Answer a = resolve(tb, {"sky"});
            QVERIFY(a.ok);
            QCOMPARE(a.matches.value("sky"), core::TagMatch{});
            QCOMPARE(site.asked(), (QStringList{"sky", "q:sky", "q:sky_("}));
        }
        QCOMPARE(rows(tb), QStringList{"sky missing NULL"});
        site.tags = {{"sky", {0, 5}}};
        age(tb, TagMatcher::kMissTtlMs + 1000);
        QCOMPARE(resolve(tb, {"sky"}).matches.value("sky").how, How::Same);
        QCOMPARE(rows(tb), QStringList{"sky same sky"});
    }

    // Without Gelbooru's category the one candidate may be the tag: said to be missing, but asked
    // again next time.
    void missWithoutTheCategoryIsNotStored_data()
    {
        QTest::addColumn<bool>("switchedOff");
        QTest::newRow("Gelbooru fails") << false;
        QTest::newRow("Gelbooru is off") << true;
    }
    void missWithoutTheCategoryIsNotStored()
    {
        QFETCH(bool, switchedOff);
        TestBackend tb;
        TagSite site;
        site.tags = {{"saber_(fate)", {4, 50}}};
        site.gelbooru = {{"saber", {4, 100}}};
        join(tb, site);
        matcher(tb).setPauseMs(0);
        if (switchedOff) {
            QVERIFY(runOn(*tb.backend, &BooruRegistry::setDefault, kBooru).ok);
            QVERIFY(runOn(*tb.backend, &BooruRegistry::setEnabled, QString("gelbooru"), false).ok);
        } else {
            site.gelbooruStatus = 404;
        }
        const Answer a = resolve(tb, {"saber"});
        QVERIFY(a.ok);
        QCOMPARE(a.matches.value("saber"), core::TagMatch{});
        QCOMPARE(rows(tb), QStringList());
        site.gelbooruStatus = 200;
        if (switchedOff)
            QVERIFY(runOn(*tb.backend, &BooruRegistry::setEnabled, QString("gelbooru"), true).ok);
        QCOMPARE(resolve(tb, {"saber"}).matches.value("saber").how, How::Qualifier);
    }

    void failuresStoreNothing_data()
    {
        QTest::addColumn<int>("tagStatus");
        QTest::addColumn<int>("suggestStatus");
        QTest::addColumn<QString>("failing");
        QTest::newRow("tag API") << 404 << 200 << QString();
        QTest::newRow("rate limit") << 429 << 200 << QString();
        QTest::newRow("suggestions") << 200 << 404 << QString();
        QTest::newRow("a spelling") << 200 << 200 << "a-b";
        QTest::newRow("a candidate") << 200 << 200 << "a_b_(y)";
    }
    void failuresStoreNothing()
    {
        QFETCH(int, tagStatus);
        QFETCH(int, suggestStatus);
        QFETCH(QString, failing);
        TestBackend tb;
        TagSite site;
        site.tags = {{"a_b_(x)", {4, 9}}, {"a_b_(y)", {4, 8}}};
        site.gelbooru = {{"a_b", {4, 100}}};
        site.tagStatus = tagStatus;
        site.suggestStatus = suggestStatus;
        site.failing = {failing};
        join(tb, site);
        const Answer a = resolve(tb, {"a_b"});
        QVERIFY(!a.ok);
        QVERIFY(a.matches.isEmpty());
        QCOMPARE(rows(tb), QStringList());
    }

    // A failed name is not asked again for a while; what is stored meanwhile counts at once.
    void failedNamesArePaused()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"sky", {0, 5}}, {"sea", {0, 5}}};
        site.failing = {"sky"};
        join(tb, site);
        QVERIFY(!resolve(tb, {"sky"}).ok);
        QCOMPARE(site.asked(), QStringList{"sky"});
        site.failing.clear();
        const Answer a = resolve(tb, {"sky", "sea"}); // the others are still asked
        QVERIFY(!a.ok);
        QCOMPARE(a.matches.keys(), QStringList{"sea"});
        QVERIFY(!resolve(tb, {"sky"}).ok);
        QCOMPARE(site.asked(), (QStringList{"sky", "sea"}));
        // The pause is the booru's own.
        site.gelbooru = {{"sky", {0, 5}}};
        QVERIFY(resolve(tb, {"sky"}, "gelbooru").ok);

        QVERIFY(correct(tb, "sky", "clouds").ok);
        const Answer corrected = resolve(tb, {"sky"});
        QVERIFY(corrected.ok);
        QCOMPARE(corrected.matches.value("sky"), (core::TagMatch{How::User, "clouds"}));
    }

    void thePauseEnds()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"sky", {0, 5}}};
        site.failing = {"sky"};
        join(tb, site);
        matcher(tb).setPauseMs(300);
        QVERIFY(!resolve(tb, {"sky"}).ok);
        site.failing.clear();
        QTest::qWait(400);
        QVERIFY(resolve(tb, {"sky"}).ok);
    }

    // Switched off while asked is not a failure: no pause once it is back.
    void switchingOffIsNoFailure()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"a_b", {0, 5}}};
        site.hold = true;
        join(tb, site);
        std::optional<bool> ok;
        // Not found at first: the lookup goes on and finds the booru gone.
        matcher(tb).resolve(kBooru, {"a-b"}, nullptr,
                            [&](bool o, const TagMatcher::Matches &) { ok = o; });
        QTRY_COMPARE(site.server.held(), 1);
        QVERIFY(runOn(*tb.backend, &BooruRegistry::setEnabled, kBooru, false).ok);
        site.hold = false;
        site.server.release();
        QTRY_VERIFY(ok);
        QVERIFY(!*ok);
        QVERIFY(runOn(*tb.backend, &BooruRegistry::setEnabled, kBooru, true).ok);
        QVERIFY(resolve(tb, {"a-b"}).ok);
    }

    // Names nothing waits for: one at a time, 20 per call, one call at a time.
    void backgroundLookupsAreCapped()
    {
        TestBackend tb;
        TagSite site;
        QStringList names;
        for (int i = 0; i < 25; ++i) {
            names << QStringLiteral("t%1").arg(i, 2, 10, QLatin1Char('0'));
            site.tags.insert(names.last(), {0, 5});
        }
        site.hold = true;
        join(tb, site);
        matcher(tb).setBackgroundGapMs(0);
        matcher(tb).resolveInBackground(kBooru, names);
        matcher(tb).resolveInBackground(kBooru, names.mid(20));
        QTRY_COMPARE(site.server.held(), 1);
        QTest::qWait(50);
        QCOMPARE(site.asked(), QStringList{"t00"});
        site.hold = false;
        site.server.release();
        QTRY_COMPARE_WITH_TIMEOUT(rows(tb).size(), TagMatcher::kBackgroundNames, 20'000);
        QTest::qWait(300);
        QCOMPARE(site.asked(), names.first(20));
        matcher(tb).resolveInBackground(kBooru, names.mid(20));
        QTRY_COMPARE_WITH_TIMEOUT(rows(tb).size(), 25, 20'000);
    }

    // A failure ends the round; the next one goes on with the names after it.
    void aFailureEndsTheBackgroundRound()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"a", {0, 5}}, {"c", {0, 5}}};
        site.failing = {"b"};
        join(tb, site);
        matcher(tb).setBackgroundGapMs(0);
        matcher(tb).resolveInBackground(kBooru, {"a", "b", "c"});
        QTRY_COMPARE(site.asked(), (QStringList{"a", "b"}));
        QTest::qWait(300);
        QCOMPARE(site.asked(), (QStringList{"a", "b"}));
        matcher(tb).resolveInBackground(kBooru, {"b", "c"});
        QTRY_COMPARE(rows(tb), (QStringList{"a same a", "c same c"}));
        QCOMPARE(site.asked(), (QStringList{"a", "b", "c"}));
    }

    // A miss that isn't stored is not looked up again either, and takes no background place.
    void aMissWithoutTheCategoryIsRemembered()
    {
        TestBackend tb;
        TagSite site;
        QStringList names;
        for (int i = 0; i < TagMatcher::kBackgroundNames; ++i) {
            names << QStringLiteral("m%1").arg(i);
            site.tags.insert(names.last() + "_(x)", {4, 5});
        }
        site.tags.insert("new", {0, 5});
        site.gelbooruStatus = 404;
        join(tb, site);
        matcher(tb).setBackgroundGapMs(0);
        Answer a = resolve(tb, names);
        QVERIFY(a.ok);
        QCOMPARE(a.matches.value("m0"), core::TagMatch{});
        const QStringList asked = site.asked();
        a = resolve(tb, names);
        QVERIFY(a.ok);
        QCOMPARE(a.matches.size(), names.size());
        QCOMPARE(a.matches.value("m0"), core::TagMatch{});
        QCOMPARE(site.asked(), asked);

        matcher(tb).resolveInBackground(kBooru, names + QStringList{"new"});
        QTRY_COMPARE(rows(tb), QStringList{"new same new"});
        QCOMPARE(site.asked(), asked + QStringList{"new"});

        QVERIFY(correct(tb, "m0", "mine").ok);
        QCOMPARE(resolve(tb, {"m0"}).matches.value("m0"), (core::TagMatch{How::User, "mine"}));
    }

    static QStringList numbered(const QString &prefix, int count)
    {
        QStringList out;
        for (int i = 0; i < count; ++i)
            out << prefix + QString::number(i);
        return out;
    }
    void ask(TestBackend &tb, const QStringList &names)
    {
        matcher(tb).resolve(kBooru, names, nullptr, [](bool, const TagMatcher::Matches &) {});
    }
    /// Lets the held requests go and waits for `next` new ones.
    static void releaseFor(TagSite &site, int next)
    {
        const qsizetype before = site.asked().size();
        site.server.release();
        QTRY_COMPARE(site.asked().size(), before + next);
    }

    void backgroundSendsOneRequestAtATime()
    {
        TestBackend tb;
        TagSite site;
        for (const QString &q : numbered("", 6))
            site.tags.insert("saber_(" + q + ")", {0, 5});
        site.hold = true;
        join(tb, site);
        matcher(tb).setBackgroundGapMs(0);
        matcher(tb).resolveInBackground(kBooru, {"saber"});
        QTRY_COMPARE(site.server.held(), 1);
        for (int i = 0; i < 8; ++i) { // the name, two lists of suggestions, six candidates
            releaseFor(site, 1);
            QTest::qWait(20);
            QCOMPARE(site.server.held(), 1);
        }
        releaseFor(site, 1); // Gelbooru's category
        site.hold = false;
        site.server.release();
        QTRY_COMPARE(rows(tb), QStringList{"saber missing NULL"});
    }

    void aSearchTakesOverABackgroundLookup()
    {
        TestBackend tb;
        TagSite site;
        for (const QString &q : numbered("", 6))
            site.tags.insert("saber_(" + q + ")", {0, 5});
        site.hold = true;
        join(tb, site);
        matcher(tb).setBackgroundGapMs(0);
        matcher(tb).resolveInBackground(kBooru, {"saber"});
        QTRY_COMPARE(site.server.held(), 1);
        for (int i = 0; i < 3; ++i)
            releaseFor(site, 1); // up to the first candidate
        ask(tb, {"saber"});
        QTest::qWait(50);
        site.server.release();
        QTRY_COMPARE(site.server.held(), 4); // as many as a search's lookup gets
        site.hold = false;
        site.server.release();
        QTRY_COMPARE(rows(tb), QStringList{"saber missing NULL"});
    }

    // Nothing waits for them, so they leave the booru's request turns to the searches.
    void backgroundRequestsAreSpaced()
    {
        constexpr int gap = 150;
        TestBackend tb;
        TagSite site;
        site.tags = {{"a", {0, 5}}, {"b_c", {0, 5}}};
        join(tb, site);
        matcher(tb).setBackgroundGapMs(gap);
        QElapsedTimer clock;
        clock.start();
        matcher(tb).resolveInBackground(kBooru, {"a", "b-c", "d"});
        QList<qint64> sent;
        while (rows(tb).size() < 3 && clock.elapsed() < 10'000) {
            QTest::qWait(1);
            while (sent.size() < site.asked().size())
                sent << clock.elapsed();
        }
        // Each step of a lookup counts, not only each name.
        QCOMPARE(site.asked(), (QStringList{"a", "b-c", "b_c", "bc", "d", "q:d", "q:d_("}));
        for (qsizetype i = 1; i < sent.size(); ++i)
            QVERIFY2(sent.at(i) - sent.at(i - 1) >= gap - 30, qPrintable(QString::number(i)));
    }

    // A search waits for none of it, and takes a background lookup along that waits for its turn.
    void searchesDoNotWaitForBackgroundTurns()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"b_c", {0, 5}}, {"cat", {0, 5}}, {"dog", {0, 5}}};
        join(tb, site);
        matcher(tb).setBackgroundGapMs(60'000);
        matcher(tb).resolveInBackground(kBooru, {"b-c", "dog"});
        QTRY_COMPARE(site.asked(), QStringList{"b-c"});
        QTest::qWait(100);
        QCOMPARE(site.asked(), QStringList{"b-c"}); // its next spelling waits
        QCOMPARE(resolve(tb, {"cat"}).matches.value("cat").name, QString("cat"));
        QCOMPARE(resolve(tb, {"b-c"}).matches.value("b-c").name, QString("b_c"));
        QTest::qWait(100);
        QCOMPARE(site.asked(), (QStringList{"b-c", "cat", "b_c", "bc"}));
        QCOMPARE(resolve(tb, {"dog"}).matches.value("dog").name, QString("dog"));
    }

    // With every place taken, the lookups a search waits for go first, also when asked later.
    void searchesGoAheadOfBackgroundLookups_data()
    {
        QTest::addColumn<bool>("joined");
        QTest::newRow("background") << false;
        QTest::newRow("a search wants it too") << true;
    }
    void searchesGoAheadOfBackgroundLookups()
    {
        QFETCH(bool, joined);
        TestBackend tb;
        TagSite site;
        for (const QString &name : numbered("t", 8) + QStringList{"bg"})
            site.tags.insert(name, {0, 5});
        site.hold = true;
        join(tb, site);
        matcher(tb).setBackgroundGapMs(0);
        ask(tb, numbered("t", 4));
        QTRY_COMPARE(site.server.held(), 4);
        matcher(tb).resolveInBackground(kBooru, {"bg"});
        waitForReads(*tb.backend); // it waits in the queue
        if (joined)
            ask(tb, {"bg"});
        ask(tb, numbered("t", 8).mid(4));
        waitForReads(*tb.backend);
        site.server.release();
        QTRY_COMPARE(site.server.held(), 4);
        QCOMPARE(site.asked().contains("bg"), joined);
        site.hold = false;
        site.server.release();
        QTRY_COMPARE(rows(tb).size(), 9);
    }

    // One name failing keeps the others' answers.
    void partialFailure()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"sky", {0, 5}}};
        site.failing = {"bad"};
        join(tb, site);
        const Answer a = resolve(tb, {"sky", "bad"});
        QVERIFY(!a.ok);
        QCOMPARE(a.matches.keys(), QStringList{"sky"});
        QCOMPARE(rows(tb), QStringList{"sky same sky"});
    }

    void userMatchWins()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"sky", {0, 5}}};
        join(tb, site);
        QCOMPARE(resolve(tb, {"sky"}).matches.value("sky").how, How::Same);
        QVERIFY(correct(tb, "sky", "clouds").ok);
        age(tb, 400LL * 24 * 60 * 60 * 1000); // never stale
        const core::TagMatch user{How::User, "clouds"};
        QCOMPARE(resolve(tb, {"sky"}).matches.value("sky"), user);
        QCOMPARE(site.asked().size(), 1);
        QCOMPARE(rows(tb), QStringList{"sky user clouds"});

        QVERIFY(correct(tb, "sky", "").ok);
        QCOMPARE(rows(tb), QStringList());
        QCOMPARE(resolve(tb, {"sky"}).matches.value("sky").how, How::Same);
        // Removing a correction that isn't there leaves the found match.
        QVERIFY(correct(tb, "sky", "").ok);
        QCOMPARE(rows(tb), QStringList{"sky same sky"});
        QCOMPARE(correct(tb, "", "x").code, QString("BAD_REQUEST"));
    }

    void onlyAPlainTagIsACorrection()
    {
        TestBackend tb;
        for (const char *bad : {"two tags", "-sky", "sort:score", "a*", "{x", "{x}", "~x", "{a ~ b}"})
            QCOMPARE(correct(tb, "sky", bad).code, QString("BAD_REQUEST"));
        QCOMPARE(rows(tb), QStringList());
        for (const char *good : {"saber_(fate)", "re:zero", "a-b", " sky "})
            QVERIFY2(correct(tb, "sky", good).ok, good);
        QCOMPARE(rows(tb), QStringList{"sky user sky"});
    }

    // A lookup that ends without storing anything still answers with the correction.
    void userMatchMadeDuringAFailingLookupIsTheAnswer_data()
    {
        QTest::addColumn<QString>("failing");
        QTest::addColumn<int>("suggestStatus");
        QTest::addColumn<int>("gelbooruStatus");
        QTest::newRow("the name") << "a_b" << 200 << 200;
        QTest::newRow("a spelling") << "a-b" << 200 << 200;
        QTest::newRow("the suggestions") << "" << 404 << 200;
        QTest::newRow("the category") << "" << 200 << 404;
    }
    void userMatchMadeDuringAFailingLookupIsTheAnswer()
    {
        QFETCH(QString, failing);
        QFETCH(int, suggestStatus);
        QFETCH(int, gelbooruStatus);
        TestBackend tb;
        TagSite site;
        site.tags = {{"a_b_(x)", {4, 9}}};
        site.failing = {failing};
        site.suggestStatus = suggestStatus;
        site.gelbooruStatus = gelbooruStatus;
        site.hold = true;
        join(tb, site);
        std::optional<Answer> out;
        matcher(tb).resolve(kBooru, {"a_b"}, nullptr,
                            [&](bool ok, const TagMatcher::Matches &m) { out = Answer{ok, m}; });
        QTRY_COMPARE(site.server.held(), 1);
        QVERIFY(correct(tb, "a_b", "mine").ok);
        site.hold = false;
        site.server.release();
        QTRY_VERIFY(out);
        QVERIFY(out->ok);
        QCOMPARE(out->matches.value("a_b"), (core::TagMatch{How::User, "mine"}));
    }

    void failedWritesAreLogged()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"sky", {0, 5}}};
        join(tb, site);
        exec(tb, "drop table tag_matches");
        for (int i = 0; i < 3; ++i) // twice before the lookup, once after it
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Could not read the tag matches:"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Could not store a tag match:"));
        QCOMPARE(resolve(tb, {"sky"}).matches.value("sky").how, How::Same);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Could not store a tag correction:"));
        QCOMPARE(correct(tb, "sky", "clouds").code, QString("INTERNAL"));
    }

    void userMatchMadeDuringALookupStays()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"sky", {0, 5}}};
        site.hold = true;
        join(tb, site);
        std::optional<Answer> out;
        matcher(tb).resolve(kBooru, {"sky"}, nullptr,
                            [&](bool ok, const TagMatcher::Matches &m) { out = Answer{ok, m}; });
        QTRY_COMPARE(site.server.held(), 1);
        QVERIFY(correct(tb, "sky", "clouds").ok);
        site.server.release();
        QTRY_VERIFY(out);
        QCOMPARE(out->matches.value("sky"), (core::TagMatch{How::User, "clouds"}));
        QCOMPARE(rows(tb), QStringList{"sky user clouds"});
    }

    void learnedMatchYieldsOnlyToTheSameName()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"a_b", {0, 5}}};
        join(tb, site);
        exec(tb, QStringLiteral("insert into tag_matches values ('safebooru.org', 'a-b', 'taught', "
                                "'learned', %1)")
                     .arg(QDateTime::currentMSecsSinceEpoch()));
        const core::TagMatch learned{How::Learned, "taught"};
        QCOMPARE(resolve(tb, {"a-b"}).matches.value("a-b"), learned);
        QCOMPARE(site.asked(), QStringList());
        age(tb, TagMatcher::kMatchTtlMs + 1000);
        QCOMPARE(resolve(tb, {"a-b"}).matches.value("a-b"), learned); // a folded one was found
        const qsizetype asked = site.asked().size();
        QVERIFY(asked > 0);
        QCOMPARE(resolve(tb, {"a-b"}).matches.value("a-b"), learned); // and the row is fresh again
        QCOMPARE(site.asked().size(), asked);
        site.tags.insert("a-b", {0, 1});
        age(tb, TagMatcher::kMatchTtlMs + 1000);
        QCOMPARE(resolve(tb, {"a-b"}).matches.value("a-b"), (core::TagMatch{How::Same, "a-b"}));
        QCOMPARE(rows(tb), QStringList{"a-b same a-b"});
    }

    // Twenty files with the tag and twenty without it, whichever comes last.
    void aSynonymIsLearnedOnceBothCountsAreReached_data()
    {
        QTest::addColumn<bool>("withoutLast");
        QTest::newRow("a file without the tag last") << true;
        QTest::newRow("a file with the tag last") << false;
    }
    void aSynonymIsLearnedOnceBothCountsAreReached()
    {
        QFETCH(bool, withoutLast);
        TestBackend tb;
        TagSite site;
        join(tb, site);
        store(tb, "cat", "missing");
        learnMany(tb, "with", withoutLast ? 20 : 19, {"cat"}, {"neko"});
        learnMany(tb, "without", withoutLast ? 19 : 20, {}, {});
        QCOMPARE(rows(tb), QStringList{"cat missing NULL"});
        QVERIFY(evidence(tb).contains(withoutLast ? "cat  20 19" : "cat  19 20"));
        QVERIFY(evidence(tb).contains(withoutLast ? "cat neko 20 0" : "cat neko 19 0"));
        QVERIFY(!evidence(tb).join(',').contains("shared"));
        if (withoutLast)
            learn(tb, "last", {"shared"}, {"shared"});
        else
            learn(tb, "last", {"cat"}, {"neko"});
        QCOMPARE(rows(tb), QStringList{"cat learned neko"});
        QCOMPARE(evidence(tb), QStringList());
        QCOMPARE(evidencePosts(tb).size(), 40);

        const core::TagMatch learned{How::Learned, "neko"};
        std::optional<TagMatcher::Matches> known;
        matcher(tb).cached(kBooru, {"cat"}, nullptr,
                           [&](const TagMatcher::Matches &m, const QStringList &,
                               const TagMatcher::Matches &) { known = m; });
        QTRY_VERIFY(known);
        QCOMPARE(known->value("cat"), learned);
        QCOMPARE(resolve(tb, {"cat"}).matches.value("cat"), learned);
        // No longer missing: no more evidence.
        learnMany(tb, "c", 1, {"cat"}, {"neko"});
        QCOMPARE(evidence(tb), QStringList());
        QCOMPARE(evidencePosts(tb).size(), 40);
        QCOMPARE(site.server.requests().size(), 0);
    }

    void learningNeedsAgreement_data()
    {
        QTest::addColumn<int>("agreeing"); // of 20 files with the tag
        QTest::addColumn<int>("against");  // of 20 files without it
        QTest::addColumn<QStringList>("there");
        QTest::addColumn<QString>("row");
        const QString missing = "cat missing NULL", learned = "cat learned neko";
        QTest::newRow("17 of 20") << 17 << 0 << QStringList{"neko"} << missing;
        QTest::newRow("18 of 20") << 18 << 0 << QStringList{"neko"} << learned;
        QTest::newRow("18 of 20 with it") << 18 << 2 << QStringList{"neko"} << learned;
        QTest::newRow("18 of 21 with it") << 18 << 3 << QStringList{"neko"} << missing;
        QTest::newRow("two candidates") << 18 << 0 << QStringList{"neko", "kitty"} << missing;
    }
    void learningNeedsAgreement()
    {
        QFETCH(int, agreeing);
        QFETCH(int, against);
        QFETCH(QStringList, there);
        QFETCH(QString, row);
        TestBackend tb;
        store(tb, "cat", "missing");
        learnMany(tb, "with", agreeing, {"cat"}, there);
        learnMany(tb, "other", 20 - agreeing, {"cat"}, {});
        learnMany(tb, "against", against, {}, there);
        learnMany(tb, "without", 20 - against, {}, {});
        QCOMPARE(rows(tb), QStringList{row});
    }

    // The searched tag is on every file there under its own name: it never stands for another.
    void aTagThatStandsForAnotherIsNoCandidate_data()
    {
        QTest::addColumn<QString>("name"); // the other tag of the files with the missing one
        QTest::addColumn<QString>("there");
        QTest::addColumn<QString>("match"); // stored for it, if any
        QTest::newRow("a stored match") << "miku" << "miku_(vocaloid)" << "miku_(vocaloid)";
        QTest::newRow("another spelling") << "hatsune-miku" << "Hatsune_Miku" << "";
    }
    void aTagThatStandsForAnotherIsNoCandidate()
    {
        QFETCH(QString, name);
        QFETCH(QString, there);
        QFETCH(QString, match);
        for (const bool named : {false, true}) { // whether the missing tag has a name there
            TestBackend tb;
            store(tb, "long_twintails", "missing");
            if (!match.isEmpty())
                store(tb, name, "qualifier", match);
            learnMany(tb, "with", 20, {name, "long_twintails"},
                      named ? QStringList{there, "twin_tails"} : QStringList{there});
            learnMany(tb, "without", 20, {}, {});
            QCOMPARE(rows(tb).first(), QString(named ? "long_twintails learned twin_tails"
                                                     : "long_twintails missing NULL"));
        }
    }

    // Its own spelling is the best candidate a missing tag can have.
    void anotherSpellingOfTheMissingTagIsLearned()
    {
        TestBackend tb;
        store(tb, "long-hair", "missing");
        learnMany(tb, "with", 20, {"long-hair"}, {"long_hair"});
        learnMany(tb, "without", 20, {}, {});
        QCOMPARE(rows(tb), QStringList{"long-hair learned long_hair"});
    }

    void aTagOnNearlyEveryFileIsNeverLearned()
    {
        TestBackend tb;
        store(tb, "cat", "missing");
        for (int i = 0; i < 5; ++i) {
            learnMany(tb, QStringLiteral("with%1_").arg(i), 10, {"cat"}, {"everywhere"});
            learnMany(tb, QStringLiteral("without%1_").arg(i), 9, {}, {"everywhere"});
            learnMany(tb, QStringLiteral("none%1_").arg(i), 1, {}, {});
        }
        QCOMPARE(rows(tb), QStringList{"cat missing NULL"});
        QVERIFY(evidence(tb).contains("cat everywhere 50 45"));
    }

    // All files with the tag are by one artist at first, then by others.
    void anArtistsTagIsNotLearned()
    {
        TestBackend tb;
        store(tb, "cat", "missing");
        learnMany(tb, "artist", 20, {"cat"}, {"someone_(artist)"});
        QCOMPARE(rows(tb), QStringList{"cat missing NULL"});
        learnMany(tb, "others", 20, {"cat"}, {});
        QCOMPARE(rows(tb), QStringList{"cat missing NULL"});
        learnMany(tb, "without", 20, {}, {});
        QCOMPARE(rows(tb), QStringList{"cat missing NULL"});
    }

    // Files with the candidate and without the tag count from before their first common file.
    void earlierCounterexamplesCount_data()
    {
        QTest::addColumn<QStringList>("typed"); // on the files with the candidate alone
        QTest::newRow("only there") << QStringList{};
        QTest::newRow("also here") << QStringList{"neko"};
    }
    void earlierCounterexamplesCount()
    {
        QFETCH(QStringList, typed);
        TestBackend tb;
        store(tb, "cat", "missing");
        learnMany(tb, "first", 1, {"cat"}, {});
        learnMany(tb, "unrelated", 20, {}, {});
        learnMany(tb, "against", 10, typed, {"neko"});
        learnMany(tb, "with", 19, {"cat"}, {"neko"});
        QCOMPARE(rows(tb), QStringList{"cat missing NULL"});
        QVERIFY(evidence(tb).contains("cat  20 30"));
        QVERIFY(evidence(tb).contains("cat neko 19 10"));
        QVERIFY(baseline(tb).contains("neko 29"));
    }

    // The same files, the candidate's other ones before the tag's first: they say nothing about it.
    void filesFromBeforeTheTagWasTrackedDoNotCount()
    {
        TestBackend tb;
        store(tb, "dog", "missing");
        learn(tb, "tracks", {"dog"}, {"inu"}); // from here on every file counts
        learnMany(tb, "before", 10, {}, {"neko"});
        QVERIFY(baseline(tb).contains("neko 10"));
        store(tb, "cat", "missing");
        learnMany(tb, "with", 19, {"cat"}, {"neko"});
        learnMany(tb, "first", 1, {"cat"}, {});
        QVERIFY(evidence(tb).contains("cat neko 19 0"));
        learnMany(tb, "unrelated", 20, {}, {});
        QCOMPARE(rows(tb).first(), QString("cat learned neko"));
    }

    void theBoorusOwnRowsTrackNothing()
    {
        TestBackend tb;
        store(tb, "cat", "missing");
        learn(tb, "a", {"cat", "both"}, {"neko", "neko", "", "both"});
        QCOMPARE(baseline(tb), (QStringList{"both 1", "neko 1"})); // no row without a tag
        QVERIFY(correct(tb, "cat", "mine").ok);
        QCOMPARE(evidence(tb), QStringList());
        learn(tb, "b", {"dog"}, {"neko"}); // nothing is tracked any more
        QCOMPARE(evidencePosts(tb), QStringList{kBooru + " a"});
        QCOMPARE(baseline(tb), (QStringList{"both 1", "neko 1"}));
    }

    // Whatever files the other name is on, and whenever its match was stored.
    void aTagAnotherNameHasIsNotLearned_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("how");
        QTest::newRow("its own name") << "neko" << "same";
        QTest::newRow("another name") << "kitty" << "learned";
        QTest::newRow("a correction") << "kitty" << "user";
    }
    void aTagAnotherNameHasIsNotLearned()
    {
        QFETCH(QString, name);
        QFETCH(QString, how);
        for (const bool storedFirst : {true, false}) {
            for (const bool named : {false, true}) { // whether another tag fits as well
                TestBackend tb;
                store(tb, "cat", "missing");
                if (storedFirst)
                    store(tb, name, how, "neko");
                learnMany(tb, "with", 20, {"cat"},
                          named ? QStringList{"neko", "gato"} : QStringList{"neko"});
                if (!storedFirst)
                    store(tb, name, how, "neko");
                learnMany(tb, "without", 20, {}, {});
                QCOMPARE(rows(tb), (QStringList{named ? "cat learned gato" : "cat missing NULL",
                                                name + ' ' + how + " neko"}));
            }
        }
    }

    void twoNamesNeverLearnOneTag()
    {
        TestBackend tb;
        store(tb, "cat", "missing");
        store(tb, "kitty", "missing");
        store(tb, "dog", "missing");
        learnMany(tb, "dog", 1, {"dog"}, {"inu"});
        learnMany(tb, "with", 20, {"cat", "kitty"}, {"neko"});
        learnMany(tb, "dogs", 20, {"dog"}, {"inu"}); // enough for all three
        QCOMPARE(rows(tb),
                 (QStringList{"cat missing NULL", "dog learned inu", "kitty missing NULL"}));
        // Once one of them has it, the other is still not it.
        QVERIFY(correct(tb, "kitty", "neko").ok);
        learnMany(tb, "more", 1, {"cat"}, {"neko"});
        QCOMPARE(rows(tb), (QStringList{"cat missing NULL", "dog learned inu", "kitty user neko"}));
    }

    void categoriesMustNotDiffer_data()
    {
        QTest::addColumn<QString>("tags"); // rows of source_tags
        QTest::addColumn<bool>("learned");
        const QString row = "('%1', '%2', '%3', 5, 0)";
        const QString cat = row.arg("gelbooru", "cat", "general");
        QTest::newRow("differ") << cat + ',' + row.arg(kBooru, "neko", "artist") << false;
        QTest::newRow("equal") << cat + ',' + row.arg(kBooru, "neko", "general") << true;
        QTest::newRow("one unknown") << cat + ',' + row.arg(kBooru, "neko", "unknown") << true;
        QTest::newRow("one a miss") << cat + ',' + row.arg(kBooru, "neko", "") << true;
        QTest::newRow("one absent") << cat << true;
        // The other booru's row for the typed name says nothing about the tag the user means.
        QTest::newRow("the name's own there")
            << row.arg(kBooru, "cat", "artist") + ',' + row.arg(kBooru, "neko", "general") << true;
    }
    void categoriesMustNotDiffer()
    {
        QFETCH(QString, tags);
        QFETCH(bool, learned);
        TestBackend tb;
        TagSite site;
        join(tb, site);
        store(tb, "cat", "missing");
        exec(tb, "insert into source_tags (source, name, category, count, fetched_at) values " + tags);
        learnMany(tb, "with", 20, {"cat"}, {"neko"});
        learnMany(tb, "without", 20, {}, {});
        QCOMPARE(rows(tb), QStringList{learned ? "cat learned neko" : "cat missing NULL"});
        QCOMPARE(site.server.requests().size(), 0);
    }

    void aSharedPostCountsOncePerBooru()
    {
        TestBackend tb;
        store(tb, "cat", "missing");
        exec(tb, "insert into tag_matches values ('tbib.org', 'cat', NULL, 'missing', 0)");
        for (int i = 0; i < 25; ++i) {
            learn(tb, "same", {"cat"}, {"neko"});
            learn(tb, "without", {"dog", QString()}, {"neko"});
        }
        QCOMPARE(evidence(tb), (QStringList{"cat  1 1", "cat neko 1 1"}));
        // Another booru's copy, known later, still counts there.
        matcher(tb).learn({"gelbooru", "same", {"cat"}},
                          {{kBooru, "same", {"neko"}}, {"tbib.org", "same", {"gato"}}});
        QCOMPARE(evidence(tb), (QStringList{"cat  1 1", "cat  1 0", "cat gato 1 0", "cat neko 1 1"}));
        QCOMPARE(evidencePosts(tb),
                 (QStringList{kBooru + " same", kBooru + " without", "tbib.org same"}));
    }

    // Only a stored miss gathers evidence, of any age; without one the post isn't used up.
    void onlyMissingTagsGatherEvidence()
    {
        TestBackend tb;
        store(tb, "cat", "same", "cat");
        learn(tb, "a", {"cat", "never_looked_up"}, {"neko"});
        QCOMPARE(evidence(tb), QStringList());
        QCOMPARE(evidencePosts(tb), QStringList());
        store(tb, "cat", "missing");
        age(tb, 10 * TagMatcher::kMissTtlMs);
        learn(tb, "b", {"dog"}, {"neko"}); // nothing is tracked yet
        QCOMPARE(evidencePosts(tb), QStringList());
        learn(tb, "a", {"cat", "never_looked_up"}, {"neko"});
        QCOMPARE(evidence(tb), (QStringList{"cat  1 0", "cat neko 1 0"}));
        QCOMPARE(evidencePosts(tb), QStringList{kBooru + " a"});
        // One file counts for one missing tag and against another.
        store(tb, "dog", "missing");
        learn(tb, "b", {"dog"}, {"neko", "inu"});
        QCOMPARE(evidence(tb), (QStringList{"cat  1 1", "cat neko 1 1", "dog  1 0", "dog inu 1 0",
                                            "dog neko 1 0"}));
    }

    void learningSkipsWhatIsNoCopyOrNoPlainTag()
    {
        TestBackend tb;
        store(tb, "cat", "missing");
        store(tb, "a*", "missing");
        learn(tb, "", {"cat"}, {"neko"});
        matcher(tb).learn({kBooru, "a", {"cat"}}, {{kBooru, "a", {"neko"}}});
        QCOMPARE(evidencePosts(tb), QStringList());
        learn(tb, "b", {"a*"}, {"neko"});
        QCOMPARE(evidencePosts(tb), QStringList());
        learn(tb, "c", {"cat", "", "cat"}, {"", "neko", "neko", "sort:score", "b*", "-x", "Neko"});
        QCOMPARE(evidence(tb), (QStringList{"cat  1 0", "cat Neko 1 0", "cat neko 1 0"}));
    }

    // A row that stopped being missing keeps what it holds, whatever the evidence says.
    void learningOverwritesOnlyAMiss_data()
    {
        QTest::addColumn<QString>("how");
        QTest::newRow("correction") << "user";
        QTest::newRow("lookup") << "folded";
    }
    void learningOverwritesOnlyAMiss()
    {
        QFETCH(QString, how);
        TestBackend tb;
        store(tb, "cat", "missing");
        learnMany(tb, "with", 19, {"cat"}, {"neko"});
        learnMany(tb, "without", 20, {}, {});
        store(tb, "cat", how, "mine");
        learnMany(tb, "b", 5, {"cat"}, {"neko"});
        learnMany(tb, "c", 5, {}, {});
        QCOMPARE(rows(tb), QStringList{"cat " + how + " mine"});
    }

    void aStoredMatchEndsTheEvidence()
    {
        TestBackend tb;
        TagSite site;
        join(tb, site);
        store(tb, "cat", "missing");
        store(tb, "dog", "missing");
        learn(tb, "a", {"cat", "dog"}, {"neko"});
        QVERIFY(correct(tb, "cat", "mine").ok);
        QCOMPARE(evidence(tb), (QStringList{"dog  1 0", "dog neko 1 0"}));
        age(tb, TagMatcher::kMissTtlMs + 1000);
        QCOMPARE(resolve(tb, {"dog"}).matches.value("dog").how, How::Missing); // still a miss
        QCOMPARE(evidence(tb), (QStringList{"dog  1 0", "dog neko 1 0"}));
        site.tags = {{"dog", {0, 5}}};
        age(tb, TagMatcher::kMissTtlMs + 1000);
        QCOMPARE(resolve(tb, {"dog"}).matches.value("dog").how, How::Same);
        QCOMPARE(evidence(tb), QStringList());
    }

    // A failure half way leaves neither the post nor its counts.
    void failedLearningLeavesNothing()
    {
        TestBackend tb;
        store(tb, "cat", "missing");
        exec(tb, "create trigger refuse before insert on tag_evidence when new.candidate = 'bad' "
                 "begin select raise(abort, 'refused'); end");
        const QRegularExpression warning("Could not learn from a shared post:");
        QTest::ignoreMessage(QtWarningMsg, warning);
        learn(tb, "a", {"cat"}, {"neko", "bad"});
        QCOMPARE(evidence(tb), QStringList());
        QCOMPARE(evidencePosts(tb), QStringList());
        learn(tb, "a", {"cat"}, {"neko"});
        QCOMPARE(evidence(tb), (QStringList{"cat  1 0", "cat neko 1 0"}));

        // The stored matches can't be read: the file is not used up.
        exec(tb, "alter table tag_matches rename to away");
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Could not read the tag matches:"));
        QTest::ignoreMessage(QtWarningMsg, warning);
        learn(tb, "b", {"cat"}, {"neko"});
        QCOMPARE(evidencePosts(tb), QStringList{kBooru + " a"});
    }

    void lookupsOfOneNameJoin()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"sky", {0, 5}}};
        site.hold = true;
        join(tb, site);
        QList<Answer> answers;
        const auto ask = [&] {
            matcher(tb).resolve(kBooru, {"sky"}, nullptr, [&](bool ok, const TagMatcher::Matches &m) {
                answers << Answer{ok, m};
            });
        };
        ask();
        ask();
        QTRY_COMPARE(site.server.held(), 1);
        ask(); // while the request is out
        QTest::qWait(50);
        site.server.release();
        QTRY_COMPARE(answers.size(), 3);
        for (const Answer &a : answers)
            QCOMPARE(a.matches.value("sky").how, How::Same);
        QCOMPARE(site.asked(), QStringList{"sky"});
    }

    void cachedAsksNothing()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"sky", {0, 5}}};
        join(tb, site);
        resolve(tb, {"sky", "gone"});
        const qsizetype asked = site.asked().size();
        std::optional<std::pair<TagMatcher::Matches, QStringList>> out;
        TagMatcher::Matches old;
        const auto cached = [&](const QStringList &names) {
            out.reset();
            matcher(tb).cached(kBooru, names, nullptr,
                               [&](const TagMatcher::Matches &known, const QStringList &unknown,
                                   const TagMatcher::Matches &stale) {
                                   out = {known, unknown};
                                   old = stale;
                               });
            if (!QTest::qWaitFor([&] { return out.has_value(); }, 5000))
                qFatal("never answered");
        };
        cached({"new", "sky", "gone", "new"});
        QVERIFY(out);
        QCOMPARE(out->first.size(), 2);
        QCOMPARE(out->second, QStringList{"new"});
        age(tb, TagMatcher::kMissTtlMs + 1000); // the miss is stale, the match is not
        cached({"sky", "gone"});
        QVERIFY(out);
        QCOMPARE(out->first.keys(), QStringList{"sky"});
        QCOMPARE(out->second, QStringList{"gone"});
        QVERIFY(old.isEmpty());
        age(tb, TagMatcher::kMatchTtlMs + 1000); // both are: only the match is handed out as such
        cached({"sky", "gone"});
        QVERIFY(out->first.isEmpty());
        QCOMPARE(out->second, (QStringList{"sky", "gone"}));
        QCOMPARE(old, (TagMatcher::Matches{{"sky", {How::Same, "sky"}}}));
        QCOMPARE(site.asked().size(), asked);
    }

    void unusableBooruIsNotAsked()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"sky", {0, 5}}};
        join(tb, site);
        QVERIFY(runOn(*tb.backend, &BooruRegistry::setEnabled, kBooru, false).ok);
        QVERIFY(!resolve(tb, {"sky"}).ok);
        QVERIFY(!resolve(tb, {"sky"}, "never.added.org").ok);
        QVERIFY(runOn(*tb.backend, &BooruRegistry::setEnabled, kBooru, true).ok);
        tb.backend->setSafeMode(true);
        QVERIFY(!resolve(tb, {"sky"}).ok);
        QCOMPARE(site.asked(), QStringList());
        QCOMPARE(rows(tb), QStringList());
    }

    void goneCallersStopTheLookup()
    {
        TestBackend tb;
        TagSite site;
        site.hold = true;
        join(tb, site);
        bool called = false;
        const auto ask = [&](const QString &name, QObject *context) {
            matcher(tb).resolve(kBooru, {name}, context,
                                [&](bool, const TagMatcher::Matches &) { called = true; });
        };
        auto *first = new QObject;
        auto *second = new QObject;
        ask("a_b", first);
        ask("a_b", second);
        QTRY_COMPARE(site.server.held(), 1);
        delete first;
        delete second;
        site.hold = false;
        site.server.release();
        QTest::qWait(150);
        QVERIFY(!called);
        QCOMPARE(site.asked(), QStringList{"a_b"}); // no further step
        QCOMPARE(rows(tb), QStringList());
        // The name can be looked up again.
        QVERIFY(resolve(tb, {"a_b"}).ok);
    }

    void oneCallerLeavingKeepsTheLookup()
    {
        TestBackend tb;
        TagSite site;
        site.tags = {{"sky", {0, 5}}};
        site.hold = true;
        join(tb, site);
        auto *gone = new QObject;
        bool goneCalled = false;
        std::optional<bool> stays;
        matcher(tb).resolve(kBooru, {"sky"}, gone,
                            [&](bool, const TagMatcher::Matches &) { goneCalled = true; });
        matcher(tb).resolve(kBooru, {"sky"}, nullptr,
                            [&](bool ok, const TagMatcher::Matches &) { stays = ok; });
        QTRY_COMPARE(site.server.held(), 1);
        delete gone;
        site.server.release();
        QTRY_VERIFY(stays);
        QVERIFY(*stays);
        QVERIFY(!goneCalled);
    }

    // Switched off with four requests out and the rest waiting: everything answers, nothing is
    // stored as a miss.
    void switchedOffWhileWaiting_data()
    {
        QTest::addColumn<QString>("booru");
        QTest::newRow("another booru") << kBooru;
        QTest::newRow("Gelbooru") << QString("gelbooru");
    }
    void switchedOffWhileWaiting()
    {
        QFETCH(QString, booru);
        TestBackend tb;
        TagSite site;
        site.hold = true;
        join(tb, site);
        if (booru != kBooru)
            QVERIFY(runOn(*tb.backend, &BooruRegistry::setDefault, kBooru).ok);
        QStringList names;
        for (int i = 0; i < 10; ++i)
            names << QStringLiteral("t%1").arg(i);
        std::optional<Answer> out;
        matcher(tb).resolve(booru, names, nullptr,
                            [&](bool ok, const TagMatcher::Matches &m) { out = Answer{ok, m}; });
        QTRY_COMPARE(site.server.held(), 4); // at most four at once
        QVERIFY(runOn(*tb.backend, &BooruRegistry::setEnabled, booru, false).ok);
        site.server.release();
        QTRY_VERIFY(out);
        QVERIFY(!out->ok);
        QVERIFY(out->matches.isEmpty());
        QCOMPARE(site.asked().size(), 4);
        QCOMPARE(rows(tb), QStringList());
    }

    void shutdownDuringLookups()
    {
        TagSite site;
        site.hold = true;
        QObject context;
        bool called = false;
        {
            TestBackend tb;
            join(tb, site);
            QStringList names;
            for (int i = 0; i < 10; ++i)
                names << QStringLiteral("t%1").arg(i);
            matcher(tb).resolve(kBooru, names, &context,
                                [&](bool, const TagMatcher::Matches &) { called = true; });
            QTRY_COMPARE(site.server.held(), 4);
        }
        site.server.release();
        QTest::qWait(50);
        QVERIFY(!called);
    }
};

QTEST_MAIN(TstTagMatcher)
#include "tst_tagmatcher.moc"
