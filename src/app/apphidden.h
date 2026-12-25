#pragma once

#include <QtGlobal>

#include <functional>
#include <memory>

namespace panbooru::app
{

/// Calls `changed` whenever the app is hidden (Cmd+H) or shown again, until the returned object
/// goes. Only macOS has that: there neither the windows nor the application state tell.
#ifdef Q_OS_MACOS
std::shared_ptr<void> watchAppHidden(std::function<void(bool hidden)> changed);
#else
inline std::shared_ptr<void> watchAppHidden(const std::function<void(bool hidden)> &)
{
    return {};
}
#endif

} // namespace panbooru::app
