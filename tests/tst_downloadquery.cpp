#include <QtTest>

#include "core/downloadquery.h"

using namespace panbooru::core;

// Search downloads walk a frozen query by id (docs/features/search-downloads.md, Paging).
class TstDownloadQuery : public QObject
{
    Q_OBJECT

private slots:
    void stripsSort()
    {
        QCOMPARE(stripSortTerms(QStringLiteral("cat sort:score order:id dog")), QStringLiteral("cat dog"));
        QCOMPARE(stripSortTerms(QStringLiteral("SORT:random  cat")), QStringLiteral("cat"));
        QCOMPARE(stripSortTerms(QStringLiteral("{a ~ sort:score ~ b} c")), QStringLiteral("{a ~ b} c"));
        QCOMPARE(stripSortTerms(QStringLiteral("resort:x")), QStringLiteral("resort:x"));
    }

    void batchTagsBounds()
    {
        QCOMPARE(batchTags(QStringLiteral("cat"), 10, 500, 300), QStringLiteral("cat id:>=10 id:<300 sort:id:desc"));
        QCOMPARE(batchTags(QStringLiteral("cat"), 10, 500, std::nullopt),
                 QStringLiteral("cat id:>=10 id:<500 sort:id:desc"));
        QCOMPARE(batchTags(QStringLiteral("cat"), std::nullopt, std::nullopt, 300),
                 QStringLiteral("cat id:<300 sort:id:desc"));
        QCOMPARE(batchTags(QStringLiteral("cat"), std::nullopt, 200, 300), QStringLiteral("cat id:<200 sort:id:desc"));
        QCOMPARE(batchTags(QStringLiteral("cat"), std::nullopt, std::nullopt, std::nullopt),
                 QStringLiteral("cat sort:id:desc"));
        QCOMPARE(batchTags(QString(), std::nullopt, std::nullopt, std::nullopt), QStringLiteral("sort:id:desc"));
    }

    void batchTagsKeepsGroupsAndUserIdTerms()
    {
        QCOMPARE(batchTags(QStringLiteral("{a ~ b} id:>5"), std::nullopt, std::nullopt, 90),
                 QStringLiteral("{a ~ b} id:>5 id:<90 sort:id:desc"));
    }

    void folderNames()
    {
        QCOMPARE(downloadFolderName(QStringLiteral("blue_sky rating:general")),
                 QStringLiteral("blue_sky rating_general"));
        QCOMPARE(downloadFolderName(QString()), QStringLiteral("download"));
        QCOMPARE(downloadFolderName(QStringLiteral("  ")), QStringLiteral("download"));
        QCOMPARE(downloadFolderName(QString(200, u'a')).size(), 80);
    }
};

QTEST_MAIN(TstDownloadQuery)
#include "tst_downloadquery.moc"
