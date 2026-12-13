#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"

#include <QtTest>

#include <QDir>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QFont>
#include <QColor>
#include <cmath>
#include <QTemporaryDir>

#include <functional>
#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

// The viewer's notes overlay (NotesLayer), from the real Panbooru module (offscreen).
// The engine gets an empty scratch library, as the app's controllers expect an AppContext.
class TstNotesLayer : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    std::unique_ptr<panbooru::backend::Backend> m_backend;
    std::unique_ptr<ApiBridge> m_bridge;
    std::unique_ptr<panbooru::app::AppContext> m_context;
    std::unique_ptr<QQmlEngine> m_engine;
    std::vector<std::unique_ptr<QObject>> m_made;

    QQuickItem *make(const QByteArray &qml)
    {
        QQmlComponent component(m_engine.get());
        component.setData("import QtQuick\n" + qml, QUrl::fromLocalFile(m_dir.filePath("test.qml")));
        QObject *object = component.create();
        if (!object)
            qFatal("%s", qPrintable(component.errorString()));
        m_made.emplace_back(object);
        auto *item = qobject_cast<QQuickItem *>(object);
        if (!item)
            qFatal("not an item");
        return item;
    }

    static constexpr const char *kLayer = R"(import Panbooru
NotesLayer {
    width: 1000; height: 800
    postWidth: 2000; postHeight: 1000
    imageLeft: 100; imageTop: 50; imageWidth: 800; imageHeight: 400
    notes: [
        { id: "1", x: 200, y: 100, width: 100, height: 50, body: "<i>Hi</i> & <script>x</script>" },
        { id: "2", x: 1950, y: 0, width: 200, height: 50, body: "edge" }
    ]
})";

    static constexpr const char *kLayerWithBackdrop = R"(import Panbooru
Item {
    width: 1000; height: 800
    property alias hoveredIndex: notes.hoveredIndex
    Rectangle { id: art; anchors.fill: parent; color: "white" }
    NotesLayer {
        id: notes
        anchors.fill: parent
        backdrop: art
        postWidth: 2000; postHeight: 1000
        imageLeft: 100; imageTop: 50; imageWidth: 800; imageHeight: 400
        notes: [{ id: "1", x: 200, y: 100, width: 100, height: 50, body: "Hi" }]
    }
})";

    static QQuickItem *bubbleOf(QQuickItem *layer)
    {
        // `layer` may be a wrapper holding the NotesLayer.
        for (QQuickItem *child : layer->childItems())
            if (child->property("notes").isValid() && child->property("backdrop").isValid())
                return bubbleIn(child);
        return bubbleIn(layer);
    }

    static QQuickItem *bubbleIn(QQuickItem *layer)
    {
        for (QQuickItem *child : layer->childItems())
            if (child->property("note").isValid() && child->property("place").isValid())
                return child;
        qFatal("no bubble");
    }

    static QList<QQuickItem *> noteBoxes(QQuickItem *layer)
    {
        QList<QQuickItem *> out;
        for (QQuickItem *child : layer->childItems())
            if (child->property("modelData").isValid())
                out.append(child);
        return out;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        panbooru::backend::DataPaths paths;
        paths.root = m_dir.filePath("data");
        paths.cache = m_dir.filePath("cache");
        QDir().mkpath(paths.root);
        m_backend = std::make_unique<panbooru::backend::Backend>(paths);
        QString error;
        QVERIFY2(m_backend->open(&error), qPrintable(error));
        m_bridge = std::make_unique<ApiBridge>(m_backend.get());
        m_context = std::make_unique<panbooru::app::AppContext>(m_backend.get(), m_bridge.get());
        m_engine = std::make_unique<QQmlEngine>();
        panbooru::app::AppContext::attach(m_engine.get(), m_context.get());
    }

    void cleanupTestCase()
    {
        m_made.clear();
        m_engine.reset();
        m_context.reset();
        m_bridge.reset();
        m_backend.reset();
    }

    void boxesFollowTheImageBox()
    {
        QQuickItem *layer = make(kLayer);
        const QList<QQuickItem *> boxes = noteBoxes(layer);
        QCOMPARE(boxes.size(), 2);
        // Scale 0.4 (800 px shown for 2000), image box at (100, 50).
        QCOMPARE(QRectF(boxes[0]->x(), boxes[0]->y(), boxes[0]->width(), boxes[0]->height()),
                 QRectF(180, 90, 40, 20));
        // Partly outside the post: clamped to the image box's right edge (900).
        QCOMPARE(boxes[1]->x(), 880.0);
        QCOMPARE(boxes[1]->width(), 20.0);

        // Zoomed and panned: the boxes move with the image.
        layer->setProperty("imageLeft", -300);
        layer->setProperty("imageWidth", 1600);
        layer->setProperty("imageHeight", 800);
        QCOMPARE(boxes[0]->x(), -300 + 200 * 0.8);
        QCOMPARE(boxes[0]->width(), 80.0);
    }

    void bubbleShowsSanitizedText()
    {
        QQuickItem *layer = make(kLayer);
        QQuickItem *bubble = bubbleOf(layer);
        QVERIFY(!bubble->isVisible());
        layer->setProperty("hoveredIndex", 0);
        QVERIFY(bubble->isVisible());
        QQuickItem *label = bubble->property("label").value<QQuickItem *>();
        QVERIFY(label);
        QCOMPARE(label->property("text").toString(), QString("<i>Hi</i> &amp; x"));
        // Right of the box (180 + 40 + 8).
        QCOMPARE(bubble->x(), 228.0);
        QCOMPARE(bubble->y(), 90.0);
        // New notes (the next post) drop the bubble at once.
        layer->setProperty("notes", QVariantList{});
        QVERIFY(!bubble->isVisible());
    }

    void bubbleIsFrostedGlass()
    {
        QQuickItem *layer = make(kLayerWithBackdrop);
        QQuickItem *bubble = bubbleOf(layer);
        layer->setProperty("hoveredIndex", 0);
        // The art behind the bubble, blurred: a blur effect over a capture of the backdrop.
        QQuickItem *frost = bubble->property("frost").value<QQuickItem *>();
        QVERIFY(frost);
        QVERIFY(frost->isVisible());
        QCOMPARE(frost->property("blurEnabled").toBool(), true);
        QVERIFY(frost->property("blur").toDouble() > 0.5);
        // Without a backdrop there is nothing to blur: plain tint.
        QQuickItem *plain = make(kLayer);
        QQuickItem *plainBubble = bubbleOf(plain);
        plain->setProperty("hoveredIndex", 0);
        QVERIFY(!plainBubble->property("frost").value<QQuickItem *>()->isVisible());
    }

    void switchingNotesSwapsAtOnce()
    {
        QQuickItem *layer = make(kLayer);
        QQuickItem *bubble = bubbleOf(layer);
        QQuickItem *label = bubble->property("label").value<QQuickItem *>();
        layer->setProperty("hoveredIndex", 0);
        layer->setProperty("hoveredIndex", 1);
        QCOMPARE(label->property("text").toString(), QString("edge"));
        QCOMPARE(bubble->opacity(), 1.0);
    }

    void hoverHighlightIsInstant()
    {
        QQuickItem *layer = make(kLayer);
        QQuickItem *inner = noteBoxes(layer).first()->childItems().at(1);
        QObject *border = inner->property("border").value<QObject *>();
        QVERIFY(border);
        layer->setProperty("hoveredIndex", 0);
        QCOMPARE(border->property("color").value<QColor>(), QColor("#bcc9e4")); // Theme.accent
    }

    void overlappingBoxesKeepTheBubble()
    {
        // Box A (180, 90, 80 x 80) holds box B (200, 110, 20 x 20).
        QQuickWindow window;
        window.resize(1000, 800);
        QQuickItem *layer = make(R"(import Panbooru
NotesLayer {
    width: 1000; height: 800
    postWidth: 1000; postHeight: 800
    imageLeft: 0; imageTop: 0; imageWidth: 1000; imageHeight: 800
    notes: [
        { id: "a", x: 180, y: 90, width: 80, height: 80, body: "outer" },
        { id: "b", x: 200, y: 110, width: 20, height: 20, body: "inner" }
    ]
})");
        layer->setParentItem(window.contentItem());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QQuickItem *bubble = bubbleOf(layer);
        QQuickItem *label = bubble->property("label").value<QQuickItem *>();
        const auto move = [&](QPoint at) {
            QTest::mouseMove(&window, at);
            QTest::qWait(20);
        };
        move(QPoint(500, 500));
        move(QPoint(185, 95)); // In A only.
        QCOMPARE(label->property("text").toString(), QString("outer"));
        move(QPoint(210, 120)); // In B (and A).
        QCOMPARE(label->property("text").toString(), QString("inner"));
        move(QPoint(185, 95)); // Out of B, still in A: back to A's text.
        QVERIFY(bubble->isVisible());
        QCOMPARE(label->property("text").toString(), QString("outer"));
        move(QPoint(500, 500)); // Out of both.
        QVERIFY(!bubble->isVisible());
    }

    void smallBoxOverABigOneIsReachable()
    {
        // The small box comes first, so it would be stacked under the big one.
        QQuickWindow window;
        window.resize(1000, 800);
        QQuickItem *layer = make(R"(import Panbooru
NotesLayer {
    width: 1000; height: 800
    postWidth: 1000; postHeight: 800
    imageLeft: 0; imageTop: 0; imageWidth: 1000; imageHeight: 800
    notes: [
        { id: "b", x: 200, y: 110, width: 20, height: 20, body: "inner" },
        { id: "a", x: 180, y: 90, width: 80, height: 80, body: "outer" }
    ]
})");
        layer->setParentItem(window.contentItem());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QQuickItem *label = bubbleOf(layer)->property("label").value<QQuickItem *>();
        QTest::mouseMove(&window, QPoint(500, 500));
        QTest::qWait(20);
        QTest::mouseMove(&window, QPoint(210, 120));
        QTest::qWait(20);
        QCOMPARE(label->property("text").toString(), QString("inner"));
        // Touch taps pick the small box too.
        QVariant index;
        QVERIFY(QMetaObject::invokeMethod(layer, "indexAt", Q_RETURN_ARG(QVariant, index),
                                          Q_ARG(QVariant, QVariant(QPointF(210, 120)))));
        QCOMPARE(index.toInt(), 0);
    }

    void boxesShowAtOnce()
    {
        QQuickItem *layer = make(kLayer);
        for (QQuickItem *box : noteBoxes(layer))
            QCOMPARE(box->opacity(), 1.0);
    }

    void bubbleKeepsClearOfTheControls()
    {
        QQuickItem *layer = make(kLayer);
        QQuickItem *bubble = bubbleOf(layer);
        // A control right of the box (where the bubble would go): the bubble drops below it.
        layer->setProperty("avoid", QVariantList{QVariantMap{{"x", 200}, {"y", 0}, {"width", 400}, {"height", 112}}});
        layer->setProperty("hoveredIndex", 0); // Box at (180, 90).
        QCOMPARE(bubble->y(), 120.0);
        layer->setProperty("avoid", QVariantList{});
        QCOMPARE(bubble->y(), 90.0);
        layer->setProperty("rightInset", 760); // Too little room on the right: left of the box.
        QVERIFY(bubble->x() + bubble->width() <= 180);
    }

    void bubbleLooksLikeTheApp()
    {
        QQuickItem *layer = make(kLayer);
        QQuickItem *bubble = bubbleOf(layer);
        layer->setProperty("hoveredIndex", 0);
        // A dark see-through tint, no blur: dark enough that the text stays readable over white
        // (main text at least 7:1, translator's notes at least 4.5:1, composited over #ffffff).
        const QColor tint =
            bubble->property("tint").value<QQuickItem *>()->property("color").value<QColor>();
        QVERIFY2(tint.alphaF() < 0.9, qPrintable(tint.name(QColor::HexArgb)));
        const auto over = [](const QColor &c, double base) {
            return QColor::fromRgbF(c.redF() * c.alphaF() + base * (1 - c.alphaF()),
                                    c.greenF() * c.alphaF() + base * (1 - c.alphaF()),
                                    c.blueF() * c.alphaF() + base * (1 - c.alphaF()));
        };
        const auto luminance = [](const QColor &c) {
            const auto ch = [](double v) {
                return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
            };
            return 0.2126 * ch(c.redF()) + 0.7152 * ch(c.greenF()) + 0.0722 * ch(c.blueF());
        };
        const auto contrast = [&](const QColor &a, const QColor &b) {
            const double la = luminance(a), lb = luminance(b);
            return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
        };
        const QColor onWhite = over(tint, 1.0);
        QQuickItem *label = bubble->property("label").value<QQuickItem *>();
        QVERIFY(label);
        QCOMPARE(label->property("font").value<QFont>().pixelSize(), 14);
        const QColor text = label->property("color").value<QColor>();
        QVERIFY2(contrast(text, onWhite) >= 7.0, qPrintable(QString::number(contrast(text, onWhite))));
        const QColor aside("#b4bccb"); // ViewerLogic::noteText's translator's note colour
        QVERIFY2(contrast(aside, onWhite) >= 4.5, qPrintable(QString::number(contrast(aside, onWhite))));
        // No glyph shadow (it smeared the text).
        QCOMPARE(label->property("style").toInt(), 0);
        // Shows at once: no fade.
        QCOMPARE(bubble->opacity(), 1.0);
        QVERIFY(bubble->isVisible());
    }


    void touchTapPinsAndUnpins()
    {
        QQuickWindow window;
        window.resize(1000, 800);
        QQuickItem *layer = make(kLayer);
        layer->setParentItem(window.contentItem());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QPointingDevice *touch = QTest::createTouchDevice();
        const auto tap = [&](QPoint at) {
            QTest::touchEvent(&window, touch).press(0, at, &window);
            QTest::touchEvent(&window, touch).release(0, at, &window);
            QTest::qWait(400); // Past the double-tap interval.
        };
        tap(QPoint(200, 100)); // Inside the first box (180, 90, 40 x 20).
        QCOMPARE(layer->property("pinnedIndex").toInt(), 0);
        tap(QPoint(500, 500)); // Outside every box.
        QCOMPARE(layer->property("pinnedIndex").toInt(), -1);
        tap(QPoint(200, 100));
        tap(QPoint(200, 100)); // The same box again closes it.
        QCOMPARE(layer->property("pinnedIndex").toInt(), -1);
    }
};

QTEST_MAIN(TstNotesLayer)
#include "tst_noteslayer.moc"
