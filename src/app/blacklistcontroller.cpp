#include "blacklistcontroller.h"
#include "appcontext.h"

#include "core/blacklist.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <QTextDocument>

using namespace panbooru;
using core::BlacklistTerm;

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

QString kindName(BlacklistTerm::Kind kind)
{
    switch (kind) {
    case BlacklistTerm::Kind::Tag:
        return QStringLiteral("tag");
    case BlacklistTerm::Kind::Rating:
        return QStringLiteral("rating");
    case BlacklistTerm::Kind::Error:
        return QStringLiteral("error");
    }
    return {};
}

bool isCommentLine(const QString &text, qsizetype lineStart, qsizetype lineEnd)
{
    qsizetype i = lineStart;
    while (i < lineEnd && text.at(i).isSpace())
        ++i;
    return i < lineEnd && text.at(i) == QLatin1Char('#');
}

/// Start and end (exclusive) of the whitespace-free run touching `cursor`; empty (start == end)
/// when there is none or the line is a comment.
std::pair<qsizetype, qsizetype> termRange(const QString &text, qsizetype cursor)
{
    cursor = std::clamp<qsizetype>(cursor, 0, text.size());
    const auto [lineStart, lineEnd] = lineAt(text, cursor);
    if (isCommentLine(text, lineStart, lineEnd))
        return {cursor, cursor};
    qsizetype start = cursor;
    while (start > lineStart && !text.at(start - 1).isSpace())
        --start;
    qsizetype end = cursor;
    while (end < lineEnd && !text.at(end).isSpace())
        ++end;
    return {start, end};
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
                       m_workspace = ListState{id, {}, false, 0, m_workspace.timer};
                   }
                   applyLists(r.data.toObject());
               }));
}

void BlacklistController::applyLists(const QJsonObject &data)
{
    auto take = [](ListState &state, const QJsonObject &o) {
        if (state.pending || state.inFlight)
            return; // the field's text is newer
        state.text = o.value(QStringLiteral("text")).toString();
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
    state->pending = true;
    state->timer->start();
    emit listsChanged();
}

void BlacklistController::flush()
{
    send(m_global);
    send(m_workspace);
}

QVariantList BlacklistController::parseTerms(const QString &text) const
{
    QVariantList out;
    for (const BlacklistTerm &term : core::parseList(text).terms)
        out.append(QVariantMap{{QStringLiteral("kind"), kindName(term.kind)},
                               {QStringLiteral("term"), term.term},
                               {QStringLiteral("message"), term.message},
                               {QStringLiteral("line"), term.line},
                               {QStringLiteral("start"), term.start},
                               {QStringLiteral("end"), term.start + term.length}});
    return out;
}

QVariantMap BlacklistController::acceptSuggestion(const QString &text, int cursor,
                                                  const QString &name) const
{
    auto [start, end] = termRange(text, cursor);
    const bool negative = end > start && text.at(start) == QLatin1Char('-');
    const QString term = (negative ? QStringLiteral("-") : QString()) + name;
    const QString rest = text.mid(end);
    const qsizetype termEnd = start + term.size();
    if (rest.startsWith(QLatin1Char('\n')))
        return edited(text.left(start) + term + rest, termEnd); // the line break ends it
    if (!rest.isEmpty() && rest.at(0).isSpace())
        return edited(text.left(start) + term + rest, termEnd + 1); // step over it
    return edited(text.left(start) + term + QLatin1Char(' ') + rest, termEnd + 1);
}

QString BlacklistController::termAt(const QString &text, int cursor) const
{
    const auto [start, end] = termRange(text, cursor);
    return text.mid(start, end - start);
}

void BlacklistController::lookupCategories(const QString &text)
{
    backend::SourceService *source = BackendClient::service<backend::SourceService>();
    if (!source)
        return;
    QStringList names;
    for (const BlacklistTerm &term : core::parseList(text).terms)
        if (term.kind == BlacklistTerm::Kind::Tag && !m_looked.contains(term.term) &&
            !m_inFlight.contains(term.term) && !names.contains(term.term))
            names << term.term;
    if (names.isEmpty())
        return;
    for (const QString &n : names)
        m_inFlight.insert(n);
    source->tags(names, app::replyOn(this, [this, names](const backend::Result &r) {
                     for (const QString &n : names)
                         m_inFlight.remove(n);
                     if (!r.ok)
                         return; // offline or limited: tags keep the general color
                     const QJsonObject data = r.data.toObject();
                     // Those whose request failed are asked again with the next edit.
                     const QJsonArray unanswered = data.value(QStringLiteral("unanswered")).toArray();
                     for (const QString &n : names)
                         if (!unanswered.contains(n))
                             m_looked.insert(n);
                     for (const QJsonValue &v : data.value(QStringLiteral("tags")).toArray()) {
                         const QJsonObject t = v.toObject();
                         m_categories.insert(t.value(QStringLiteral("name")).toString().toLower(),
                                             t.value(QStringLiteral("category")).toString());
                     }
                     emit tagCategoriesChanged();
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

void BlacklistHighlighter::setTagCategories(const QVariantMap &categories)
{
    if (m_tagCategories == categories)
        return;
    m_tagCategories = categories;
    rehighlight();
    emit tagCategoriesChanged();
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
    const QString category = m_tagCategories.value(name).toString();
    const QVariant color =
        m_categoryColors.value(category.isEmpty() ? QStringLiteral("general") : category);
    if (color.isValid())
        return color.value<QColor>();
    return m_categoryColors.value(QStringLiteral("general")).value<QColor>();
}

void BlacklistHighlighter::highlightBlock(const QString &text)
{
    if (text.trimmed().startsWith(QLatin1Char('#'))) {
        setFormat(0, int(text.size()), m_faint);
        return;
    }
    qsizetype i = 0;
    while (i < text.size()) {
        while (i < text.size() && text.at(i).isSpace())
            ++i;
        const qsizetype start = i;
        while (i < text.size() && !text.at(i).isSpace())
            ++i;
        if (i == start)
            break;
        const QStringView word = QStringView(text).mid(start, i - start);
        if (word.startsWith(QLatin1String("rating:"), Qt::CaseInsensitive)) {
            setFormat(int(start), int(word.size()), m_muted);
            continue;
        }
        qsizetype termStart = start;
        if (word.startsWith(QLatin1Char('-'))) {
            setFormat(int(start), 1, m_faint);
            ++termStart;
        }
        setFormat(int(termStart), int(i - termStart),
                  tagColor(text.mid(termStart, i - termStart).toLower()));
    }
}
