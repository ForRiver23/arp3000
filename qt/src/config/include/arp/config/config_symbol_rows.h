#ifndef ARP_CONFIG_CONFIG_SYMBOL_ROWS_H
#define ARP_CONFIG_CONFIG_SYMBOL_ROWS_H

#include <QString>
#include <QtGlobal>

/*
 * 图元相关三张表的装载行。列名、类型和顺序与 arp/symbols/symbol_tables.h 的同名结构一致。
 * 不直接包含那个头：它里面的 STDEQUIPTYPE 和模型的 STDEQUIPTYPE 同名不同形，
 * 同一个编译单元里包含两者会报重定义。改任一边的字段时两边一起改，并跑 arp_config_load_check。
 */

namespace arp {
namespace config {

/* 图元文件信息。表 SYMBOLFILEINFO，主键 GRAID。 */
struct ConfigSymbolFile {
    qint64 GRAID = 0;
    QString GRANAME;
    QString REMARK;
    qint64 FILEID = 0;
    qint64 GRATYPE = 0;
    qint64 GRPID = 0;
};

/* 符号组。表 SYMBOLGRPINFO，主键 GRPID。 */
struct ConfigSymbolGroup {
    qint64 GRPID = 0;
    QString GRPNAME;
    QString REMARK;
};

/* 符号组策略。表 SYMBOLGRPPOLICYINFO，主键 ID。REMARK 在本库里保存策略编码。 */
struct ConfigSymbolPolicy {
    qint64 ID = 0;
    qint64 GRPID = 0;
    qint64 POLID = 0;
    QString REMARK;
};

} // namespace config
} // namespace arp

#endif
