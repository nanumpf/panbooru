#pragma once

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickWindow>

/// Turns the mouse's side buttons (Qt::BackButton, Qt::ForwardButton) into `back()` and
/// `forward()` signals for one window. It filters the window's events, so the buttons work over
/// any item, including ones whose MouseArea accepts every button; the press and its release are
/// consumed and never reach an item.
///
/// Android's Back key (Qt::Key_Back) also emits `back()`, but only while `backAvailable`: with
/// nothing to close or go back to, the key passes through so Android's own handling runs. An open
/// popup accepts every key, though: under one that Back does not close, set `backToSystem`, which
/// keeps the key from the items and leaves it to Android.
///
///   MouseNavigation { window: window; backAvailable: Shell.canGoBack
///                     onBack: Shell.back(); onForward: Shell.forward() }
class MouseNavigation : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickWindow *window READ window WRITE setWindow NOTIFY windowChanged)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(bool backAvailable READ backAvailable WRITE setBackAvailable NOTIFY
                   backAvailableChanged)
    Q_PROPERTY(bool backToSystem MEMBER m_backToSystem NOTIFY backToSystemChanged)
public:
    explicit MouseNavigation(QObject *parent = nullptr) : QObject(parent) {}

    QQuickWindow *window() const { return m_window; }
    void setWindow(QQuickWindow *window);
    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    bool backAvailable() const { return m_backAvailable; }
    void setBackAvailable(bool available);

signals:
    void windowChanged();
    void enabledChanged();
    void backAvailableChanged();
    void backToSystemChanged();
    void back();
    void forward();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QPointer<QQuickWindow> m_window;
    bool m_enabled = true;
    bool m_backAvailable = false;
    bool m_backToSystem = false;
    bool m_backPressConsumed = false; ///< The Back press was ours, so its release is too.
};
