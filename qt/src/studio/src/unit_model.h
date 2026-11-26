#ifndef ARP_STUDIO_UNIT_MODEL_H
#define ARP_STUDIO_UNIT_MODEL_H

#include "arp/studio/export.h"

#include "arp/studio/studio_store.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace studio {

/*
 * 二次设备模板：CFGUNITMODEL 的一行，加上以模板名（UNITMODELNAME）为表名的点表。
 * 模板文件是 UTF-8 文本，格式见 qt/src/studio/README.md「二次设备模板文件」：
 *   # arp_studio unit model 1
 *   [CFGUNITMODEL]   一行列名、一行取值（CSV）
 *   [POINTS]         一行列名、每个点一行（CSV）
 * 列名都是原列名，导入时按列名对位，不认识的列报错。
 */
struct UnitModelFile {
    RecordRow model;
    QVector<RecordRow> points;
};

/* 从 SCL <Communication>/<SubNetwork>/<ConnectedAP> 提取的 61850 装置网络参数。 */
struct IcdNetworkInfo {
    QString ipA;
    QString subnetA;
    QString gatewayA;
    int portA = 102;
    QString ipB;
    QString subnetB;
    QString gatewayB;
    int portB = 102;
    bool doubleNet = false;
    QString apTitle;
    QString aeQualifier;
    QString psel;
    QString ssel;
    QString tsel;
};

/* 从 .icd / .cid / .scd 解析出的二次设备模板：CFGUNITMODEL 行、原始文件字节、
 * 控制块（LD/RCB/SGCB/GOCB）、通信网络参数及 147 列分类点表。 */
struct IcdUnitModel {
    /* 文件里的 IED 名（CID 是装置自己的名字，ICD 一般是 TEMPLATE）。 */
    QString iedName;
    RecordRow model;
    QByteArray rawBytes;
    QStringList logicalDevices;
    QVector<StudioStore::IcdRcbRecord> rcbs;
    QVector<StudioStore::IcdSgcbRecord> sgcbs;
    QVector<StudioStore::IcdGocbRecord> gocbs;
    IcdNetworkInfo network;
    QVector<RecordRow> points;
};

ARP_STUDIO_CORE_EXPORT bool isIcdFilePath(const QString &path);
/* 按 UTF-8 字节上限安全截断字符串，保证不切半个多字节字符、不触发 Oracle/达梦 ORA-12899。 */
ARP_STUDIO_CORE_EXPORT QString clipUtf8Bytes(const QString &text, int maxBytes);
/* 将模板 MMS 路径/数据集名前导的 templateIed（CFGUNITMODEL.SERVERNAME61850）替换为装置实例
 * IEDNAME。 */
ARP_STUDIO_CORE_EXPORT QString replaceMmsIedPrefix(const QString &mmsRef, const QString &templateIed,
                            const QString &unitIed);
/* 列出 SCL/SCD 文件中全部 <IED name="..."> 名称（轻量流式扫描）。 */
ARP_STUDIO_CORE_EXPORT bool listSclIeds(const QByteArray &bytes, QStringList *iedNames, QString *error);
/* 仅提取指定 IED（空串取首个）的 <Communication> A/B 网参数。 */
ARP_STUDIO_CORE_EXPORT bool readIcdNetworkInfo(const QByteArray &bytes, IcdNetworkInfo *out,
                        const QString &targetIedName = QString(), QString *error = nullptr);
ARP_STUDIO_CORE_EXPORT bool writeUnitModelFile(const QString &path, const RecordRow &model,
                        const QVector<RecordRow> &points, QString *error);
ARP_STUDIO_CORE_EXPORT bool readUnitModelFile(const QString &path, UnitModelFile *out, QString *error);
ARP_STUDIO_CORE_EXPORT bool readIcdUnitModelBytes(const QByteArray &bytes, const QString &fallbackName, IcdUnitModel *out,
                           QString *error, const QString &targetIedName = QString());
ARP_STUDIO_CORE_EXPORT bool readIcdUnitModelFile(const QString &path, IcdUnitModel *out, QString *error,
                          const QString &targetIedName = QString());

/* 一张四遥点表要新增的行。 */
struct GeneratedPoints {
    QString table;
    QVector<RecordRow> rows;
    /* 与 rows 同序：模板里的点号、测点原名（不带前缀）、MMS 变量名（从 ICD/CID 来的模板才有）。 */
    QStringList pointNos;
    QStringList baseNames;
    QStringList mmsNames;
};

/* 点描述的缺省前缀：装置属于间隔时是间隔名称（CFGBAY.BAYNAME，NS3000 的信号导入就这样带），
 * 不属于间隔的公用装置用装置名称。unit 里给 BAYID、UNITNAME。 */
ARP_STUDIO_CORE_EXPORT QString unitPointPrefix(const StudioStore *store, const QHash<QString, QString> &unit);
/* 前缀接在测点名前面，中间空一格；测点名已经以前缀开头时不再重复。 */
ARP_STUDIO_CORE_EXPORT QString prefixedPointName(const QString &prefix, const QString &baseName);

/*
 * 在新装置下按模板生成四遥点。prefix 为空串时不加前缀，为 null（缺省）时按 unitPointPrefix 取。
 * 模板点表的一行是一个点号（ID），某类点的类型列不空就生成该类的一个点：
 * YCTYPE → RTANALOG、YXTYPE → RTDIGITAL、YKTYPE → RTCONTROL、YSTYPE → ARPSET、YMTYPE → RTPOWER。
 * 点号写 POINTID；unit 里给 UNITID、UNITNAME、SITEID、BAYID、UNITMODELID、NODEALIAID。
 * 这套对应关系按列名推断，记在 README 的「推断」里。
 */
ARP_STUDIO_CORE_EXPORT QList<GeneratedPoints> generateUnitPoints(const StudioStore *store,
                                          const QVector<RecordRow> &templatePoints,
                                          const QHash<QString, QString> &unit,
                                          const QString &prefix = QString());

/*
 * 模板点表按点的种类分页签。模板点表是一张宽表（unitModelPointTable 的 147 列），一行是一个点号 ID，
 * 同一行可以同时定义几类点，各类点占各自前缀的一组列。keyColumns 里任一列不空，这一行就有该类的点。
 * 「五遥配置」一页列遥测、遥信、遥控、遥调（遥设）、遥脉五类，判断列与 generateUnitPoints 相同，列的正是
 * 按模板生成的点。各类列的归属按列名前缀整理，记在 README「推断」里。谐波系数、保留参数不在点表里
 * （在模板记录 CFGUNITMODEL 上），由模板页另列。
 */
struct ModelPointKind {
    /* 对象名用的短名，ASCII。 */
    QString id;
    QString title;
    QStringList keyColumns;
    /* 总是列出的列，第一列是点号 ID。 */
    QStringList columns;
    /* 有内容才列出的列：61850 映射、扩展信息这类多数装置不填的列。 */
    QStringList optionalColumns;
};

ARP_STUDIO_CORE_EXPORT QVector<ModelPointKind> modelPointKinds();

/* 模板点表里属于 kind 的行号（rows 的下标），按 rows 的顺序。 */
ARP_STUDIO_CORE_EXPORT QList<int> modelPointRows(const ModelPointKind &kind, const QVector<RecordRow> &rows);

/* kind 在这些行里要列出的列：columns 全部，加上 optionalColumns 里至少一行有内容的列。 */
ARP_STUDIO_CORE_EXPORT QStringList modelPointColumns(const ModelPointKind &kind, const QVector<RecordRow> &rows,
                              const QList<int> &lines);

}  // namespace studio
}  // namespace arp

#endif
