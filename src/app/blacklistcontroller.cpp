#include "blacklistcontroller.h"
#include "appcontext.h"

#include "core/blacklist.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <QTextDocument>

using namespace panbooru;
using core::BlacklistLine;

namespace
{
QVariantMap edited(const QString &text, qsizetype cursor)
{
    return {{QStringLiteral("text"), text}, {QStringLiteral("cursor"), int(cursor)}};
}

/// Start and end (exclusive, before the "\n") of the line holding `cursor`.
std::pair<qsizetype, qsizetype> lineAt(const QString &text, qsizetype cursor)
{
    cursor = std::clamp<qsizetype>(cursor, 0, text.size());
    const qsizetype start = cursor > 0 ? text.lastIndexOf(QLatin1Char('\n'), cursor - 1) + 1 : 0;
    qsizetype end = text.indexOf(QLatin1Char('\n'), cursor);
    if (end < 0)
        end = text.size();
    return {start, end};
}

QString kindName(BlacklistLine::Kind kind)
{
    switch (kind) {
    case BlacklistLine::Kind::Blank:
        return QStringLiteral("blank");
    case BlacklistLine::Kind::Comment:
        return QStringLiteral("comment");
    case BlacklistLine::Kind::Tag:
        return QStringLiteral("tag");
    case BlacklistLine::Kind::Rating:
        return QStringLiteral("rating");
    case BlacklistLine::Kind::Error:
        return QStringLiteral("error");
    }
    return {};
}
} // namespace

BlacklistController::BlacklistController(QObject *parent) : QObject(parent)
{
    for (ListState *state : {&m_global, &m_workspace}) {
        state->timer = new QTimer(this);
        state->timer->setSingleShot(true);
        state->timer->setInterval(kSaveDelayMs);
        connect(state->timer, &QTimer::timeout, this, [this, state] { send(*state); });
    }
    m_global.scope = QString(backend::BlacklistService::kGlobalScope);
}

BlacklistController::BlacklistController(backend::Backend *backend, QObject *parent)
    : BlacklistController(parent)
{
    setBackend(backend);
}

BlacklistController::~BlacklistController()
{
    // Edits typed just before the page closed still reach the store.
    flush();
}

void BlacklistController::componentComplete()
{
    if (!appBackend())
        setBackend(app::AppContext::backendOf(this));
}

void BlacklistController::backendChanged()
{
    disconnect(m_changedConn);
    backend::Backend *be = appBackend();
    if (!be)
        return;
    m_changedConn = connect(be, &backend::Backend::changed, this, [this](const QString &kind) {
        if (kind != QLatin1String("blacklist"))
            return;
        const QString held = appBackend()->blacklistWorkspace();
        if (held != m_workspaceId) {
            flush(); // pending edits belong to the workspace they were typed in
            m_hasClearUndo = false;
            reload();
            return;
        }
        // Another editor (or the switch) changed a list: read it unless we are mid-edit.
        if (!m_global.pending && !m_global.inFlight && !m_workspace.pending &&
            !m_workspace.inFlight)
            reload();
    });
    reload();
}

void BlacklistController::reload()
{
    backend::BlacklistService *svc = service();
    if (!svc)
        return;
    const QString id = appBackend()->blacklistWorkspace();
    if (id.isEmpty())
        return;
    const int token = ++m_reloadToken;
    svc->lists(id, app::replyOn(this, [this, token, id](const backend::Result &r) {
                   if (token != m_reloadToken || !r.ok)
                       return;
                   if (id != m_workspaceId) {
                       m_workspaceId = id;
                       m_workspace = ListState{id, {}, 0, false, 0, m_workspace.timer};
                   }
                   applyLists(r.data.toObject());
               }));
}

void BlacklistController::applyLists(const QJsonObject &data)
{
    auto take = [](ListState &state, const QJsonObject &o) {
        if (state.pending || state.inFlight)
            return; // the editor's text is newer
        state.text = o.value(QStringLiteral("text")).toString();
        state.count = o.value(QStringLiteral("count")).toInt();
    };
    take(m_global, data.value(QStringLiteral("global")).toObject());
    take(m_workspace, data.value(QStringLiteral("workspace")).toObject());
    m_useGlobal = data.value(QStringLiteral("useGlobal")).toBool(true);
    m_loaded = true;
    emit listsChanged();
}

BlacklistController::ListState *BlacklistController::listFor(const QString &list)
{
    if (list == QLatin1String("global"))
        return &m_global;
    if (list == QLatin1String("workspace") && !m_workspaceId.isEmpty())
        return &m_workspace;
    return nullptr;
}

void BlacklistController::send(ListState &state)
{
    state.timer->stop();
    backend::BlacklistService *svc = service();
    if (!state.pending || !svc || state.scope.isEmpty())
        return;
    state.pending = false;
    ++state.inFlight;
    ListState *target = &state;
    const QString scope = state.scope;
    // A null QString binds as SQL NULL, which blacklist_lists.text refuses: send "" instead.
    const QString text = state.text.isNull() ? QStringLiteral("") : state.text;
    svc->saveList(scope, text, app::replyOn(this, [this, target, scope](const backend::Result &r) {
                      if (target->scope == scope && target->inFlight > 0)
                          --target->inFlight;
                      if (r.ok)
                          emit saved();
                      else
                          emit saveFailed(r.message);
                  }));
}

void BlacklistController::setUseGlobal(bool on)
{
    backend::BlacklistService *svc = service();
    if (!svc || m_workspaceId.isEmpty() || on == m_useGlobal)
        return;
    m_useGlobal = on;
    emit listsChanged();
    svc->setUseGlobal(m_workspaceId, on, app::replyOn(this, [this](const backend::Result &r) {
                          if (r.ok) {
                              emit saved();
                              return;
                          }
                          emit saveFailed(r.message);
                          reload();
                      }));
}

void BlacklistController::edit(const QString &list, const QString &text)
{
    ListState *state = listFor(list);
    if (!state || (text == state->text && !state->pending))
        return;
    state->text = text;
    state->count = core::parseList(text).list.size();
    state->pending = true;
    state->timer->start();
    if (state == &m_workspace)
        m_hasClearUndo = false;
    emit listsChanged();
}

void BlacklistController::flush()
{
    send(m_global);
    send(m_workspace);
}

void BlacklistController::clearWorkspace()
{
    if (m_workspaceId.isEmpty() || m_workspace.text.isEmpty())
        return;
    m_clearUndoText = m_workspace.text;
    m_hasClearUndo = true;
    m_workspace.text.clear();
    m_workspace.count = 0;
    m_workspace.pending = true;
    send(m_workspace);
    emit listsChanged();
}

void BlacklistController::undoClear()
{
    if (!m_hasClearUndo)
        return;
    m_hasClearUndo = false;
    m_workspace.text = m_clearUndoText;
    m_workspace.count = core::parseList(m_clearUndoText).list.size();
    m_workspace.pending = true;
    m_clearUndoText.clear();
    send(m_workspace);
    emit listsChanged();
}

QVariantList BlacklistController::parseLines(const QString &text) const
{
    QVariantList out;
    for (const BlacklistLine &line : core::parseList(text).lines)
        out.append(QVariantMap{{QStringLiteral("kind"), kindName(line.kind)},
                               {QStringLiteral("term"), line.term},
                               {QStringLiteral("message"), line.message}});
    return out;
}

QVariantMap BlacklistController::splitPaste(const QString &text) const
{
    const core::SplitPaste s = core::splitPaste(text);
    return {{QStringLiteral("text"), s.text},
            {QStringLiteral("splitLines"), s.splitLines},
            {QStringLiteral("splitTags"), s.splitTags}};
}

QVariantMap BlacklistController::typeSpace(const QString &text, int cursor) const
{
    const qsizetype pos = std::clamp<qsizetype>(cursor, 0, text.size());
    const auto [start, end] = lineAt(text, pos);
    const QString before = text.mid(start, pos - start).trimmed();
    if (before.startsWith(QLatin1Char('#')))
        return edited(text.left(pos) + QLatin1Char(' ') + text.mid(pos), pos + 1);
    if (before.isEmpty())
        return edited(text, pos);
    return edited(text.left(pos) + QLatin1Char('\n') + text.mid(pos), pos + 1);
}

QVariantMap BlacklistController::acceptSuggestion(const QString &text, int cursor,
                                                  const QString &name) const
{
    const auto [start, end] = lineAt(text, cursor);
    const bool negative = text.mid(start, end - start).trimmed().startsWith(QLatin1Char('-'));
    const QString term = (negative ? QStringLiteral("-") : QString()) + name;
    const QString rest = text.mid(end);
    // Reuse a blank line that already follows; otherwise start one.
    if (rest.startsWith(QLatin1Char('\n'))) {
        const auto [nextStart, nextEnd] = lineAt(rest, 1);
        if (rest.mid(nextStart, nextEnd - nextStart).trimmed().isEmpty())
            return edited(text.left(start) + term + rest, start + term.size() + 1);
    }
    return edited(text.left(start) + term + QLatin1Char('\n') + rest, start + term.size() + 1);
}

QVariantMap BlacklistController::replaceLine(const QString &text, int line,
                                             const QString &term) const
{
    QStringList lines = text.split(QLatin1Char('\n'));
    if (line < 0 || line >= lines.size())
        return edited(text, text.size());
    lines[line] = term;
    qsizetype cursor = 0;
    for (int i = 0; i <= line; ++i)
        cursor += lines[i].size() + (i < line ? 1 : 0);
    return edited(lines.join(QLatin1Char('\n')), cursor);
}

QString BlacklistController::termAt(const QString &text, int cursor) const
{
    const auto [start, end] = lineAt(text, cursor);
    const QString line = text.mid(start, end - start).trimmed();
    if (line.startsWith(QLatin1Char('#')) || line.contains(QLatin1Char(' ')))
        return {};
    return line;
}

QString BlacklistController::clipboardText() const
{
    const QClipboard *clipboard = QGuiApplication::clipboard();
    return clipboard ? clipboard->text() : QString();
}

void BlacklistController::checkTags(const QString &text)
{
    backend::SourceService *source = BackendClient::service<backend::SourceService>();
    if (!source)
        return;
    QStringList names;
    for (const BlacklistLine &line : core::parseList(text).lines)
        if (line.kind == BlacklistLine::Kind::Tag && !m_tagCache.contains(line.term) &&
            !m_tagInFlight.contains(line.term) && !names.contains(line.term))
            names << line.term;
    if (names.isEmpty())
        return;
    for (const QString &n : names)
        m_tagInFlight.insert(n);
    source->tags(
        names, app::replyOn(this, [this, names](const backend::Result &r) {
            for (const QString &n : names)
                m_tagInFlight.remove(n);
            if (!r.ok)
                return; // offline or limited: mark nothing, ask again on the next edit
            QHash<QString, QString> found;
            for (const QJsonValue &v : r.data.toObject().value(QStringLiteral("tags")).toArray()) {
                const QJsonObject t = v.toObject();
                found.insert(t.value(QStringLiteral("name")).toString().toLower(),
                             t.value(QStringLiteral("category")).toString());
            }
            for (const QString &n : names) {
                const auto it = found.constFind(n);
                m_tagCache.insert(n,
                                  it != found.constEnd() ? TagInfo{*it, false} : TagInfo{{}, true});
            }
            QVariantMap map;
            for (auto it = m_tagCache.constBegin(); it != m_tagCache.constEnd(); ++it)
                map.insert(it.key(), QVariantMap{{QStringLiteral("category"), it->category},
                                                 {QStringLiteral("unknown"), it->unknown}});
            m_tagInfoMap = map;
            emit tagInfoChanged();
        }));
}

// ---------------------------------------------------------------------------------------------

BlacklistHighlighter::BlacklistHighlighter(QObject *parent) : QSyntaxHighlighter(parent)
{
    connect(this, &BlacklistHighlighter::colorsChanged, this, &QSyntaxHighlighter::rehighlight);
}

void BlacklistHighlighter::setDocument(QQuickTextDocument *document)
{
    if (m_document == document)
        return;
    m_document = document;
    QSyntaxHighlighter::setDocument(document ? document->textDocument() : nullptr);
    reset();
    emit documentChanged();
}

void BlacklistHighlighter::setTagInfo(const QVariantMap &info)
{
    if (m_tagInfo == info)
        return;
    m_tagInfo = info;
    rehighlight();
    emit tagInfoChanged();
}

void BlacklistHighlighter::reset()
{
    QTextDocument *doc = QSyntaxHighlighter::document();
    if (!doc)
        return;
    const bool undo = doc->isUndoRedoEnabled();
    doc->setUndoRedoEnabled(false); // also drops the history of the replaced text
    QTextCursor cursor(doc);
    cursor.select(QTextCursor::Document);
    QTextBlockFormat format;
    // Adjacent block margins collapse, so the whole gap goes above each line (the layout drops
    // it for the first one).
    format.setTopMargin(m_lineGap);
    format.setBottomMargin(0);
    cursor.mergeBlockFormat(format);
    doc->setUndoRedoEnabled(undo);
}

QColor BlacklistHighlighter::tagColor(const QString &name) const
{
    const QString category =
        m_tagInfo.value(name).toMap().value(QStringLiteral("category")).toString();
    const QVariant color =
        m_categoryColors.value(category.isEmpty() ? QStringLiteral("general") : category);
    if (color.isValid())
        return color.value<QColor>();
    return m_categoryColors.value(QStringLiteral("general")).value<QColor>();
}

void BlacklistHighlighter::highlightBlock(const QString &text)
{
    qsizetype start = 0;
    while (start < text.size() && text.at(start).isSpace())
        ++start;
    const QString line = text.trimmed();
    if (line.isEmpty())
        return;
    if (line.startsWith(QLatin1Char('#'))) {
        setFormat(0, int(text.size()), m_faint);
        return;
    }
    if (line.startsWith(QLatin1String("rating:"), Qt::CaseInsensitive)) {
        setFormat(0, int(text.size()), m_muted);
        return;
    }
    qsizetype termStart = start;
    if (line.startsWith(QLatin1Char('-'))) {
        setFormat(int(start), 1, m_faint);
        ++termStart;
    }
    setFormat(int(termStart), int(text.size() - termStart),
              tagColor(text.mid(termStart).trimmed().toLower()));
}
