#include <QtTest>

#include "backend/backend.h"
#include "backend/net/destinationpolicy.h"
#include "backend/source/booruregistry.h"
#include "backend/source/gelbooruclient.h"
#include "backendtestutil.h"
#include "heldsecretstore.h"
#include "core/booruprofile.h"
#include "svccall.h"

#include <QSqlQuery>

using namespace panbooru;
using namespace panbooru::backend;

namespace
{

core::BooruProfile knownBooru(const QString &id)
{
    for (const core::BooruProfile &p : core::knownBoorus())
        if (p.id == id)
            return p;
    qFatal("unknown booru");
}

/// Records the destinations it is given; never contacts anything.
class RecordingFetcher : public SafeFetcher
{
public:
    QList<DestinationOptions> destinations{DestinationOptions()};
    int calls = 0;
    void fetch(const QUrl &, FetchKind, QObject *, Done, qint64) override {}
    void download(const QUrl &, FetchKind, const QString &, QObject *, Progress, Done,
                  std::function<bool()>) override
    {
    }
    void setDestinations(const QList<DestinationOptions> &list) override
    {
        destinations = list;
        ++calls;
    }
};

DestinationOptions gelbooruOptions()
{
    return DestinationOptions::forProfile(core::gelbooruProfile());
}

/// A backend over a data dir that outlives it, so a test can reopen the same library.
struct Library {
    QTemporaryDir dir;
    std::unique_ptr<Backend> backend;
    RecordingFetcher *fetcher = nullptr;

    DataPaths paths() const { return {dir.path() + "/data", dir.path() + "/cache"}; }
    /// Opens the backend without waiting for the registry to load.
    void openOnly(std::unique_ptr<SecretStore> secrets = nullptr)
    {
        backend.reset();
        backend = std::make_unique<Backend>(paths(), std::move(secrets));
        auto f = std::make_unique<RecordingFetcher>();
        fetcher = f.get();
        backend->setFetcher(std::move(f));
        QString err;
        if (!backend->open(&err))
            qFatal("backend open failed: %s", qPrintable(err));
    }
    void open(std::unique_ptr<SecretStore> secrets = nullptr)
    {
        openOnly(std::move(secrets));
        waitForBoorus(*backend);
    }
    BooruRegistry *registry() const { return backend->service<BooruRegistry>(); }
    Result add(const core::BooruProfile &p, const QByteArray &icon = {})
    {
        return runOn(*backend, &BooruRegistry::add, p, icon);
    }
    Result remove(const QString &id) { return runOn(*backend, &BooruRegistry::remove, id); }
    Result setEnabled(const QString &id, bool on)
    {
        return runOn(*backend, &BooruRegistry::setEnabled, id, on);
    }
    Result setDefault(const QString &id) { return runOn(*backend, &BooruRegistry::setDefault, id); }
    void sql(const QString &statement)
    {
        backend->db().runBlocking([statement](QSqlDatabase &db) {
            QSqlQuery q(db);
            if (!q.exec(statement))
                qFatal("sql failed");
        });
    }
    QStringList ids() const
    {
        QStringList out;
        for (const auto &e : registry()->entries())
            out << e.profile.id;
        return out;
    }
    QString storedDefault() const
    {
        for (const auto &e : registry()->entries())
            if (e.isDefault)
                return e.profile.id;
        return {};
    }
};

} // namespace

class TestBooruRegistry : public QObject
{
    Q_OBJECT
private slots:
    void startsWithGelbooruAsDefault()
    {
        Library lib;
        lib.open();
        const auto entries = lib.registry()->entries();
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries[0].profile, core::gelbooruProfile());
        QVERIFY(entries[0].enabled);
        QVERIFY(entries[0].isDefault);
        QVERIFY(entries[0].iconPng.isEmpty());
        QCOMPARE(lib.registry()->defaultBooru(false), QStringLiteral("gelbooru"));
        QCOMPARE(lib.registry()->defaultBooru(true), QStringLiteral("gelbooru"));
        QCOMPARE(lib.registry()->profile("gelbooru"), core::gelbooruProfile());
        QVERIFY(!lib.registry()->profile("xbooru.com"));
        QCOMPARE(lib.fetcher->destinations, QList<DestinationOptions>{gelbooruOptions()});
    }

    void storesAndReloads()
    {
        Library lib;
        lib.open();
        const QByteArray icon("\x89PNG fake", 9);
        QVERIFY(lib.add(knownBooru("safebooru.org"), icon).ok);
        QVERIFY(lib.add(knownBooru("xbooru.com")).ok);
        QVERIFY(lib.setEnabled("xbooru.com", false).ok);
        lib.open();
        const auto entries = lib.registry()->entries();
        QCOMPARE(entries.size(), 3);
        QCOMPARE(lib.ids(), (QStringList{"gelbooru", "safebooru.org", "xbooru.com"}));
        QCOMPARE(entries[1].profile, knownBooru("safebooru.org"));
        QVERIFY(entries[1].enabled);
        QVERIFY(!entries[1].isDefault);
        QCOMPARE(entries[1].iconPng, icon);
        QVERIFY(!entries[2].enabled);
        QCOMPARE(lib.storedDefault(), QStringLiteral("gelbooru"));
    }

    void defaultCantBeSwitchedOffOrRemoved()
    {
        Library lib;
        lib.open();
        QCOMPARE(lib.setEnabled("gelbooru", false).code, QStringLiteral("CONFLICT"));
        QCOMPARE(lib.remove("gelbooru").code, QStringLiteral("CONFLICT"));
        QVERIFY(lib.add(knownBooru("safebooru.org")).ok);
        QVERIFY(lib.setDefault("safebooru.org").ok);
        QCOMPARE(lib.storedDefault(), QStringLiteral("safebooru.org"));
        QCOMPARE(lib.setEnabled("safebooru.org", false).code, QStringLiteral("CONFLICT"));
        QCOMPARE(lib.remove("safebooru.org").code, QStringLiteral("CONFLICT"));
        // Gelbooru, no longer the default, can be switched off but still not removed.
        QVERIFY(lib.setEnabled("gelbooru", false).ok);
        QCOMPARE(lib.remove("gelbooru").code, QStringLiteral("CONFLICT"));
        QCOMPARE(lib.setDefault("gelbooru").code, QStringLiteral("BAD_REQUEST"));
        QCOMPARE(lib.setDefault("tbib.org").code, QStringLiteral("NOT_FOUND"));
        lib.open();
        QCOMPARE(lib.storedDefault(), QStringLiteral("safebooru.org"));
        QVERIFY(!lib.registry()->entries()[0].enabled);
    }

    void removeDeletesItsCredentialsAndKeepsSavedPosts()
    {
        Library lib;
        lib.open();
        QVERIFY(lib.add(knownBooru("rule34.xxx")).ok);
        const BooruSecretKeys keys = secretKeys("rule34.xxx");
        const BooruSecretKeys gelbooru = secretKeys("gelbooru");
        auto &secrets = lib.backend->secrets();
        QVERIFY(secrets.set(keys.userId, "7"));
        QVERIFY(secrets.set(keys.apiKey, "k"));
        QVERIFY(secrets.set(keys.validated, "1"));
        QVERIFY(secrets.set(gelbooru.userId, "8"));
        QVERIFY(secrets.set(gelbooru.apiKey, "g"));
        const QJsonObject post{{"remoteId", "rule34.xxx:5"},
                               {"tags", QJsonArray{"solo"}},
                               {"width", 800},
                               {"height", 600},
                               {"rating", "questionable"},
                               {"fileUrl", "https://api-cdn.rule34.xxx/images/1/a.jpg"}};
        const QString itemId =
            svc::addFavorite(*lib.backend, post).data.toObject().value("itemId").toString();
        QVERIFY(!itemId.isEmpty());

        QVERIFY(lib.remove("rule34.xxx").ok);
        QCOMPARE(lib.ids(), QStringList{"gelbooru"});
        QVERIFY(!lib.registry()->profile("rule34.xxx"));
        QCOMPARE(secrets.get(keys.userId), QString());
        QCOMPARE(secrets.get(keys.apiKey), QString());
        QCOMPARE(secrets.get(keys.validated), QString());
        QCOMPARE(secrets.get(gelbooru.userId), QStringLiteral("8"));
        QCOMPARE(secrets.get(gelbooru.apiKey), QStringLiteral("g"));
        int items = 0;
        lib.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("select count(*) from saved_items where id = ?");
            q.addBindValue(itemId);
            q.exec();
            q.next();
            items = q.value(0).toInt();
        });
        QCOMPARE(items, 1);
        QCOMPARE(lib.remove("rule34.xxx").code, QStringLiteral("NOT_FOUND"));
        lib.open();
        QCOMPARE(lib.ids(), QStringList{"gelbooru"});
    }

    void needsKeyWithoutKeyIsNotUsable()
    {
        Library lib;
        lib.open();
        QVERIFY(lib.add(knownBooru("rule34.xxx")).ok);
        QVERIFY(!lib.registry()->usable("rule34.xxx", false));
        const BooruSecretKeys keys = secretKeys("rule34.xxx");
        QVERIFY(lib.backend->secrets().set(keys.userId, "7"));
        QVERIFY(!lib.registry()->usable("rule34.xxx", false));
        QVERIFY(lib.backend->secrets().set(keys.apiKey, "k"));
        QVERIFY(lib.registry()->usable("rule34.xxx", false));
        QVERIFY(lib.setEnabled("rule34.xxx", false).ok);
        QVERIFY(!lib.registry()->usable("rule34.xxx", false));
        // Gelbooru keeps today's rule: searchable without a key.
        QVERIFY(lib.registry()->usable("gelbooru", false));
        QVERIFY(lib.registry()->usable("gelbooru", true));
        QVERIFY(!lib.registry()->usable("tbib.org", false));
        QVERIFY(lib.add(knownBooru("tbib.org")).ok);
        QVERIFY(lib.registry()->usable("tbib.org", false));
    }

    void safeWorkspaceSearchesGelbooruOnly()
    {
        Library lib;
        lib.open();
        // safebooru.org has General posts; a safe workspace still doesn't search it.
        QVERIFY(lib.add(knownBooru("safebooru.org")).ok);
        QVERIFY(lib.setDefault("safebooru.org").ok);
        QVERIFY(lib.registry()->usable("safebooru.org", false));
        QVERIFY(!lib.registry()->usable("safebooru.org", true));
        QVERIFY(lib.registry()->usable("gelbooru", true));
        QCOMPARE(lib.registry()->defaultBooru(false), QStringLiteral("safebooru.org"));
        QCOMPARE(lib.registry()->defaultBooru(true), QStringLiteral("gelbooru"));
        // Nothing usable in a safe workspace: no booru.
        QVERIFY(lib.setEnabled("gelbooru", false).ok);
        QCOMPARE(lib.registry()->defaultBooru(true), QString());
    }

    void destinationsFollowEveryChange()
    {
        Library lib;
        lib.open();
        int changes = 0;
        QList<DestinationOptions> atSignal;
        connect(lib.registry(), &BooruRegistry::changed, this, [&] {
            ++changes;
            atSignal = lib.fetcher->destinations;
        });
        QVERIFY(lib.add(knownBooru("rule34.xxx")).ok);
        QVERIFY(lib.add(knownBooru("tbib.org")).ok);
        const auto rule34 = DestinationOptions::forProfile(knownBooru("rule34.xxx"));
        const auto tbib = DestinationOptions::forProfile(knownBooru("tbib.org"));
        QCOMPARE(lib.fetcher->destinations, (QList<DestinationOptions>{gelbooruOptions(), rule34, tbib}));
        QCOMPARE(atSignal, lib.fetcher->destinations);
        QCOMPARE(changes, 2);

        QVERIFY(lib.setEnabled("rule34.xxx", false).ok);
        auto mediaOnly = rule34;
        mediaOnly.mediaOnly = true;
        QCOMPARE(lib.fetcher->destinations, (QList<DestinationOptions>{gelbooruOptions(), mediaOnly, tbib}));
        QCOMPARE(atSignal, lib.fetcher->destinations);

        QVERIFY(lib.setDefault("tbib.org").ok);
        QVERIFY(lib.setEnabled("gelbooru", false).ok);
        DestinationOptions gelbooruMedia = gelbooruOptions();
        gelbooruMedia.mediaOnly = true;
        QCOMPARE(lib.fetcher->destinations,
                 (QList<DestinationOptions>{gelbooruMedia, mediaOnly, tbib}));

        QVERIFY(lib.remove("rule34.xxx").ok);
        QCOMPARE(lib.fetcher->destinations, (QList<DestinationOptions>{gelbooruMedia, tbib}));
        QCOMPARE(atSignal, lib.fetcher->destinations);

        // A reload gives the same list.
        lib.open();
        QCOMPARE(lib.fetcher->destinations, (QList<DestinationOptions>{gelbooruMedia, tbib}));
    }

    void probeAddsItsCandidateLastAndStoresNothing()
    {
        Library lib;
        lib.open();
        QVERIFY(lib.add(knownBooru("tbib.org")).ok);
        const auto tbib = DestinationOptions::forProfile(knownBooru("tbib.org"));
        const auto hypno = DestinationOptions::forProfile(knownBooru("hypnohub.net"));
        QVERIFY(lib.registry()->setProbe(knownBooru("hypnohub.net")));
        QCOMPARE(lib.fetcher->destinations, (QList<DestinationOptions>{gelbooruOptions(), tbib, hypno}));
        QVERIFY(!lib.registry()->profile("hypnohub.net"));
        // Other changes keep the probe.
        QVERIFY(lib.setEnabled("tbib.org", false).ok);
        auto tbibMedia = tbib;
        tbibMedia.mediaOnly = true;
        QCOMPARE(lib.fetcher->destinations, (QList<DestinationOptions>{gelbooruOptions(), tbibMedia, hypno}));
        QVERIFY(lib.registry()->setProbe(std::nullopt));
        QCOMPARE(lib.fetcher->destinations, (QList<DestinationOptions>{gelbooruOptions(), tbibMedia}));
        // An unreadable candidate widens nothing.
        auto bad = knownBooru("hypnohub.net");
        bad.apiHost = "evil.example";
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Refused a booru candidate"));
        QVERIFY(!lib.registry()->setProbe(bad));
        QCOMPARE(lib.fetcher->destinations, (QList<DestinationOptions>{gelbooruOptions(), tbibMedia}));
        lib.open();
        QCOMPARE(lib.ids(), (QStringList{"gelbooru", "tbib.org"}));
    }

    void addRefusesOverlapsAndBadProfiles()
    {
        Library lib;
        lib.open();
        QVERIFY(lib.add(knownBooru("rule34.xxx")).ok);
        QCOMPARE(lib.add(knownBooru("rule34.xxx")).code, QStringLiteral("CONFLICT"));

        core::BooruProfile p = knownBooru("tbib.org");
        const auto with = [&](const QString &site, const QString &api) {
            core::BooruProfile q = p;
            q.id = q.siteHost = site;
            q.apiHost = api;
            return q;
        };
        // The API host of rule34.xxx as a site.
        QCOMPARE(lib.add(with("api.rule34.xxx", "api.rule34.xxx")).code,
                 QStringLiteral("CONFLICT"));
        // A subdomain of an existing site.
        QCOMPARE(lib.add(with("img.rule34.xxx", "img.rule34.xxx")).code,
                 QStringLiteral("CONFLICT"));
        // Gelbooru counts as existing.
        QCOMPARE(lib.add(with("gelbooru.com", "gelbooru.com")).code, QStringLiteral("CONFLICT"));
        QCOMPARE(lib.add(with("img3.gelbooru.com", "img3.gelbooru.com")).code,
                 QStringLiteral("CONFLICT"));
        // Gelbooru's own id.
        core::BooruProfile g = core::gelbooruProfile();
        QCOMPARE(lib.add(g).code, QStringLiteral("CONFLICT"));
        // A parent domain of an existing site (xxx is a label boundary; the check is symmetric).
        // Not at a label boundary: no overlap.
        QVERIFY(lib.add(with("ule34.xxx", "ule34.xxx")).ok);
        QVERIFY(lib.add(with("myrule34.xxx", "myrule34.xxx")).ok);

        // Does not survive the JSON round trip: refused.
        QCOMPARE(lib.add(with("Tbib.org", "Tbib.org")).code, QStringLiteral("BAD_REQUEST"));
        QCOMPARE(lib.add(with("tbib.org", "other.org")).code, QStringLiteral("BAD_REQUEST"));
        core::BooruProfile noName = with("tbib.org", "tbib.org");
        noName.name.clear();
        QCOMPARE(lib.add(noName).code, QStringLiteral("BAD_REQUEST"));
        core::BooruProfile wrongId = with("tbib.org", "tbib.org");
        wrongId.id = "tbib";
        QCOMPARE(lib.add(wrongId).code, QStringLiteral("BAD_REQUEST"));
        QCOMPARE(lib.ids(), (QStringList{"gelbooru", "rule34.xxx", "ule34.xxx", "myrule34.xxx"}));
    }

    void unreadableRowsAreSkipped()
    {
        Library lib;
        lib.open();
        QVERIFY(lib.add(knownBooru("tbib.org")).ok);
        lib.sql("insert into boorus (id, profile, enabled, is_default, position) values "
                "('broken.org', 'not json', 1, 0, 5), "
                "('wrong.org', '{\"name\":\"W\",\"siteHost\":\"other.org\",\"orStyle\":\"none\"}', "
                "1, 0, 6), "
                "('evil.org', "
                "'{\"name\":\"E\",\"siteHost\":\"evil.org\",\"apiHost\":\"api.gelbooru.com\","
                "\"orStyle\":\"none\"}', 1, 0, 7), "
                "('sub.tbib.org', "
                "'{\"name\":\"S\",\"siteHost\":\"sub.tbib.org\",\"orStyle\":\"none\"}', 1, 0, 8)");
        QTest::ignoreMessage(QtWarningMsg,
                             QRegularExpression("Skipped a stored booru that could not be read"));
        QTest::ignoreMessage(QtWarningMsg,
                             QRegularExpression("Skipped a stored booru that could not be read"));
        QTest::ignoreMessage(QtWarningMsg,
                             QRegularExpression("Skipped a stored booru that could not be read"));
        QTest::ignoreMessage(QtWarningMsg,
                             QRegularExpression("Skipped a stored booru whose hosts overlap"));
        lib.open();
        QCOMPARE(lib.ids(), (QStringList{"gelbooru", "tbib.org"}));
        const auto tbib = DestinationOptions::forProfile(knownBooru("tbib.org"));
        QCOMPARE(lib.fetcher->destinations, (QList<DestinationOptions>{gelbooruOptions(), tbib}));
        // An unreadable row keeps its id.
        core::BooruProfile broken = knownBooru("tbib.org");
        broken.id = broken.siteHost = broken.apiHost = "broken.org";
        QCOMPARE(lib.add(broken).code, QStringLiteral("CONFLICT"));
        QCOMPARE(lib.ids(), (QStringList{"gelbooru", "tbib.org"}));
    }

    void oddDefaultsLeaveExactlyOne()
    {
        Library lib;
        lib.open();
        QVERIFY(lib.add(knownBooru("tbib.org")).ok);
        QVERIFY(lib.add(knownBooru("safebooru.org")).ok);

        // None marked: Gelbooru.
        lib.sql("update boorus set is_default = 0");
        lib.open();
        QCOMPARE(lib.storedDefault(), QStringLiteral("gelbooru"));

        // Two marked: Gelbooru.
        lib.sql("update boorus set is_default = 1 where id in ('tbib.org', 'safebooru.org')");
        lib.sql("update boorus set is_default = 0 where id = 'gelbooru'");
        lib.open();
        QCOMPARE(lib.storedDefault(), QStringLiteral("gelbooru"));

        // A switched-off default with Gelbooru off: the first enabled one.
        lib.sql(
            "update boorus set is_default = (id = 'tbib.org'), enabled = (id = 'safebooru.org')");
        lib.open();
        QCOMPARE(lib.storedDefault(), QStringLiteral("safebooru.org"));

        // The marked default is unreadable: Gelbooru.
        lib.sql("update boorus set is_default = 0, enabled = 1");
        lib.sql("insert into boorus (id, profile, enabled, is_default, position) values "
                "('broken.org', '{}', 1, 1, 9)");
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("could not be read"));
        lib.open();
        QCOMPARE(lib.storedDefault(), QStringLiteral("gelbooru"));
        int defaults = 0;
        for (const auto &e : lib.registry()->entries())
            defaults += e.isDefault;
        QCOMPARE(defaults, 1);
    }

    void gelbooruRowMissingComesBack()
    {
        Library lib;
        lib.open();
        lib.sql("delete from boorus");
        lib.open();
        QCOMPARE(lib.ids(), QStringList{"gelbooru"});
        QCOMPARE(lib.storedDefault(), QStringLiteral("gelbooru"));
        QVERIFY(lib.setEnabled("gelbooru", true).ok);
    }

    void operationsBeforeLoadRunAfterIt()
    {
        Library lib;
        lib.open();
        QVERIFY(lib.add(knownBooru("tbib.org")).ok);
        lib.openOnly();
        // Not loaded yet: Gelbooru alone.
        QCOMPARE(lib.ids(), QStringList{"gelbooru"});
        QCOMPARE(lib.fetcher->calls, 0);
        auto loaded = std::make_shared<bool>(false);
        lib.registry()->whenLoaded([loaded] { *loaded = true; });
        QVERIFY(!*loaded);
        // Checked against the loaded state, not the one it arrived in.
        QCOMPARE(lib.add(knownBooru("tbib.org")).code, QStringLiteral("CONFLICT"));
        QVERIFY(*loaded);
        QVERIFY(lib.add(knownBooru("safebooru.org")).ok);
        QCOMPARE(lib.ids(), (QStringList{"gelbooru", "tbib.org", "safebooru.org"}));
        // Loaded: runs at once.
        bool now = false;
        lib.registry()->whenLoaded([&] { now = true; });
        QVERIFY(now);
    }

    void probeNeverSharesAStoredBoorusHosts()
    {
        Library lib;
        lib.open();
        QVERIFY(lib.add(knownBooru("tbib.org")).ok);
        QVERIFY(lib.setDefault("tbib.org").ok);
        QVERIFY(lib.setEnabled("gelbooru", false).ok);
        const auto before = lib.fetcher->destinations;
        core::BooruProfile gelbooruSite = knownBooru("tbib.org");
        gelbooruSite.id = gelbooruSite.siteHost = gelbooruSite.apiHost = "gelbooru.com";
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Refused a booru candidate"));
        QVERIFY(!lib.registry()->setProbe(gelbooruSite));
        QCOMPARE(lib.fetcher->destinations, before);

        // A switched-off rule34.xxx and its pasted API host.
        QVERIFY(lib.add(knownBooru("rule34.xxx")).ok);
        QVERIFY(lib.setEnabled("rule34.xxx", false).ok);
        const auto withRule34 = lib.fetcher->destinations;
        core::BooruProfile api = knownBooru("tbib.org");
        api.id = api.siteHost = api.apiHost = "api.rule34.xxx";
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Refused a booru candidate"));
        QVERIFY(!lib.registry()->setProbe(api));
        QCOMPARE(lib.fetcher->destinations, withRule34);

        // Adding the probed booru clears the probe; removing it leaves nothing allowed.
        const auto hypno = knownBooru("hypnohub.net");
        QVERIFY(lib.registry()->setProbe(hypno));
        QCOMPARE(lib.fetcher->destinations.size(), withRule34.size() + 1);
        QTest::ignoreMessage(QtWarningMsg,
                             QRegularExpression("Probe dropped: overlaps a stored booru"));
        QVERIFY(lib.add(hypno).ok);
        QCOMPARE(lib.fetcher->destinations,
                 withRule34 + QList<DestinationOptions>{DestinationOptions::forProfile(hypno)});
        QVERIFY(lib.remove("hypnohub.net").ok);
        QCOMPARE(lib.fetcher->destinations, withRule34);
    }

    void probeBeforeLoadIsRefused()
    {
        Library lib;
        lib.open();
        QVERIFY(lib.add(knownBooru("tbib.org")).ok);
        QVERIFY(lib.setEnabled("tbib.org", false).ok);
        lib.openOnly();
        const auto tbib = DestinationOptions::forProfile(knownBooru("tbib.org"));
        const auto hypno = DestinationOptions::forProfile(knownBooru("hypnohub.net"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("before the boorus were loaded"));
        QVERIFY(!lib.registry()->setProbe(knownBooru("tbib.org")));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("before the boorus were loaded"));
        QVERIFY(!lib.registry()->setProbe(knownBooru("hypnohub.net")));
        QVERIFY(!lib.fetcher->destinations.contains(tbib));
        QVERIFY(!lib.fetcher->destinations.contains(hypno));
        QVERIFY(lib.registry()->setProbe(std::nullopt)); // clearing is always allowed
        waitForBoorus(*lib.backend);
        auto tbibMedia = tbib;
        tbibMedia.mediaOnly = true;
        QCOMPARE(lib.fetcher->destinations, (QList<DestinationOptions>{gelbooruOptions(), tbibMedia}));
        // Once loaded, a probe is checked and published.
        QVERIFY(lib.registry()->setProbe(knownBooru("hypnohub.net")));
        QCOMPARE(lib.fetcher->destinations, (QList<DestinationOptions>{gelbooruOptions(), tbibMedia, hypno}));
    }

    void skippedRowsKeepTheirIdsAndHosts()
    {
        Library lib;
        lib.open();
        // sub.tbib.org comes first, so tbib.org is skipped for overlapping it; broken.org can't be
        // read.
        lib.sql("insert into boorus (id, profile, enabled, is_default, position) values "
                "('sub.tbib.org', '{\"name\":\"S\",\"siteHost\":\"sub.tbib.org\","
                "\"orStyle\":\"none\"}', 1, 0, 1), "
                "('tbib.org', '{\"name\":\"T\",\"siteHost\":\"tbib.org\","
                "\"orStyle\":\"none\"}', 1, 0, 2), "
                "('broken.org', 'not json', 1, 0, 3)");
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("hosts overlap"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("could not be read"));
        lib.open();
        QCOMPARE(lib.ids(), (QStringList{"gelbooru", "sub.tbib.org"}));
        const auto with = [](const QString &host) {
            core::BooruProfile p = knownBooru("tbib.org");
            p.id = p.siteHost = p.apiHost = host;
            return p;
        };
        QCOMPARE(lib.add(with("tbib.org")).code, QStringLiteral("CONFLICT"));
        QCOMPARE(lib.add(with("broken.org")).code, QStringLiteral("CONFLICT"));
        QCOMPARE(lib.add(with("sub.broken.org")).code, QStringLiteral("CONFLICT"));
        // Overlaps the skipped tbib.org row, not sub.tbib.org.
        QCOMPARE(lib.add(with("other.tbib.org")).code, QStringLiteral("CONFLICT"));
        const auto before = lib.fetcher->destinations;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Refused a booru candidate"));
        QVERIFY(!lib.registry()->setProbe(with("other.tbib.org")));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Refused a booru candidate"));
        QVERIFY(!lib.registry()->setProbe(with("broken.org")));
        QCOMPARE(lib.fetcher->destinations, before);
        QCOMPARE(lib.ids(), (QStringList{"gelbooru", "sub.tbib.org"}));
    }

    void pendingKeysGiveOneChange()
    {
        Library lib;
        lib.open();
        auto owned = std::make_unique<HeldSecretStore>(lib.dir.path() + "/held.json");
        HeldSecretStore *store = owned.get();
        store->holding = true;
        lib.open(std::move(owned));
        int changes = 0;
        connect(lib.registry(), &BooruRegistry::changed, this, [&changes] { ++changes; });
        QVERIFY(lib.add(knownBooru("rule34.xxx")).ok);
        QVERIFY(lib.add(knownBooru("tbib.org")).ok);
        QVERIFY(lib.setEnabled("tbib.org", false).ok);
        QCOMPARE(changes, 3);
        QCOMPARE(store->waits.size(), 1);
        store->release();
        QCOMPARE(changes, 4);
        QVERIFY(store->waits.isEmpty());
    }

    // Keys still being read at launch are not missing: the booru stays usable and the default,
    // so views, searches and recovered jobs on it go ahead and wait for the keys. Only keys read
    // and absent, or a failed read, make it unusable.
    void pendingKeysAreNotMissing()
    {
        Library lib;
        lib.open();
        QVERIFY(lib.add(knownBooru("rule34.xxx")).ok);
        const BooruSecretKeys keys = secretKeys("rule34.xxx");
        QVERIFY(lib.backend->secrets().set(keys.userId, "7"));
        QVERIFY(lib.backend->secrets().set(keys.apiKey, "k"));
        QVERIFY(lib.setDefault("rule34.xxx").ok);

        auto owned = std::make_unique<HeldSecretStore>(lib.paths().root + "/secrets.json");
        HeldSecretStore *store = owned.get();
        store->holding = true;
        lib.open(std::move(owned));
        QVERIFY(store->pending(keys.apiKey));
        QVERIFY(lib.registry()->usable("rule34.xxx", false));
        QCOMPARE(lib.registry()->defaultBooru(false), QStringLiteral("rule34.xxx"));
        store->release();
        QVERIFY(lib.registry()->usable("rule34.xxx", false));
        QCOMPARE(lib.registry()->defaultBooru(false), QStringLiteral("rule34.xxx"));

        store->failing = true;
        QVERIFY(!lib.registry()->usable("rule34.xxx", false));
        QCOMPARE(lib.registry()->defaultBooru(false), QStringLiteral("gelbooru"));
        store->failing = false;
        QVERIFY(store->remove(keys.apiKey));
        QVERIFY(!lib.registry()->usable("rule34.xxx", false));
        QCOMPARE(lib.registry()->defaultBooru(false), QStringLiteral("gelbooru"));
    }

    void credentialsChangedRefreshesUsable()
    {
        Library lib;
        lib.open();
        QVERIFY(lib.add(knownBooru("rule34.xxx")).ok);
        int changes = 0;
        connect(lib.registry(), &BooruRegistry::changed, this, [&changes] { ++changes; });
        const BooruSecretKeys keys = secretKeys("rule34.xxx");
        QVERIFY(lib.backend->secrets().set(keys.userId, "7"));
        QVERIFY(lib.backend->secrets().set(keys.apiKey, "k"));
        lib.registry()->credentialsChanged();
        QCOMPARE(changes, 1);
        QVERIFY(lib.registry()->usable("rule34.xxx", false));
    }

    void overlappingRowsAreSwitchedOff()
    {
        Library lib;
        lib.open();
        QVERIFY(lib.add(knownBooru("tbib.org")).ok);
        lib.sql("insert into boorus (id, profile, enabled, is_default, position) values "
                "('sub.tbib.org', '{\"name\":\"S\",\"siteHost\":\"sub.tbib.org\","
                "\"orStyle\":\"none\"}', 1, 0, 8)");
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("hosts overlap"));
        lib.open();
        QCOMPARE(lib.ids(), (QStringList{"gelbooru", "tbib.org"}));
        QVERIFY(lib.remove("tbib.org").ok);
        lib.open();
        QCOMPARE(lib.ids(), (QStringList{"gelbooru", "sub.tbib.org"}));
        QVERIFY(!lib.registry()->entries()[1].enabled);
        auto sub = DestinationOptions::forProfile(*lib.registry()->profile("sub.tbib.org"));
        sub.mediaOnly = true;
        QCOMPARE(lib.fetcher->destinations, (QList<DestinationOptions>{gelbooruOptions(), sub}));
    }

    void setIconStoresAndReloads()
    {
        Library lib;
        lib.open();
        QVERIFY(lib.add(knownBooru("tbib.org")).ok);
        int changes = 0;
        connect(lib.registry(), &BooruRegistry::changed, this, [&] { ++changes; });
        const QByteArray gelbooru("\x89PNG gelbooru", 13);
        const QByteArray tbib("\x89PNG tbib", 9);
        QVERIFY(runOn(*lib.backend, &BooruRegistry::setIcon, QString("gelbooru"), gelbooru).ok);
        QVERIFY(runOn(*lib.backend, &BooruRegistry::setIcon, QString("tbib.org"), tbib).ok);
        QCOMPARE(changes, 2);
        QCOMPARE(lib.registry()->entries()[0].iconPng, gelbooru);
        QCOMPARE(lib.registry()->entries()[1].iconPng, tbib);
        QCOMPARE(runOn(*lib.backend, &BooruRegistry::setIcon, QString("xbooru.com"), tbib).code,
                 QStringLiteral("NOT_FOUND"));
        // The same icon again changes nothing.
        QVERIFY(runOn(*lib.backend, &BooruRegistry::setIcon, QString("tbib.org"), tbib).ok);
        QCOMPARE(changes, 2);
        lib.open();
        QCOMPARE(lib.registry()->entries()[0].iconPng, gelbooru);
        QCOMPARE(lib.registry()->entries()[1].iconPng, tbib);
    }

    void iconTriedSurvivesAReload()
    {
        Library lib;
        lib.open();
        // Gelbooru starts untried; an added booru was tried by its add, with or without icon.
        QVERIFY(lib.add(knownBooru("tbib.org")).ok);
        QVERIFY(!lib.registry()->entries()[0].iconTried);
        QVERIFY(lib.registry()->entries()[1].iconTried);
        // A failed fetch: tried, no icon, no change signalled.
        int changes = 0;
        connect(lib.registry(), &BooruRegistry::changed, this, [&] { ++changes; });
        QVERIFY(runOn(*lib.backend, &BooruRegistry::setIcon, QString("gelbooru"), QByteArray()).ok);
        QCOMPARE(changes, 0);
        QVERIFY(lib.registry()->entries()[0].iconTried);
        lib.open();
        QVERIFY(lib.registry()->entries()[0].iconTried);
        QVERIFY(lib.registry()->entries()[0].iconPng.isEmpty());
        QVERIFY(lib.registry()->entries()[1].iconTried);
    }

    void refusedWhileInMaintenance()
    {
        Library lib;
        lib.open();
        lib.backend->setMaintenance(true);
        QCOMPARE(lib.add(knownBooru("tbib.org")).code, QStringLiteral("UNAVAILABLE"));
        lib.backend->setMaintenance(false);
        QVERIFY(lib.add(knownBooru("tbib.org")).ok);
    }
};

QTEST_GUILESS_MAIN(TestBooruRegistry)
#include "tst_booruregistry.moc"
