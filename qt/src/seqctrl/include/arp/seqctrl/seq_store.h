#ifndef ARP_SEQCTRL_SEQ_STORE_H
#define ARP_SEQCTRL_SEQ_STORE_H

#include "arp/seqctrl/seq_types.h"

#include <QtCore/QString>
#include <QtCore/QVector>

namespace arp {

namespace db {
class Database;
}  // namespace db

namespace seqctrl {

// 顺控与 IEC 61850 定值区持久化访问层（严守零新表、零新列）：
//   - 加载 SEQDEVSTATUSGROUP / SEQDEVSTATUS / SEQCTRLTICKET / SEQCTRLTICKETITEM /
//     RTSCRIPTEXPRESSINFO / SGCBTABLE61850 / RTCONTROL / ARPSET / RTDIGITAL / RTUNITINFO 等既有表；
//   - 静态校验全部顺控票（公式语法、点表引用、定值区号与 61850 SGCB 引用合法性）；
//   - 写入 HTRLYSETTINGLOG（单列推进 HTLOCALID.RELAYSETTINGID）与 HTVQCLOG（单列推进
//   HTLOCALID.VQCID）。
class SeqStore {
public:
    static bool loadCatalog(db::Database *db, SeqCatalog *out, QString *error);

    static bool validateCatalog(const SeqCatalog &catalog, QVector<SeqValidationIssue> *issues);

    static bool appendRelaySettingLog(db::Database *db, const RelaySettingLogEntry &entry,
                                      QString *error);

    static bool appendAuditLogs(db::Database *db, const QVector<SeqAuditLogEntry> &entries,
                                QString *error);
};

}  // namespace seqctrl
}  // namespace arp

#endif  // ARP_SEQCTRL_SEQ_STORE_H
