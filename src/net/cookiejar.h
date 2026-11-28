#pragma once

#include <QNetworkCookieJar>

namespace panbooru::net
{

/// Cookie jar persisted to a file readable only by the user (0600). Holds the server's
/// `panbooru_session` cookie across restarts. Never log its contents.
class PersistentCookieJar : public QNetworkCookieJar
{
    Q_OBJECT
public:
    /// `path` empty means in-memory only (tests).
    explicit PersistentCookieJar(QString path, QObject *parent = nullptr);

    bool setCookiesFromUrl(const QList<QNetworkCookie> &cookies, const QUrl &url) override;
    bool deleteCookie(const QNetworkCookie &cookie) override;

    /// Drops every cookie (logout, or 401 from the server).
    void clear();
    bool hasSessionCookie() const;

private:
    void load();
    void save() const;
    QString m_path;
};

} // namespace panbooru::net
