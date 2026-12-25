#pragma once

#include <QObject>
#include <QJSValue>
#include <QQmlEngine>
#include <QVariantList>
#include <QVariantMap>

/// `ViewerLogic` QML singleton: the viewer's navigation decisions (core/viewernav), taking the
/// viewer's post maps as they are.
///   step(posts, currentId, delta)   -> index, -1 at the ends
///   stepUnblurred(posts, currentId, delta, revealed) -> index like `step`, stepping over posts
///                                   that are blurred (`blacklisted` and not in `revealed`, a map
///                                   id -> true of posts shown with Show on the page)
///   neighbors(posts, currentId, revealed) -> {previous, next}: `stepUnblurred` by -1 and +1 in
///                                   one pass. Reads only each post's `id` and `blacklisted` from
///                                   the JS array (no copy of the whole list with its tags), so the
///                                   viewer can afford it on every move
///   nextShown(posts, from, revealed, loop) -> the slideshow's next post: the first one after index
///                                   `from` (-1: from the start) that is not blurred, -1 when there
///                                   is none. With `loop` the list starts over, up to `from` itself
///   isBlurred(post, revealed)       -> bool
///   wantsMore(index, count)         -> bool: ask the host to load more posts
///   afterRemoval(posts, removedId, revealed) -> {nextId, direction}: past blurred posts, as
///                                   `stepUnblurred`; `nextId` is empty when only those are left
///   downloadName(post), externalUrl(post)   of the post's acted copy (ViewerSupport.actId)
///   externalBooru(post)             -> the id of the booru that externalUrl(post) opens
///   shareName(post)                 -> the name a dragged-out file gets: `downloadName` without
///                                   the extension (the booru's bare id, never a post key)
///   copyLink(post)                  -> puts externalUrl(post) on the clipboard; false when there
///                                   is no clipboard (no GUI application)
///   copyMd5(post)                   -> puts the post's `md5` on the clipboard; false when it has
///                                   none or there is no clipboard
///   swipeCloses(dx, dy)             -> whether a finger's way over the picture (px, + = down)
///                                   closes the viewer: down at least 120, and steeply
///   noteText(body)                  -> Gelbooru note body as Qt StyledText: keeps b i u s br,
///                                   shows <tn> (translator's note) as small italic on its own
///                                   line, drops every other tag (keeping its text), escapes the
///                                   rest
///   noteBubble(box, w, h, areaW, areaH, avoid, rightInset) -> {x, y}: a note's text bubble
///                                   right of its box (left when it does not fit), clamped into
///                                   the area minus the open details panel (`rightInset`), and
///                                   pushed below any of the `avoid` rects ({x, y, width,
///                                   height}: the viewer's controls) it would cover
///   noteText: translator's notes (<tn>) come out smaller and dimmer
class ViewerLogic : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    explicit ViewerLogic(QObject *parent = nullptr) : QObject(parent) {}

    Q_INVOKABLE int indexOfId(const QVariantList &posts, const QString &id) const;
    Q_INVOKABLE int step(const QVariantList &posts, const QString &currentId, int delta) const;
    Q_INVOKABLE int stepUnblurred(const QVariantList &posts, const QString &currentId, int delta,
                                  const QVariantMap &revealed) const;
    Q_INVOKABLE QVariantMap neighbors(const QJSValue &posts, const QString &currentId,
                                      const QJSValue &revealed) const;
    Q_INVOKABLE int nextShown(const QJSValue &posts, int from, const QJSValue &revealed,
                              bool loop) const;
    Q_INVOKABLE bool swipeCloses(double dx, double dy) const;
    Q_INVOKABLE QString noteText(const QString &body) const;
    Q_INVOKABLE QVariantMap noteBubble(const QVariantMap &box, double bubbleWidth,
                                       double bubbleHeight, double areaWidth, double areaHeight,
                                       const QVariantList &avoid = {},
                                       double rightInset = 0) const;
    Q_INVOKABLE bool isBlurred(const QVariantMap &post, const QVariantMap &revealed) const;
    Q_INVOKABLE bool wantsMore(int index, int count) const;
    Q_INVOKABLE QVariantMap afterRemoval(const QVariantList &posts, const QString &removedId,
                                         const QVariantMap &revealed = {}) const;
    Q_INVOKABLE QString downloadName(const QVariantMap &post) const;
    Q_INVOKABLE QString shareName(const QVariantMap &post) const;
    Q_INVOKABLE QString externalUrl(const QVariantMap &post) const;
    Q_INVOKABLE QString externalBooru(const QVariantMap &post) const;
    Q_INVOKABLE bool copyLink(const QVariantMap &post) const;
    Q_INVOKABLE bool copyMd5(const QVariantMap &post) const;

    static QStringList idsOf(const QVariantList &posts);
};
