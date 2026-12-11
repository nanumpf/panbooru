#pragma once

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickTextDocument>
#include <QSyntaxHighlighter>
#include <QVariantMap>

/// Tag-query helpers for QML over `core/querytokens` (OR groups `{a ~ b}`, `~a`, `-tag`, meta-tags).
/// Singleton `QuerySyntax` in module `Panbooru`; stateless.
///
///   wordAt(text, cursor) -> {start, end, prefix, name, closing, typed}   (typed: name up to the
///     cursor, what autocomplete completes)
///   replaceWord(text, cursor, name) -> {text, cursor}   (keeps the word's prefix and closing braces;
///     inside an OR group the caret moves to the next slot or out of the group)
///   wrapGroup(text, selectionStart, selectionEnd) -> {text, cursor} or null: selected words as
///     one OR group
///   openGroup(text, cursor), advanceGroup(text, cursor), removeEmptyGroup(text, cursor)
///     -> {text, cursor} or null: auto-closing `{ ~ }` groups (core/querytokens.h)
///   tidy(query) -> the query with empty OR slots and groups removed (as it is submitted)
///   setText(textDocument, text) -> replaces a TextEdit's text as ONE undoable step (only the
///     changed middle is rewritten). Assigning `TextEdit.text` instead wipes the undo history.
///   leadingTag(query) -> the first word's tag, "" for a meta-tag or an empty query
///   tags(query) -> the distinct tag names in the query (no meta-tags or wildcard patterns)
///   helpEntries(local) -> [{group, example, meaning}] for one place, in display order, and
///     helpNote(local) -> its closing note (core/searchhelp.h, the "Search help" panel)
///   appendExample(text, example) -> {text, cursor}: `example` appended after one space
class QuerySyntax : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    explicit QuerySyntax(QObject *parent = nullptr) : QObject(parent) {}

    Q_INVOKABLE QVariantMap wordAt(const QString &text, int cursor) const;
    Q_INVOKABLE QVariantMap replaceWord(const QString &text, int cursor, const QString &name) const;
    Q_INVOKABLE QVariant wrapGroup(const QString &text, int selectionStart, int selectionEnd) const;
    Q_INVOKABLE QVariant openGroup(const QString &text, int cursor) const;
    Q_INVOKABLE QVariant advanceGroup(const QString &text, int cursor) const;
    Q_INVOKABLE QVariant removeEmptyGroup(const QString &text, int cursor) const;
    Q_INVOKABLE QString tidy(const QString &query) const;
    Q_INVOKABLE void setText(QQuickTextDocument *document, const QString &text) const;
    Q_INVOKABLE QString leadingTag(const QString &query) const;
    Q_INVOKABLE QStringList tags(const QString &query) const;
    /// [{group, example, meaning}] for one place, in display order.
    Q_INVOKABLE QVariantList helpEntries(bool local) const;
    Q_INVOKABLE QString helpNote(bool local) const;
    /// {text, cursor}: core appendQueryExample.
    Q_INVOKABLE QVariantMap appendExample(const QString &text, const QString &example) const;
};

/// Colors a single-line tag query in a TextEdit (docs/features/search-field.md, "Colored tags"):
/// tags by category (plain while unknown), the `-` of an exclusion faint, OR marks (`{`, `}`, `~`)
/// in `orColor`, meta-tag keys muted with operators faint, `*` faint. What breaks the syntax (an
/// unbalanced brace, a stray `~`) is drawn in `invalidColor` with a wavy underline; with `local`,
/// so is what the local search cannot apply (parentheses, `or`, `score:`, `id:`, `date:`).
///
///   QueryHighlighter { document: input.textDocument; tagCategories: field.categories; ... }
class QueryHighlighter : public QSyntaxHighlighter
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickTextDocument *document READ document WRITE setDocument NOTIFY documentChanged)
    /// {name: category}; "unknown" and missing names stay `textColor`.
    Q_PROPERTY(QVariantMap tagCategories READ tagCategories WRITE setTagCategories NOTIFY
                   tagCategoriesChanged)
    /// {category: color}
    Q_PROPERTY(QVariantMap categoryColors MEMBER m_categoryColors NOTIFY styleChanged)
    Q_PROPERTY(QColor textColor MEMBER m_text NOTIFY styleChanged)
    Q_PROPERTY(QColor faintColor MEMBER m_faint NOTIFY styleChanged)
    Q_PROPERTY(QColor mutedColor MEMBER m_muted NOTIFY styleChanged)
    Q_PROPERTY(QColor orColor MEMBER m_or NOTIFY styleChanged)
    Q_PROPERTY(QColor invalidColor MEMBER m_invalid NOTIFY styleChanged)
    Q_PROPERTY(bool local MEMBER m_local NOTIFY styleChanged)
    /// False while the user edits: a group still waiting for a term (`{cat ~ }`) is not flagged.
    Q_PROPERTY(bool showIncomplete MEMBER m_showIncomplete NOTIFY styleChanged)
public:
    explicit QueryHighlighter(QObject *parent = nullptr);

    QQuickTextDocument *document() const { return m_document; }
    void setDocument(QQuickTextDocument *document);
    QVariantMap tagCategories() const { return m_tagCategories; }
    void setTagCategories(const QVariantMap &categories);

signals:
    void documentChanged();
    void tagCategoriesChanged();
    void styleChanged();

protected:
    void highlightBlock(const QString &text) override;

private:
    QColor tagColor(const QString &name) const;

    QPointer<QQuickTextDocument> m_document;
    QVariantMap m_tagCategories;
    QVariantMap m_categoryColors;
    QColor m_text;
    QColor m_faint;
    QColor m_muted;
    QColor m_or;
    QColor m_invalid;
    bool m_local = false;
    bool m_showIncomplete = true;
};
