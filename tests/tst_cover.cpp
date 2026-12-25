#include <QtTest>

#include "backend/library/collectioninput.h"
#include "backend/library/cover.h"
#include "vectorutil.h"

using namespace panbooru::backend;
using namespace panbooru::backend::collection;

namespace
{
QByteArray png(const QJsonValue &base64)
{
    return QByteArray::fromBase64(base64.toString().toLatin1());
}

QJsonArray strArray(const QStringList &list)
{
    QJsonArray a;
    for (const QString &s : list)
        a.append(s);
    return a;
}
} // namespace

class TstCover : public QObject
{
    Q_OBJECT

private slots:
    void constants()
    {
        const QJsonObject v = vectors::load("cover");
        QCOMPARE(cover::borderFraction, v.value("borderFraction").toDouble());
        QCOMPARE(cover::stopDistance, v.value("stopDistance").toDouble());
    }

    void borderColorMatches()
    {
        const QJsonArray samples = vectors::load("cover").value("samples").toArray();
        QVERIFY(!samples.isEmpty());
        for (const QJsonValue &item : samples) {
            const QJsonObject s = item.toObject();
            cover::Candidate c{"x", {}, png(s.value("png"))};
            const auto color = cover::sampleBorderColor(c);
            QVERIFY(color.has_value());
            const QJsonObject expected = s.value("color").toObject();
            const QString label = QStringLiteral("%1x%2x%3")
                                      .arg(s.value("width").toInt())
                                      .arg(s.value("height").toInt())
                                      .arg(s.value("channels").toInt());
            QVERIFY2(color->r == expected.value("r").toInt() &&
                         color->g == expected.value("g").toInt() &&
                         color->b == expected.value("b").toInt(),
                     qPrintable(label));
        }
    }

    void supportSelectionMatches()
    {
        const QJsonArray cases = vectors::load("cover").value("matchCases").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &item : cases) {
            const QJsonObject c = item.toObject();
            const QString name = c.value("name").toString();
            const QJsonObject p = c.value("primary").toObject();
            cover::Candidate primary{p.value("id").toString(), {}, png(p.value("png"))};
            QList<cover::Candidate> others;
            for (const QJsonValue &o : c.value("candidates").toArray())
                others.push_back({o.toObject().value("id").toString(), {},
                               png(o.toObject().value("png"))});
            const auto match = cover::matchCoverColors(primary, others);
            QVERIFY2(match.has_value(), qPrintable(name));
            const QJsonArray expected = c.value("supports").toArray();
            QVERIFY2(match->supports.size() == expected.size(), qPrintable(name));
            for (int i = 0; i < expected.size(); ++i) {
                QCOMPARE(match->supports[i].id, expected[i].toObject().value("id").toString());
                QVERIFY2(qFuzzyCompare(match->supports[i].distance + 1,
                                       expected[i].toObject().value("distance").toDouble() + 1),
                         qPrintable(name));
            }
            QVERIFY2(match->stopped == c.value("stopped").toBool(), qPrintable(name));
        }
    }

    void unreadableImageFailsTheMatch()
    {
        cover::Candidate primary{"p", {}, QByteArray("not an image")};
        QVERIFY(!cover::matchCoverColors(primary, {}).has_value());
    }

    void appliedSearchMatches()
    {
        for (const QJsonValue &item : vectors::load("cover").value("appliedCases").toArray()) {
            const QJsonObject c = item.toObject();
            const QJsonObject expected = c.value("result").toObject();
            const AppliedParse actual = readAppliedSearch(c.value("body"));
            QVERIFY2(actual.ok == expected.value("ok").toBool(),
                     qPrintable(QString::fromUtf8(QJsonDocument(c).toJson(QJsonDocument::Compact))));
            if (!actual.ok)
                continue;
            const QJsonObject a = expected.value("applied").toObject();
            QCOMPARE(actual.applied.query, a.value("query").toString());
            VERIFY_SAME(strArray(actual.applied.rating), a.value("rating"));
            VERIFY_SAME(strArray(actual.applied.media), a.value("media"));
            QCOMPARE(actual.applied.sort, a.value("sort").toString());
            QCOMPARE(actual.applied.postedFrom, a.value("postedFrom").toString());
            QCOMPARE(actual.applied.postedTo, a.value("postedTo").toString());
        }
    }

    void coverSlotsMatch()
    {
        for (const QJsonValue &item : vectors::load("cover").value("slotCases").toArray()) {
            const QJsonObject c = item.toObject();
            const auto actual = parseCoverSlots(c.value("input"));
            const QJsonValue expected = c.value("result");
            QCOMPARE(actual.has_value(), expected.isArray());
            if (!actual)
                continue;
            QJsonArray out;
            for (const QString &s : *actual)
                out.append(s.isNull() ? QJsonValue(QJsonValue::Null) : QJsonValue(s));
            VERIFY_SAME(out, expected);
        }
    }

    // Native: a slot may hold a post key of any booru (core::PostKey), which the original never had.
    void coverSlotsTakePostKeys()
    {
        const auto first = [](const QString &id) {
            const auto ids = parseCoverSlots(
                QJsonArray{id, QJsonValue::Null, QJsonValue::Null, QJsonValue::Null});
            return ids ? ids->first() : QStringLiteral("refused");
        };
        QCOMPARE(first("safebooru.org:555"), "safebooru.org:555");
        for (const char *bad : {"gelbooru:555", "Safebooru.org:555", "nohost:555", "safebooru.org:",
                                ":555", "safebooru.org:5/5", "https://safebooru.org:555"})
            QCOMPARE(first(bad), "refused");
    }

    void typeAndNameMatch()
    {
        const QJsonObject v = vectors::load("cover");
        for (const QJsonValue &item : v.value("typeCases").toArray()) {
            const QJsonObject c = item.toObject();
            const QJsonValue input = c.value("absent").toBool() ? QJsonValue(QJsonValue::Undefined)
                                                                : c.value("value");
            const TypeParse t = readSavedSearchType(input);
            const QJsonObject expected = c.value("result").toObject();
            QCOMPARE(t.ok, expected.value("ok").toBool());
            if (t.ok)
                QCOMPARE(t.type, expected.value("type").toString());
        }
        for (const QJsonValue &item : v.value("nameCases").toArray()) {
            const QJsonObject c = item.toObject();
            const QJsonValue input = c.value("absent").toBool() ? QJsonValue(QJsonValue::Undefined)
                                                                : c.value("value");
            const NameParse n = readSavedSearchName(input);
            const QJsonObject expected = c.value("result").toObject();
            QCOMPARE(n.ok, expected.value("ok").toBool());
            if (n.ok && !expected.value("name").isNull())
                QCOMPARE(n.name, expected.value("name").toString());
            if (n.ok && expected.value("name").isNull())
                QVERIFY(n.name.isNull());
        }
        for (const QJsonValue &item : v.value("labels").toArray())
            QCOMPARE(bookmarkLabel(item.toObject().value("type").toString()),
                     item.toObject().value("label").toString());
    }
};

QTEST_MAIN(TstCover)
#include "tst_cover.moc"
