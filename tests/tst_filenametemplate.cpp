#include <QtTest>

#include "core/filenametemplate.h"

using namespace panbooru::core;

// File name templates for search downloads (native, docs/features/search-downloads.md).
class TstFileNameTemplate : public QObject
{
    Q_OBJECT

    static TemplatePost post()
    {
        TemplatePost p;
        p.id = QStringLiteral("10377120");
        p.md5 = QStringLiteral("0123456789abcdef0123456789abcdef");
        p.ext = QStringLiteral("mp4");
        p.rating = QStringLiteral("general");
        p.score = 12;
        p.width = 1920;
        p.height = 1080;
        p.tags.insert(QStringLiteral("artist"), {QStringLiteral("kantoku"), QStringLiteral("wlop")});
        return p;
    }

    static QString render(const QString &text, const TemplatePost &p)
    {
        const ParsedTemplate t = parseTemplate(text);
        if (!t.ok)
            return QStringLiteral("ERROR: ") + t.error;
        return renderFileName(t, p);
    }

private slots:
    void defaultTemplate()
    {
        const ParsedTemplate t = parseTemplate(QStringLiteral("{id}.{ext}"));
        QVERIFY(t.ok);
        QVERIFY(t.unique);
        QCOMPARE(renderFileName(t, post()), QStringLiteral("10377120.mp4"));
        QVERIFY(!parseTemplate(QStringLiteral("{rating}.{ext}")).unique);
        QVERIFY(parseTemplate(QStringLiteral("{md5}")).unique);
    }

    void tagTokens()
    {
        QCOMPARE(render(QStringLiteral("{artist:n=1} - {id}.{ext}"), post()),
                 QStringLiteral("kantoku - 10377120.mp4"));
        QCOMPARE(render(QStringLiteral("{artist:sep=+}.{ext}"), post()), QStringLiteral("kantoku+wlop.mp4"));
        QCOMPARE(render(QStringLiteral("{artist}.{ext}"), post()), QStringLiteral("kantoku wlop.mp4"));
        TemplatePost p = post();
        p.tags.insert(QStringLiteral("general"), {QStringLiteral("long_tag_name")});
        QCOMPARE(render(QStringLiteral("{general:max=5}.{ext}"), p), QStringLiteral("long_.mp4"));
        QCOMPARE(render(QStringLiteral("{rating}-{score}-{width}x{height}"), p),
                 QStringLiteral("general-12-1920x1080.mp4"));
    }

    void emptyTokenDropsSeparator()
    {
        QCOMPARE(render(QStringLiteral("{artist:n=1} - {copyright} - {id}.{ext}"), post()),
                 QStringLiteral("kantoku - 10377120.mp4"));
        TemplatePost p = post();
        p.tags.remove(QStringLiteral("artist"));
        QCOMPARE(render(QStringLiteral("{id} - {artist}.{ext}"), p), QStringLiteral("10377120.mp4"));
    }

    void extAppended()
    {
        QCOMPARE(render(QStringLiteral("{id}"), post()), QStringLiteral("10377120.mp4"));
    }

    void parseErrors_data()
    {
        QTest::addColumn<QString>("text");
        QTest::newRow("unknown token") << QStringLiteral("{foo}");
        QTest::newRow("unclosed") << QStringLiteral("{id");
        QTest::newRow("unknown option") << QStringLiteral("{artist:x=1}");
        QTest::newRow("bad n") << QStringLiteral("{artist:n=0}");
        QTest::newRow("empty") << QString();
    }
    void parseErrors()
    {
        QFETCH(QString, text);
        const ParsedTemplate t = parseTemplate(text);
        QVERIFY(!t.ok);
        QVERIFY(!t.error.isEmpty());
    }

    void unknownTokenNamed()
    {
        QCOMPARE(parseTemplate(QStringLiteral("{foo}")).error, QStringLiteral("Unknown token {foo}"));
    }

    void unsafeCharacters()
    {
        TemplatePost p = post();
        p.ext = QStringLiteral("jpg");
        p.tags.insert(QStringLiteral("artist"), {QStringLiteral("a/b:c*d?\"e<f>g|h")});
        QCOMPARE(render(QStringLiteral("{artist}"), p), QStringLiteral("a_b_c_d__e_f_g_h.jpg"));
        QCOMPARE(safeFileStem(QStringLiteral(" .x\ty. "), QStringLiteral("1")), QStringLiteral("x_y"));
        QCOMPARE(safeFileStem(QStringLiteral(" .. "), QStringLiteral("42")), QStringLiteral("42"));
    }

    void reservedNames()
    {
        TemplatePost p = post();
        p.ext = QStringLiteral("jpg");
        p.tags.insert(QStringLiteral("general"), {QStringLiteral("con")});
        QCOMPARE(render(QStringLiteral("{general}"), p), QStringLiteral("_con.jpg"));
        QCOMPARE(safeFileStem(QStringLiteral("LPT1.txt"), QStringLiteral("1")), QStringLiteral("_LPT1.txt"));
        QCOMPARE(safeFileStem(QStringLiteral("console"), QStringLiteral("1")), QStringLiteral("console"));
    }

    void byteBudget()
    {
        TemplatePost p = post();
        p.ext = QStringLiteral("jpg");
        QStringList many;
        for (int i = 0; i < 150; ++i)
            many << QStringLiteral("日本語");
        p.tags.insert(QStringLiteral("general"), many);
        const QString name = render(QStringLiteral("{general}"), p);
        QVERIFY(name.endsWith(QStringLiteral(".jpg")));
        const QString stem = name.chopped(4);
        QVERIFY(stem.toUtf8().size() <= kMaxStemBytes);
        QVERIFY(stem.toUtf8().size() > kMaxStemBytes - 4);
        QCOMPARE(QString::fromUtf8(stem.toUtf8()), stem); // no broken character
    }

    void numbered()
    {
        QCOMPARE(numberedName(QStringLiteral("a.jpg"), 2), QStringLiteral("a (2).jpg"));
        QCOMPARE(numberedName(QStringLiteral("noext"), 3), QStringLiteral("noext (3)"));
        QCOMPARE(numberedName(QStringLiteral("a.b.jpg"), 2), QStringLiteral("a.b (2).jpg"));
    }

    void tokenNames()
    {
        QCOMPARE(templateTokenNames().size(), 12);
        QVERIFY(templateTokenNames().contains(QStringLiteral("copyright")));
    }
};

QTEST_MAIN(TstFileNameTemplate)
#include "tst_filenametemplate.moc"
