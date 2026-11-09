#ifndef ARP_DBCFG_CONNECTION_INI_H
#define ARP_DBCFG_CONNECTION_INI_H

#include "dbcfg_backend.h"

namespace arp {
namespace dbcfg {

enum ConnectionIniStatus {
    ConnectionIniOk = 0,
    ConnectionIniMissing = 1,
    ConnectionIniInvalid = 2
};

const char *passwordEnvName();
bool isKnownDriver(const QString &driver);
QString defaultLibraryForDriver(const QString &driver);
DbConnectionFields defaultConnectionFields();
bool validateConnectionFields(const DbConnectionFields &fields, QString *errorMessage);
ConnectionIniStatus readConnectionIni(const QString &path,
                                      DbConnectionFields *fields,
                                      QString *errorMessage);
bool writeConnectionIni(const QString &path,
                        const DbConnectionFields &fields,
                        QString *errorMessage);

} // namespace dbcfg
} // namespace arp

#endif
