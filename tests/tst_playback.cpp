#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "core/playback.h"

#include <cmath>

using namespace panbooru::core;

namespace
{

QJsonObject loadVectors()
{
    QFile file(QStringLiteral(VECTORS_DIR "/playback.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

std::optional<QString> optionalString(const QJsonValue &value)
{
    return value.isNull() ? std::nullopt : std::optional<QString>(value.toString());
}

} // namespace

class TstPlayback : public QObject
{
    Q_OBJECT

private slots:
    void preferencesMatchTypeScript()
    {
        const QJsonArray cases = loadVectors().value("preferences").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &value : cases) {
            const QJsonObject c = value.toObject();
            const PlaybackPreference actual = readPlaybackPreference(
                optionalString(c.value("volume")), optionalString(c.value("muted")));
            const QJsonObject expected = c.value("result").toObject();
            const QString label =
                QStringLiteral("volume=%1 muted=%2")
                    .arg(c.value("volume").toString("null"), c.value("muted").toString("null"));
            QVERIFY2(actual.volume == expected.value("volume").toDouble(), qPrintable(label));
            QVERIFY2(actual.muted == expected.value("muted").toBool(), qPrintable(label));
        }
    }

    void missingVolumeReadsAsZeroLikeTheWebClient()
    {
        QCOMPARE(readPlaybackPreference(std::nullopt, std::nullopt).volume, 0.0);
        QCOMPARE(readPlaybackPreference(QStringLiteral("abc"), std::nullopt).volume, 1.0);
    }

    void writesMatchTypeScript()
    {
        for (const QJsonValue &value : loadVectors().value("writes").toArray()) {
            const QJsonObject c = value.toObject();
            const auto [volume, muted] = serializePlaybackPreference(c.value("volume").toDouble(),
                                                                     c.value("muted").toBool());
            QCOMPARE(volume, c.value("volumeText").toString());
            QCOMPARE(muted, c.value("mutedText").toString());
        }
    }

    void positionsMatchTypeScript()
    {
        PlaybackPositions positions;
        for (const QJsonValue &value : loadVectors().value("positions").toArray()) {
            const QJsonObject op = value.toObject();
            if (op.contains("save")) {
                const QJsonArray args = op.value("save").toArray();
                const double time = args[1].isString()
                                        ? (args[1].toString() == "NaN" ? std::nan("") : INFINITY)
                                        : args[1].toDouble();
                positions.save(args[0].toString(), time);
            } else {
                const auto saved = positions.saved(op.value("saved").toString());
                QCOMPARE(saved.has_value(), !op.value("result").isNull());
                if (saved)
                    QCOMPARE(*saved, op.value("result").toDouble());
            }
        }
    }
};

QTEST_APPLESS_MAIN(TstPlayback)
#include "tst_playback.moc"
