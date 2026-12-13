#pragma once

#include "backend/blacklist/blacklistservice.h"
#include "backend/source/sourceservice.h"
#include "backendaccess.h"

#include <QColor>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QQmlParserStatus>
#include <QQuickTextDocument>
#include <QSet>
#include <QSyntaxHighlighter>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

/// Settings > Blacklist and the blacklist editor (docs/features/tag-blacklist.md).
///
/// Works on the held workspace (`Backend::blacklistWorkspace()`) and the global list. QML names a
/// list by `"global"` or `"workspace"`.
///
///   BlacklistController { id: blacklist; onSaved: page.flashSaved() }
///   blacklist.useGlobal / setUseGlobal(on)
///   blacklist.globalText, workspaceText
///   blacklist.edit("global", text)        saved after 600 ms of quiet (flush() saves at once)
///   blacklist.parseTerms(text)            [{kind, term, message, line, start, end}] per term
///                                          (core::parseList)
///   blacklist.lookupCategories(text)      fetches the tags' categories for coloring;
///                                          tagCategories then holds {name: category}
///
/// The text helpers (`termAt`, `acceptSuggestion`) are pure (`acceptSuggestion` returns
/// `{text, cursor}`) so the field's key handling is testable outside QML.
class BlacklistController : public QObject,
                            public panbooru::app::BackendClient,
                            public QQmlParserStatus
{
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    QML_ELEMENT
    Q_PROPERTY(bool loaded READ loaded NOTIFY listsChanged)
    Q_PROPERTY(QString workspaceId READ workspaceId NOTIFY listsChanged)
    Q_PROPERTY(bool useGlobal READ useGlobal NOTIFY listsChanged)
    Q_PROPERTY(QString globalText READ globalText NOTIFY listsChanged)
    Q_PROPERTY(QString workspaceText READ workspaceText NOTIFY listsChanged)
    /// {name: category} for the tags Gelbooru knows, for coloring the fields.
    Q_PROPERTY(QVariantMap tagCategories READ tagCategories NOTIFY tagCategoriesChanged)
public:
    static constexpr int kSaveDelayMs = 600;

    explicit BlacklistController(QObject *parent = nullptr);
    explicit BlacklistController(panbooru::backend::Backend *backend, QObject *parent = nullptr);
    ~BlacklistController() override;
    void classBegin() override {}
    void componentComplete() override;

    bool loaded() const { return m_loaded; }
    QString workspaceId() const { return m_workspaceId; }
    bool useGlobal() const { return m_useGlobal; }
    QString globalText() const { return m_global.text; }
    QString workspaceText() const { return m_workspace.text; }
    QVariantMap tagCategories() const { return m_categories; }

    /// Reads both lists and the switch of the held workspace.
    Q_INVOKABLE void reload();
    Q_INVOKABLE void setUseGlobal(bool on);
    /// The field's new text for `list` ("global" or "workspace"); saved after kSaveDelayMs.
    Q_INVOKABLE void edit(const QString &list, const QString &text);
    /// Saves pending edits now (a field loses focus).
    Q_INVOKABLE void flush();

    /// One entry per term: {kind: "tag"|"rating"|"error", term, message, line, start, end}
    /// (`end` is exclusive).
    Q_INVOKABLE QVariantList parseTerms(const QString &text) const;
    /// An accepted suggestion: the term at `cursor` (see termAt) becomes `name` (a leading `-`
    /// is kept), followed by a space unless whitespace follows already. {text, cursor} with the
    /// cursor after that space (or tab), or at the term's end before a line break.
    Q_INVOKABLE QVariantMap acceptSuggestion(const QString &text, int cursor,
                                             const QString &name) const;
    /// The whitespace-free run touching `cursor` (the cursor may sit right after it), for
    /// autocomplete. Empty between terms and on comment lines.
    Q_INVOKABLE QString termAt(const QString &text, int cursor) const;

    /// Looks up the categories of the tags of `text` not looked up yet, in one request,
    /// cached per name for the controller's lifetime. Only colors tags: the field has no tag
    /// check (no alias or unknown-tag marks, docs/features/tag-blacklist.md). A failed lookup
    /// changes nothing and is asked again on the next call.
    Q_INVOKABLE void lookupCategories(const QString &text);

signals:
    void listsChanged();
    void tagCategoriesChanged();
    /// A save went through ("Saved" flashes).
    void saved();
    void saveFailed(const QString &message);

protected:
    void backendChanged() override;

private:
    struct ListState {
        QString scope;
        QString text;
        bool pending = false; ///< edited, not yet sent
        int inFlight = 0;     ///< saves sent, not answered
        QTimer *timer = nullptr;
    };
    ListState *listFor(const QString &list);
    void send(ListState &state);
    void applyLists(const QJsonObject &data);
    panbooru::backend::BlacklistService *service() const
    {
        return BackendClient::service<panbooru::backend::BlacklistService>();
    }

    QMetaObject::Connection m_changedConn;
    bool m_loaded = false;
    bool m_useGlobal = true;
    QString m_workspaceId;
    ListState m_global;
    ListState m_workspace;
    int m_reloadToken = 0;

    QSet<QString> m_looked;   ///< names answered (found or not)
    QSet<QString> m_inFlight; ///< names asked, not answered
    QVariantMap m_categories;
};

/// Colors a blacklist field like the search field: tags by category, comment lines faint,
/// `rating:` terms muted, the `-` of an exception faint. Also spaces the lines apart (`lineGap`
/// above each line; new lines inherit it). Attach it to a TextEdit's
/// `textDocument`; call `reset()` after the text was replaced from outside: it applies the gap
/// and clears the undo history, so the first Cmd+Z does not undo the spacing.
class BlacklistHighlighter : public QSyntaxHighlighter
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickTextDocument *document READ document WRITE setDocument NOTIFY documentChanged)
    /// {name: category} (BlacklistController.tagCategories).
    Q_PROPERTY(QVariantMap tagCategories READ tagCategories WRITE setTagCategories NOTIFY
                   tagCategoriesChanged)
    /// {category: color}; "general" is also used for tags that were not looked up.
    Q_PROPERTY(QVariantMap categoryColors MEMBER m_categoryColors NOTIFY colorsChanged)
    Q_PROPERTY(QColor faintColor MEMBER m_faint NOTIFY colorsChanged)
    Q_PROPERTY(QColor mutedColor MEMBER m_muted NOTIFY colorsChanged)
    Q_PROPERTY(qreal lineGap MEMBER m_lineGap NOTIFY colorsChanged)
public:
    explicit BlacklistHighlighter(QObject *parent = nullptr);

    QQuickTextDocument *document() const { return m_document; }
    void setDocument(QQuickTextDocument *document);
    QVariantMap tagCategories() const { return m_tagCategories; }
    void setTagCategories(const QVariantMap &categories);

    Q_INVOKABLE void reset();

signals:
    void documentChanged();
    void tagCategoriesChanged();
    void colorsChanged();

protected:
    void highlightBlock(const QString &text) override;

private:
    QColor tagColor(const QString &name) const;

    QPointer<QQuickTextDocument> m_document;
    QVariantMap m_tagCategories;
    QVariantMap m_categoryColors;
    QColor m_faint;
    QColor m_muted;
    qreal m_lineGap = 0;
};
