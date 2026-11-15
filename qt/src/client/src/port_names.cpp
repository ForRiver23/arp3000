#include "port_names.h"

#include "arp/db/database.h"
#include "arp/proto_page/port_directory.h"

#include <QCoreApplication>
#include <QHash>
#include <QList>

namespace arp {

bool loadPortNames(db::Database *db, proto_page::PortTable *table, QString *error) {
    if (db == nullptr || !db->isOpen()) {
        if (error != nullptr) {
            *error = QCoreApplication::translate("arp::PortNames", "配置库没有打开");
        }
        return false;
    }
    QList<DbRow> protocols;
    if (!db->queryRows(QStringLiteral("SELECT \"PROTOCOLID\", \"PROTOCOLNAME\" FROM \"PROTOCOLS\""),
                       QList<DbParam>(), &protocols, error)) {
        return false;
    }
    QHash<qint64, QString> protocolNames;
    for (int i = 0; i < protocols.size(); ++i) {
        const DbRow &row = protocols.at(i);
        if (row.size() >= 2 && !row.at(0).isNull()) {
            protocolNames.insert(row.at(0).text().toLongLong(), row.at(1).text().trimmed());
        }
    }
    QList<DbRow> ports;
    if (!db->queryRows(QStringLiteral("SELECT \"PORTID\", \"PORTNAME\", \"PORTPROTOCOLID\" "
                                      "FROM \"CFGCOMMPORT\" ORDER BY \"PORTID\""),
                       QList<DbParam>(), &ports, error)) {
        return false;
    }
    table->clear();
    for (int i = 0; i < ports.size(); ++i) {
        const DbRow &row = ports.at(i);
        if (row.size() < 3 || row.at(0).isNull()) {
            continue;
        }
        proto_page::PortInfo info;
        info.name = row.at(1).text().trimmed();
        info.protocolName = protocolNames.value(row.at(2).text().toLongLong());
        table->setPort(row.at(0).text().toLongLong(), info);
    }
    return true;
}

}  // namespace arp
