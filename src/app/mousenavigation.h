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
///   MouseNavigation { window: window; onBack: Shell.back(); onForward: Shell.forward() }
class MouseNavigation : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickWindow *window READ window WRITE setWindow NOTIFY windowChanged)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
public:
    explicit MouseNavigation(QObject *parent = nullptr) : QObject(parent) {}

    QQuickWindow *window() const { return m_window; }
    void setWindow(QQuickWindow *window);
    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);

signals:
    void windowChanged();
    void enabledChanged();
    void back();
    void forward();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QPointer<QQuickWindow> m_window;
    bool m_enabled = true;
};
