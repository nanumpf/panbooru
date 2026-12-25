#include "viewerlogic.h"

#include <cmath>
#include <QClipboard>
#include <QGuiApplication>
#include <QRegularExpression>
#include <algorithm>

#include "core/postkey.h"
#include "core/viewernav.h"

using namespace panbooru::core;

QStringList ViewerLogic::idsOf(const QVariantList &posts)
{
    QStringList ids;
    ids.reserve(posts.size());
    for (const QVariant &p : posts)
        ids.append(p.toMap().value(QStringLiteral("id")).toString());
    return ids;
}

int ViewerLogic::indexOfId(const QVariantList &posts, const QString &id) const
{
    return int(idsOf(posts).indexOf(id));
}

int ViewerLogic::step(const QVariantList &posts, const QString &currentId, int delta) const
{
    return viewerStep(idsOf(posts), currentId, delta);
}

bool ViewerLogic::isBlurred(const QVariantMap &post, const QVariantMap &revealed) const
{
    return post.value(QStringLiteral("blacklisted")).toBool() &&
           !revealed.value(post.value(QStringLiteral("id")).toString()).toBool();
}

int ViewerLogic::stepUnblurred(const QVariantList &posts, const QString &currentId, int delta,
                               const QVariantMap &revealed) const
{
    QSet<QString> skipped;
    for (const QVariant &p : posts) {
        const QVariantMap post = p.toMap();
        if (isBlurred(post, revealed))
            skipped.insert(post.value(QStringLiteral("id")).toString());
    }
    return viewerStepSkipping(idsOf(posts), skipped, currentId, delta);
}

QVariantMap ViewerLogic::neighbors(const QJSValue &posts, const QString &currentId,
                                   const QJSValue &revealed) const
{
    const QString idKey = QStringLiteral("id");
    const QString blacklistedKey = QStringLiteral("blacklisted");
    const qint64 count = posts.isObject() ? posts.property(QStringLiteral("length")).toInt() : 0;
    QStringList ids;
    ids.reserve(count);
    QSet<QString> skipped;
    for (qint64 i = 0; i < count; ++i) {
        const QJSValue post = posts.property(quint32(i));
        const QString id = post.isObject() ? post.property(idKey).toString() : QString();
        ids.append(id);
        // isBlurred, on the JS values.
        const bool shown = revealed.isObject() && revealed.property(id).toBool();
        if (post.isObject() && post.property(blacklistedKey).toBool() && !shown)
            skipped.insert(id);
    }
    return {{QStringLiteral("previous"), viewerStepSkipping(ids, skipped, currentId, -1)},
            {QStringLiteral("next"), viewerStepSkipping(ids, skipped, currentId, 1)}};
}

int ViewerLogic::nextShown(const QJSValue &posts, int from, const QJSValue &revealed,
                           bool loop) const
{
    const int count = posts.isObject() ? posts.property(QStringLiteral("length")).toInt() : 0;
    const int last = loop && from >= 0 ? from + count : count - 1;
    for (int i = from + 1; i <= last; ++i) {
        const QJSValue post = posts.property(quint32(i % count));
        if (!post.isObject())
            continue;
        if (!post.property(QStringLiteral("blacklisted")).toBool()
            || revealed.property(post.property(QStringLiteral("id")).toString()).toBool())
            return i % count;
    }
    return -1;
}

bool ViewerLogic::swipeCloses(double dx, double dy) const
{
    return dy >= 120 && dy > 1.5 * std::abs(dx);
}

bool ViewerLogic::wantsMore(int index, int count) const
{
    return viewerWantsMore(index, count);
}

QVariantMap ViewerLogic::afterRemoval(const QVariantList &posts, const QString &removedId,
                                      const QVariantMap &revealed) const
{
    QStringList ids;
    for (const QVariant &p : posts) {
        const QVariantMap post = p.toMap();
        const QString id = post.value(QStringLiteral("id")).toString();
        if (id == removedId || !isBlurred(post, revealed))
            ids.append(id);
    }
    const ViewerAfterRemoval r = viewerAfterRemoval(ids, removedId);
    return {{QStringLiteral("nextId"), r.nextId}, {QStringLiteral("direction"), r.direction}};
}

QString ViewerLogic::downloadName(const QVariantMap &post) const
{
    return viewerDownloadName(post.value(QStringLiteral("remoteId")).toString(),
                              actedKey(post),
                              post.value(QStringLiteral("mediaType")).toString());
}

QString ViewerLogic::shareName(const QVariantMap &post) const
{
    return viewerDownloadName(post.value(QStringLiteral("remoteId")).toString(),
                              actedKey(post), QString());
}

QString ViewerLogic::externalUrl(const QVariantMap &post) const
{
    return viewerExternalUrl(post.value(QStringLiteral("remoteId")).toString(),
                             actedKey(post));
}

QString ViewerLogic::externalBooru(const QVariantMap &post) const
{
    const QString remoteId = post.value(QStringLiteral("remoteId")).toString();
    return PostKey::parse(remoteId.isEmpty() ? actedKey(post) : remoteId).booru;
}

bool ViewerLogic::copyLink(const QVariantMap &post) const
{
    if (!qobject_cast<QGuiApplication *>(QCoreApplication::instance()))
        return false;
    QGuiApplication::clipboard()->setText(externalUrl(post));
    return true;
}

bool ViewerLogic::copyMd5(const QVariantMap &post) const
{
    const QString md5 = post.value(QStringLiteral("md5")).toString();
    if (md5.isEmpty() || !qobject_cast<QGuiApplication *>(QCoreApplication::instance()))
        return false;
    QGuiApplication::clipboard()->setText(md5);
    return true;
}

namespace
{
QString escapedText(QStringView text)
{
    QString out = text.toString().toHtmlEscaped();
    out.replace(QLatin1String("&quot;"), QLatin1String("\""));
    out.replace(QLatin1Char('\n'), QLatin1String("<br>"));
    return out;
}
} // namespace

QString ViewerLogic::noteText(const QString &body) const
{
    // A tag starts right after `<` with a letter ("a < b" and "<3" stay text).
    static const QRegularExpression tag(QStringLiteral("<(/?)([A-Za-z]+)\\b[^<>]*>"));
    static const QStringList inlineTags{QStringLiteral("b"), QStringLiteral("i"),
                                        QStringLiteral("u"), QStringLiteral("s")};
    QString out;
    qsizetype at = 0;
    auto it = tag.globalMatch(body);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out += escapedText(QStringView(body).mid(at, m.capturedStart() - at));
        at = m.capturedEnd();
        const bool closing = !m.capturedView(1).isEmpty();
        const QString name = m.captured(2).toLower();
        if (inlineTags.contains(name))
            out += (closing ? QLatin1String("</") : QLatin1String("<")) + name + QLatin1Char('>');
        else if (name == QLatin1String("br"))
            out += QLatin1String("<br>");
        else if (name == QLatin1String("tn"))
            out += closing ? QLatin1String("</i></font>")
                           : QLatin1String("<br><font size=\"2\" color=\"#b4bccb\"><i>");
    }
    out += escapedText(QStringView(body).mid(at));

    const QLatin1String br("<br>");
    for (bool changed = true; changed;) {
        const QString before = out;
        out = out.trimmed();
        if (out.startsWith(br))
            out.remove(0, br.size());
        if (out.endsWith(br))
            out.chop(br.size());
        changed = out != before;
    }
    return out;
}

QVariantMap ViewerLogic::noteBubble(const QVariantMap &box, double bubbleWidth, double bubbleHeight,
                                    double areaWidth, double areaHeight,
                                    const QVariantList &avoid, double rightInset) const
{
    constexpr double gap = 8;
    constexpr double margin = 8;
    const double bx = box.value(QStringLiteral("x")).toDouble();
    const double by = box.value(QStringLiteral("y")).toDouble();
    const double bw = box.value(QStringLiteral("width")).toDouble();
    const double right = bx + bw + gap;
    const double left = bx - gap - bubbleWidth;
    const double rightEdge = areaWidth - std::max(0.0, rightInset) - margin;
    double x = right;
    if (right + bubbleWidth > rightEdge && left >= margin)
        x = left;
    x = std::max(margin, std::min(x, rightEdge - bubbleWidth));
    double y = std::max(margin, std::min(by, areaHeight - margin - bubbleHeight));

    // Below every control it would cover (the rects are few; a push can land on another one).
    for (int pass = 0; pass <= avoid.size(); ++pass) {
        bool moved = false;
        for (const QVariant &v : avoid) {
            const QVariantMap r = v.toMap();
            const double rx = r.value(QStringLiteral("x")).toDouble();
            const double ry = r.value(QStringLiteral("y")).toDouble();
            const double rw = r.value(QStringLiteral("width")).toDouble();
            const double rh = r.value(QStringLiteral("height")).toDouble();
            const bool overlaps = x < rx + rw && x + bubbleWidth > rx && y < ry + rh &&
                                  y + bubbleHeight > ry;
            if (overlaps && rw > 0 && rh > 0) {
                y = ry + rh + gap;
                moved = true;
            }
        }
        if (!moved)
            break;
    }
    return {{QStringLiteral("x"), x}, {QStringLiteral("y"), y}};
}
