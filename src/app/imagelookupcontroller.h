#pragma once

#include "backendaccess.h"

#include <QObject>
#include <QQmlEngine>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

class QMimeData;

namespace panbooru::backend
{
class ImageLookupService;
}

/// "Find on Gelbooru" as QML sees it (LookupDialog, LookupDropZone, Settings' Image lookup, the
/// tile menu). Singleton `ImageLookup`. Carries no key, path, hash or address: a typed key only
/// flows to the backend, dropped and pasted data is read here.
///
///   open          a lookup runs or shows its outcome: the window is open.
///   busy          it runs; `message` says what it does.
///   message       the outcome in one sentence, `detail` a second, quieter one.
///   error         `message` is a failure (red).
///   action        what the first button does: "retry", "settings" or "".
///   picture       `image://lookup/<n>` of the looked-up image, "" when there is none.
///   video         the looked-up file is a video.
///   matches       [{id, similarity, width, height, video, post}], best first; `id` is a post key.
///   searchesLeft  SauceNAO searches left today, -1 unknown.
///   keySaved, keyUnreadable
///
/// `postFound(id)`: the one match; the window has closed. `keyFailed(message)`: a key could not be
/// saved or removed; `keyStored()`: it was saved.
class ImageLookupController : public QObject, public panbooru::app::BackendClient
{
    Q_OBJECT
    QML_NAMED_ELEMENT(ImageLookup)
    QML_SINGLETON
    Q_PROPERTY(bool open READ isOpen NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString detail READ detail NOTIFY changed)
    Q_PROPERTY(bool error READ error NOTIFY changed)
    Q_PROPERTY(QString action READ action NOTIFY changed)
    Q_PROPERTY(QString picture READ picture NOTIFY changed)
    Q_PROPERTY(bool video READ video NOTIFY changed)
    Q_PROPERTY(QVariantList matches READ matches NOTIFY changed)
    Q_PROPERTY(int searchesLeft READ searchesLeft NOTIFY keyChanged)
    Q_PROPERTY(bool keySaved READ keySaved NOTIFY keyChanged)
    Q_PROPERTY(bool keyUnreadable READ keyUnreadable NOTIFY keyChanged)

public:
    /// Not default-constructible on purpose: QML must use `create` (which supplies the backend).
    explicit ImageLookupController(QObject *parent);
    explicit ImageLookupController(panbooru::backend::Backend *backend, QObject *parent = nullptr);
    static ImageLookupController *create(QQmlEngine *engine, QJSEngine *);

    bool isOpen() const { return m_open; }
    bool busy() const { return m_busy; }
    QString message() const { return m_message; }
    QString detail() const { return m_detail; }
    bool error() const { return m_error; }
    QString action() const { return m_action; }
    QString picture() const { return m_picture; }
    bool video() const { return m_video; }
    QVariantList matches() const { return m_matches; }
    int searchesLeft() const { return m_searchesLeft; }
    bool keySaved() const { return m_keySaved; }
    bool keyUnreadable() const { return m_keyUnreadable; }

    /// Whether a tile's menu has the entry: a post of another booru without a Gelbooru copy.
    Q_INVOKABLE bool offers(const QVariantMap &post) const;
    Q_INVOKABLE void findPost(const QVariantMap &post);
    /// Looks up what the clipboard holds; false when that is no image or video.
    Q_INVOKABLE bool paste();
    /// The same for `data` of a drop.
    bool lookUp(const QMimeData *data);
    Q_INVOKABLE void retry();
    /// Ends the lookup and closes the window.
    Q_INVOKABLE void close();

    /// Reads the key's state when Settings shows it; `retry` asks a keychain again that refused.
    Q_INVOKABLE void refreshKey(bool retry = false);
    Q_INVOKABLE void saveKey(const QString &key);
    Q_INVOKABLE void removeKey();
    /// SauceNAO's page with the account's key, in the browser.
    Q_INVOKABLE void openKeyPage();

signals:
    void changed();
    void keyChanged();
    void postFound(const QString &id);
    void keyStored();
    void keyFailed(const QString &message);

protected:
    void backendChanged() override;

private:
    void refresh();
    void refreshKeyStatus();
    panbooru::backend::ImageLookupService *lookup() const;

    bool m_open = false;
    bool m_busy = false;
    bool m_error = false;
    bool m_video = false;
    QString m_message;
    QString m_detail;
    QString m_action;
    QString m_picture;
    QVariantList m_matches;
    int m_searchesLeft = -1;
    bool m_keySaved = false;
    bool m_keyUnreadable = false;
    QList<QMetaObject::Connection> m_connections;
};
