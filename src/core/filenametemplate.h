#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace panbooru::core
{

/// File name templates for search downloads (native, docs/features/search-downloads.md).
///
/// A template is literal text with tokens `{name}` or `{name:opt=val:opt=val}`. Tokens: `id md5 ext
/// rating score width height` and the tag tokens `artist character copyright meta general`.
/// Options: `n` (first N tags), `sep` (tag separator, default a space), `max` (characters). An
/// empty token drops the literal that follows it when another token (not `{ext}`) comes next,
/// otherwise the literal before it. The name always ends in `.<ext>`.

/// What a template can read from one post.
struct TemplatePost {
    QString id;
    QString md5;
    QString ext;
    QString rating;
    double score = 0;
    double width = 0;
    double height = 0;
    QHash<QString, QStringList> tags; ///< category -> names in post order
};

struct TemplateToken {
    QString name;
    int n = -1;
    QString sep = QStringLiteral(" ");
    int max = -1;
};

struct TemplatePart {
    bool isToken = false;
    QString text; ///< Literal text (when not a token).
    TemplateToken token;
};

struct ParsedTemplate {
    bool ok = false;
    QString error;
    QList<TemplatePart> parts;
    bool unique = false; ///< Contains `{id}` or `{md5}`.
};

/// Longest file stem in UTF-8 bytes (the extension comes on top).
inline constexpr int kMaxStemBytes = 200;

ParsedTemplate parseTemplate(const QString &text);
/// The safe file name of `post` (always ends in `.<ext>` when the post has an extension).
QString renderFileName(const ParsedTemplate &tpl, const TemplatePost &post);
/// NFC; `/ \ : * ? " < > |` and control characters become `_`; outer spaces and dots trimmed;
/// Windows device names get a leading `_`; at most kMaxStemBytes UTF-8 bytes; `fallback` if empty.
QString safeFileStem(const QString &stem, const QString &fallback);
/// `a.jpg`, 2 -> `a (2).jpg`; `noext`, 3 -> `noext (3)`.
QString numberedName(const QString &fileName, int n);
/// Every token name, in display order.
QStringList templateTokenNames();

} // namespace panbooru::core
