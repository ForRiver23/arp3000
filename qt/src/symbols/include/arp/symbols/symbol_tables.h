#ifndef ARP_SYMBOLS_SYMBOL_TABLES_H
#define ARP_SYMBOLS_SYMBOL_TABLES_H

#include <QString>
#include <QtGlobal>

// 图符库元数据列定义，与 db/ghlxagc-scada/source/oracle_structure.sql 一致。
// 仅用 SYMBOLFILEINFO、SYMBOLGRPINFO、SYMBOLGRPPOLICYINFO、STDEQUIPTYPE 已有列；不扩展 DDL。
// 数据库导出里没有这些表的数据行，取值以 symbol_kind.h 的种类编号为准。

namespace arp
{

// 图元文件信息。表 SYMBOLFILEINFO。
struct SYMBOLFILEINFO
{
    qint64 GRAID = 0; // NUMBER，不可空，主键。图元标识。
    QString GRANAME; // VARCHAR2(256)，可空。图元名称。
    QString REMARK; // VARCHAR2(256)，可空。备注。
    qint64 FILEID = 0; // NUMBER，可空。图形文件标识（本库阶段不绑文件，缺省 0）。
    qint64 GRATYPE = 0; // NUMBER，可空。图元类型；内置目录中与 STDEQUIPTYPE.EQUIPTYPEID 对齐。
    qint64 GRPID = 0; // NUMBER，可空。所属符号组标识。
};

// 标准设备类型。表 STDEQUIPTYPE。
struct STDEQUIPTYPE
{
    qint64 EQUIPTYPEID = 0; // NUMBER，不可空，主键。设备类型标识。
    QString EQUIPTYPENAME; // VARCHAR2(80)，不可空。设备类型名称。
    QString TAGINFO; // VARCHAR2(80)，可空。标签。
    qint64 ISPRINT = 0; // NUMBER，可空。是否打印。
    qint64 ISDOWNTOKEY = 0; // NUMBER，可空。是否下装到钥匙。
    qint64 ISGENBAYLAYERRULE = 0; // NUMBER，可空。是否生成间隔层规则。
    QString SHORTOFEQUIPTYPECONTRON; // VARCHAR2(31)，可空。设备类型简称。列名保持库中原文。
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
