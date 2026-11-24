#ifndef ARP_STUDIO_UNIT_MODEL_H
#define ARP_STUDIO_UNIT_MODEL_H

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

/* IEC 61850 VARASSOCTABLE61850 的一条变量关联。 */
struct IcdVarAssoc {
    int appDataType;
    QString mmsVarName;
    int mmsDataType;
    QString dataSetName;
    QString mmsLevel;
};

/* 从 .icd / .cid 解析出的二次设备模板：CFGUNITMODEL 行、原始文件字节、LD 与变量关联及分类点表。 */
struct IcdUnitModel {
    RecordRow model;
    QByteArray rawBytes;
    QStringList logicalDevices;
    QVector<IcdVarAssoc> varAssocs;
    QVector<RecordRow> points;
};

bool isIcdFilePath(const QString &path);
bool writeUnitModelFile(const QString &path, const RecordRow &model,
                        const QVector<RecordRow> &points, QString *error);
bool readUnitModelFile(const QString &path, UnitModelFile *out, QString *error);
bool readIcdUnitModelBytes(const QByteArray &bytes, const QString &fallbackName, IcdUnitModel *out,
                           QString *error);
bool readIcdUnitModelFile(const QString &path, IcdUnitModel *out, QString *error);

/* 一张四遥点表要新增的行。 */
struct GeneratedPoints {
    QString table;
    QVector<RecordRow> rows;
};

/*
 * 在新装置下按模板生成四遥点。模板点表的一行是一个点号（ID），某类点的类型列不空就生成该类的一个点：
 * YCTYPE → RTANALOG、YXTYPE → RTDIGITAL、YKTYPE → RTCONTROL、YSTYPE → ARPSET、YMTYPE → RTPOWER。
 * 点号写 POINTID；unit 里给 UNITID、UNITNAME、SITEID、BAYID、UNITMODELID、NODEALIAID。
 * 这套对应关系按列名推断，记在 README 的「推断」里。
 */
QList<GeneratedPoints> generateUnitPoints(const StudioStore *store,
                                          const QVector<RecordRow> &templatePoints,
                                          const QHash<QString, QString> &unit);

/*
 * 模板点表按点的种类分页签。模板点表是一张宽表（unitModelPointTable 的 147 列），一行是一个点号 ID，
 * 同一行可以同时定义几类点，各类点占各自前缀的一组列。keyColumns 里任一列不空，这一行就有该类的点。
 * 遥测、遥信、遥控、遥调（遥设）、遥脉的判断列与 generateUnitPoints 相同，页签里列的正是按模板生成的点。
 * 各类列的归属按列名前缀整理，记在 README「推断」里；没有对应列的种类（谐波系数、保留参数）不列。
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

QVector<ModelPointKind> modelPointKinds();

/* 模板点表里属于 kind 的行号（rows 的下标），按 rows 的顺序。 */
QList<int> modelPointRows(const ModelPointKind &kind, const QVector<RecordRow> &rows);

/* kind 在这些行里要列出的列：columns 全部，加上 optionalColumns 里至少一行有内容的列。 */
QStringList modelPointColumns(const ModelPointKind &kind, const QVector<RecordRow> &rows,
                              const QList<int> &lines);

}  // namespace studio
}  // namespace arp

#endif
