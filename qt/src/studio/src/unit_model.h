#ifndef ARP_STUDIO_UNIT_MODEL_H
#define ARP_STUDIO_UNIT_MODEL_H

#include "arp/studio/studio_store.h"

#include <QHash>
#include <QList>
#include <QString>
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

bool writeUnitModelFile(const QString &path, const RecordRow &model,
                        const QVector<RecordRow> &points, QString *error);
bool readUnitModelFile(const QString &path, UnitModelFile *out, QString *error);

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

}  // namespace studio
}  // namespace arp

#endif
