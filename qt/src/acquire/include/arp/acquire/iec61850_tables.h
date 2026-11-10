#ifndef ARP_ACQUIRE_IEC61850_TABLES_H
#define ARP_ACQUIRE_IEC61850_TABLES_H

#include <QtGlobal>
#include <QString>

namespace arp {
namespace acquire {

// 61850 配置表。成员名与 oracle_structure.sql 的列名一致。
// 主键列按约束视为非空。空文本、无效时间和空二进制表示可空列的缺省状态。
// 只建表结构，不建立 IED 或逻辑节点类。

// 61850 逻辑设备引用。
struct LDTABLE61850
{
    qint64 ID = 0; // 记录标识，非空，主键
    qint64 MODELID = 0; // 型号标识，非空
    QString LDREF; // 逻辑设备引用，非空
};

// 61850 报告控制块。
struct RCBTABLE61850
{
    qint64 ID = 0; // 记录标识，非空，主键
    qint64 MODELID = 0; // 型号标识，非空
    QString LDNAME; // 逻辑设备名称，非空
    QString RCBNAME; // 报告控制块名称，非空
    QString DATASETNAME; // 数据集名称，非空
};

// 61850 GOOSE 控制块。
struct GOCBTABLE61850
{
    qint64 ID = 0; // 记录标识，非空，主键
    qint64 MODELID = 0; // 型号标识，非空
    QString LDNAME; // 逻辑设备名称，非空
    QString GOCBNAME; // GOOSE 控制块名称，非空
    QString DATASETNAME; // 数据集名称，非空
    QString APPID; // 应用标识，非空
};

// 61850 定值组控制块。
struct SGCBTABLE61850
{
    qint64 ID = 0; // 记录标识，非空，主键
    qint64 DEVICEID = 0; // 装置标识，非空
    QString LDNAME; // 逻辑设备名称，非空
    QString SGCBNAME; // 定值组控制块名称，非空
    qint64 MODELID = 0; // 型号标识，非空
};

// 61850 变量关联。
struct VARASSOCTABLE61850
{
    qint64 ID = 0; // 记录标识，非空，主键
    qint64 SCADALINKID = 0; // 监控侧关联标识，非空
    qint64 DEVICEID = 0; // 装置标识，非空
    qint64 MODELID = 0; // 型号标识，非空
    qint64 APPDATATYPE = 0; // 应用数据类型，非空
    QString MMSVARNAME; // MMS 变量名，非空
    qint64 MMSDATATYPE = 0; // MMS 数据类型，非空
    QString DATASETNAME; // 数据集名称，非空
    QString MMSLEVEL; // MMS 层级，非空
};

// 61850 事件关联。
struct SOEASSOCTABLE61850
{
    qint64 ID = 0; // 记录标识，非空，主键
    qint64 SCADALINKID = 0; // 监控侧关联标识，非空
    qint64 DEVICEID = 0; // 装置标识，非空
    qint64 MODELID = 0; // 型号标识，非空
    QString DATASETNAME; // 数据集名称，非空
    qint64 STATEIDX = 0; // 状态序号，非空，缺省 0
    QString STVALLEVEL; // 状态值层级，非空
    QString QLEVEL; // 品质层级，非空
    QString TLEVEL; // 时标层级，非空
};

} // namespace acquire
} // namespace arp

#endif
