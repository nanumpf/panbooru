#include "backend/log.h"

#include <QFile>
#include <QTemporaryFile>
#include <QtTest>

#include <unistd.h>

using panbooru::backend::redact;

namespace
{
const QString kRef =
    QStringLiteral("2WYjr8ACCZ-XXJU6lEp_xb-jjO0bZbLxq9RMM6foCJb_pzT9LTrf4eL_mdo6f8KlyUGfgSCL6J3zx-"
                   "f8RchzLOYwyzK2jZJMbmiqdkgSm_"
                   "oKt-u7w-6anfKU-CqRtnwxUZGdrAY0zrzd6pkAa5NBmoQZDBsE3UpYRpBX6OZQL5u_"
                   "E1V4IDi65wp5jliZpcWcVjwmmN4AaohEe1-tg8");
const QString kSession = QStringLiteral("s3cr3tSessionValue_abcDEF-123");
} // namespace

class TstRedact : public QObject
{
    Q_OBJECT
private slots:
    void cookies_data()
    {
        QTest::addColumn<QString>("text");
        QTest::newRow("cookie header") << "Cookie: panbooru_session=" + kSession + "; other=1";
        QTest::newRow("set-cookie")
            << "Set-Cookie: panbooru_session=" + kSession + "; Path=/; HttpOnly; SameSite=Lax";
        QTest::newRow("bare pair") << "got panbooru_session=" + kSession + " back";
        QTest::newRow("json") << "{\"cookie\":\"panbooru_session=" + kSession + "\"}";
        QTest::newRow("uppercase") << "COOKIE: PANBOORU_SESSION=" + kSession;
    }
    void cookies()
    {
        QFETCH(QString, text);
        const QString out = redact(text);
        QVERIFY2(!out.contains(kSession), qPrintable(out));
    }

    void credentials_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("secret");
        QTest::newRow("password json") << R"({"password":"hunter2hunter2"})" << "hunter2hunter2";
        QTest::newRow("password pair") << "password=hunter2hunter2&x=1" << "hunter2hunter2";
        QTest::newRow("new password") << R"({"newPassword": "pw-NEW-123456"})" << "pw-NEW-123456";
        QTest::newRow("current password")
            << R"({"currentPassword":"pw-OLD-123456"})" << "pw-OLD-123456";
        QTest::newRow("api_key") << "https://x/index.php?api_key=ABCDEF0123456789&user_id=424242"
                                 << "ABCDEF0123456789";
        QTest::newRow("user_id") << "https://x/index.php?api_key=ABCDEF0123456789&user_id=424242"
                                 << "424242";
        QTest::newRow("looked up hash")
            << "https://x/index.php?tags=md5%3A0a1b2c3d4e5f60718293a4b5c6d7e8f9&limit=1"
            << "0a1b2c3d4e5f60718293a4b5c6d7e8f9";
        QTest::newRow("typed hash") << "tags md5:0A1B2c3d4e5f60718293a4b5c6d7e8f9 cat"
                                    << "0A1B2c3d4e5f60718293a4b5c6d7e8f9";
        // Bug hunt F5: the favorites import sends the account's user id as `id=`.
        QTest::newRow("favorites id")
            << "https://gelbooru.com/index.php?page=dapi&s=favorite&q=index&id=424242"
               "&api_key=ABCDEF0123456789&user_id=424242"
            << "424242";
        QTest::newRow("favorites id before s")
            << "https://gelbooru.com/index.php?page=dapi&id=424242&s=favorite&q=index" << "424242";
        QTest::newRow("rule34.xxx api_key")
            << "https://api.rule34.xxx/index.php?page=dapi&s=post&q=index&tags=a&user_id=7654321"
               "&api_key=f00dfeedc0ffee0123456789abcdef"
            << "f00dfeedc0ffee0123456789abcdef";
        QTest::newRow("rule34.xxx user_id")
            << "https://api.rule34.xxx/index.php?page=dapi&s=post&q=index&tags=a&user_id=7654321"
               "&api_key=f00dfeedc0ffee0123456789abcdef"
            << "7654321";
        QTest::newRow("userId json") << R"({"userId":"9876543"})" << "9876543";
        QTest::newRow("apiKey json")
            << R"({"apiKey": "sekrit-api-key-value"})" << "sekrit-api-key-value";
        QTest::newRow("bootstrap token")
            << R"({"token":"bootstrap-token-9f8e7d6c"})" << "bootstrap-token-9f8e7d6c";
        QTest::newRow("bootstrapToken")
            << "bootstrapToken=bootstrap-token-9f8e7d6c" << "bootstrap-token-9f8e7d6c";
        QTest::newRow("bearer") << "Authorization: Bearer abc.def.ghi-secret"
                                << "abc.def.ghi-secret";
        QTest::newRow("mediaRef json") << "{\"mediaRef\":\"" + kRef + "\"}" << kRef;
    }
    void credentials()
    {
        QFETCH(QString, text);
        QFETCH(QString, secret);
        const QString out = redact(text);
        QVERIFY2(!out.contains(secret), qPrintable(out));
    }

    void mediaRefs_data()
    {
        QTest::addColumn<QString>("text");
        QTest::newRow("path") << "GET /api/media/" + kRef + "?recipe=thumb";
        QTest::newRow("image url") << "image://api/media/" + kRef + "?recipe=thumb";
        QTest::newRow("bare") << "failed to decode " + kRef;
        QTest::newRow("proxy url") << "http://127.0.0.1:5555/tok/api/media/" + kRef;
    }
    void mediaRefs()
    {
        QFETCH(QString, text);
        const QString out = redact(text);
        QVERIFY2(!out.contains(kRef.left(40)), qPrintable(out));
        QVERIFY2(!out.contains(kRef.right(40)), qPrintable(out));
    }

    void harmlessTextSurvives()
    {
        const QString text = QStringLiteral("GET /api/library/items?limit=20 -> 200 OK in 12 ms");
        QCOMPARE(redact(text), text);
        const QString uuid =
            QStringLiteral("GET /api/library/originals/0f96fa9f-5f4c-4c1c-a6ee-45ce40fbf9c8");
        QCOMPARE(redact(uuid), uuid);
        // Outside the favorites listing `id=` is a post id, which is not a secret.
        const QString post =
            QStringLiteral("https://gelbooru.com/index.php?page=dapi&s=post&q=index&id=424242");
        QCOMPARE(redact(post), post);
    }

    void messageHandlerRedacts()
    {
        // Route stderr into a file, log through Qt, and read back what actually got printed.
        QTemporaryFile file;
        QVERIFY(file.open());
        fflush(stderr);
        const int saved = dup(fileno(stderr));
        QVERIFY(saved >= 0);
        QVERIFY(dup2(file.handle(), fileno(stderr)) >= 0);
        const QtMessageHandler previous = qInstallMessageHandler(nullptr);
        panbooru::backend::installRedactingMessageHandler();
        qWarning().noquote() << "Cookie: panbooru_session=" + kSession << "password=hunter2hunter2"
                             << "/api/media/" + kRef << "api_key=ABCDEF0123456789";
        fflush(stderr);
        qInstallMessageHandler(previous);
        dup2(saved, fileno(stderr));
        close(saved);

        file.seek(0);
        const QString printed = QString::fromUtf8(file.readAll());
        QVERIFY(!printed.isEmpty());
        QVERIFY2(!printed.contains(kSession), qPrintable(printed));
        QVERIFY2(!printed.contains(QStringLiteral("hunter2hunter2")), qPrintable(printed));
        QVERIFY2(!printed.contains(kRef.left(40)), qPrintable(printed));
        QVERIFY2(!printed.contains(QStringLiteral("ABCDEF0123456789")), qPrintable(printed));
    }
};

QTEST_MAIN(TstRedact)
#include "tst_redact.moc"
