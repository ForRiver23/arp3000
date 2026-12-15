#include "arp/launcher/config.h"

#include <QDir>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QVariant>

namespace arp {
namespace launcher {
namespace {

const char kGeneralGroup[] = "launcher";
const char kDefaultReadyText[] = "ARP_READY";

// QSettings::IniFormat 会将含未加引号逗号的值解析为 QStringList，直接调 toString() 会得到空串；
// 统一按英文逗号拼回原串，保留 --witness a,b、--hub-a h1,h2 等含逗号参数与路径。
QString variantToText(const QVariant &raw) {
    if (raw.type() == QVariant::StringList) {
        return raw.toStringList().join(QLatin1Char(','));
    }
    return raw.toString();
}

// 读一个整数键。不是整数或超出范围时写进 errors，返回 false。
bool readInt(QSettings *settings, const QString &key, int fallback, int minimum, int maximum,
             const QString &where, int *out, QStringList *errors) {
    const QVariant raw = settings->value(key, fallback);
    const QString text = variantToText(raw);
    bool ok = false;
    const int value = text.trimmed().toInt(&ok);
    if (!ok || value < minimum || value > maximum) {
        errors->append(QStringLiteral("%1: %2 应为 %3 到 %4 的整数，实际为「%5」")
                           .arg(where, key)
                           .arg(minimum)
                           .arg(maximum)
                           .arg(text));
        return false;
    }
    *out = value;
    return true;
}

// 依赖排序（Kahn）。deps 只取 names 里出现的进程。无法排完的进程写进 blocked。
bool topoSort(const QStringList &names, const QMap<QString, QStringList> &deps, QStringList *order,
              QStringList *blocked) {
    QStringList done;
    QStringList pending = names;
    bool progress = true;
    while (progress && !pending.isEmpty()) {
        progress = false;
        for (int i = 0; i < pending.size(); ++i) {
            const QString name = pending.at(i);
            bool ready = true;
            const QStringList &needed = deps.value(name);
            for (int d = 0; d < needed.size(); ++d) {
                if (names.contains(needed.at(d)) && !done.contains(needed.at(d))) {
                    ready = false;
                    break;
                }
            }
            if (ready) {
                done.append(name);
                pending.removeAt(i);
                --i;
                progress = true;
            }
        }
    }
    *order = done;
    *blocked = pending;
    return pending.isEmpty();
}

// 布尔键：true/false、1/0、yes/no、on/off。
bool readBool(QSettings *settings, const QString &key, bool fallback, const QString &where,
              bool *out, QStringList *errors) {
    const QVariant raw =
        settings->value(key, fallback ? QStringLiteral("true") : QStringLiteral("false"));
    const QString rawText = variantToText(raw);
    const QString text = rawText.trimmed().toLower();
    if (text == QStringLiteral("true") || text == QStringLiteral("1") ||
        text == QStringLiteral("yes") || text == QStringLiteral("on")) {
        *out = true;
        return true;
    }
    if (text == QStringLiteral("false") || text == QStringLiteral("0") ||
        text == QStringLiteral("no") || text == QStringLiteral("off")) {
        *out = false;
        return true;
    }
    errors->append(QStringLiteral("%1: %2 应为 true 或 false，实际为「%3」")
                       .arg(where, key, variantToText(settings->value(key))));
    return false;
}

}  // namespace

bool loadConfig(const QString &path, LauncherConfig *config, QStringList *errors) {
    const QFileInfo info(path);
    if (!info.isFile()) {
        errors->append(QStringLiteral("%1: 找不到配置文件").arg(path));
        return false;
    }
    const QString dir = info.absolutePath();
    QSettings settings(info.absoluteFilePath(), QSettings::IniFormat);
    settings.setIniCodec("UTF-8");
    const int errorsBefore = errors->size();

    LauncherConfig result;
    result.logDir = QDir(dir).absoluteFilePath(QStringLiteral("logs"));
    result.stopTimeoutMs = 5000;
    result.backoffBaseMs = 1000;
    result.backoffMaxMs = 60000;
    result.restartWindowMs = 600000;
    result.statusName = QStringLiteral("arp_launcher_status");

    const QString general = QString::fromLatin1(kGeneralGroup);
    settings.beginGroup(general);
    const QString logDir =
        variantToText(settings.value(QStringLiteral("log_dir"), QStringLiteral("logs"))).trimmed();
    if (!logDir.isEmpty()) {
        result.logDir = QDir(dir).absoluteFilePath(logDir);
    }
    // 子进程的工作目录：相对配置文件目录解析，缺省 ".."（conf/ 的上一级，即安装根），
    // 这样配置里的 conf/database.ini 之类相对路径在安装目录里都能找到。
    const QString workDir =
        variantToText(settings.value(QStringLiteral("workdir"), QStringLiteral(".."))).trimmed();
    result.workDir = QDir::cleanPath(
        QDir(dir).absoluteFilePath(workDir.isEmpty() ? QStringLiteral("..") : workDir));
    readInt(&settings, QStringLiteral("stop_timeout_ms"), result.stopTimeoutMs, 1, 600000, general,
            &result.stopTimeoutMs, errors);
    readInt(&settings, QStringLiteral("backoff_base_ms"), result.backoffBaseMs, 1, 3600000, general,
            &result.backoffBaseMs, errors);
    readInt(&settings, QStringLiteral("backoff_max_ms"), result.backoffMaxMs, 1, 3600000, general,
            &result.backoffMaxMs, errors);
    readInt(&settings, QStringLiteral("restart_window_ms"), result.restartWindowMs, 1, 86400000,
            general, &result.restartWindowMs, errors);
    const QString statusName =
        variantToText(settings.value(QStringLiteral("status_name"))).trimmed();
    if (!statusName.isEmpty()) {
        result.statusName = statusName;
    }
    settings.endGroup();

    const QStringList groups = settings.childGroups();
    for (int g = 0; g < groups.size(); ++g) {
        const QString name = groups.at(g);
        if (name == general) {
            continue;
        }
        ProcessSpec spec;
        spec.name = name;
        spec.autostart = true;
        spec.optional = false;
        spec.restartLimit = 3;
        spec.readyMs = 1000;
        spec.readyText = QString::fromLatin1(kDefaultReadyText);

        settings.beginGroup(name);
        spec.program = variantToText(settings.value(QStringLiteral("program"))).trimmed();
        spec.module = variantToText(settings.value(QStringLiteral("module"))).trimmed();
        spec.args = variantToText(settings.value(QStringLiteral("args")))
                        .split(QLatin1Char(' '), Qt::SkipEmptyParts);
        // QSettings 的 IniFormat 会把未加引号的逗号分隔值直接解析成 QStringList；
        // 调用 toStringList() 同时兼容单个依赖和逗号分隔的多个依赖。
        const QStringList rawDepends = settings.value(QStringLiteral("depends")).toStringList();
        for (int r = 0; r < rawDepends.size(); ++r) {
            const QStringList parts =
                rawDepends.at(r).split(QLatin1Char(','), Qt::SkipEmptyParts);
            for (int d = 0; d < parts.size(); ++d) {
                const QString dep = parts.at(d).trimmed();
                if (!dep.isEmpty()) {
                    spec.dependsOn.append(dep);
                }
            }
        }
        readBool(&settings, QStringLiteral("autostart"), true, name, &spec.autostart, errors);
        readBool(&settings, QStringLiteral("optional"), false, name, &spec.optional, errors);
        readInt(&settings, QStringLiteral("restart_limit"), spec.restartLimit, 0, 100, name,
                &spec.restartLimit, errors);
        readInt(&settings, QStringLiteral("ready_ms"), spec.readyMs, 0, 600000, name, &spec.readyMs,
                errors);
        const QString readyText =
            variantToText(settings.value(QStringLiteral("ready_text"))).trimmed();
        if (!readyText.isEmpty()) {
            spec.readyText = readyText;
        }
        settings.endGroup();

        result.processes.append(spec);
    }

    *config = result;
    return errors->size() == errorsBefore;
}

QStringList checkConfig(const LauncherConfig &config, const QStringList &searchDirs,
                        bool checkPrograms) {
    QStringList errors;
    const QRegularExpression validName(QStringLiteral("^[A-Za-z0-9_]+$"));

    if (config.stopTimeoutMs <= 0) {
        errors << QStringLiteral("stop_timeout_ms 应大于 0");
    }
    if (config.backoffBaseMs <= 0) {
        errors << QStringLiteral("backoff_base_ms 应大于 0");
    }
    if (config.backoffMaxMs < config.backoffBaseMs) {
        errors << QStringLiteral("backoff_max_ms 不能小于 backoff_base_ms");
    }
    if (config.restartWindowMs <= 0) {
        errors << QStringLiteral("restart_window_ms 应大于 0");
    }

    QStringList names;
    QMap<QString, const ProcessSpec *> byName;
    for (int i = 0; i < config.processes.size(); ++i) {
        const ProcessSpec &spec = config.processes.at(i);
        if (!validName.match(spec.name).hasMatch()) {
            errors << QStringLiteral("进程名「%1」不合法，只允许字母、数字、下划线").arg(spec.name);
        }
        if (names.contains(spec.name)) {
            errors << QStringLiteral("进程名「%1」重复").arg(spec.name);
            continue;
        }
        names.append(spec.name);
        byName.insert(spec.name, &spec);

        if (spec.restartLimit < 0 || spec.readyMs < 0) {
            errors << QStringLiteral("%1: restart_limit 与 ready_ms 不能为负").arg(spec.name);
        }
        if (!spec.program.isEmpty() && !spec.module.isEmpty()) {
            errors << QStringLiteral("%1: program 与 module 不能同时设置").arg(spec.name);
        }
        if (!spec.autostart) {
            continue;
        }
        if (spec.program.isEmpty() && spec.module.isEmpty()) {
            if (!spec.optional) {
                errors << QStringLiteral("%1: 自启动进程缺少 program 或 module").arg(spec.name);
            }
        } else if (checkPrograms && !spec.optional) {
            if (!spec.module.isEmpty()) {
                if (resolveProgram(serviceHostProgram(), searchDirs).isEmpty()) {
                    errors << QStringLiteral("%1: 找不到服务宿主「%2」")
                                  .arg(spec.name, serviceHostProgram());
                } else if (resolveModule(spec.module, searchDirs).isEmpty()) {
                    errors << QStringLiteral("%1: 找不到服务插件「%2」").arg(spec.name, spec.module);
                }
            } else if (resolveProgram(spec.program, searchDirs).isEmpty()) {
                errors << QStringLiteral("%1: 找不到程序「%2」").arg(spec.name, spec.program);
            }
        }
    }

    QMap<QString, QStringList> deps;
    for (int i = 0; i < config.processes.size(); ++i) {
        const ProcessSpec &spec = config.processes.at(i);
        deps.insert(spec.name, spec.dependsOn);
        for (int d = 0; d < spec.dependsOn.size(); ++d) {
            const QString &dep = spec.dependsOn.at(d);
            if (dep == spec.name) {
                errors << QStringLiteral("%1: 不能依赖自己").arg(spec.name);
            } else if (!byName.contains(dep)) {
                errors << QStringLiteral("%1: 依赖的进程「%2」不存在").arg(spec.name, dep);
            } else if (spec.autostart && !byName.value(dep)->autostart) {
                errors << QStringLiteral("%1: 自启动进程不能依赖不自动启动的「%2」")
                              .arg(spec.name, dep);
            }
        }
    }

    QStringList order;
    QStringList blocked;
    if (!topoSort(names, deps, &order, &blocked)) {
        errors << QStringLiteral("依赖有环，无法排序的进程：%1")
                      .arg(blocked.join(QStringLiteral(", ")));
    }
    return errors;
}

bool startOrder(const LauncherConfig &config, QStringList *order, QString *cycle) {
    QStringList names;
    QMap<QString, QStringList> deps;
    for (int i = 0; i < config.processes.size(); ++i) {
        const ProcessSpec &spec = config.processes.at(i);
        if (spec.autostart) {
            names.append(spec.name);
            deps.insert(spec.name, spec.dependsOn);
        }
    }
    QStringList blocked;
    const bool ok = topoSort(names, deps, order, &blocked);
    if (!ok && cycle != nullptr) {
        *cycle = blocked.join(QStringLiteral(", "));
    }
    return ok;
}

QString resolveProgram(const QString &program, const QStringList &searchDirs) {
    if (program.isEmpty()) {
        return QString();
    }
    const QFileInfo direct(program);
    if (direct.isAbsolute()) {
        return direct.isFile() ? direct.absoluteFilePath() : QString();
    }
    for (int i = 0; i < searchDirs.size(); ++i) {
        const QString found =
            QStandardPaths::findExecutable(program, QStringList(searchDirs.at(i)));
        if (!found.isEmpty()) {
            return found;
        }
    }
    return QStandardPaths::findExecutable(program);
}

QString serviceHostProgram() { return QStringLiteral("arp_service"); }

QString resolveModule(const QString &module, const QStringList &searchDirs) {
    if (module.isEmpty()) {
        return QString();
    }
    const QFileInfo direct(module);
    if (direct.isAbsolute() || module.contains(QLatin1Char('/')) ||
        module.contains(QLatin1Char('\\'))) {
        return direct.isFile() ? direct.absoluteFilePath() : QString();
    }
    QStringList names;
#if defined(Q_OS_WIN)
    names << (module + QStringLiteral(".dll")) << module;
#elif defined(Q_OS_MAC)
    names << (QStringLiteral("lib") + module + QStringLiteral(".dylib"))
          << (module + QStringLiteral(".dylib")) << module;
#else
    names << (QStringLiteral("lib") + module + QStringLiteral(".so"))
          << (module + QStringLiteral(".so")) << module;
#endif
    for (int i = 0; i < searchDirs.size(); ++i) {
        const QDir base(searchDirs.at(i));
        const QStringList subDirs = QStringList()
                                    << base.filePath(QStringLiteral("modules")) << base.path();
        for (int s = 0; s < subDirs.size(); ++s) {
            const QDir dir(subDirs.at(s));
            for (int n = 0; n < names.size(); ++n) {
                const QFileInfo candidate(dir.filePath(names.at(n)));
                if (candidate.isFile()) {
                    return candidate.absoluteFilePath();
                }
            }
        }
    }
    return QString();
}

}  // namespace launcher
}  // namespace arp
