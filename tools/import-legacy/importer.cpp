#include "importer.h"

#include "store/dbthread.h"
#include "store/itemcolumns.h"
#include "store/migrations.h"
#include "store/tagdecode.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QUuid>
#include <functional>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

namespace panbooru::importer
{
namespace
{
/// A database connection that is closed and unregistered when it goes out of scope.
class Connection
{
public:
    Connection(const QString &path, bool readOnly)
        : m_name(QStringLiteral("import-") + QUuid::createUuid().toString(QUuid::Id128))
    {
        m_db = store::openConnection(path, m_name, readOnly);
    }
    ~Connection()
    {
        if (m_db.isOpen())
            m_db.close();
        m_db = QSqlDatabase();
        QSqlDatabase::removeDatabase(m_name);
    }
    Connection(const Connection &) = delete;
    Connection &operator=(const Connection &) = delete;
    QSqlDatabase &db() { return m_db; }
    bool isOpen() const { return m_db.isOpen(); }
    QString error() const { return m_db.lastError().text(); }

private:
    QString m_name;
    QSqlDatabase m_db;
};

QString quoted(const QString &name)
{
    return QLatin1Char('"') + name + QLatin1Char('"');
}

QStringList columnsOf(QSqlDatabase &db, const QString &table)
{
    QStringList names;
    QSqlQuery q(db);
    q.exec(QStringLiteral("pragma table_info(%1)").arg(quoted(table)));
    while (q.next())
        names << q.value(1).toString();
    return names;
}

bool tableExists(QSqlDatabase &db, const QString &table)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("select count(*) from sqlite_master where type = 'table' and name = ?"));
    q.addBindValue(table);
    return q.exec() && q.next() && q.value(0).toInt() > 0;
}

qint64 countRows(QSqlDatabase &db, const QString &table)
{
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("select count(*) from %1").arg(quoted(table))) || !q.next())
        return -1;
    return q.value(0).toLongLong();
}

const QStringList &skippedTables()
{
    static const QStringList list{QStringLiteral("derivatives")};
    return list;
}

bool validHash(const QString &hash)
{
    static const QRegularExpression re(QStringLiteral("^[0-9a-f]{64}$"));
    return re.match(hash).hasMatch();
}

struct FileRow {
    QString hash;
    QString relativePath;
    QString mime;
    qint64 size = -1;
};

QString hashFile(const QString &path, qint64 *size)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(&f);
    if (size)
        *size = f.size();
    return QString::fromLatin1(h.result().toHex());
}

bool isUnder(const QString &root, const QString &path)
{
    const QString r = QDir::cleanPath(QDir(root).absolutePath()) + QLatin1Char('/');
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath()).startsWith(r);
}

/// Hard link, else copy through a temp name. Returns "linked", "copied" or an empty string.
QString placeFile(const QString &src, const QString &dst, bool forceCopy)
{
    QDir().mkpath(QFileInfo(dst).absolutePath());
#ifdef Q_OS_UNIX
    if (!forceCopy && ::link(QFile::encodeName(src).constData(), QFile::encodeName(dst).constData()) == 0)
        return QStringLiteral("linked");
#endif
    const QString part = dst + QStringLiteral(".part");
    QFile::remove(part);
    if (!QFile::copy(src, part))
        return {};
    if (!QFile::rename(part, dst)) {
        QFile::remove(part);
        return {};
    }
    return QStringLiteral("copied");
}

QSet<QString> listFiles(const QString &root)
{
    QSet<QString> out;
    const QDir base(root);
    QDirIterator it(root, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext())
        out.insert(base.relativeFilePath(it.next()));
    return out;
}

/// Columns the native schema added after the legacy one (all have defaults): a legacy table may
/// lack them, and the copied rows take the default. Migration 1 is the legacy schema.
bool nativeOnly(const QString &table, const QString &column)
{
    static const QSet<QString> legacy = [] {
        QSet<QString> out;
        Connection first(QStringLiteral(":memory:"), false);
        for (const QString &statement :
             store::migrations().first().sql.split(QStringLiteral(";\n"), Qt::SkipEmptyParts))
            QSqlQuery(first.db()).exec(statement.trimmed());
        for (const QString &t : copiedTables())
            for (const QString &c : columnsOf(first.db(), t))
                out.insert(t + QLatin1Char('.') + c);
        return out;
    }();
    return !legacy.contains(table + QLatin1Char('.') + column);
}

bool columnsCompatible(const QStringList &legacy, const QStringList &native, QStringList *use,
                       QString *error, const QString &table)
{
    for (const QString &c : native) {
        if (!legacy.contains(c) && nativeOnly(table, c))
            continue;
        if (!legacy.contains(c)) {
            *error = QStringLiteral("Legacy table %1 has no column %2 (schema differs).")
                         .arg(table, c);
            return false;
        }
        use->append(c);
    }
    return true;
}

bool copyTable(QSqlDatabase &src, QSqlDatabase &dst, const QString &table, QString *error,
               const std::function<void(const QStringList &, QVariantList &)> &rowHook = {})
{
    QStringList cols;
    if (!columnsCompatible(columnsOf(src, table), columnsOf(dst, table), &cols, error, table))
        return false;
    QStringList quotedCols, marks;
    for (const QString &c : cols) {
        quotedCols << quoted(c);
        marks << QStringLiteral("?");
    }
    QSqlQuery read(src);
    read.setForwardOnly(true);
    if (!read.exec(QStringLiteral("select %1 from %2").arg(quotedCols.join(QLatin1Char(',')),
                                                           quoted(table)))) {
        *error = read.lastError().text();
        return false;
    }
    QSqlQuery write(dst);
    write.prepare(QStringLiteral("insert into %1 (%2) values (%3)")
                      .arg(quoted(table), quotedCols.join(QLatin1Char(',')),
                           marks.join(QLatin1Char(','))));
    while (read.next()) {
        QVariantList row;
        for (int i = 0; i < cols.size(); ++i)
            row << read.value(i);
        if (rowHook)
            rowHook(cols, row);
        for (const QVariant &v : row)
            write.addBindValue(v);
        if (!write.exec()) {
            *error = QStringLiteral("Insert into %1 failed: %2").arg(table, write.lastError().text());
            return false;
        }
    }
    return true;
}

/// Copies every table into the empty library `native` and decodes the tags of the copied rows (the
/// legacy server stored them as Gelbooru escaped them; migration 11 ran on the empty library).
/// `removed` gets the rows per table which that merged away or dropped. Caller owns the transaction.
bool copyRows(QSqlDatabase &legacy, QSqlDatabase &native, QMap<QString, qint64> *removed,
              store::TagDecodeStats *decoded, QString *error)
{
    for (const QString &table : copiedTables()) {
        std::function<void(const QStringList &, QVariantList &)> hook;
        if (table == QLatin1String("media_objects")) {
            // Files move from media/originals/<hash> to originals/ab/cd/<hash>.<ext>.
            hook = [](const QStringList &cols, QVariantList &row) {
                const int hash = cols.indexOf(QStringLiteral("content_hash"));
                const int rel = cols.indexOf(QStringLiteral("relative_path"));
                const int mime = cols.indexOf(QStringLiteral("mime"));
                if (hash < 0 || rel < 0 || mime < 0 || row[hash].isNull() ||
                    !validHash(row[hash].toString()))
                    return;
                row[rel] = QStringLiteral("originals/") +
                           originalRelativePath(row[hash].toString(), row[mime].toString());
            };
        }
        if (!copyTable(legacy, native, table, error, hook))
            return false;
    }
    QMap<QString, qint64> before;
    for (const QString &table : copiedTables())
        before.insert(table, countRows(native, table));
    if (!store::decodeStoredTags(native, error, decoded))
        return false;
    for (const QString &table : copiedTables())
        if (const qint64 gone = before.value(table) - countRows(native, table); gone != 0)
            removed->insert(table, gone);
    return true;
}

/// A leftover `-wal` with content or a rollback `-journal` means a writer is (or was) active.
QString activeWriterReason(const QString &dbPath)
{
    const QFileInfo wal(dbPath + QStringLiteral("-wal"));
    if (wal.exists() && wal.size() > 0)
        return QStringLiteral("%1 is not empty").arg(wal.fileName());
    if (QFileInfo::exists(dbPath + QStringLiteral("-journal")))
        return QStringLiteral("a rollback journal exists next to the database");
    return {};
}

void removeNativeDb(const QString &path)
{
    for (const QString &suffix : {QString(), QStringLiteral("-wal"), QStringLiteral("-shm")})
        QFile::remove(path + suffix);
}
} // namespace

QStringList copiedTables()
{
    // Parents before children (foreign keys are enforced while copying).
    return {"media_objects", "saved_items",        "post_snapshots",
            "favorites",     "albums",             "album_items",
            "saved_searches", "removal_actions",   "removal_memberships",
            "source_tags",   "jobs",               "collection_imports",
            "favorite_import_entries", "workspaces", "posted_id_samples"};
}

QString extensionForMime(const QString &mime)
{
    static const QHash<QString, QString> map{
        {"image/jpeg", "jpg"},        {"image/png", "png"},        {"image/gif", "gif"},
        {"image/webp", "webp"},       {"image/avif", "avif"},      {"image/bmp", "bmp"},
        {"video/mp4", "mp4"},         {"video/webm", "webm"},      {"video/quicktime", "mov"},
        {"video/x-matroska", "mkv"},
    };
    return map.value(mime.toLower(), QStringLiteral("bin"));
}

QString originalRelativePath(const QString &hash, const QString &mime)
{
    return QStringLiteral("%1/%2/%3.%4").arg(hash.mid(0, 2), hash.mid(2, 2), hash, extensionForMime(mime));
}

bool run(const Options &options, Report *report, QString *error)
{
    Report &rep = *report;
    QMap<QString, qint64> decodeRemoved; // per table: rows the tag decode merged away or dropped
    rep = Report();
    QString err;
    auto fail = [&](const QString &message) {
        if (error)
            *error = message;
        return false;
    };

    const QString legacyDb = options.from + QStringLiteral("/db/panbooru.sqlite");
    if (!QFileInfo(legacyDb).isFile())
        return fail(QStringLiteral("No legacy database at %1").arg(legacyDb));
    if (const QString why = activeWriterReason(legacyDb); !why.isEmpty())
        return fail(QStringLiteral("The legacy database looks in use (%1). Stop the Node server "
                                   "(or import a copy of the data directory).")
                        .arg(why));
    if (options.to.isEmpty() && !options.verifyOnly)
        return fail(QStringLiteral("--to is required"));
    if (!options.to.isEmpty() &&
        QDir::cleanPath(QFileInfo(options.to).absoluteFilePath()) ==
            QDir::cleanPath(QFileInfo(options.from).absoluteFilePath()))
        return fail(QStringLiteral("--from and --to are the same directory"));

    const QString nativeDb = options.to + QStringLiteral("/library.sqlite");
    const bool nativeExists = !options.to.isEmpty() && QFileInfo::exists(nativeDb);
    if (!options.verifyOnly && nativeExists)
        return fail(QStringLiteral("%1 already exists. The importer only writes a fresh library.")
                        .arg(nativeDb));

    Connection legacy(legacyDb, true);
    if (!legacy.isOpen())
        return fail(QStringLiteral("Cannot open the legacy database: %1").arg(legacy.error()));
    for (const QString &t : copiedTables() + skippedTables())
        if (!tableExists(legacy.db(), t))
            return fail(QStringLiteral("Legacy database has no table %1.").arg(t));
    {
        QSqlQuery q(legacy.db());
        if (q.exec(QStringLiteral("select max(version) from schema_migrations")) && q.next())
            rep.notes << QStringLiteral("legacy schema version %1 (native %2)")
                             .arg(q.value(0).toInt())
                             .arg(store::latestVersion());
    }

    // ---- 1. rows ----------------------------------------------------------------------------
    bool createdNative = false;
    if (!options.verifyOnly) {
        QDir().mkpath(options.to);
        Connection native(nativeDb, false);
        if (!native.isOpen())
            return fail(QStringLiteral("Cannot create the native library: %1").arg(native.error()));
        createdNative = true;
        if (!store::migrate(native.db(), &err)) {
            native.db().close();
            removeNativeDb(nativeDb);
            return fail(QStringLiteral("Migration failed: %1").arg(err));
        }
        if (!native.db().transaction()) {
            native.db().close();
            removeNativeDb(nativeDb);
            return fail(native.error());
        }
        store::TagDecodeStats decoded;
        bool ok = copyRows(legacy.db(), native.db(), &decodeRemoved, &decoded, &err);
        if (ok && decoded.snapshots + decoded.tagNames > 0)
            rep.notes << QStringLiteral("decoded HTML entities in tags: %1 snapshot(s), %2 item "
                                        "hash(es), %3 tag name(s), %4 duplicate item(s) merged")
                             .arg(decoded.snapshots)
                             .arg(decoded.hashes)
                             .arg(decoded.tagNames)
                             .arg(decoded.merged);
        // Migration 12 ran on the empty library too: fill md5 and upload date of the copied items.
        if (ok)
            ok = store::fillItemColumns(native.db(), &err);
        if (ok) {
            QSqlQuery q(native.db());
            q.exec(QStringLiteral("pragma foreign_key_check"));
            while (q.next())
                ++rep.foreignKeyViolations;
        }
        if (!ok || rep.foreignKeyViolations > 0) {
            native.db().rollback();
            native.db().close();
            removeNativeDb(nativeDb);
            if (!ok)
                return fail(err);
            return fail(QStringLiteral("Foreign key check failed on %1 row(s); nothing was written.")
                            .arg(rep.foreignKeyViolations));
        }
        if (!native.db().commit()) {
            err = native.error();
            native.db().close();
            removeNativeDb(nativeDb);
            return fail(err);
        }
        QSqlQuery q(native.db());
        q.exec(QStringLiteral("pragma wal_checkpoint(truncate)"));
    }

    // Counts, legacy vs native.
    bool checkNative = options.verifyOnly ? nativeExists : true;
    if (options.verifyOnly && checkNative) {
        // The rows the tag decode removed at import time are missing in the native library for a
        // reason: repeat it on a copy in memory to know how many.
        Connection copy(QStringLiteral(":memory:"), false);
        store::TagDecodeStats decoded;
        if (!store::migrate(copy.db(), &err) || !copy.db().transaction() ||
            !copyRows(legacy.db(), copy.db(), &decodeRemoved, &decoded, &err))
            return fail(QStringLiteral("The legacy rows could not be checked: %1").arg(err));
        copy.db().rollback();
    }
    rep.checkedNative = checkNative;
    {
        std::unique_ptr<Connection> native;
        if (checkNative) {
            native = std::make_unique<Connection>(nativeDb, true);
            if (!native->isOpen())
                return fail(QStringLiteral("Cannot read the native library: %1").arg(native->error()));
        }
        for (const QString &table : copiedTables() + skippedTables()) {
            TableCount c;
            c.table = table;
            c.legacy = countRows(legacy.db(), table);
            c.skipped = skippedTables().contains(table);
            if (!c.skipped && native)
                c.native = countRows(native->db(), table);
            c.decoded = decodeRemoved.value(table);
            if (!c.match())
                rep.countsMatch = false;
            rep.tables << c;
        }
    }
    for (const TableCount &c : rep.tables) {
        if (c.table == QLatin1String("saved_items"))
            rep.items = c.legacy;
        else if (c.table == QLatin1String("albums"))
            rep.albums = c.legacy;
        else if (c.table == QLatin1String("favorites"))
            rep.favorites = c.legacy;
    }

    // ---- 2. files ---------------------------------------------------------------------------
    QList<FileRow> files;
    {
        QSqlQuery q(legacy.db());
        q.exec(QStringLiteral("select content_hash, relative_path, mime, byte_size from media_objects"));
        while (q.next()) {
            if (q.value(0).isNull() || q.value(0).toString().isEmpty())
                continue;
            files.push_back({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(),
                          q.value(3).isNull() ? -1 : q.value(3).toLongLong()});
        }
    }
    QSet<QString> legacyRefs, nativeRefs;
    for (const FileRow &f : files) {
        ++rep.filesExpected;
        if (f.size > 0)
            rep.bytesExpected += f.size;
        if (!validHash(f.hash)) {
            rep.mismatched << f.hash + QStringLiteral(" (invalid hash)");
            continue;
        }
        const QString relative =
            f.relativePath.isEmpty() ? QStringLiteral("media/originals/") + f.hash : f.relativePath;
        const QString src = QDir::cleanPath(options.from + QLatin1Char('/') + relative);
        if (!isUnder(options.from, src)) {
            rep.mismatched << f.hash + QStringLiteral(" (path escapes the data dir)");
            continue;
        }
        legacyRefs.insert(QDir(options.from + QStringLiteral("/media/originals")).relativeFilePath(src));
        const QString dstRelative = originalRelativePath(f.hash, f.mime);
        const QString dst = options.to + QStringLiteral("/originals/") + dstRelative;
        nativeRefs.insert(dstRelative);

        const QString prefix = options.verifyOnly && checkNative ? QStringLiteral("native:") : QString();
        QString checked; // the file whose hash we verify
        if (options.verifyOnly) {
            // Legacy side first: it must be intact before anything can be imported.
            checked = src;
            qint64 size = 0;
            if (!QFileInfo(src).isFile()) {
                rep.missing << f.hash;
            } else if (hashFile(src, &size) != f.hash || (f.size >= 0 && size != f.size)) {
                rep.mismatched << f.hash;
            } else if (!checkNative) {
                ++rep.filesPresent;
                rep.bytesPresent += size;
            }
            if (!checkNative)
                continue;
            checked = dst;
        } else {
            if (!QFileInfo(dst).isFile()) {
                if (!QFileInfo(src).isFile()) {
                    rep.missing << f.hash;
                    continue;
                }
                const QString how = placeFile(src, dst, options.forceCopy);
                if (how.isEmpty()) {
                    rep.mismatched << f.hash + QStringLiteral(" (could not place file)");
                    continue;
                }
                (how == QLatin1String("linked") ? rep.filesLinked : rep.filesCopied)++;
            }
            checked = dst;
        }
        qint64 size = 0;
        if (!QFileInfo(checked).isFile()) {
            rep.missing << prefix + f.hash;
        } else if (hashFile(checked, &size) != f.hash || (f.size >= 0 && size != f.size)) {
            rep.mismatched << prefix + f.hash;
        } else {
            ++rep.filesPresent;
            rep.bytesPresent += size;
        }
    }

    // Orphans: files nothing refers to.
    const QString legacyOriginals = options.from + QStringLiteral("/media/originals");
    for (const QString &rel : listFiles(legacyOriginals)) {
        if (legacyRefs.contains(rel))
            continue;
        ++rep.orphans;
        rep.orphanBytes += QFileInfo(legacyOriginals + QLatin1Char('/') + rel).size();
    }
    if (checkNative) {
        qint64 nativeOrphans = 0;
        const QString nativeOriginals = options.to + QStringLiteral("/originals");
        for (const QString &rel : listFiles(nativeOriginals))
            if (!nativeRefs.contains(rel))
                ++nativeOrphans;
        rep.notes << QStringLiteral("%1 orphan file(s) in the native originals/").arg(nativeOrphans);
    }
    Q_UNUSED(createdNative)
    return true;
}

QString format(const Options &options, const Report &r)
{
    QString out;
    auto line = [&](const QString &s) { out += s + QLatin1Char('\n'); };
    line(options.verifyOnly ? QStringLiteral("Verification report") : QStringLiteral("Import report"));
    line(QStringLiteral("  from: %1").arg(options.from));
    if (!options.to.isEmpty())
        line(QStringLiteral("  to:   %1").arg(options.to));
    for (const QString &n : r.notes)
        line(QStringLiteral("  note: %1").arg(n));
    line(QString());
    line(QStringLiteral("Rows            legacy    native"));
    for (const TableCount &c : r.tables) {
        QString nativeText = c.skipped ? QStringLiteral("skipped") : c.native < 0 ? QStringLiteral("-")
                                                                                  : QString::number(c.native);
        line(QStringLiteral("  %1 %2 %3%4")
                 .arg(c.table, -24)
                 .arg(c.legacy, 8)
                 .arg(nativeText, 9)
                 .arg(!c.match()     ? QStringLiteral("   MISMATCH")
                      : c.decoded != 0 ? QStringLiteral("   (%1 merged by the tag decode)").arg(c.decoded)
                                       : QString()));
    }
    line(QString());
    line(QStringLiteral("Library         %1 items, %2 albums, %3 favorites")
             .arg(r.items)
             .arg(r.albums)
             .arg(r.favorites));
    line(QStringLiteral("Files           %1 expected, %2 verified (%3 linked, %4 copied)")
             .arg(r.filesExpected)
             .arg(r.filesPresent)
             .arg(r.filesLinked)
             .arg(r.filesCopied));
    line(QStringLiteral("Bytes           %1 expected, %2 verified").arg(r.bytesExpected).arg(r.bytesPresent));
    line(QStringLiteral("Missing files   %1").arg(r.missing.size()));
    for (const QString &h : r.missing)
        line(QStringLiteral("  missing    %1").arg(h));
    line(QStringLiteral("Hash mismatches %1").arg(r.mismatched.size()));
    for (const QString &h : r.mismatched)
        line(QStringLiteral("  mismatch   %1").arg(h));
    line(QStringLiteral("Orphan files    %1 (%2 bytes) in the legacy originals/")
             .arg(r.orphans)
             .arg(r.orphanBytes));
    line(QStringLiteral("Foreign keys    %1 violation(s)").arg(r.foreignKeyViolations));
    line(QString());
    line(r.ok() ? QStringLiteral("RESULT: OK") : QStringLiteral("RESULT: FAILED"));
    return out;
}

} // namespace panbooru::importer
