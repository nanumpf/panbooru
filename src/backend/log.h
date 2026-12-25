#pragma once

#include <QLoggingCategory>
#include <QString>

namespace panbooru::backend
{

Q_DECLARE_LOGGING_CATEGORY(lcApi)
/// Media requests that fail (thumbnails, viewer images): code, HTTP status and recipe, never a URL.
Q_DECLARE_LOGGING_CATEGORY(lcMedia)

/// Removes secrets from text before it is logged: session cookies, tokens, passwords, API keys,
/// Gelbooru user ids, md5 hashes that were searched for, and the opaque media references (they encode upstream URLs).
QString redact(const QString &text);

/// Installs a Qt message handler that runs every message through `redact` before printing it.
/// All logging in the app goes through Qt's logging, so this is the one redacting logger.
void installRedactingMessageHandler();

} // namespace panbooru::backend
