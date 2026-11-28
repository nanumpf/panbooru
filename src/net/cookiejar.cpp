#include "net/cookiejar.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkCookie>
#include <QSaveFile>

namespace panbooru::net
{

PersistentCookieJar::PersistentCookieJar(QString path, QObject *parent)
    : QNetworkCookieJar(parent), m_path(std::move(path))
{
    load();
}

bool PersistentCookieJar::setCookiesFromUrl(const QList<QNetworkCookie> &cookies, const QUrl &url)
{
    const bool changed = QNetworkCookieJar::setCookiesFromUrl(cookies, url);
    // The server clears the session by sending an expired cookie; drop expired entries.
    QList<QNetworkCookie> live;
    const auto now = QDateTime::currentDateTimeUtc();
    for (const auto &cookie : allCookies())
        if (cookie.isSessionCookie() || cookie.expirationDate() > now)
            live.append(cookie);
    setAllCookies(live);
    save();
    return changed;
}

bool PersistentCookieJar::deleteCookie(const QNetworkCookie &cookie)
{
    const bool removed = QNetworkCookieJar::deleteCookie(cookie);
    save();
    return removed;
}

void PersistentCookieJar::clear()
{
    setAllCookies({});
    save();
}

bool PersistentCookieJar::hasSessionCookie() const
{
    for (const auto &cookie : allCookies())
        if (cookie.name() == "panbooru_session")
            return true;
    return false;
}

void PersistentCookieJar::load()
{
    if (m_path.isEmpty())
        return;
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    QList<QNetworkCookie> cookies;
    const auto now = QDateTime::currentDateTimeUtc();
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.isEmpty())
            continue;
        for (const auto &cookie : QNetworkCookie::parseCookies(line))
            if (cookie.isSessionCookie() || cookie.expirationDate() > now)
                cookies.append(cookie);
    }
    setAllCookies(cookies);
}

void PersistentCookieJar::save() const
{
    if (m_path.isEmpty())
        return;
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    for (const auto &cookie : allCookies()) {
        file.write(cookie.toRawForm(QNetworkCookie::Full));
        file.write("\n");
    }
    file.commit();
    QFile::setPermissions(m_path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

} // namespace panbooru::net
