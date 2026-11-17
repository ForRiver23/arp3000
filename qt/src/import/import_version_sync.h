#ifndef ARP_IMPORT_VERSION_SYNC_H
#define ARP_IMPORT_VERSION_SYNC_H

#include <QString>

namespace arp {
namespace import {

/* 导入完成后的配置版本。接了真实库时是统一提交入口在库里记下的版本号（recordVersion）；
 * 内存假库（演示、自检）没有版本记录，只递增本地号（bumpForImport）。 */
class ImportVersionSync {
public:
    ImportVersionSync();

    qint64 currentVersion() const;
    qint64 bumpForImport(const QString &reason);
    void recordVersion(qint64 version, const QString &reason);
    QString lastReason() const;

private:
    qint64 m_version;
    QString m_lastReason;
};

} // namespace import
} // namespace arp

#endif
