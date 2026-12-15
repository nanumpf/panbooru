#pragma once

#include <QObject>

#include <memory>

/// One `tick` per animation frame while running, carrying the seconds since the previous one.
/// Qt Quick's render loop drives it at the display's refresh rate; without a window (tests) Qt's
/// animation timer does. A stall never reports more than `maxStep` at once.
class FrameTicker : public QObject
{
    Q_OBJECT
public:
    static constexpr double maxStep = 0.1;

    explicit FrameTicker(QObject *parent = nullptr);
    ~FrameTicker() override;

    bool running() const;
    void start(); // no-op while running
    void stop();

signals:
    void tick(double dtSeconds);

private:
    class Driver;
    void frame(int elapsedMs);

    std::unique_ptr<Driver> m_driver;
    int m_lastMs = 0;
};
