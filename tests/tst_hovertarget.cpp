#include "core/hovertarget.h"

#include <QSet>
#include <QtTest>

using namespace panbooru::core;

class TstHoverTarget : public QObject
{
    Q_OBJECT

    static KeyTarget resolve(const KeyTargetInput &in, const QSet<QString> &selected = {})
    {
        return resolveKeyTarget(in, [&](const QString &id) { return selected.contains(id); });
    }

private slots:
    void hoveredTileWins()
    {
        QCOMPARE(resolve({"a", true, "b", false}), (KeyTarget{KeyTargetKind::Post, "a"}));
    }

    void stillPointerAfterScrollIsNotATarget()
    {
        QCOMPARE(resolve({"a", false, "", false}), KeyTarget{});
        QCOMPARE(resolve({"a", false, "b", false}), (KeyTarget{KeyTargetKind::Post, "b"}));
    }

    void focusedTileWithoutHover()
    {
        QCOMPARE(resolve({"", true, "b", false}), (KeyTarget{KeyTargetKind::Post, "b"}));
    }

    void selectedTileMeansTheSelection()
    {
        QCOMPARE(resolve({"a", true, "", true}, {"a", "c"}),
                 (KeyTarget{KeyTargetKind::Selection, {}}));
        // An unselected hovered tile is just that tile, even with a selection.
        QCOMPARE(resolve({"b", true, "", true}, {"a", "c"}), (KeyTarget{KeyTargetKind::Post, "b"}));
    }

    void selectionWithoutTile()
    {
        QCOMPARE(resolve({"", false, "", true}, {"a"}), (KeyTarget{KeyTargetKind::Selection, {}}));
        QCOMPARE(resolve({"a", false, "", true}, {"a"}), (KeyTarget{KeyTargetKind::Selection, {}}));
    }

    void nothing()
    {
        QCOMPARE(resolve({}), KeyTarget{});
    }
};

QTEST_APPLESS_MAIN(TstHoverTarget)
#include "tst_hovertarget.moc"
