#include <QtTest>

#include "querysyntax.h"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>

// Cmd/Ctrl+Z in the search field: edits the field makes itself (auto-closed `{ ~ }`, suggestions,
// absorbed filters) go through QuerySyntax.setText, which keeps the TextEdit's undo history.
// Assigning `TextEdit.text` wipes it; the "assign" case pins that so the reason stays visible.
class TstSearchUndo : public QObject
{
    Q_OBJECT

    /// Types "cat ", runs `after()` in QML, types "dog", then presses undo twice. Returns the text
    /// before undo and after each undo.
    static QStringList run(const QByteArray &after)
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport SearchUndo\n"
                          "Window { width: 400; height: 60; visible: true\n"
                          "property string draft: ''\n"
                          "TextEdit { id: e; objectName: 'edit'; width: 300; height: 30\n"
                          "  text: draft; onTextEdited: draft = text\n"
                          "  QueryHighlighter { document: e.textDocument } }\n"
                          "function after() { " + after + " } }",
                          QUrl::fromLocalFile(QDir::temp().filePath("searchundo.qml")));
        std::unique_ptr<QObject> root(component.create());
        if (!root)
            return {component.errorString()};
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        if (!QTest::qWaitForWindowExposed(window))
            return {"not exposed"};
        auto *edit = window->findChild<QQuickItem *>("edit");
        edit->forceActiveFocus();
        auto type = [&](const QByteArray &keys) {
            for (char ch : keys)
                QTest::keyClick(window, ch);
        };
        type("cat ");
        QMetaObject::invokeMethod(root.get(), "after");
        type("dog");
        QStringList out{edit->property("text").toString()};
        for (int i = 0; i < 2; ++i) {
            QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
            out.append(edit->property("text").toString());
        }
        return out;
    }

private slots:
    void initTestCase()
    {
        qmlRegisterType<QueryHighlighter>("SearchUndo", 1, 0, "QueryHighlighter");
        qmlRegisterSingletonType<QuerySyntax>("SearchUndo", 1, 0, "QuerySyntax",
                                              [](QQmlEngine *, QJSEngine *) -> QObject * { return new QuerySyntax; });
    }

    void setTextKeepsHistory()
    {
        // Qt merges typing that follows an edit into its step: undo takes back "~ dog", then "cat ".
        QCOMPARE(run("QuerySyntax.setText(e.textDocument, e.text + '~ '); e.cursorPosition = e.length; "
                     "draft = e.text"),
                 (QStringList{"cat ~ dog", "cat ", ""}));
    }

    void setTextRewritesOnlyTheChange()
    {
        // The `{ ~ }` scaffold is its own step: typing in the slot undoes first, then the scaffold.
        QCOMPARE(run("QuerySyntax.setText(e.textDocument, '{' + e.text.trim() + ' ~ }'); "
                     "e.cursorPosition = e.length - 1; draft = e.text"),
                 (QStringList{"{cat ~ dog}", "{cat ~ }", "cat "}));
    }

    void assigningTextLosesHistory()
    {
        QCOMPARE(run("e.text = e.text + '~ '; e.cursorPosition = e.length"),
                 (QStringList{"cat ~ dog", "cat ~ ", "cat ~ "}));
    }
};

QTEST_MAIN(TstSearchUndo)
#include "tst_searchundo.moc"
