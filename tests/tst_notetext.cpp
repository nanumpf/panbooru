#include "viewerlogic.h"

#include <QtTest>

/// Gelbooru note text as the viewer bubble shows it (Qt StyledText) and where the bubble goes.
class TstNoteText : public QObject
{
    Q_OBJECT

    static QVariantMap box(double x, double y, double w, double h)
    {
        return {{"x", x}, {"y", y}, {"width", w}, {"height", h}};
    }
    static QPointF at(const QVariantMap &m) { return {m.value("x").toDouble(), m.value("y").toDouble()}; }

private slots:
    void keepsInlineStyle()
    {
        ViewerLogic logic;
        QCOMPARE(logic.noteText("It's <i>because</i> you stand out"),
                 QString("It's <i>because</i> you stand out"));
        QCOMPARE(logic.noteText("<b>Bold</b> <u>u</u> <s>s</s>"), QString("<b>Bold</b> <u>u</u> <s>s</s>"));
        QCOMPARE(logic.noteText("<I>Caps</I>"), QString("<i>Caps</i>"));
    }

    void lineBreaks()
    {
        ViewerLogic logic;
        QCOMPARE(logic.noteText("one<br>two<br/>three<BR />four"), QString("one<br>two<br>three<br>four"));
        QCOMPARE(logic.noteText("one\ntwo"), QString("one<br>two"));
        QCOMPARE(logic.noteText("<br>  edge <br>"), QString("edge"));
    }

    void stripsUnknownTags()
    {
        ViewerLogic logic;
        const QString out = logic.noteText("<a href=\"x\">hi</a><img src=y><script>z</script>"
                                           "<span style=\"color:red\">red</span>");
        QCOMPARE(out, QString("hizred"));
        QCOMPARE(logic.noteText("<i style=\"x\">styled</i>"), QString("<i>styled</i>"));
    }

    void escapesText()
    {
        ViewerLogic logic;
        QCOMPARE(logic.noteText("a < b & c > d"), QString("a &lt; b &amp; c &gt; d"));
        QCOMPARE(logic.noteText("x <3 y"), QString("x &lt;3 y"));
    }

    void translatorNote()
    {
        ViewerLogic logic;
        // Smaller and dimmer (StyledText ignores <small>).
        QCOMPARE(logic.noteText("Hi<tn>a pun</tn>"),
                 QString("Hi<br><font size=\"2\" color=\"#b4bccb\"><i>a pun</i></font>"));
    }

    void bubbleRight()
    {
        ViewerLogic logic;
        // Right of the box with an 8 px gap, top-aligned.
        QCOMPARE(at(logic.noteBubble(box(100, 50, 40, 30), 200, 80, 1000, 800)), QPointF(148, 50));
    }

    void bubbleFlipsLeft()
    {
        ViewerLogic logic;
        // No room on the right (900 + 50 + 8 + 200 > 1000 - 8): left of the box.
        QCOMPARE(at(logic.noteBubble(box(900, 50, 50, 30), 200, 80, 1000, 800)), QPointF(692, 50));
    }

    void bubbleClamped()
    {
        ViewerLogic logic;
        // Near the bottom-right corner: flipped left, then pulled up inside the 8 px margin.
        QCOMPARE(at(logic.noteBubble(box(900, 780, 50, 30), 200, 80, 1000, 800)), QPointF(692, 712));
        // Neither side fits: clamped into the area from the left margin.
        QCOMPARE(at(logic.noteBubble(box(10, 10, 980, 30), 300, 80, 1000, 800)), QPointF(692, 10));
    }

    void bubbleStaysClearOfTheControls()
    {
        ViewerLogic logic;
        // The back button (top left) and the icon bar (top right).
        const QVariantList avoid{box(20, 20, 44, 44), box(700, 8, 292, 48)};
        // Under the icon bar: pushed below it, 8 px clear.
        QCOMPARE(at(logic.noteBubble(box(600, 20, 50, 30), 200, 80, 1000, 800, avoid)),
                 QPointF(658, 64));
        // At the top left, beside the back button but not under it: stays where it is.
        QCOMPARE(at(logic.noteBubble(box(80, 20, 50, 30), 200, 80, 1000, 800, avoid)),
                 QPointF(138, 20));
        // Over the back button: pushed below it.
        QCOMPARE(at(logic.noteBubble(box(0, 10, 10, 30), 200, 80, 1000, 800, avoid)),
                 QPointF(18, 72));
    }

    void bubbleAvoidsThePanel()
    {
        ViewerLogic logic;
        // A 310 px panel on the right: 658 + 200 > 1000 - 310 - 8, so the bubble goes left.
        QCOMPARE(at(logic.noteBubble(box(600, 200, 50, 30), 200, 80, 1000, 800, {}, 310)),
                 QPointF(392, 200));
    }
};

QTEST_GUILESS_MAIN(TstNoteText)
#include "tst_notetext.moc"
