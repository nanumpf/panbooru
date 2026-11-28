#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "core/posteddate.h"

#include <ctime>

using namespace panbooru::core;

namespace
{

void setLocalZone(const QByteArray &zone)
{
    qputenv("TZ", zone);
#ifdef Q_OS_WIN
    _tzset();
#else
    tzset();
#endif
}

QJsonObject loadVectors()
{
    QFile file(QStringLiteral(VECTORS_DIR "/posteddate.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

} // namespace

class TstPostedDate : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // The vectors were generated under en-US.
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
        setLocalZone("UTC");
    }

    // The cases below mirror posted-date.spec.ts.
    void readsDayMonthYearSpans()
    {
        QCOMPARE(*dateToken("date:2024-05-01"),
                 (DateBound{QStringLiteral("2024-05-01"), QStringLiteral("2024-05-01")}));
        QCOMPARE(*dateToken("date:2024-02"),
                 (DateBound{QStringLiteral("2024-02-01"), QStringLiteral("2024-02-29")}));
        QCOMPARE(*dateToken("date:2023"),
                 (DateBound{QStringLiteral("2023-01-01"), QStringLiteral("2023-12-31")}));
    }

    void keepsStrictComparisonsStrict()
    {
        QCOMPARE(*dateToken("date:>=2024-05-01"), (DateBound{QStringLiteral("2024-05-01"), {}}));
        QCOMPARE(*dateToken("date:>2024-05-01"), (DateBound{QStringLiteral("2024-05-02"), {}}));
        QCOMPARE(*dateToken("date:<=2024-05"), (DateBound{{}, QStringLiteral("2024-05-31")}));
        QCOMPARE(*dateToken("date:<2024-05"), (DateBound{{}, QStringLiteral("2024-04-30")}));
        QCOMPARE(*dateToken("date:>2024"), (DateBound{QStringLiteral("2025-01-01"), {}}));
    }

    void readsRanges()
    {
        QCOMPARE(*dateToken("date:2024-05..2024-07"),
                 (DateBound{QStringLiteral("2024-05-01"), QStringLiteral("2024-07-31")}));
        QCOMPARE(*dateToken("date:2024-05-03.."), (DateBound{QStringLiteral("2024-05-03"), {}}));
        QCOMPARE(*dateToken("date:..2024"), (DateBound{{}, QStringLiteral("2024-12-31")}));
    }

    void leavesOtherTokens()
    {
        for (const char *token : {"date:2024-13", "date:2024-02-30", "date:yesterday",
                                  "date:2024-07..2024-05", "date:>=2024..2025", "date:.."})
            QVERIFY2(!dateToken(QString::fromLatin1(token)), token);
    }

    void zonedDayStartCutsAtZoneMidnight()
    {
        QCOMPARE(zonedDayStartMs("2024-05-01", "UTC"), qint64(1714521600000));
        // Europe/Zurich is UTC+2 on 1 May: midnight is 22:00 UTC the day before.
        QCOMPARE(zonedDayStartMs("2024-05-01", "Europe/Zurich"),
                 QDateTime(QDate(2024, 4, 30), QTime(22, 0), QTimeZone::UTC).toMSecsSinceEpoch());
        QCOMPARE(zonedDayStartMs("2024-01-15", "America/New_York", true),
                 QDateTime(QDate(2024, 1, 16), QTime(5, 0), QTimeZone::UTC).toMSecsSinceEpoch());
    }

    void handlesDaylightSavingDay()
    {
        const qint64 start = zonedDayStartMs("2024-03-31", "Europe/Zurich");
        const qint64 end = zonedDayStartMs("2024-03-31", "Europe/Zurich", true);
        QCOMPARE(start,
                 QDateTime(QDate(2024, 3, 30), QTime(23, 0), QTimeZone::UTC).toMSecsSinceEpoch());
        QCOMPARE(end - start, qint64(23 * 3'600'000));
    }

    void rejectsUnknownZones()
    {
        QCOMPARE(validTimeZone("Europe/Zurich"), QStringLiteral("Europe/Zurich"));
        QCOMPARE(validTimeZone("Mars/Olympus"), QString());
        QCOMPARE(validTimeZone(QString()), QString());
    }

    void presetsEndToday()
    {
        const QList<DatePreset> presets = datePresets("2024-03-10");
        for (const DatePreset &preset : presets)
            QCOMPARE(preset.to, QStringLiteral("2024-03-10"));
        const auto from = [&](const QString &label) {
            for (const DatePreset &preset : presets) {
                if (preset.label == label)
                    return preset.from;
            }
            return QString();
        };
        QCOMPARE(from("Past 7 days"), QStringLiteral("2024-03-04"));
        QCOMPARE(from("This month"), QStringLiteral("2024-03-01"));
        QCOMPARE(shiftDay("2024-03-01", -1), QStringLiteral("2024-02-29"));
    }

    void describesRanges()
    {
        QCOMPARE(describeRange("", ""), QString());
        QVERIFY(describeRange("2024-05-01", "").startsWith("Since "));
        QVERIFY(describeRange("", "2024-05-01").startsWith("Until "));
        QVERIFY(!describeRange("2024-05-01", "2024-05-01").contains(QChar(0x2013)));
        QVERIFY(describeRange("2024-05-01", "2024-05-31").contains(QChar(0x2013)));
    }

    // Generated from the TypeScript original.
    void matchesTokens()
    {
        const QJsonArray tokens = loadVectors().value("tokens").toArray();
        QVERIFY(!tokens.isEmpty());
        for (const QJsonValue &value : tokens) {
            const QJsonObject c = value.toObject();
            const QString token = c.value("token").toString();
            const auto actual = dateToken(token);
            const QJsonValue expected = c.value("result");
            QVERIFY2(actual.has_value() == expected.isObject(), qPrintable(token));
            if (!actual)
                continue;
            const QJsonObject e = expected.toObject();
            QVERIFY2(actual->from.has_value() == e.contains("from"), qPrintable(token));
            QVERIFY2(actual->to.has_value() == e.contains("to"), qPrintable(token));
            if (actual->from)
                QCOMPARE(*actual->from, e.value("from").toString());
            if (actual->to)
                QCOMPARE(*actual->to, e.value("to").toString());
        }
    }

    void matchesCivilDatesShiftsAndInversion()
    {
        const QJsonObject root = loadVectors();
        for (const QJsonValue &value : root.value("civilDates").toArray()) {
            const QJsonObject c = value.toObject();
            QVERIFY2(isCivilDate(c.value("value").toString()) == c.value("result").toBool(),
                     qPrintable(c.value("value").toString()));
        }
        for (const QJsonValue &value : root.value("shifts").toArray()) {
            const QJsonObject c = value.toObject();
            QCOMPARE(shiftDay(c.value("day").toString(), c.value("count").toInt()),
                     c.value("result").toString());
        }
        for (const QJsonValue &value : root.value("inverted").toArray()) {
            const QJsonObject c = value.toObject();
            QCOMPARE(rangeInverted(c.value("from").toString(), c.value("to").toString()),
                     c.value("result").toBool());
        }
        for (const QJsonValue &value : root.value("zones").toArray()) {
            const QJsonObject c = value.toObject();
            const QString zone = c.value("value").toString();
            QCOMPARE(validTimeZone(zone).isEmpty(), c.value("result").isNull());
        }
    }

    void matchesLocalZoneCases()
    {
        const QJsonArray cases = loadVectors().value("localCases").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &value : cases) {
            const QJsonObject c = value.toObject();
            setLocalZone(c.value("tz").toString().toUtf8());
            if (c.value("op").toString() == "dayStartMs") {
                const qint64 actual =
                    dayStartMs(c.value("day").toString(), c.value("after").toBool());
                QVERIFY2(actual == qint64(c.value("result").toDouble()),
                         qPrintable(QStringLiteral("%1 %2: %3 != %4")
                                        .arg(c.value("tz").toString(), c.value("day").toString())
                                        .arg(actual)
                                        .arg(qint64(c.value("result").toDouble()))));
            } else {
                QCOMPARE(civilDay(qint64(c.value("ms").toDouble())), c.value("result").toString());
            }
        }
        setLocalZone("UTC");
    }

    void matchesZonedDayStarts()
    {
        const QJsonArray cases = loadVectors().value("zoned").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &value : cases) {
            const QJsonObject c = value.toObject();
            const qint64 actual = zonedDayStartMs(
                c.value("day").toString(), c.value("zone").toString(), c.value("after").toBool());
            QVERIFY2(actual == qint64(c.value("result").toDouble()),
                     qPrintable(QStringLiteral("%1 %2 after=%3: %4 != %5")
                                    .arg(c.value("zone").toString(), c.value("day").toString())
                                    .arg(c.value("after").toBool())
                                    .arg(actual)
                                    .arg(qint64(c.value("result").toDouble()))));
        }
    }

    void matchesPresetsAndLabels()
    {
        const QJsonObject root = loadVectors();
        for (const QJsonValue &value : root.value("presets").toArray()) {
            const QJsonObject c = value.toObject();
            const QList<DatePreset> actual = datePresets(c.value("today").toString());
            const QJsonArray expected = c.value("result").toArray();
            QCOMPARE(actual.size(), expected.size());
            for (int i = 0; i < actual.size(); ++i) {
                const QJsonObject e = expected[i].toObject();
                QCOMPARE(actual[i].label, e.value("label").toString());
                QCOMPARE(actual[i].from, e.value("from").toString());
                QCOMPARE(actual[i].to, e.value("to").toString());
            }
        }
        for (const QJsonValue &value : root.value("ranges").toArray()) {
            const QJsonObject c = value.toObject();
            QCOMPARE(describeRange(c.value("from").toString(), c.value("to").toString()),
                     c.value("result").toString());
        }
    }

    // A fixed non-UTC local zone, resolved through QTimeZone like the server cut.
    void localZoneNonUtc()
    {
        setLocalZone("America/New_York");
        QCOMPARE(dayStartMs("2024-01-15"), qint64(1705294800000));
        QCOMPARE(civilDay(1705294799000), QStringLiteral("2024-01-14"));
        QCOMPARE(civilDay(1705294800000), QStringLiteral("2024-01-15"));
        setLocalZone("UTC");
    }
};

QTEST_APPLESS_MAIN(TstPostedDate)
#include "tst_posteddate.moc"
