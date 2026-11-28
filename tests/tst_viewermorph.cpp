#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "core/squircle.h"
#include "core/viewermorph.h"

#include <cmath>

using namespace panbooru::core;

namespace
{

QJsonObject loadVectors()
{
    QFile file(QStringLiteral(VECTORS_DIR "/viewermorph.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

MorphRect rectOf(const QJsonValue &value)
{
    const QJsonObject o = value.toObject();
    return {o.value("left").toDouble(), o.value("top").toDouble(), o.value("width").toDouble(),
            o.value("height").toDouble()};
}

bool sameTransform(const MorphTransform &t, const QJsonObject &e)
{
    const auto near = [](double a, double b) {
        return std::abs(a - b) <= 1e-9 * std::max(1.0, std::abs(b));
    };
    return near(t.tx, e.value("tx").toDouble()) && near(t.ty, e.value("ty").toDouble()) &&
           near(t.sx, e.value("sx").toDouble()) && near(t.sy, e.value("sy").toDouble());
}

} // namespace

class TstViewerMorph : public QObject
{
    Q_OBJECT

private slots:
    // Mirrors viewer-morph.spec.ts.
    void mapsStageOntoOriginTile()
    {
        const MorphTransform t = morphFromOrigin({100, 200, 80, 120}, 40, 60, 400, 600);
        QCOMPARE(t, (MorphTransform{60, 140, 0.2, 0.2}));
    }

    void buildsFlipTransform()
    {
        QCOMPARE(flipTransform({100, 200, 80, 120}, {40, 60, 400, 600}),
                 (MorphTransform{60, 140, 0.2, 0.2}));
    }

    void restsAtUniformScale() { QCOMPARE(morphRest(0.5), (MorphTransform{0, 0, 0.5, 0.5})); }

    void exposesBackdropConstants()
    {
        QCOMPARE(backdropRecipeEdge, 48.0);
        QCOMPARE(backdropRecipeBlur, 6.0);
        QCOMPARE(backdropRecipeQuality, 0.4);
    }

    void identityWhenTileEqualsDisplay()
    {
        const MorphRect box{10, 20, 300, 200};
        QCOMPARE(morphTileState(box, box, 0), morphDisplayState(box));
    }

    void scalesUniformlyAndCropsToTileAspect()
    {
        const MorphState state = morphTileState({150, 150, 100, 100}, {100, 0, 200, 400}, 20);
        QCOMPARE(state.transform, QStringLiteral("translate(0px, 0px) scale(0.5)"));
        QCOMPARE(state.clipPath,
                 QStringLiteral("path('%1')").arg(squirclePath(200, 200, 40, 0, 100)));
        const MorphTileGeometry g = morphTileGeometry({150, 150, 100, 100}, {100, 0, 200, 400}, 20);
        QCOMPARE(g.scale, 0.5);
        QCOMPARE(g.insetY, 100.0);
        QCOMPARE(g.clipRadius, 40.0);
    }

    void keepsSamePathCommandsAtRest()
    {
        const auto commands = [](QString value) {
            return value.replace(QRegularExpression(QStringLiteral("[-\\d.\\s]+")),
                                 QStringLiteral("|"));
        };
        const MorphRect display{0, 0, 200, 400};
        const MorphRect tile{0, 0, 100, 100};
        QCOMPARE(commands(morphDisplayState(display).clipPath),
                 commands(morphTileState(tile, display, 23).clipPath));
    }

    void matchesTypeScript()
    {
        const QJsonObject root = loadVectors();
        const QJsonObject constants = root.value("constants").toObject();
        QCOMPARE(morphMs, constants.value("morphMs").toInt());
        QCOMPARE(QString::fromLatin1(morphEase), constants.value("morphEase").toString());
        QCOMPARE(backdropRecipeEdge, constants.value("backdropEdge").toDouble());
        QCOMPARE(backdropRecipeBlur, constants.value("backdropBlur").toDouble());
        QCOMPARE(backdropRecipeQuality, constants.value("backdropQuality").toDouble());

        for (const QJsonValue &value : root.value("flip").toArray()) {
            const QJsonObject c = value.toObject();
            QVERIFY(sameTransform(flipTransform(rectOf(c.value("from")), rectOf(c.value("to"))),
                                  c.value("result").toObject()));
        }
        for (const QJsonValue &value : root.value("origin").toArray()) {
            const QJsonObject c = value.toObject();
            const QJsonObject placed = c.value("placed").toObject();
            const QJsonObject size = c.value("size").toObject();
            QVERIFY(sameTransform(
                morphFromOrigin(rectOf(c.value("origin")), placed.value("left").toDouble(),
                                placed.value("top").toDouble(), size.value("width").toDouble(),
                                size.value("height").toDouble()),
                c.value("result").toObject()));
        }
        for (const QJsonValue &value : root.value("rest").toArray()) {
            const QJsonObject c = value.toObject();
            QVERIFY(sameTransform(morphRest(c.value("scale").toDouble()),
                                  c.value("result").toObject()));
        }
        for (const QJsonValue &value : root.value("display").toArray()) {
            const QJsonObject c = value.toObject();
            const MorphState state = morphDisplayState(rectOf(c.value("rect")));
            QCOMPARE(state.transform, c.value("result").toObject().value("transform").toString());
            QCOMPARE(state.clipPath, c.value("result").toObject().value("clipPath").toString());
        }
        const QJsonArray tiles = root.value("tile").toArray();
        QVERIFY(!tiles.isEmpty());
        for (const QJsonValue &value : tiles) {
            const QJsonObject c = value.toObject();
            const MorphState state = morphTileState(
                rectOf(c.value("tile")), rectOf(c.value("display")), c.value("radius").toDouble());
            const QJsonObject e = c.value("result").toObject();
            QVERIFY2(state.transform == e.value("transform").toString(),
                     qPrintable(state.transform + " != " + e.value("transform").toString()));
            QVERIFY2(state.clipPath == e.value("clipPath").toString(),
                     qPrintable(state.clipPath + " != " + e.value("clipPath").toString()));
        }
    }
};

QTEST_APPLESS_MAIN(TstViewerMorph)
#include "tst_viewermorph.moc"
