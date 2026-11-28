#include "core/postedwindow.h"

#include "core/posteddate.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>

namespace panbooru::core
{

double boundFraction(const WindowProgress &progress)
{
    if (progress.phase == QStringLiteral("newest"))
        return 0;
    if (progress.startSpan <= 1)
        return 1;
    const double within = 1 - std::log(std::max(1.0, progress.span)) / std::log(progress.startSpan);
    return std::min(1.0, std::max(0.0, within));
}

QString lookupKey(const QString &from, const QString &to, const QString &timeZone)
{
    return from + QLatin1Char('|') + to + QLatin1Char('|') + timeZone;
}

bool shouldPrefetchWindow(const QString &from, const QString &to)
{
    if (from.isEmpty() && to.isEmpty())
        return false;
    if ((!from.isEmpty() && !isCivilDate(from)) || (!to.isEmpty() && !isCivilDate(to)))
        return false;
    return !rangeInverted(from, to);
}

QByteArray dateBoundsRequestBody(const QString &from, const QString &to, const QString &timeZone)
{
    // Built by hand: QJsonObject sorts keys, and the web client sends them in this order.
    const auto quote = [](const QString &text) {
        return QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact).mid(1).chopped(1);
    };
    QByteArray body = "{\"from\":" + quote(from) + ",\"to\":" + quote(to);
    if (!timeZone.isEmpty())
        body += ",\"timeZone\":" + quote(timeZone);
    body += ",\"stream\":true}";
    return body;
}

QStringList postedWindowTags(const PostedWindow &window)
{
    QStringList tags;
    if (window.fromId)
        tags.append(QStringLiteral("id:>=%1").arg(*window.fromId));
    if (window.toId)
        tags.append(QStringLiteral("id:<%1").arg(*window.toId));
    return tags;
}

void WindowStreamParser::handleLine(const QString &line, QList<WindowProgress> &progress)
{
    if (line.trimmed().isEmpty() || m_failed)
        return;
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(line.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        m_failed = true;
        return;
    }
    const QJsonObject event = doc.object();
    const QString type = event.value(QStringLiteral("type")).toString();
    if (type == QStringLiteral("progress")) {
        WindowProgress step;
        step.bound = event.value(QStringLiteral("bound")).toString();
        step.bounds = event.value(QStringLiteral("bounds")).toInt();
        step.index = event.value(QStringLiteral("index")).toInt();
        step.step = event.value(QStringLiteral("step")).toInt();
        step.span = event.value(QStringLiteral("span")).toDouble();
        step.startSpan = event.value(QStringLiteral("startSpan")).toDouble();
        step.seeded = event.value(QStringLiteral("seeded")).toBool();
        step.phase = event.value(QStringLiteral("phase")).toString();
        progress.append(step);
    } else if (type == QStringLiteral("done")) {
        m_done = true;
        m_window = {};
        const QJsonValue fromId = event.value(QStringLiteral("fromId"));
        const QJsonValue toId = event.value(QStringLiteral("toId"));
        if (fromId.isDouble())
            m_window.fromId = qint64(fromId.toDouble());
        if (toId.isDouble())
            m_window.toId = qint64(toId.toDouble());
    }
}

QList<WindowProgress> WindowStreamParser::feed(const QString &chunk)
{
    QList<WindowProgress> progress;
    m_buffer += chunk;
    qsizetype at;
    while ((at = m_buffer.indexOf(QLatin1Char('\n'))) >= 0) {
        handleLine(m_buffer.left(at), progress);
        m_buffer.remove(0, at + 1);
    }
    return progress;
}

QList<WindowProgress> WindowStreamParser::finish()
{
    QList<WindowProgress> progress;
    handleLine(m_buffer, progress);
    m_buffer.clear();
    return progress;
}

std::optional<PostedWindow> WindowStreamParser::result() const
{
    if (m_failed || !m_done)
        return std::nullopt;
    return m_window;
}

} // namespace panbooru::core
