#ifndef ARP_SYMBOLS_SYMBOL_TABLES_H
#define ARP_SYMBOLS_SYMBOL_TABLES_H

#include <QString>
#include <QtGlobal>

// 图符库元数据列定义，与 db/ghlxagc-scada/source/oracle_structure.sql 一致。
// 仅用 SYMBOLFILEINFO、SYMBOLGRPINFO、SYMBOLGRPPOLICYINFO 已有列；不扩展 DDL。

namespace arp
{

// 图元文件信息。表 SYMBOLFILEINFO。
struct SYMBOLFILEINFO
{
    qint64 GRAID = 0; // NUMBER，不可空，主键。图元标识。
    QString GRANAME; // VARCHAR2(256)，可空。图元名称。
    QString REMARK; // VARCHAR2(256)，可空。备注。
    qint64 FILEID = 0; // NUMBER，可空。图形文件标识（本库阶段不绑文件，缺省 0）。
    qint64 GRATYPE = 0; // NUMBER，可空。图元类型；内置目录中与 EQUIPTYPE 对齐。
    qint64 GRPID = 0; // NUMBER，可空。所属符号组标识。
};

// 符号组。表 SYMBOLGRPINFO。
struct SYMBOLGRPINFO
{
    qint64 GRPID = 0; // NUMBER，不可空，主键。符号组标识。
    QString GRPNAME; // VARCHAR2(256)，可空。组名称。
    QString REMARK; // VARCHAR2(256)，可空。备注。
};

// 符号组策略。表 SYMBOLGRPPOLICYINFO。
struct SYMBOLGRPPOLICYINFO
{
    qint64 ID = 0; // NUMBER，不可空，主键。
    qint64 GRPID = 0; // NUMBER，可空。符号组标识。
    qint64 POLID = 0; // NUMBER，可空。策略标识。
    QString REMARK; // VARCHAR2(256)，可空。备注。
};

} // namespace arp

#endif
