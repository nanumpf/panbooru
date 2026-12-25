#pragma once

#include <QString>

namespace panbooru::app
{

/// Shows a message before there is a library or a main window, and returns once the user dismissed
/// it: the native dialog where there is one (macOS, Android), else a window of its own (Linux).
/// Returns at once when neither can be shown, so the caller can end the app. Runs the application's
/// event loop.
void showStartupNotice(const QString &text, const QString &details);

} // namespace panbooru::app
