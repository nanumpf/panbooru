// The viewer's tag panel asks the booru of the post it shows (ViewerSupport).

#include "backend/net/gelboorufetcher.h"
#include "backend/source/booruregistry.h"
#include "backendtestutil.h"
#include "core/booruprofile.h"
#include "fakehttpserver.h"
#include "viewersupport.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QUrlQuery>
#include <QtTest>

using namespace panbooru::backend;

namespace
{
QUrlQuery queryOf(const FakeRequest &r)
{
    return QUrlQuery(QUrl(QString::fromUtf8(r.target)).query());
}

/// Gelbooru knows "sky" as general (100 posts) and "cloud" as an artist (3 posts); safebooru.org
/// knows "sky" as a character (7 posts) and "cloud" as general (9 posts).
FakeResponse answer(const FakeRequest &r)
{
    const QUrlQuery q = queryOf(r);
    if (q.hasQueryItem("json")) {
        const QHash<QString, QPair<int, int>> known{{"sky", {0, 100}}, {"cloud", {1, 3}}};
        QJsonArray tags;
        for (const QString &name :
             q.queryItemValue("names", QUrl::FullyDecoded).split(' ', Qt::SkipEmptyParts))
            if (known.contains(name))
                tags.append(QJsonObject{{"id", 1},
                                        {"name", name},
                                        {"type", known.value(name).first},
                                        {"count", known.value(name).second},
                                        {"ambiguous", 0}});
        return FakeResponse::json(
            200, QJsonDocument(QJsonObject{{"@attributes", QJsonObject{{"count", tags.size()}}},
                                           {"tag", tags}})
                     .toJson(QJsonDocument::Compact));
    }
    const QString name = q.queryItemValue("name", QUrl::FullyDecoded);
    const QHash<QString, QPair<int, int>> known{{"sky", {4, 7}}, {"cloud", {0, 9}}};
    QByteArray body = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><tags type=\"array\">";
    if (known.contains(name))
        body += QStringLiteral("<tag type=\"%1\" count=\"%2\" name=\"%3\" ambiguous=\"false\" "
                               "id=\"1\"/>")
                    .arg(known.value(name).first)
                    .arg(known.value(name).second)
                    .arg(name)
                    .toUtf8();
    FakeResponse xml;
    xml.add("Content-Type", "text/xml");
    xml.body = body + "</tags>";
    return xml;
}
} // namespace

class TstViewerSupport : public QObject
{
    Q_OBJECT

    static bool addBooru(TestBackend &tb, FakeHttpServer &server, const QString &id)
    {
        for (const auto &profile : panbooru::core::knownBoorus()) {
            if (profile.id != id)
                continue;
            if (!runOn(*tb.backend, &BooruRegistry::add, profile, QByteArray()).ok)
                return false;
            qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
                ->setTestHostOverride(profile.apiHost, QUrl(server.baseUrl()));
            return true;
        }
        return false;
    }

    static QVariantMap meta(ViewerSupport &viewer, const QString &name, const QString &postKey)
    {
        return viewer.tagMeta({name}, postKey).value(name).toMap();
    }

private slots:
    void tagsComeFromThePostsBooru()
    {
        TestBackend tb;
        FakeHttpServer server(answer);
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("gelbooru.com", QUrl(server.baseUrl()));
        QVERIFY(addBooru(tb, server, "safebooru.org"));
        ViewerSupport viewer(tb.backend.get());
        QSignalSpy changed(&viewer, &ViewerSupport::tagsChanged);

        // The same name on two boorus: two lookups, each booru's category and count.
        viewer.ensureTags({"sky"}, "safebooru.org:7000100");
        QVERIFY(changed.wait(5000));
        viewer.ensureTags({"sky"}, "15358368");
        QVERIFY(changed.wait(5000));
        QCOMPARE(meta(viewer, "sky", "safebooru.org:7000100").value("category").toString(),
                 QString("character"));
        QCOMPARE(meta(viewer, "sky", "safebooru.org:7000100").value("count").toDouble(), 7.0);
        QCOMPARE(meta(viewer, "sky", "15358368").value("category").toString(), QString("general"));
        QCOMPARE(meta(viewer, "sky", "15358368").value("count").toDouble(), 100.0);
        QCOMPARE(server.requests().size(), 2);
        QVERIFY(queryOf(server.requests().at(0)).hasQueryItem("name"));
        QVERIFY(queryOf(server.requests().at(1)).hasQueryItem("json"));

        // A post without a key, or from a source that is no booru, is Gelbooru's (as before).
        QCOMPARE(meta(viewer, "sky", "").value("count").toDouble(), 100.0);
        QCOMPARE(meta(viewer, "sky", "archive:5").value("count").toDouble(), 100.0);
        QVERIFY(viewer.tagMeta({"sky"}, "rule34.xxx:1").isEmpty()); // not asked there yet

        // A count the booru doesn't know shows no number: once Gelbooru knows "cloud", the other
        // booru takes Gelbooru's category without asking and has no count of its own.
        viewer.ensureTags({"cloud"}, "15358368");
        QVERIFY(changed.wait(5000));
        viewer.ensureTags({"cloud"}, "safebooru.org:7000100");
        QVERIFY(changed.wait(5000));
        QCOMPARE(meta(viewer, "cloud", "15358368").value("count").toDouble(), 3.0);
        const QVariantMap other = meta(viewer, "cloud", "safebooru.org:7000100");
        QCOMPARE(other.value("category").toString(), QString("artist"));
        QVERIFY(other.contains("count"));
        QVERIFY(other.value("count").isNull());
    }
};

QTEST_MAIN(TstViewerSupport)
#include "tst_viewersupport.moc"
