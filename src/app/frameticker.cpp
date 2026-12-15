#include "frameticker.h"

#include <QAbstractAnimation>

#include <algorithm>

// An endless animation: Qt calls updateCurrentTime once per animation frame.
class FrameTicker::Driver : public QAbstractAnimation
{
public:
    explicit Driver(FrameTicker *owner) : m_owner(owner) {}
    int duration() const override { return -1; }

protected:
    void updateCurrentTime(int currentTime) override { m_owner->frame(currentTime); }

private:
    FrameTicker *m_owner;
};

FrameTicker::FrameTicker(QObject *parent) : QObject(parent), m_driver(std::make_unique<Driver>(this))
{
}

FrameTicker::~FrameTicker() = default;

bool FrameTicker::running() const
{
    return m_driver->state() == QAbstractAnimation::Running;
}

void FrameTicker::start()
{
    if (running())
        return;
    m_lastMs = 0;
    m_driver->start();
}

void FrameTicker::stop()
{
    m_driver->stop();
}

void FrameTicker::frame(int elapsedMs)
{
    const int delta = elapsedMs - m_lastMs;
    m_lastMs = elapsedMs;
    if (delta > 0)
        emit tick(std::min(delta / 1000.0, maxStep));
}
