#include "querysyntax.h"

#include "core/querytokens.h"
#include "core/searchhelp.h"

#include <QSet>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <algorithm>

using panbooru::core::QueryTokenKind;

QVariantMap QuerySyntax::wordAt(const QString &text, int cursor) const
{
    const panbooru::core::QueryWord w = panbooru::core::queryWordAt(text, cursor);
    return {{"start", w.start}, {"end", w.end},         {"prefix", w.prefix},
            {"name", w.name},   {"closing", w.closing}, {"typed", w.typed}};
}

QVariantMap QuerySyntax::replaceWord(const QString &text, int cursor, const QString &name) const
{
    const panbooru::core::QueryEdit e = panbooru::core::replaceQueryWord(text, cursor, name);
    return {{"text", e.text}, {"cursor", e.cursor}};
}

namespace
{
QVariant editOrNull(const std::optional<panbooru::core::QueryEdit> &edit)
{
    if (!edit)
        return {};
    return QVariantMap{{"text", edit->text}, {"cursor", edit->cursor}};
}
} // namespace

QVariant QuerySyntax::wrapGroup(const QString &text, int selectionStart, int selectionEnd) const
{
    return editOrNull(panbooru::core::wrapQueryGroup(text, selectionStart, selectionEnd));
}

QVariant QuerySyntax::openGroup(const QString &text, int cursor) const
{
    return editOrNull(panbooru::core::openQueryGroup(text, cursor));
}

QVariant QuerySyntax::advanceGroup(const QString &text, int cursor) const
{
    return editOrNull(panbooru::core::advanceQueryGroup(text, cursor));
}

QVariant QuerySyntax::removeEmptyGroup(const QString &text, int cursor) const
{
    return editOrNull(panbooru::core::removeEmptyQueryGroup(text, cursor));
}

QString QuerySyntax::tidy(const QString &query) const
{
    return panbooru::core::tidyQueryGroups(query);
}

void QuerySyntax::setText(QQuickTextDocument *document, const QString &text) const
{
    QTextDocument *doc = document ? document->textDocument() : nullptr;
    if (!doc)
        return;
    const QString old = doc->toPlainText();
    if (old == text)
        return;
    // Rewrite only what differs, so the undo step (and the caret's neighbourhood) stays small.
    qsizetype prefix = 0;
    const qsizetype limit = std::min(old.size(), text.size());
    while (prefix < limit && old.at(prefix) == text.at(prefix))
        ++prefix;
    qsizetype suffix = 0;
    while (suffix < limit - prefix && old.at(old.size() - 1 - suffix) == text.at(text.size() - 1 - suffix))
        ++suffix;
    QTextCursor cursor(doc);
    cursor.beginEditBlock();
    cursor.setPosition(int(prefix));
    cursor.setPosition(int(old.size() - suffix), QTextCursor::KeepAnchor);
    cursor.insertText(text.mid(prefix, text.size() - suffix - prefix));
    cursor.endEditBlock();
}

QString QuerySyntax::leadingTag(const QString &query) const
{
    return panbooru::core::leadingQueryTag(query);
}

QStringList QuerySyntax::tags(const QString &query) const
{
    QStringList out;
    QSet<QString> seen;
    for (const auto &span : panbooru::core::tokenizeQuery(query)) {
        if (span.kind != QueryTokenKind::Tag || span.name.contains(u'*') || seen.contains(span.name))
            continue;
        seen.insert(span.name);
        out.append(span.name);
    }
    return out;
}

QVariantList QuerySyntax::helpEntries(bool local) const
{
    QVariantList out;
    for (const panbooru::core::SearchHelpEntry &e : panbooru::core::searchHelpEntries(local))
        out.append(QVariantMap{{"group", e.group}, {"example", e.example}, {"meaning", e.meaning}});
    return out;
}

QString QuerySyntax::helpNote(bool local) const
{
    return panbooru::core::searchHelpNote(local);
}

QVariantMap QuerySyntax::appendExample(const QString &text, const QString &example) const
{
    const panbooru::core::QueryEdit e = panbooru::core::appendQueryExample(text, example);
    return {{"text", e.text}, {"cursor", e.cursor}};
}

QueryHighlighter::QueryHighlighter(QObject *parent) : QSyntaxHighlighter(parent)
{
    connect(this, &QueryHighlighter::styleChanged, this, &QSyntaxHighlighter::rehighlight);
}

void QueryHighlighter::setDocument(QQuickTextDocument *document)
{
    if (m_document == document)
        return;
    m_document = document;
    QSyntaxHighlighter::setDocument(document ? document->textDocument() : nullptr);
    emit documentChanged();
}

void QueryHighlighter::setTagCategories(const QVariantMap &categories)
{
    if (m_tagCategories == categories)
        return;
    m_tagCategories = categories;
    rehighlight();
    emit tagCategoriesChanged();
}

QColor QueryHighlighter::tagColor(const QString &name) const
{
    const QString category = m_tagCategories.value(name).toString();
    const QVariant color = m_categoryColors.value(category);
    return color.isValid() ? color.value<QColor>() : m_text;
}

void QueryHighlighter::highlightBlock(const QString &text)
{
    for (const auto &span : panbooru::core::tokenizeQuery(text, m_local)) {
        QTextCharFormat format;
        switch (span.kind) {
        case QueryTokenKind::Tag: format.setForeground(tagColor(span.name)); break;
        case QueryTokenKind::Negation:
        case QueryTokenKind::MetaOperator:
        case QueryTokenKind::Wildcard: format.setForeground(m_faint); break;
        case QueryTokenKind::GroupOpen:
        case QueryTokenKind::GroupClose:
        case QueryTokenKind::Or:
            format.setForeground(m_or);
            format.setFontWeight(QFont::DemiBold);
            break;
        case QueryTokenKind::MetaKey: format.setForeground(m_muted); break;
        case QueryTokenKind::MetaValue: format.setForeground(m_text); break;
        }
        if (span.invalid && (!span.incomplete || m_showIncomplete)) {
            format.setForeground(m_invalid);
            format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
            format.setUnderlineColor(m_invalid);
        }
        setFormat(span.start, span.length, format);
    }
}
