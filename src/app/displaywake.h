#pragma once

#include <memory>

namespace panbooru::app
{

/// Keeps the display from sleeping while `set(true)`, for the slideshow. Released with the object
/// at the latest. Does nothing where the system offers no way (Windows; a Linux desktop without
/// `org.freedesktop.ScreenSaver`).
class DisplayWake
{
public:
    DisplayWake();
    ~DisplayWake();
    DisplayWake(const DisplayWake &) = delete;
    DisplayWake &operator=(const DisplayWake &) = delete;

    void set(bool on);
    bool on() const { return m_on; }

private:
    struct Platform;
    std::shared_ptr<Platform> m_platform;
    bool m_on = false;
};

} // namespace panbooru::app
