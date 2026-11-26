#include "arp/core/service_launch.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace arp {
namespace core {
namespace {

const char kHostName[] = "arp_service";

QString findHostInDir(const QString &dirPath) {
    if (dirPath.isEmpty()) {
        return QString();
    }
    return QStandardPaths::findExecutable(QString::fromLatin1(kHostName), QStringList(dirPath));
}

}  // namespace

bool isServiceModulePath(const QString &path) {
    const QString lower = path.toLower();
    return lower.endsWith(QStringLiteral(".dll")) || lower.endsWith(QStringLiteral(".so")) ||
           lower.endsWith(QStringLiteral(".dylib"));
}

QString logicalServiceName(const QString &modulePathOrName) {
    QString name = QFileInfo(modulePathOrName).completeBaseName();
    if (name.startsWith(QStringLiteral("lib")) && name.size() > 3) {
        const QString stripped = name.mid(3);
        if (stripped.startsWith(QStringLiteral("arp_"))) {
            name = stripped;
        }
    }
    const QString modPrefix = QStringLiteral("arp_mod_");
    if (name.startsWith(modPrefix) && name.size() > modPrefix.size()) {
        name = QStringLiteral("arp_") + name.mid(modPrefix.size());
    }
    return name;
}

QString findServiceHostFor(const QString &modulePath) {
    const QFileInfo info(modulePath);
    const QDir dir = info.absoluteDir();
    // 典型布局：bin/modules/arp_mod_xxx.dll，宿主在上一级 bin/arp_service.exe。
    QString found = findHostInDir(dir.absoluteFilePath(QStringLiteral("..")));
    if (!found.isEmpty()) {
        return found;
    }
    found = findHostInDir(dir.absolutePath());
    if (!found.isEmpty()) {
        return found;
    }
    if (QCoreApplication::instance() != nullptr) {
        found = findHostInDir(QCoreApplication::applicationDirPath());
        if (!found.isEmpty()) {
            return found;
        }
    }
    return QStandardPaths::findExecutable(QString::fromLatin1(kHostName));
}

void resolveServiceLaunch(const QString &target, const QStringList &args, QString *program,
                          QStringList *launchArgs) {
    if (program == nullptr || launchArgs == nullptr) {
        return;
    }
    if (!isServiceModulePath(target)) {
        *program = target;
        *launchArgs = args;
        return;
    }
    const QString host = findServiceHostFor(target);
    *program = host.isEmpty() ? QString::fromLatin1(kHostName) : host;
    QStringList full;
    full << QStringLiteral("--module") << target;
    const QString logical = logicalServiceName(target);
    if (!logical.isEmpty()) {
        full << QStringLiteral("--name") << logical;
    }
    full << QStringLiteral("--");
    full += args;
    *launchArgs = full;
}

}  // namespace core
}  // namespace arp
