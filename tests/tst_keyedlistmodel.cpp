#include "keyedlistmodel.h"

#include <QtTest>

#include <QAbstractItemModelTester>

/// KeyedListModel: a row outlives a new list as long as its item's key is in it.
class TstKeyedListModel : public QObject
{
    Q_OBJECT

    /// One item per word: "a" or "a:text".
    static QVariantList list(const QString &words)
    {
        QVariantList out;
        for (const QString &word : words.split(' ', Qt::SkipEmptyParts))
            out << QVariantMap{{"id", word.section(':', 0, 0)}, {"text", word.section(':', 1)}};
        return out;
    }

private slots:
    void rowsFollowTheirItems_data()
    {
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::addColumn<int>("inserted");
        QTest::addColumn<int>("removed");
        QTest::addColumn<int>("moved");
        QTest::addColumn<int>("changed");
        QTest::newRow("the same") << "a b c" << "a b c" << 0 << 0 << 0 << 0;
        QTest::newRow("one changes") << "a b c" << "a b:new c" << 0 << 0 << 0 << 1;
        QTest::newRow("one more at the front") << "a b" << "new a b" << 1 << 0 << 0 << 0;
        QTest::newRow("one gone, one changes") << "a b c" << "a c:new" << 0 << 1 << 0 << 1;
        QTest::newRow("last to front") << "a b c" << "c a b" << 0 << 0 << 1 << 0;
        QTest::newRow("all others") << "a b" << "c d e" << 3 << 2 << 0 << 0;
        QTest::newRow("a key twice") << "a b" << "a a b" << 1 << 0 << 0 << 0;
        QTest::newRow("a key twice before") << "a a b" << "a b" << 0 << 1 << 1 << 0;
        QTest::newRow("emptied") << "a b" << "" << 0 << 2 << 0 << 0;
    }

    void rowsFollowTheirItems()
    {
        QFETCH(QString, before);
        QFETCH(QString, after);
        KeyedListModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setItems(list(before));
        QCOMPARE(model.items(), list(before));
        QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted);
        QSignalSpy removed(&model, &QAbstractItemModel::rowsRemoved);
        QSignalSpy moved(&model, &QAbstractItemModel::rowsMoved);
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        QSignalSpy reset(&model, &QAbstractItemModel::modelReset);
        model.setItems(list(after));
        QCOMPARE(model.items(), list(after));
        QTEST(int(inserted.count()), "inserted");
        QTEST(int(removed.count()), "removed");
        QTEST(int(moved.count()), "moved");
        QTEST(int(changed.count()), "changed");
        QCOMPARE(reset.count(), 0);
    }
};

QTEST_GUILESS_MAIN(TstKeyedListModel)
#include "tst_keyedlistmodel.moc"
