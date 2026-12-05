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
///   blacklist.globalText, workspaceText, globalCount, workspaceCount
///   blacklist.edit("global", text)        saved after 600 ms of quiet (flush() saves at once)
///   blacklist.clearWorkspace()            empties the workspace's list at once; undoClear()
///                                          puts the old text back
///   blacklist.parseLines(text)            [{kind, term, message}] per line (core::parseList)
///   blacklist.checkTags(text)             looks the tag lines up on Gelbooru; tagInfo then
///                                          holds {name: {category, unknown}}
///
/// The text helpers (`splitPaste`, `typeSpace`, `acceptSuggestion`, `replaceLine`) are pure and
/// return `{text, cursor}` so the editor's key handling is testable outside QML.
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
    Q_PROPERTY(int globalCount READ globalCount NOTIFY listsChanged)
    Q_PROPERTY(int workspaceCount READ workspaceCount NOTIFY listsChanged)
    /// Clear was used and `undoClear` can put the old text back.
    Q_PROPERTY(bool canUndoClear READ canUndoClear NOTIFY listsChanged)
    /// {name: {category, unknown}} for every tag line looked up so far.
    Q_PROPERTY(QVariantMap tagInfo READ tagInfo NOTIFY tagInfoChanged)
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
    int globalCount() const { return m_global.count; }
    int workspaceCount() const { return m_workspace.count; }
    bool canUndoClear() const { return m_hasClearUndo; }
    QVariantMap tagInfo() const { return m_tagInfoMap; }

    /// Reads both lists and the switch of the held workspace.
    Q_INVOKABLE void reload();
    Q_INVOKABLE void setUseGlobal(bool on);
    /// The editor's new text for `list` ("global" or "workspace"); saved after kSaveDelayMs.
    Q_INVOKABLE void edit(const QString &list, const QString &text);
    /// Saves pending edits now (the editor closes).
    Q_INVOKABLE void flush();
    /// Empties the workspace's list at once; `undoClear` restores it.
    Q_INVOKABLE void clearWorkspace();
    Q_INVOKABLE void undoClear();

    /// One entry per line: {kind: "blank"|"comment"|"tag"|"rating"|"error", term, message}.
    Q_INVOKABLE QVariantList parseLines(const QString &text) const;
    /// core::splitPaste: {text, splitLines, splitTags}.
    Q_INVOKABLE QVariantMap splitPaste(const QString &text) const;
    /// Space typed at `cursor`: a new line, except on a `#` comment line (a space) and at the
    /// start of a blank line (nothing). {text, cursor}.
    Q_INVOKABLE QVariantMap typeSpace(const QString &text, int cursor) const;
    /// An accepted suggestion: the term on the cursor's line becomes `name` (a leading `-` is
    /// kept) and a new line starts after it. {text, cursor}.
    Q_INVOKABLE QVariantMap acceptSuggestion(const QString &text, int cursor,
                                             const QString &name) const;
    /// Replaces line `line` with `term` ("Use kneeling"). {text, cursor} with the cursor at the
    /// end of that line.
    Q_INVOKABLE QVariantMap replaceLine(const QString &text, int line, const QString &term) const;
    /// The term on the cursor's line, for autocomplete: empty on comment lines.
    Q_INVOKABLE QString termAt(const QString &text, int cursor) const;
    /// The clipboard's plain text (for the editor's paste).
    Q_INVOKABLE QString clipboardText() const;

    /// Looks up the tag lines of `text` that are not known yet, in one request. Results are
    /// cached per name for the controller's lifetime. Nothing is marked when the lookup fails.
    Q_INVOKABLE void checkTags(const QString &text);

signals:
    void listsChanged();
    void tagInfoChanged();
    /// A save went through ("Saved" flashes).
    void saved();
    void saveFailed(const QString &message);

protected:
    void backendChanged() override;

private:
    struct ListState {
        QString scope;
        QString text;
        int count = 0;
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
    bool m_hasClearUndo = false;
    QString m_clearUndoText;
    int m_reloadToken = 0;

    struct TagInfo {
        QString category;
        bool unknown = false;
    };
    QHash<QString, TagInfo> m_tagCache;
    QSet<QString> m_tagInFlight;
    QVariantMap m_tagInfoMap;
};

/// Colors the blacklist editor's lines like the search field: tags by category, comments faint,
/// `rating:` lines muted, the `-` of an exception faint. Also spaces the lines apart (`lineGap`
/// above each line; new lines inherit it). Attach it to a TextEdit's
/// `textDocument`; call `reset()` after the text was replaced from outside: it applies the gap
/// and clears the undo history, so the first Cmd+Z does not undo the spacing.
class BlacklistHighlighter : public QSyntaxHighlighter
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickTextDocument *document READ document WRITE setDocument NOTIFY documentChanged)
    /// {name: {category, unknown}} (BlacklistController.tagInfo).
    Q_PROPERTY(QVariantMap tagInfo READ tagInfo WRITE setTagInfo NOTIFY tagInfoChanged)
    /// {category: color}; "general" is also used for tags that were not looked up.
    Q_PROPERTY(QVariantMap categoryColors MEMBER m_categoryColors NOTIFY colorsChanged)
    Q_PROPERTY(QColor faintColor MEMBER m_faint NOTIFY colorsChanged)
    Q_PROPERTY(QColor mutedColor MEMBER m_muted NOTIFY colorsChanged)
    Q_PROPERTY(qreal lineGap MEMBER m_lineGap NOTIFY colorsChanged)
public:
    explicit BlacklistHighlighter(QObject *parent = nullptr);

    QQuickTextDocument *document() const { return m_document; }
    void setDocument(QQuickTextDocument *document);
    QVariantMap tagInfo() const { return m_tagInfo; }
    void setTagInfo(const QVariantMap &info);

    Q_INVOKABLE void reset();

signals:
    void documentChanged();
    void tagInfoChanged();
    void colorsChanged();

protected:
    void highlightBlock(const QString &text) override;

private:
    QColor tagColor(const QString &name) const;

    QPointer<QQuickTextDocument> m_document;
    QVariantMap m_tagInfo;
    QVariantMap m_categoryColors;
    QColor m_faint;
    QColor m_muted;
    qreal m_lineGap = 0;
};
