#ifndef ARP_IMPORT_VERSION_SYNC_H
#define ARP_IMPORT_VERSION_SYNC_H

#include <QString>

namespace arp {
namespace import {

/* 对齐 DBMODIFYVERSION / CFGMODIFYINDEXLOG 概念；不连库，仅递增本地版本号。 */
class ImportVersionSync {
public:
    ImportVersionSync();

    qint64 currentVersion() const;
    qint64 bumpForImport(const QString &reason);
    QString lastReason() const;

private:
    qint64 m_version;
    QString m_lastReason;
};

} // namespace import
} // namespace arp

#endif
