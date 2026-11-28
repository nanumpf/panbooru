#include "importer.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QTextStream>

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("import-legacy");

    QCommandLineParser parser;
    parser.setApplicationDescription(
        "Imports a legacy Panbooru (Node server) data directory into a native library.\n"
        "The legacy directory is only read. Run it against a copy of the data first.\n"
        "Exit codes: 0 ok, 1 cannot run or copy failed, 2 verification failed.");
    parser.addHelpOption();
    QCommandLineOption from(QStringList{"from"}, "Legacy data directory (contains db/ and media/).", "dir");
    QCommandLineOption to(QStringList{"to"}, "Native data directory to create.", "dir");
    QCommandLineOption verify(QStringList{"verify-only"},
                              "Write nothing. Check the legacy files (and --to if it has a library).");
    QCommandLineOption copy(QStringList{"copy"}, "Copy files instead of hard-linking them.");
    parser.addOptions({from, to, verify, copy});
    parser.process(app);

    QTextStream out(stdout);
    QTextStream err(stderr);
    panbooru::importer::Options options;
    options.from = parser.value(from);
    options.to = parser.value(to);
    options.verifyOnly = parser.isSet(verify);
    options.forceCopy = parser.isSet(copy);
    if (options.from.isEmpty() || (options.to.isEmpty() && !options.verifyOnly)) {
        err << "--from and --to are required (--to is optional with --verify-only)\n";
        return 1;
    }

    panbooru::importer::Report report;
    QString error;
    if (!panbooru::importer::run(options, &report, &error)) {
        err << "import-legacy: " << error << "\n";
        return 1;
    }
    out << panbooru::importer::format(options, report);
    return report.ok() ? 0 : 2;
}
