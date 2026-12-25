#include "backend/log.h"

#include <QRegularExpression>
#include <cstdio>

#ifdef Q_OS_ANDROID
#include <android/log.h>
#endif

namespace panbooru::backend
{

Q_LOGGING_CATEGORY(lcApi, "panbooru.api")
Q_LOGGING_CATEGORY(lcMedia, "panbooru.media")

namespace
{

struct Rule {
    QRegularExpression pattern;
    QString replacement;
};

const QList<Rule> &rules()
{
    static const QList<Rule> list = [] {
        const auto ci = QRegularExpression::CaseInsensitiveOption;
        return QList<Rule>{
            // `Authorization: Bearer ...` style values.
            {QRegularExpression(QStringLiteral(R"((bearer\s+)[A-Za-z0-9._~+/=\-]+)"), ci),
             QStringLiteral("\\1<redacted>")},
            // Cookie headers and name=value pairs for the session cookie.
            {QRegularExpression(QStringLiteral(R"((panbooru_session=)[^;\s,"']+)"), ci),
             QStringLiteral("\\1<redacted>")},
            {QRegularExpression(QStringLiteral(R"(((?:set-)?cookie\s*[:=]\s*)[^\r\n]+)"), ci),
             QStringLiteral("\\1<redacted>")},
            // Query parameters and JSON fields that carry credentials.
            {QRegularExpression(
                 QStringLiteral(
                     R"(((?:api_key|apiKey|user_id|userId|password|newPassword|)"
                     R"(currentPassword|token|bootstrapToken|secret|authorization|mediaRef|apiKey)"
                     R"()["']?\s*[:=]\s*["']?)[^&"'\s,}]+)"),
                 ci),
             QStringLiteral("\\1<redacted>")},
            // Gelbooru's favorites listing (s=favorite) takes the account's user id as `id=`,
            // before or after `s=`. Elsewhere `id=` is a post id, which is not a secret.
            {QRegularExpression(QStringLiteral(R"(([?&]s=favorite&(?:[^\s"'#]*&)?id=)[^&#\s"']+)")),
             QStringLiteral("\\1<redacted>")},
            {QRegularExpression(QStringLiteral(
                 R"(([?&]id=)[^&#\s"']+(?=(?:&[^\s"'#]*)?&s=favorite(?:[&#\s"']|$)))")),
             QStringLiteral("\\1<redacted>")},
            // The hash of a file that was looked up (image lookup, `md5:` searches).
            {QRegularExpression(QStringLiteral(R"((md5(?::|=|%3A))[0-9a-f]{32})"), ci),
             QStringLiteral("\\1<redacted>")},
            // Opaque media references and original ids in API paths.
            {QRegularExpression(QStringLiteral(R"((/api/media/)[A-Za-z0-9_\-]{16,})")),
             QStringLiteral("\\1<ref>")},
            // Any other long opaque token (mediaRefs are 270+ base64url characters).
            {QRegularExpression(
                 QStringLiteral(R"((?<![A-Za-z0-9_\-])[A-Za-z0-9_\-]{100,}(?![A-Za-z0-9_\-]))")),
             QStringLiteral("<token>")},
        };
    }();
    return list;
}

void handler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    const QString text = qFormatLogMessage(type, context, redact(message));
#ifdef Q_OS_ANDROID
    // Android discards stderr: write to logcat instead.
    int priority = ANDROID_LOG_INFO;
    switch (type) {
    case QtDebugMsg:
        priority = ANDROID_LOG_DEBUG;
        break;
    case QtInfoMsg:
        priority = ANDROID_LOG_INFO;
        break;
    case QtWarningMsg:
        priority = ANDROID_LOG_WARN;
        break;
    case QtCriticalMsg:
        priority = ANDROID_LOG_ERROR;
        break;
    case QtFatalMsg:
        priority = ANDROID_LOG_FATAL;
        break;
    }
    __android_log_write(priority, "panbooru", qPrintable(text));
#else
    std::fprintf(stderr, "%s\n", qPrintable(text));
    std::fflush(stderr);
#endif
    if (type == QtFatalMsg)
        std::abort();
}

} // namespace

QString redact(const QString &text)
{
    QString out = text;
    for (const Rule &rule : rules())
        out.replace(rule.pattern, rule.replacement);
    return out;
}

void installRedactingMessageHandler()
{
    qInstallMessageHandler(handler);
}

} // namespace panbooru::backend
