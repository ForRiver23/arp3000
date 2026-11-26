#include "process_guard.h"

#include "arp/launcher/launcher.h"
#include "arp/launcher/status_server.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

namespace arp {
namespace client {

namespace {

const int kProbeTimeoutMs = 500;

#if defined(Q_OS_WIN)
const Qt::CaseSensitivity kPathCase = Qt::CaseInsensitive;
#else
const Qt::CaseSensitivity kPathCase = Qt::CaseSensitive;
#endif

QString canonicalPath(const QString &path)
{
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

/* launcher.ini 原本由 arp_launcher 读，里面把任务栏（arp_client）也列为受管进程。任务栏自己就是守护者，
 * 这一项不拉起，否则会再启动一个任务栏。 */
void dropSelf(launcher::LauncherConfig *config, const QStringList &searchDirs)
{
    const QString self = canonicalPath(QCoreApplication::applicationFilePath());
    QStringList dropped;
    QList<launcher::ProcessSpec> kept;
    for (int i = 0; i < config->processes.size(); ++i) {
        const launcher::ProcessSpec &spec = config->processes.at(i);
        const QString program =
            spec.module.isEmpty() ? launcher::resolveProgram(spec.program, searchDirs) : QString();
        if (!program.isEmpty() && QString::compare(canonicalPath(program), self, kPathCase) == 0) {
            dropped << spec.name;
        } else {
            kept << spec;
        }
    }
    for (int i = 0; i < kept.size(); ++i) {
        for (int k = 0; k < dropped.size(); ++k) {
            kept[i].dependsOn.removeAll(dropped.at(k));
        }
    }
    config->processes = kept;
}

} // namespace

ProcessGuard::ProcessGuard(QObject *parent)
    : QObject(parent),
      m_seenEvents(0)
{
}

ProcessGuard::~ProcessGuard()
{
    stop();
}

QString ProcessGuard::defaultConfigPath()
{
    const QDir bin(QCoreApplication::applicationDirPath());
    return QDir::cleanPath(bin.absoluteFilePath(QStringLiteral("../conf/launcher.ini")));
}

bool ProcessGuard::start(const QString &configPath, QString *error)
{
    stop();
    const QStringList searchDirs(QCoreApplication::applicationDirPath());
    launcher::LauncherConfig config;
    QStringList problems;
    launcher::loadConfig(configPath, &config, &problems);
    if (problems.isEmpty()) {
        dropSelf(&config, searchDirs);
        problems = launcher::checkConfig(config, searchDirs, true);
    }
    if (!problems.isEmpty()) {
        *error = problems.join(tr("；"));
        return false;
    }
    QStringList lines;
    QString probeError;
    if (launcher::readStatus(config.statusName, kProbeTimeoutMs, &lines, &probeError)) {
        return true;
    }

    m_config = config;
    m_searchDirs = searchDirs;
    m_launcher.reset(new launcher::Launcher(config, searchDirs));
    m_status.reset(new launcher::StatusServer(m_launcher.get()));
    QString listenError;
    if (!m_status->listen(config.statusName, &listenError)) {
        *error = tr("无法监听状态套接字 %1：%2").arg(config.statusName, listenError);
        stop();
        return false;
    }
    connect(m_launcher.get(), &launcher::Launcher::stateChanged, this, &ProcessGuard::onStateChanged);
    if (!m_launcher->start(error)) {
        stop();
        return false;
    }
    return true;
}

void ProcessGuard::stop()
{
    m_status.reset();
    if (m_launcher) {
        disconnect(m_launcher.get(), nullptr, this, nullptr);
        m_launcher->stopAll();
        m_launcher.reset();
    }
    m_seenEvents = 0;
}

bool ProcessGuard::isGuarding() const
{
    return m_launcher != nullptr;
}

QStringList ProcessGuard::processNames() const
{
    QStringList names;
    for (int i = 0; i < m_config.processes.size(); ++i) {
        names << m_config.processes.at(i).name;
    }
    return names;
}

void ProcessGuard::onStateChanged()
{
    const QStringList events = m_launcher->events();
    for (int i = m_seenEvents; i < events.size(); ++i) {
        const QString text = faultText(events.at(i));
        if (!text.isEmpty()) {
            emit processFault(text);
        }
    }
    m_seenEvents = events.size();
}

/* 引擎的事件是「动作 进程名 [其他]」（launcher.h）。只有异常才进信息区，启动、就绪、停止不报。 */
QString ProcessGuard::faultText(const QString &event) const
{
    const QString action = event.section(QLatin1Char(' '), 0, 0);
    const QString name = event.section(QLatin1Char(' '), 1, 1);
    if (action == QLatin1String("restart")) {
        return tr("后台进程 %1 异常退出，正在重启").arg(name);
    }
    if (action == QLatin1String("failed")) {
        return tr("后台进程 %1 故障，已停止拉起：%2").arg(name, reasonOf(name));
    }
    if (action == QLatin1String("blocked")) {
        // 可选程序没装是预期的，不算故障。
        for (int i = 0; i < m_config.processes.size(); ++i) {
            const launcher::ProcessSpec &spec = m_config.processes.at(i);
            const bool missing =
                !spec.module.isEmpty()
                    ? (launcher::resolveProgram(launcher::serviceHostProgram(), m_searchDirs).isEmpty() ||
                       launcher::resolveModule(spec.module, m_searchDirs).isEmpty())
                    : launcher::resolveProgram(spec.program, m_searchDirs).isEmpty();
            if (spec.name == name && spec.optional && missing) {
                return QString();
            }
        }
        return tr("后台进程 %1 未启动：%2").arg(name, event.section(QLatin1Char(' '), 2));
    }
    return QString();
}

/* 状态行以制表符分隔，最后一列是原因。 */
QString ProcessGuard::reasonOf(const QString &name) const
{
    const QStringList lines = m_launcher->statusLines();
    for (int i = 0; i < lines.size(); ++i) {
        const QStringList fields = lines.at(i).split(QLatin1Char('\t'));
        if (fields.value(0) == name) {
            return fields.last();
        }
    }
    return QString();
}

} // namespace client
} // namespace arp
