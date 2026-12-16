#pragma once

#include <QMap>
#include <QString>
#include <QStringList>

namespace panbooru::importer
{

struct Options {
    QString from;            ///< Legacy data dir (contains db/panbooru.sqlite and media/).
    QString to;              ///< Native data dir (library.sqlite, originals/).
    bool verifyOnly = false; ///< Write nothing; check the legacy files and, if present, the native copy.
    bool forceCopy = false;  ///< Copy files instead of trying hard links first.
};

struct TableCount {
    QString table;
    qint64 legacy = 0;
    qint64 native = -1; ///< -1: not copied (skipped or no native library).
    bool skipped = false;
    qint64 decoded = 0; ///< Rows the tag decode merged or dropped in this run (native has fewer).
    bool match() const { return skipped || native < 0 || legacy == native + decoded; }
};

struct Report {
    QList<TableCount> tables;
    qint64 items = 0;     ///< saved_items in the legacy library.
    qint64 albums = 0;
    qint64 favorites = 0;
    // Files (media_objects with a content hash).
    qint64 filesExpected = 0;
    qint64 filesPresent = 0;  ///< Present and hash-verified in the checked location.
    qint64 filesLinked = 0;
    qint64 filesCopied = 0;
    qint64 bytesExpected = 0;
    qint64 bytesPresent = 0;
    QStringList missing;      ///< content hashes with no file.
    QStringList mismatched;   ///< content hashes whose file hash or size differs.
    qint64 orphans = 0;       ///< Files in the originals dir no media_objects row refers to.
    qint64 orphanBytes = 0;
    qint64 foreignKeyViolations = 0;
    bool countsMatch = true;
    bool checkedNative = false;
    QStringList notes;

    bool filesOk() const { return missing.isEmpty() && mismatched.isEmpty(); }
    bool ok() const { return countsMatch && filesOk() && foreignKeyViolations == 0; }
};

/// Tables copied row for row, parents first. `derivatives` is skipped on purpose.
QStringList copiedTables();

/// Runs the import (or verification). Returns false and sets `error` when it cannot start or the
/// copy failed (nothing is left behind in `to/library.sqlite` then). A finished run with
/// verification problems returns true; look at `Report::ok()`.
bool run(const Options &options, Report *report, QString *error);

/// Human-readable verification report.
QString format(const Options &options, const Report &report);

/// Extension used under `originals/` for a MIME type ("jpg", "mp4", ... or "bin").
QString extensionForMime(const QString &mime);

/// `ab/cd/<hash>.<ext>` below `originals/`.
QString originalRelativePath(const QString &hash, const QString &mime);

} // namespace panbooru::importer
