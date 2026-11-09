#ifndef ARP_CANVAS_SYMBOL_POLICY_RECORDS_H
#define ARP_CANVAS_SYMBOL_POLICY_RECORDS_H

// SYMBOLGRPINFO、SYMBOLGRPPOLICYINFO 已有列（oracle_structure.sql）。

#include <QString>
#include <QtGlobal>

namespace arp {
namespace canvas {

struct SymbolGrpInfoRow {
    qint64 GRPID = 0;
    QString GRPNAME;
    QString REMARK;
};

struct SymbolGrpPolicyInfoRow {
    qint64 ID = 0;
    qint64 GRPID = 0;
    qint64 POLID = 0;
    QString REMARK;
};

struct SymbolFileInfoRow {
    qint64 GRAID = 0;
    QString GRANAME;
    QString REMARK;
    qint64 FILEID = 0;
    qint64 GRATYPE = 0;
    qint64 GRPID = 0;
};

} // namespace canvas
} // namespace arp

#endif
