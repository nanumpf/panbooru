#pragma once

#include <QObject>
#include <QQmlEngine>

/// `Motion` QML singleton: every interface animation takes its duration from `ms()`, so all of
/// them are off when the system asks for reduced motion. `forceReduced` (for tests) turns them off
/// regardless of the system setting.
class Motion : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool reduced READ reduced NOTIFY reducedChanged)
    Q_PROPERTY(
        bool forceReduced READ forceReduced WRITE setForceReduced NOTIFY forceReducedChanged)
public:
    explicit Motion(QObject *parent = nullptr);

    bool reduced() const { return m_forceReduced || m_systemReduced; }
    bool forceReduced() const { return m_forceReduced; }
    void setForceReduced(bool v);

    /// `duration` in milliseconds, or 0 under reduced motion. For code that starts an animation: a
    /// binding does not follow a change of `reduced` through it and reads `reduced` itself.
    Q_INVOKABLE int ms(int duration) const { return reduced() ? 0 : duration; }

signals:
    void reducedChanged();
    void forceReducedChanged();

private:
    const bool m_systemReduced;
    bool m_forceReduced = false;
};
