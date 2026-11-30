#include "devreload.h"

#if defined(Q_OS_UNIX)
#include <signal.h>
#endif

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QCoreApplication>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QQmlEngine>
#include <QSaveFile>

namespace {
const QString kModulePrefix = QStringLiteral("/qt/qml/Panbooru/");
}

QUrl DevReloader::SourceInterceptor::intercept(const QUrl &url, DataType type)
{
    if (type == QmldirFile || url.scheme() != QLatin1String("qrc"))
        return url;
    const QString path = url.path();
    if (!path.startsWith(kModulePrefix))
        return url;
    const QString local = root + QLatin1Char('/') + path.mid(kModulePrefix.size());
    if (!QFileInfo::exists(local))
        return url;
    return QUrl::fromLocalFile(local);
}

qint64 DevReloader::channelHolder() const
{
#if defined(Q_OS_UNIX)
    QFile file(m_dir + QStringLiteral("/instance"));
    if (!file.open(QIODevice::ReadOnly))
        return 0;
    const QByteArray line = file.readLine().trimmed();
    if (!line.startsWith("pid "))
        return 0;
    const qint64 pid = line.mid(4).toLongLong();
    if (pid <= 0 || pid == QCoreApplication::applicationPid())
        return 0;
    return ::kill(pid_t(pid), 0) == 0 ? pid : 0;
#else
    return 0;
#endif
}

DevReloader::DevReloader(QObject *parent) : QObject(parent)
{
#if defined(PANBOORU_DEV_SOURCE_DIR) && defined(PANBOORU_DEV_RELOAD_DIR)
    const QString mode = qEnvironmentVariable("PANBOORU_QML_LIVE");
    m_enabled = mode != QLatin1String("0");
    if (!m_enabled)
        return;
    m_interceptor.root = QStringLiteral(PANBOORU_DEV_SOURCE_DIR);
    m_dir = QStringLiteral(PANBOORU_DEV_RELOAD_DIR);
    QDir().mkpath(m_dir);

    // A command left over from an earlier run is not replayed.
    QFile old(m_dir + QStringLiteral("/command"));
    if (old.open(QIODevice::ReadOnly))
        m_lastId = QString::fromUtf8(old.readAll()).trimmed().section(QLatin1Char(' '), 1, 1);

    // One process owns the reload channel. A second debug launch (a --screenshot run, another
    // data dir) keeps live QML but leaves the channel to the running dev app, so tools/dev/reload
    // keeps finding the right process.
    if (const qint64 holder = channelHolder(); holder > 0) {
        qInfo().noquote() << "Reload channel held by pid" << holder << "- not taking it over";
    } else {
        m_ownsChannel = true;
        writeInstance();
        m_commandWatcher.addPath(m_dir);
        connect(&m_commandWatcher, &QFileSystemWatcher::directoryChanged, this,
                &DevReloader::readCommand);
    }

    if (mode == QLatin1String("watch")) {
        m_debounce.setSingleShot(true);
        m_debounce.setInterval(300);
        connect(&m_debounce, &QTimer::timeout, this, [this]() {
            watchSources(); // atomic saves replace the file and drop its watch
            emit reloadRequested(QStringLiteral("watch"));
        });
        connect(&m_sourceWatcher, &QFileSystemWatcher::fileChanged, &m_debounce,
                qOverload<>(&QTimer::start));
        connect(&m_sourceWatcher, &QFileSystemWatcher::directoryChanged, &m_debounce,
                qOverload<>(&QTimer::start));
        watchSources();
    }
    qInfo().noquote() << "Live QML from" << m_interceptor.root << "- commands in" << m_dir;
#endif
}

DevReloader::~DevReloader()
{
    if (!m_enabled || !m_ownsChannel)
        return;
    // Only this process's record; a newer instance may have replaced it.
    QFile file(m_dir + QStringLiteral("/instance"));
    if (file.open(QIODevice::ReadOnly)
        && file.readLine().trimmed()
               == "pid " + QByteArray::number(QCoreApplication::applicationPid())) {
        file.close();
        file.remove();
    }
}

void DevReloader::writeInstance()
{
    // tools/dev/reload finds the running app here, however it was started, and restarts it with
    // the same PANBOORU_* environment and arguments (secrets left out). The file's age marks what
    // the running binary was built from.
    QByteArray text = "pid " + QByteArray::number(QCoreApplication::applicationPid()) + '\n';
    const QStringList env = QProcessEnvironment::systemEnvironment().toStringList();
    for (const QString &entry : env) {
        const QString name = entry.section(QLatin1Char('='), 0, 0).toUpper();
        if (!name.startsWith(QLatin1String("PANBOORU_")) || name.contains(QLatin1String("PASSWORD"))
            || name.contains(QLatin1String("TOKEN")) || name.contains(QLatin1String("SECRET"))
            || name.contains(QLatin1String("KEY")) || entry.contains(QLatin1Char('\n')))
            continue;
        text += "env " + entry.toUtf8() + '\n';
    }
    // The QML files compiled into this binary: one added or removed since needs a restart.
    QStringList qml;
    QDirIterator it(QStringLiteral(":") + kModulePrefix + QStringLiteral("qml"),
                    {QStringLiteral("*.qml"), QStringLiteral("*.js")}, QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
        qml << it.next().mid(kModulePrefix.size() + 1);
    qml.sort();
    for (const QString &file : std::as_const(qml))
        text += "qml " + file.toUtf8() + '\n';
    const QStringList args = QCoreApplication::arguments().mid(1);
    for (const QString &arg : args)
        if (!arg.contains(QLatin1Char('\n')))
            text += "arg " + arg.toUtf8() + '\n';
    QSaveFile out(m_dir + QStringLiteral("/instance"));
    if (out.open(QIODevice::WriteOnly)) {
        out.write(text);
        out.commit();
    }
}

void DevReloader::attach(QQmlEngine *engine)
{
    m_errors.clear();
    if (!m_enabled)
        return;
    engine->addUrlInterceptor(&m_interceptor);
    connect(engine, &QQmlEngine::warnings, this,
            [this](const QList<QQmlError> &warnings) { m_errors += warnings; });
}

void DevReloader::report(const QString &id, bool ok)
{
    if (!m_enabled || !m_ownsChannel)
        return;
    QString text = id + (ok ? QStringLiteral(" ok\n") : QStringLiteral(" error\n"));
    for (const QQmlError &e : std::as_const(m_errors))
        text += e.toString() + QLatin1Char('\n');
    QSaveFile out(m_dir + QStringLiteral("/status"));
    if (out.open(QIODevice::WriteOnly)) {
        out.write(text.toUtf8());
        out.commit();
    }
}

void DevReloader::readCommand()
{
    QFile file(m_dir + QStringLiteral("/command"));
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QString line = QString::fromUtf8(file.readAll()).trimmed();
    const QString verb = line.section(QLatin1Char(' '), 0, 0);
    const QString id = line.section(QLatin1Char(' '), 1, 1);
    if (id.isEmpty() || id == m_lastId)
        return;
    m_lastId = id;
    if (verb == QLatin1String("reload"))
        emit reloadRequested(id);
    else if (verb == QLatin1String("quit"))
        emit quitRequested(id);
}

void DevReloader::watchSources()
{
    const QString qmlRoot = m_interceptor.root + QStringLiteral("/qml");
    QStringList paths{qmlRoot};
    QDirIterator it(qmlRoot, {QStringLiteral("*.qml"), QStringLiteral("*.js")},
                    QDir::Files | QDir::AllDirs | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
        paths << it.next();
    const QStringList watched = m_sourceWatcher.files() + m_sourceWatcher.directories();
    QStringList fresh;
    for (const QString &p : std::as_const(paths))
        if (!watched.contains(p))
            fresh << p;
    if (!fresh.isEmpty())
        m_sourceWatcher.addPaths(fresh);
}
