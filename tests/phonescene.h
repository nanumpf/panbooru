#pragma once

#include "apibridge.h"
#include "appcontext.h"
#include "backend/jobs/originalstore.h"
#include "backend/net/gelboorufetcher.h"
#include "fakehttpserver.h"
#include "librarytestutil.h"
#include "mediaimageprovider.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QPointingDevice>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QStyleHints>
#include <QTemporaryDir>

#include <algorithm>
#include <memory>

/// A window of a phone's size (or any other) over the real Panbooru module, touched with a finger.
/// `body` is QML inside the Window, which is `Shell.window`, so `Shell.compact` follows its width.
/// Tests that use it need `Q_IMPORT_QML_PLUGIN(PanbooruPlugin)`.
class PhoneScene
{
public:
    static constexpr QSize pixel{411, 918}; // Pixel 11 Pro in logical pixels (estimated)

    explicit PhoneScene(const QByteArray &body, QSize size = pixel)
        : m_bridge(m_backend.backend.get()), m_context(m_backend.backend.get(), &m_bridge)
    {
        // Whatever a scene asks Gelbooru (tag kinds) gets an empty answer from here.
        qobject_cast<panbooru::backend::GelbooruFetcher *>(m_backend.backend->fetcher())
            ->setTestHostOverride("gelbooru.com", QUrl(m_server.baseUrl()));
        panbooru::app::AppContext::attach(&m_engine, &m_context);
        m_engine.addImageProvider("api", new MediaImageProvider(m_backend.backend.get()));
        QQmlComponent component(&m_engine);
        component.setData("import QtQuick\nimport QtQuick.Controls.Basic\nimport Panbooru\n"
                          "ApplicationWindow {\n id: window\n width: "
                              + QByteArray::number(size.width()) + "; height: "
                              + QByteArray::number(size.height())
                              + "; visible: true; color: Theme.background\n"
                                " Component.onCompleted: Shell.window = window\n" + body + "\n}",
                          QUrl::fromLocalFile(m_dir.filePath("scene.qml")));
        m_root.reset(component.create());
        if (!m_root)
            qFatal("scene: %s", qPrintable(component.errorString()));
        if (!QTest::qWaitForWindowExposed(window()))
            qFatal("scene: the window is not shown");
        settle();
    }

    QQuickWindow *window() const { return qobject_cast<QQuickWindow *>(m_root.get()); }
    TestBackend &backend() { return m_backend; }

    /// The visible item called `name`, popups included, or null.
    QQuickItem *item(const QString &name) const
    {
        return find(window()->contentItem()->parentItem() ? window()->contentItem()->parentItem()
                                                          : window()->contentItem(),
                    name);
    }

    static QPointF center(const QQuickItem *item)
    {
        return item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
    }

    void press(QPointF at, int id = 0) { touch().press(id, at.toPoint(), window()); }
    void move(QPointF at, int id = 0) { touch().move(id, at.toPoint(), window()); }
    void release(QPointF at, int id = 0) { touch().release(id, at.toPoint(), window()); }

    void tap(QPointF at)
    {
        press(at);
        release(at);
        QCoreApplication::processEvents();
    }
    void tap(const QQuickItem *item)
    {
        if (item)
            tap(center(item));
        else
            QTest::qFail("nothing to tap", __FILE__, __LINE__);
    }
    void hold(QPointF at)
    {
        press(at);
        QTest::qWait(QGuiApplication::styleHints()->mousePressAndHoldInterval() + 150);
        release(at);
        QCoreApplication::processEvents();
    }
    void hold(const QQuickItem *item)
    {
        if (item)
            hold(center(item));
        else
            QTest::qFail("nothing to hold", __FILE__, __LINE__);
    }
    /// Finger down at `from`, ten moves to `to` over `ms`, up unless `lift` is false.
    void swipe(QPointF from, QPointF to, int ms = 150, bool lift = true)
    {
        press(from);
        for (int i = 1; i <= 10; ++i) {
            QTest::qWait(std::max(1, ms / 10));
            move(from + (to - from) * i / 10);
        }
        if (lift)
            release(to);
    }

    void resize(QSize size)
    {
        window()->resize(size);
        settle();
    }
    /// Lets bindings, layouts and callLater run.
    static void settle() { QTest::qWait(60); }

    /// Writes the window to $PANBOORU_SHOT_DIR/<name>-<width>.png (nothing when it is unset).
    void shot(const QString &name) const
    {
        const QString dir = qEnvironmentVariable("PANBOORU_SHOT_DIR");
        if (dir.isEmpty())
            return;
        // The offscreen renderer draws nothing of a surface with a shadow (a layer effect).
        QList<QQuickItem *> items{window()->contentItem()};
        while (items.first()->parentItem())
            items.first() = items.first()->parentItem();
        while (!items.isEmpty()) {
            QQuickItem *item = items.takeLast();
            if (item->property("shadowStrength").isValid())
                item->setProperty("shadow", false);
            items += item->childItems();
        }
        window()->grabWindow().save(
            QDir(dir).filePath(QString("%1-%2.png").arg(name).arg(window()->width())));
    }

    /// For several fingers at once: one sequence names every finger that is down.
    QTest::QTouchEventSequence touch() { return QTest::touchEvent(window(), device()); }

private:
    static QPointingDevice *device()
    {
        static QPointingDevice *finger = QTest::createTouchDevice();
        return finger;
    }
    static QQuickItem *find(QQuickItem *in, const QString &name)
    {
        if (!in->isVisible())
            return nullptr;
        if (in->objectName() == name)
            return in;
        for (QQuickItem *child : in->childItems())
            if (QQuickItem *hit = find(child, name))
                return hit;
        return nullptr;
    }

    QTemporaryDir m_dir;
    FakeHttpServer m_server{[](const FakeRequest &) { return FakeResponse::json(200, "[]"); }};
    TestBackend m_backend;
    ApiBridge m_bridge;
    panbooru::app::AppContext m_context;
    QQmlEngine m_engine;
    std::unique_ptr<QObject> m_root;
};

namespace phone
{

inline QString describe(const QQuickItem *item)
{
    const QRectF r = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
    const QVariant text = item->property("text");
    return QString("%1 '%2' %3,%4 %5x%6")
        .arg(item->metaObject()->className(),
             item->objectName().isEmpty() ? text.toString().left(30) : item->objectName())
        .arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
}

template <typename Check>
void walk(QQuickItem *item, const Check &check)
{
    if (!item->isVisible() || item->opacity() <= 0)
        return;
    check(item);
    for (QQuickItem *child : item->childItems())
        walk(child, check);
}

/// Text fields and areas are not QQuickControls.
inline bool isControl(const QQuickItem *item)
{
    return item->inherits("QQuickControl") || item->inherits("QQuickTextField")
        || item->inherits("QQuickTextArea");
}

/// Controls and texts that reach past the left or right edge of the window, one per line.
inline QString outside(QQuickItem *root)
{
    QStringList found;
    const qreal width = root->window()->width();
    walk(root, [&](QQuickItem *item) {
        if (!isControl(item) && !item->inherits("QQuickText"))
            return;
        const QRectF r = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
        if (r.width() > 0 && r.height() > 0 && (r.left() < -0.5 || r.right() > width + 0.5))
            found << describe(item);
    });
    return found.join('\n');
}

/// Controls and texts inside `box` that reach past its left or right edge, one per line.
inline QString overflowing(QQuickItem *box)
{
    QStringList found;
    walk(box, [&](QQuickItem *item) {
        if (!isControl(item) && !item->inherits("QQuickText"))
            return;
        const QRectF r = item->mapRectToItem(box, QRectF(0, 0, item->width(), item->height()));
        if (r.width() > 0 && r.height() > 0 && (r.left() < -0.5 || r.right() > box->width() + 0.5))
            found << describe(item);
    });
    return found.join('\n');
}

/// Enabled buttons, boxes and fields that are less than 48 high, one per line.
inline QString smallTargets(QQuickItem *root)
{
    QStringList found;
    walk(root, [&](QQuickItem *item) {
        if (!item->isEnabled() || item->height() >= 48)
            return;
        for (const char *type : {"QQuickAbstractButton", "QQuickComboBox", "QQuickTextField", "QQuickSlider"})
            if (item->inherits(type))
                found << describe(item);
    });
    return found.join('\n');
}

/// Room for a camera cutout and a gesture bar, as a phone reports it.
constexpr qreal kTopInset = 50;
constexpr qreal kBottomInset = 24;
/// QML for a scene's window: `inset()` sets them.
constexpr const char *kInsets = R"(
    function inset() {
        for (const item of [window.contentItem, window.contentItem.Overlay.overlay]) {
            item.SafeArea.additionalMargins.top = 50;
            item.SafeArea.additionalMargins.bottom = 24;
        }
    }
)";

/// Controls (and items named in `also`) that show in the insets, one per line.
inline QString underInsets(QQuickItem *root, const QStringList &also = {})
{
    QStringList found;
    const qreal height = root->window()->height();
    walk(root, [&](QQuickItem *item) {
        if (!isControl(item) && !also.contains(item->objectName()))
            return;
        if (item->inherits("QQuickPage") || item->inherits("QQuickPopupItem")
            || item->objectName() == "ApplicationWindowContentControl")
            return; // surfaces reach the edges, what is on them does not
        QRectF r = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
        for (QQuickItem *in = item->parentItem(); in; in = in->parentItem())
            if (in->clip())
                r = r.intersected(in->mapRectToScene(QRectF(0, 0, in->width(), in->height())));
        if (r.width() > 1 && r.height() > 1 && (r.top() < kTopInset - 0.5 || r.bottom() > height - kBottomInset + 0.5))
            found << describe(item);
    });
    return found.join('\n');
}

/// Settings of the test go to `dir`, never to the user's.
inline void isolateSettings(const QTemporaryDir &dir)
{
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
}

/// `count` library items with a decodable original on disk, post 5 a real video if `clip`; returns
/// their ids.
inline QStringList storeImages(TestBackend &tb, bool clip, int count = 7)
{
    const QString data = tb.dir.path() + "/data/";
    const QString path = "originals/still.png";
    QDir(data).mkpath("originals");
    QImage image(200, 300, QImage::Format_RGB32);
    image.fill(QColor(90, 120, 160));
    if (!image.save(data + path))
        qFatal("cannot store the test image");
    const QString video = "originals/clip.mp4";
    if (!QFile::copy(QStringLiteral(VECTORS_DIR "/../fixtures/video/clip.mp4"), data + video))
        qFatal("cannot store the test video");
    QStringList items;
    for (int i = 0; i < count; ++i)
        items << makeItem(tb, QString::number(900 + i), QString("still%1.jpg").arg(i));
    tb.backend->db().runBlocking([&](QSqlDatabase &db) {
        for (int i = 0; i < count; ++i) {
            const bool isVideo = clip && i == 5;
            const QString file = isVideo ? video : path;
            panbooru::backend::OriginalStore::recordOriginal(db, items[i], "hash-" + items[i], file,
                                                             isVideo ? "video/mp4" : "image/png",
                                                             QFileInfo(data + file).size());
        }
    });
    return items;
}

} // namespace phone
