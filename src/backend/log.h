#pragma once

#include <QLoggingCategory>
#include <QString>

namespace panbooru::backend
{

Q_DECLARE_LOGGING_CATEGORY(lcApi)

/// Removes secrets from text before it is logged: session cookies, tokens, passwords, API keys,
/// Gelbooru user ids, and the opaque media references (they encode upstream URLs).
QString redact(const QString &text);

/// Installs a Qt message handler that runs every message through `redact` before printing it.
/// All logging in the app goes through Qt's logging, so this is the one redacting logger.
void installRedactingMessageHandler();

} // namespace panbooru::backend

// Transitional: legacy src/net code (deleted at cutover) still names these as panbooru::net::*.
namespace panbooru::net
{
using namespace panbooru::backend;
}
