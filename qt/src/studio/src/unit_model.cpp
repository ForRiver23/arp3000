#include "unit_model.h"

#include "arp/studio/schema.h"
#include "csv_text.h"
#include "studio_ui.h"

#include <QFile>
#include <QSaveFile>
#include <QStringList>
#include <QTextStream>

namespace arp {
namespace studio {

namespace {

const char kFileHeader[] = "# arp_studio unit model 1";
const char kModelSection[] = "[CFGUNITMODEL]";
const char kPointSection[] = "[POINTS]";

void setError(QString *error, const QString &text) {
    if (error != nullptr) {
        *error = text;
    }
}

QStringList columnNames(const TableDef &def) {
    QStringList names;
    for (int i = 0; i < def.columns.size(); ++i) {
        names.append(def.columns.at(i).name);
    }
    return names;
}

/* 按文件里的列名把一行对到表结构上。 */
bool mapRow(const TableDef &def, const QStringList &header, const QStringList &fields, int lineNo,
            RecordRow *row, QString *error) {
    if (fields.size() != header.size()) {
        setError(error, StudioUi::tr("第 %1 行有 %2 个字段，列名有 %3 个")
                            .arg(lineNo).arg(fields.size()).arg(header.size()));
        return false;
    }
    row->fill(QString(), def.columns.size());
    for (int i = 0; i < header.size(); ++i) {
        const int column = def.indexOf(header.at(i));
        if (column < 0) {
            setError(error, StudioUi::tr("第 %1 行：列 %2 不在表结构里").arg(lineNo).arg(header.at(i)));
            return false;
        }
        (*row)[column] = fields.at(i);
    }
    return true;
}

struct PointKind {
    const char *table;
    const char *typeColumn;
    const char *nameColumn;
    const char *label;
    /* 模板列 → 点表列，成对给出，以空指针结束。 */
    const char *const *copies;
};

const char *const kAnalogCopies[] = {"YCPROPERTYNAME", "YCPROPERTYNAME", "YCMAXVALUE", "YCMAXVALUE",
                                     "YCSCOPE", "SCOPE", "YCSCALE", "SCALE", "YCFUN", "FUN",
                                     "YCINF", "INF", "YCCPUADR", "CPUADR", nullptr};
const char *const kDigitalCopies[] = {"YXFUN", "FUN", "YXINF", "INF", "YXCPUADR", "CPUADR",
                                      "ALWAYSONOFF", "ALWAYSONOFF", nullptr};
const char *const kControlCopies[] = {nullptr};
const char *const kSetCopies[] = {"YSCPUADR", "CPUADR", nullptr};
const char *const kPowerCopies[] = {"YMSCALE", "SCALE", nullptr};

}  // namespace

bool writeUnitModelFile(const QString &path, const RecordRow &model,
                        const QVector<RecordRow> &points, QString *error) {
    const TableDef *modelDef = findTable(QStringLiteral("CFGUNITMODEL"));
    const TableDef &pointDef = unitModelPointTable();
    if (modelDef == nullptr || model.size() != modelDef->columns.size()) {
        setError(error, StudioUi::tr("模板记录与 CFGUNITMODEL 的列不一致"));
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        setError(error, StudioUi::tr("无法写入 %1：%2").arg(path, file.errorString()));
        return false;
    }
    QTextStream out(&file);
    out.setCodec("UTF-8");
    out << kFileHeader << '\n' << kModelSection << '\n';
    out << csvLine(columnNames(*modelDef)) << '\n';
    out << csvLine(QStringList(model.toList())) << '\n';
    out << kPointSection << '\n';
    out << csvLine(columnNames(pointDef)) << '\n';
    for (int i = 0; i < points.size(); ++i) {
        out << csvLine(QStringList(points.at(i).toList())) << '\n';
    }
    out.flush();
    if (!file.commit()) {
        setError(error, StudioUi::tr("无法写入 %1：%2").arg(path, file.errorString()));
        return false;
    }
    return true;
}

bool readUnitModelFile(const QString &path, UnitModelFile *out, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setError(error, StudioUi::tr("无法读取 %1：%2").arg(path, file.errorString()));
        return false;
    }
    QTextStream in(&file);
    in.setCodec("UTF-8");
    const TableDef *modelDef = findTable(QStringLiteral("CFGUNITMODEL"));
    const TableDef &pointDef = unitModelPointTable();
    enum class Section { None, Model, Points };
    Section section = Section::None;
    QStringList header;
    bool headerSeen = false;
    bool modelSeen = false;
    int lineNo = 0;
    out->points.clear();
    while (!in.atEnd()) {
        const QString line = in.readLine();
        ++lineNo;
        if (lineNo == 1) {
            if (line.trimmed() != QLatin1String(kFileHeader)) {
                setError(error, StudioUi::tr("%1 不是二次设备模板文件").arg(path));
                return false;
            }
            continue;
        }
        if (line.trimmed().isEmpty()) {
            continue;
        }
        if (line.trimmed() == QLatin1String(kModelSection) ||
            line.trimmed() == QLatin1String(kPointSection)) {
            section = line.trimmed() == QLatin1String(kModelSection) ? Section::Model : Section::Points;
            headerSeen = false;
            continue;
        }
        QStringList fields;
        if (section == Section::None || !splitCsvLine(line, &fields)) {
            setError(error, StudioUi::tr("第 %1 行格式不对").arg(lineNo));
            return false;
        }
        if (!headerSeen) {
            header = fields;
            headerSeen = true;
            continue;
        }
        RecordRow row;
        const TableDef &def = section == Section::Model ? *modelDef : pointDef;
        if (!mapRow(def, header, fields, lineNo, &row, error)) {
            return false;
        }
        if (section == Section::Model) {
            out->model = row;
            modelSeen = true;
        } else {
            out->points.append(row);
        }
    }
    if (!modelSeen) {
        setError(error, StudioUi::tr("%1 里没有模板记录").arg(path));
        return false;
    }
    return true;
}

QList<GeneratedPoints> generateUnitPoints(const StudioStore *store,
                                          const QVector<RecordRow> &templatePoints,
                                          const QHash<QString, QString> &unit) {
    const PointKind kinds[] = {
        {"RTANALOG", "YCTYPE", "YCSIGNALNAME", "遥测", kAnalogCopies},
        {"RTDIGITAL", "YXTYPE", "YXSIGNALNAME", "遥信", kDigitalCopies},
        {"RTCONTROL", "YKTYPE", "CTRLSIGNALNAME", "遥控", kControlCopies},
        {"ARPSET", "YSTYPE", "YSSIGNALNAME", "遥设", kSetCopies},
        {"RTPOWER", "YMTYPE", "YMSIGNALNAME", "遥脉", kPowerCopies},
    };
    const TableDef &pointDef = unitModelPointTable();
    const int idColumn = pointDef.indexOf(QStringLiteral("ID"));
    QList<GeneratedPoints> result;
    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k) {
        GeneratedPoints generated;
        generated.table = QLatin1String(kinds[k].table);
        const TableDef *def = findTable(generated.table);
        const int typeColumn = pointDef.indexOf(QLatin1String(kinds[k].typeColumn));
        if (def == nullptr || typeColumn < 0) {
            continue;
        }
        QStringList used;
        for (int r = 0; r < templatePoints.size(); ++r) {
            const RecordRow &source = templatePoints.at(r);
            if (source.value(typeColumn).trimmed().isEmpty()) {
                continue;
            }
            RecordRow row = store->blankRow(generated.table);
            const QString id = store->suggestId(generated.table, used);
            used.append(id);
            row[def->indexOf(def->primaryKey)] = id;
            const QString pointNo = source.value(idColumn);
            for (QHash<QString, QString>::const_iterator it = unit.constBegin(); it != unit.constEnd(); ++it) {
                const int column = def->indexOf(it.key());
                if (column >= 0 && it.key() != def->primaryKey) {
                    row[column] = it.value();
                }
            }
            const int pointColumn = def->indexOf(QStringLiteral("POINTID"));
            if (pointColumn >= 0) {
                row[pointColumn] = pointNo;
            }
            for (int c = 0; kinds[k].copies[c] != nullptr; c += 2) {
                const int from = pointDef.indexOf(QLatin1String(kinds[k].copies[c]));
                const int to = def->indexOf(QLatin1String(kinds[k].copies[c + 1]));
                if (from >= 0 && to >= 0 && !source.value(from).isEmpty()) {
                    row[to] = source.value(from);
                }
            }
            const int nameColumn = def->indexOf(QLatin1String(kinds[k].nameColumn));
            if (nameColumn >= 0) {
                QString name = generated.table == QLatin1String("RTANALOG")
                                   ? source.value(pointDef.indexOf(QStringLiteral("YCPROPERTYNAME")))
                                   : QString();
                if (generated.table == QLatin1String("ARPSET")) {
                    name = source.value(pointDef.indexOf(QStringLiteral("YSNAME")));
                }
                if (name.trimmed().isEmpty()) {
                    name = StudioUi::tr(kinds[k].label) + pointNo;
                }
                row[nameColumn] = (unit.value(QStringLiteral("UNITNAME")) + QLatin1Char(' ') + name).trimmed();
            }
            generated.rows.append(row);
        }
        if (!generated.rows.isEmpty()) {
            result.append(generated);
        }
    }
    return result;
}

}  // namespace studio
}  // namespace arp
