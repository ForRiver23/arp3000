#include "unit_model.h"

#include "arp/studio/schema.h"
#include "arp/ui/csv_text.h"
#include "studio_ui.h"

#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSet>
#include <QStringList>
#include <QTextStream>
#include <QXmlStreamReader>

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

/* 模板点表的页签。列名用空格分开；各类点的判断列：五类遥测遥信等同 generateUnitPoints，
 * 其余取该类的名称列（VARCHAR2(480)，数字列在导出里可能整列填 0，不拿来判断）。 */
struct PointKindText {
    const char *id;
    const char *title;
    const char *keys;
    const char *columns;
    const char *optional;
};

const PointKindText kPointKinds[] = {
    {"yc", QT_TRANSLATE_NOOP("StudioUi", "遥测"), "YCTYPE",
     "ID YCTYPE YCPROPERTYNAME YCPROPERTY YCSCOPE YCMAXVALUE YCSCALE YCCPUADR YCFUN YCINF",
     "YCISRLYYC YCZFB1SCALE YCZFB2SCALE YCZFB3SCALE YCZFB4SCALE YCDDSQ YCMMSVARNAME61850 "
     "YCMMSDATATYPE61850 YCLEVEL61850 YCDATASETNAME61850 YCGOOSEDATASETNAME YCGOOSELEVEL61850 "
     "YCSADDR61850 YCEXTINFO"},
    {"yx", QT_TRANSLATE_NOOP("StudioUi", "遥信"), "YXTYPE",
     "ID YXTYPE YXPROPERTY ALWAYSONOFF YXCPUADR YXFUN YXINF",
     "YX61850SHOWASEVENT YXMMSVARNAME61850 YXMMSDATATYPE61850 YXLEVEL61850 YXDATASETNAME61850 "
     "YXSOESTVALLEVEL61850 YXSOEQLEVEL61850 YXSOETLEVEL61850 YXGOOSEDATASETNAME YXGOOSELEVEL61850 "
     "YXSADDR61850 YXEXTINFO"},
    {"yk", QT_TRANSLATE_NOOP("StudioUi", "遥控"), "YKTYPE",
     "ID YKTYPE YKPROPERTY YKCPUADR YKFUN YKINF",
     "YKMMSVARNAME61850 YKMMSDATATYPE61850 YKSADDR61850"},
    // 遥调就是遥设（ARPSET），NS3000 的模板页叫遥调。
    {"ys", QT_TRANSLATE_NOOP("StudioUi", "遥调"), "YSTYPE",
     "ID YSNAME YSTYPE YSCPUADR YSFUN YSINF", "YSMMSVARNAME61850 YSMMSDATATYPE61850 YSSADDR61850"},
    {"ym", QT_TRANSLATE_NOOP("StudioUi", "遥脉"), "YMTYPE", "ID YMTYPE YMSCALE",
     "YMSADDR61850 YMEXTINFO"},
    {"event", QT_TRANSLATE_NOOP("StudioUi", "事件"), "EVENTTYPENAME",
     "ID EVENTTYPENAME EVENTTYPEID EVENTFUNID EVENTCODE EVENTKIND EVENTRETURNTYPE EVENTCPUADR",
     "EVENTISDIRECTION61850 EVENTDATASETNAME61850 EVENTMMSVARNAME61850 EVENTGENERALLEVEL61850 "
     "EVENTRECOVERLEVEL61850 EVENTPHSALEVEL61850 EVENTPHSBLEVEL61850 EVENTPHSCLEVEL61850 "
     "EVENTNEUTLEVEL61850 EVENTMEASURELEVEL61850 EVENTDIRPHSALEVEL61850 EVENTDIRPHSBLEVEL61850 "
     "EVENTDIRPHSCLEVEL61850 EVENTDIRNEUTLEVEL61850 EVENTTLEVEL61850 EVENTQLEVEL61850 "
     "EVENTSADDR61850"},
    // BHYCEXTINFO：保护遥测的扩展信息，与保护测量值同组。
    {"measure", QT_TRANSLATE_NOOP("StudioUi", "保护测量值"), "MEASURETYPENAME",
     "ID MEASURETYPENAME MEASURETYPEID MEASURESCALE MEASUREUNITID MEASURECPUADR MEASUREFUN "
     "MEASUREINF",
     "MEASUREMMSVARNAME61850 MEASUREMMSDATATYPE61850 MEASUREDATASETNAME61850 MEASURELEVEL61850 "
     "MEASURESADDR61850 BHYCEXTINFO"},
    {"softswitch", QT_TRANSLATE_NOOP("StudioUi", "软压板"), "SOFTSWITCHNAME",
     "ID SOFTSWITCHNAME SOFTSWITCHCPUADR SOFTSWITCHFUN SOFTSWITCHINF", "SOFTSWITCHSADDR61850"},
    // DEF 前缀是定值（与 HTRLYSETTINGLOG 的 DEFGROUP、DEFTYPENAME 同名），DZEXTINFO 是定值扩展信息。
    {"setting", QT_TRANSLATE_NOOP("StudioUi", "定值"), "DEFTYPENAME",
     "ID DEFTYPENAME DEFGROUP DEFTYPEID DEFTYPE DEFSCALE DEFUNITID DEFTYPECPUADR",
     "DEFTAGCTRLWORD DEFDATASETNAME61850 DEFMMSVARNAME61850 DEFLEVEL61850 DEFDATATYPE61850 "
     "DEFSADDR61850 DZEXTINFO"},
    // ACC 是 IEC 60870-5-103 扰动数据里的实际通道号，ACCPHASE 是通道相别：这组列是录波通道。
    {"wave", QT_TRANSLATE_NOOP("StudioUi", "录波通道"), "ACCNAME",
     "ID ACCNAME ACC ACCPHASE ACCTYPE ACCUNITID ACCCPUADR ACCFUN ACCINF", ""},
    {"cpu", QT_TRANSLATE_NOOP("StudioUi", "CPU 地址"), "CPUADR CPUNAME", "ID CPUADR CPUNAME", ""},
    {"unitinfo", QT_TRANSLATE_NOOP("StudioUi", "装置信息"), "UNITINFONAME61850 UNITINFOREF61850",
     "ID UNITINFONAME61850 UNITINFOREF61850 UNITINFOMMSDATATYPE61850", ""},
};

QStringList splitNames(const char *text) {
    const QString names = QLatin1String(text);
    return names.isEmpty() ? QStringList() : names.split(QLatin1Char(' '));
}

QString xmlAttr(const QXmlStreamReader &xml, const char *name) {
    return xml.attributes().value(QLatin1String(name)).toString().trimmed();
}

QString clipText(const QString &text, int width) {
    return text.length() > width ? text.left(width) : text;
}

void setCell(const TableDef &def, RecordRow *row, const char *column, const QString &value) {
    const int c = def.indexOf(QLatin1String(column));
    if (c >= 0 && c < row->size()) {
        (*row)[c] = value;
    }
}

struct IcdFcdaInfo {
    QString dataSet;
    QString fc;
    QString ldInst;
    QString lnName;
    QString lnClass;
    QString doName;
};

struct IcdSignalItem {
    QString ldInst;
    QString ldRef;
    QString lnName;
    QString lnClass;
    QString doName;
    QString desc;
    QString dataSet;
    QString fc;
    QString sAddr;
};

enum class IcdPointCategory {
    Analog,
    Digital,
    Control,
    Power,
    Event,
    SoftSwitch,
    Setting,
    UnitInfo
};

bool isMetaDoName(const QString &doName) {
    return doName == QLatin1String("NamPlt") || doName == QLatin1String("PhyNam") ||
           doName == QLatin1String("Mod") || doName == QLatin1String("Beh") ||
           doName == QLatin1String("Health") || doName == QLatin1String("PhyHealth") ||
           doName == QLatin1String("Proxy");
}

IcdPointCategory classifyIcdSignal(const IcdSignalItem &sig) {
    if (isMetaDoName(sig.doName)) {
        return IcdPointCategory::UnitInfo;
    }
    const QString dsLower = sig.dataSet.toLower();
    const QString fcUpper = sig.fc.toUpper();
    const QString lnUpper = sig.lnClass.toUpper();

    if (fcUpper == QLatin1String("SG") || fcUpper == QLatin1String("SE") ||
        dsLower.contains(QLatin1String("setting")) || dsLower.contains(QLatin1String("dssg"))) {
        return IcdPointCategory::Setting;
    }
    if (dsLower.contains(QLatin1String("ena")) || dsLower.contains(QLatin1String("strap")) ||
        sig.doName.startsWith(QLatin1String("Ena")) ||
        sig.desc.contains(StudioUi::tr("压板"))) {
        return IcdPointCategory::SoftSwitch;
    }
    if (fcUpper == QLatin1String("CO") ||
        ((lnUpper == QLatin1String("CSWI") || lnUpper == QLatin1String("XCBR") ||
          lnUpper == QLatin1String("XSWI")) &&
         (sig.doName == QLatin1String("OpOpn") || sig.doName == QLatin1String("OpCls")))) {
        return IcdPointCategory::Control;
    }
    if (lnUpper == QLatin1String("MMTR") || dsLower.contains(QLatin1String("energy")) ||
        dsLower.contains(QLatin1String("meter"))) {
        return IcdPointCategory::Power;
    }
    if (fcUpper == QLatin1String("MX") || lnUpper == QLatin1String("MMXU") ||
        lnUpper == QLatin1String("MMXN") || lnUpper == QLatin1String("MSQI") ||
        lnUpper == QLatin1String("MHAI") || lnUpper == QLatin1String("MSTA") ||
        lnUpper == QLatin1String("ZBAT") || lnUpper == QLatin1String("ZINV") ||
        lnUpper == QLatin1String("STMP")) {
        return IcdPointCategory::Analog;
    }
    if ((lnUpper.startsWith(QLatin1Char('P')) &&
         (sig.doName == QLatin1String("Op") || sig.doName == QLatin1String("Str") ||
          sig.doName == QLatin1String("Tr"))) ||
        dsLower.contains(QLatin1String("trip")) || dsLower.contains(QLatin1String("rly"))) {
        return IcdPointCategory::Event;
    }
    if (fcUpper == QLatin1String("ST") || lnUpper == QLatin1String("GGIO") ||
        lnUpper == QLatin1String("XCBR") || lnUpper == QLatin1String("XSWI") ||
        lnUpper == QLatin1String("CSWI") || lnUpper == QLatin1String("CILO") ||
        lnUpper == QLatin1String("CALH") || lnUpper == QLatin1String("LPHD") ||
        lnUpper == QLatin1String("LLN0")) {
        return IcdPointCategory::Digital;
    }
    return IcdPointCategory::UnitInfo;
}

int appDataTypeOf(IcdPointCategory cat) {
    switch (cat) {
    case IcdPointCategory::Analog:
        return 1;
    case IcdPointCategory::Digital:
        return 2;
    case IcdPointCategory::Control:
        return 3;
    case IcdPointCategory::Setting:
        return 4;
    case IcdPointCategory::Power:
        return 5;
    case IcdPointCategory::Event:
        return 6;
    case IcdPointCategory::SoftSwitch:
        return 7;
    case IcdPointCategory::UnitInfo:
        break;
    }
    return 1;
}

QString icdSignalKey(const QString &ldInst, const QString &lnName, const QString &doName) {
    return ldInst + QLatin1Char('/') + lnName + QLatin1Char('.') + doName;
}

RecordRow buildIcdPointRow(const TableDef &pointDef, int pointId, const IcdSignalItem &sig,
                           IcdPointCategory cat, const QString &mmsVar, const QString &dataSet,
                           const QString &level) {
    RecordRow row(pointDef.columns.size());
    setCell(pointDef, &row, "ID", QString::number(pointId));
    const QString desc = sig.desc.isEmpty() ? sig.doName : sig.desc;
    const QString sAddr = clipText(sig.sAddr, 80);
    switch (cat) {
    case IcdPointCategory::Analog:
        setCell(pointDef, &row, "YCTYPE", QStringLiteral("1"));
        setCell(pointDef, &row, "YCPROPERTYNAME", clipText(desc, 120));
        setCell(pointDef, &row, "YCMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "YCDATASETNAME61850", dataSet);
        setCell(pointDef, &row, "YCLEVEL61850", level);
        setCell(pointDef, &row, "YCSADDR61850", sAddr);
        break;
    case IcdPointCategory::Digital:
        setCell(pointDef, &row, "YXTYPE", QStringLiteral("1"));
        setCell(pointDef, &row, "YXMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "YXDATASETNAME61850", dataSet);
        setCell(pointDef, &row, "YXLEVEL61850", level);
        setCell(pointDef, &row, "YXSADDR61850", sAddr);
        setCell(pointDef, &row, "YXEXTINFO", clipText(desc, 200));
        break;
    case IcdPointCategory::Control:
        setCell(pointDef, &row, "YKTYPE", QStringLiteral("1"));
        setCell(pointDef, &row, "YKMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "YKSADDR61850", sAddr);
        break;
    case IcdPointCategory::Power:
        setCell(pointDef, &row, "YMTYPE", QStringLiteral("1"));
        setCell(pointDef, &row, "YMSADDR61850", sAddr);
        setCell(pointDef, &row, "YMEXTINFO", clipText(desc, 200));
        break;
    case IcdPointCategory::Event:
        setCell(pointDef, &row, "EVENTTYPENAME", clipText(desc, 200));
        setCell(pointDef, &row, "EVENTDATASETNAME61850", dataSet);
        setCell(pointDef, &row, "EVENTMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "EVENTSADDR61850", sAddr);
        break;
    case IcdPointCategory::SoftSwitch:
        setCell(pointDef, &row, "SOFTSWITCHNAME", clipText(desc, 200));
        setCell(pointDef, &row, "SOFTSWITCHSADDR61850", sAddr);
        break;
    case IcdPointCategory::Setting:
        setCell(pointDef, &row, "DEFTYPENAME", clipText(desc, 200));
        setCell(pointDef, &row, "DEFDATASETNAME61850", dataSet);
        setCell(pointDef, &row, "DEFMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "DEFLEVEL61850", level);
        setCell(pointDef, &row, "DEFSADDR61850", sAddr);
        break;
    case IcdPointCategory::UnitInfo:
        setCell(pointDef, &row, "UNITINFONAME61850", clipText(desc, 200));
        setCell(pointDef, &row, "UNITINFOREF61850", mmsVar);
        break;
    }
    return row;
}

}  // namespace

bool isIcdFilePath(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QLatin1String("icd") || suffix == QLatin1String("cid");
}

bool writeUnitModelFile(const QString &path, const RecordRow &model,
                        const QVector<RecordRow> &points, QString *error) {
    const TableDef *modelDef = findTable(QStringLiteral("CFGUNITMODEL"));
    const TableDef &pointDef = unitModelPointTable();
    if (modelDef == nullptr || model.size() != modelDef->columns.size()) {
        setError(error, StudioUi::tr("模板记录与装置模板的字段不一致"));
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
    out << arp::ui::csvLine(columnNames(*modelDef)) << '\n';
    out << arp::ui::csvLine(QStringList(model.toList())) << '\n';
    out << kPointSection << '\n';
    out << arp::ui::csvLine(columnNames(pointDef)) << '\n';
    for (int i = 0; i < points.size(); ++i) {
        out << arp::ui::csvLine(QStringList(points.at(i).toList())) << '\n';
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
        if (section == Section::None || !arp::ui::splitCsvLine(line, &fields)) {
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

bool readIcdUnitModelBytes(const QByteArray &bytes, const QString &fallbackName, IcdUnitModel *out,
                           QString *error) {
    if (out == nullptr) {
        return false;
    }
    *out = IcdUnitModel();
    out->rawBytes = bytes;
    const TableDef *modelDef = findTable(QStringLiteral("CFGUNITMODEL"));
    if (modelDef == nullptr) {
        setError(error, StudioUi::tr("缺少装置模板表定义"));
        return false;
    }

    QXmlStreamReader xml(bytes);
    bool inFirstIed = false;
    bool iedFound = false;
    QString iedName;
    QString iedDesc;
    QString manufacturer;
    QString accessPoint;
    QString ldInst;
    QString ldRef;
    QString lnName;
    QString lnClass;
    QString currentDataSet;
    QSet<QString> seenLds;
    QHash<QString, IcdFcdaInfo> fcdaByKey;
    QVector<IcdFcdaInfo> fcdaOrder;
    QVector<IcdSignalItem> signalsList;
    QSet<QString> seenSignalKeys;

    bool inDoi = false;
    bool inDu = false;
    IcdSignalItem pending;

    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement()) {
            const QStringRef tag = xml.name();
            if (tag == QLatin1String("IED") && inFirstIed) {
                inFirstIed = false;
                break;
            }
            if (tag == QLatin1String("LDevice")) {
                ldInst.clear();
                ldRef.clear();
            } else if (tag == QLatin1String("LN") || tag == QLatin1String("LN0")) {
                lnName.clear();
                lnClass.clear();
                currentDataSet.clear();
            } else if (tag == QLatin1String("DataSet")) {
                currentDataSet.clear();
            } else if (tag == QLatin1String("DOI") && inDoi) {
                const QString key = icdSignalKey(pending.ldInst, pending.lnName, pending.doName);
                if (fcdaByKey.contains(key)) {
                    const IcdFcdaInfo info = fcdaByKey.value(key);
                    pending.dataSet = info.dataSet;
                    pending.fc = info.fc;
                }
                signalsList.append(pending);
                seenSignalKeys.insert(key);
                inDoi = false;
                inDu = false;
            } else if (tag == QLatin1String("DAI")) {
                inDu = false;
            }
            continue;
        }
        if (xml.isCharacters() && inDoi && inDu) {
            const QString text = xml.text().toString().trimmed();
            if (!text.isEmpty()) {
                pending.desc = text;
            }
            continue;
        }
        if (!xml.isStartElement()) {
            continue;
        }
        const QStringRef tag = xml.name();
        if (tag == QLatin1String("IED") && !iedFound) {
            iedFound = true;
            inFirstIed = true;
            iedName = xmlAttr(xml, "name");
            if (iedName.isEmpty()) {
                iedName = fallbackName.trimmed();
            }
            iedDesc = xmlAttr(xml, "desc");
            manufacturer = xmlAttr(xml, "manufacturer");
            continue;
        }
        if (!inFirstIed) {
            continue;
        }
        if (tag == QLatin1String("AccessPoint") && accessPoint.isEmpty()) {
            accessPoint = xmlAttr(xml, "name");
        } else if (tag == QLatin1String("LDevice")) {
            ldInst = xmlAttr(xml, "inst");
            ldRef = clipText(iedName + ldInst, 80);
            if (!ldRef.isEmpty() && !seenLds.contains(ldRef)) {
                seenLds.insert(ldRef);
                out->logicalDevices.append(ldRef);
            }
        } else if (tag == QLatin1String("LN") || tag == QLatin1String("LN0")) {
            lnClass = xmlAttr(xml, "lnClass");
            if (lnClass.isEmpty() && tag == QLatin1String("LN0")) {
                lnClass = QStringLiteral("LLN0");
            }
            lnName = xmlAttr(xml, "prefix") + lnClass + xmlAttr(xml, "inst");
        } else if (tag == QLatin1String("DataSet")) {
            currentDataSet = xmlAttr(xml, "name");
        } else if (tag == QLatin1String("FCDA") && !currentDataSet.isEmpty()) {
            IcdFcdaInfo info;
            info.dataSet = currentDataSet;
            info.fc = xmlAttr(xml, "fc");
            info.ldInst = xmlAttr(xml, "ldInst");
            if (info.ldInst.isEmpty()) {
                info.ldInst = ldInst;
            }
            info.lnClass = xmlAttr(xml, "lnClass");
            info.lnName = xmlAttr(xml, "prefix") + info.lnClass + xmlAttr(xml, "lnInst");
            info.doName = xmlAttr(xml, "doName").section(QLatin1Char('.'), 0, 0);
            if (!info.ldInst.isEmpty() && !info.lnName.isEmpty() && !info.doName.isEmpty()) {
                const QString key = icdSignalKey(info.ldInst, info.lnName, info.doName);
                if (!fcdaByKey.contains(key)) {
                    fcdaByKey.insert(key, info);
                    fcdaOrder.append(info);
                }
            }
        } else if (tag == QLatin1String("DOI") && !ldRef.isEmpty() && !lnName.isEmpty()) {
            pending = IcdSignalItem();
            pending.ldInst = ldInst;
            pending.ldRef = ldRef;
            pending.lnName = lnName;
            pending.lnClass = lnClass;
            pending.doName = xmlAttr(xml, "name");
            pending.desc = xmlAttr(xml, "desc");
            inDoi = !pending.doName.isEmpty();
            inDu = false;
        } else if (inDoi && tag == QLatin1String("DAI")) {
            const QString daiName = xmlAttr(xml, "name");
            if (daiName == QLatin1String("dU")) {
                inDu = true;
            }
            const QString addr = xmlAttr(xml, "sAddr");
            if (!addr.isEmpty() && pending.sAddr.isEmpty()) {
                pending.sAddr = addr;
            }
        } else if (inDoi && tag == QLatin1String("SDI")) {
            const QString addr = xmlAttr(xml, "sAddr");
            if (!addr.isEmpty() && pending.sAddr.isEmpty()) {
                pending.sAddr = addr;
            }
        }
    }

    if (xml.hasError()) {
        setError(error, StudioUi::tr("SCL/ICD 解析错误：%1").arg(xml.errorString()));
        return false;
    }
    if (!iedFound || iedName.isEmpty()) {
        setError(error, StudioUi::tr("文件中未找到有效的 IED 节点"));
        return false;
    }

    // 补充只在 DataSet/FCDA 里声明、但未在 LN 下展开 DOI 的信号。
    for (int i = 0; i < fcdaOrder.size(); ++i) {
        const IcdFcdaInfo &info = fcdaOrder.at(i);
        const QString key = icdSignalKey(info.ldInst, info.lnName, info.doName);
        if (seenSignalKeys.contains(key)) {
            continue;
        }
        IcdSignalItem sig;
        sig.ldInst = info.ldInst;
        sig.ldRef = clipText(iedName + info.ldInst, 80);
        sig.lnName = info.lnName;
        sig.lnClass = info.lnClass;
        sig.doName = info.doName;
        sig.dataSet = info.dataSet;
        sig.fc = info.fc;
        if (!sig.ldRef.isEmpty() && !seenLds.contains(sig.ldRef)) {
            seenLds.insert(sig.ldRef);
            out->logicalDevices.append(sig.ldRef);
        }
        signalsList.append(sig);
        seenSignalKeys.insert(key);
    }

    // 填充已有 DOI 但 FCDA 声明在后的条目。
    for (int i = 0; i < signalsList.size(); ++i) {
        IcdSignalItem &sig = signalsList[i];
        if (sig.dataSet.isEmpty()) {
            const QString key = icdSignalKey(sig.ldInst, sig.lnName, sig.doName);
            if (fcdaByKey.contains(key)) {
                sig.dataSet = fcdaByKey.value(key).dataSet;
                sig.fc = fcdaByKey.value(key).fc;
            }
        }
    }

    out->model.fill(QString(), modelDef->columns.size());
    setCell(*modelDef, &out->model, "UNITMODELNAME", clipText(iedName, 80));
    setCell(*modelDef, &out->model, "BHEVENTTERMINALSTART", QStringLiteral("0"));
    setCell(*modelDef, &out->model, "BHSELFTERMINALSTART", QStringLiteral("0"));
    setCell(*modelDef, &out->model, "UNITTYPE", QStringLiteral("1"));
    setCell(*modelDef, &out->model, "SUPPORTOPERPROP", QStringLiteral("0"));
    setCell(*modelDef, &out->model, "VIRTUALFLAG", QStringLiteral("0"));
    setCell(*modelDef, &out->model, "COMPANYNAME",
            manufacturer.isEmpty() ? StudioUi::tr("导入") : clipText(manufacturer, 80));
    setCell(*modelDef, &out->model, "SERVERNAME61850",
            clipText(accessPoint.isEmpty() ? iedName : accessPoint, 80));
    if (!iedDesc.isEmpty()) {
        setCell(*modelDef, &out->model, "RESINFO", clipText(iedDesc, 480));
    }

    const TableDef &pointDef = unitModelPointTable();
    for (int i = 0; i < signalsList.size(); ++i) {
        const IcdSignalItem &sig = signalsList.at(i);
        const IcdPointCategory cat = classifyIcdSignal(sig);
        const QString mmsVar = clipText(
            sig.ldRef + QLatin1Char('/') + sig.lnName + QLatin1Char('.') + sig.doName, 80);
        const QString dataSet =
            clipText(sig.dataSet.isEmpty() ? QStringLiteral("ds1") : sig.dataSet, 80);
        const QString level = clipText(sig.fc.isEmpty() ? QStringLiteral("MMS") : sig.fc, 80);

        IcdVarAssoc assoc;
        assoc.appDataType = appDataTypeOf(cat);
        assoc.mmsVarName = mmsVar;
        assoc.mmsDataType = 0;
        assoc.dataSetName = dataSet;
        assoc.mmsLevel = level;
        out->varAssocs.append(assoc);

        out->points.append(
            buildIcdPointRow(pointDef, i + 1, sig, cat, mmsVar, dataSet, level));
    }
    return true;
}

bool readIcdUnitModelFile(const QString &path, IcdUnitModel *out, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setError(error, StudioUi::tr("无法读取 %1：%2").arg(path, file.errorString()));
        return false;
    }
    const QByteArray bytes = file.readAll();
    return readIcdUnitModelBytes(bytes, QFileInfo(path).completeBaseName(), out, error);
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

QVector<ModelPointKind> modelPointKinds() {
    QVector<ModelPointKind> kinds;
    for (size_t k = 0; k < sizeof(kPointKinds) / sizeof(kPointKinds[0]); ++k) {
        ModelPointKind kind;
        kind.id = QLatin1String(kPointKinds[k].id);
        kind.title = StudioUi::tr(kPointKinds[k].title);
        kind.keyColumns = splitNames(kPointKinds[k].keys);
        kind.columns = splitNames(kPointKinds[k].columns);
        kind.optionalColumns = splitNames(kPointKinds[k].optional);
        kinds.append(kind);
    }
    return kinds;
}

QList<int> modelPointRows(const ModelPointKind &kind, const QVector<RecordRow> &rows) {
    const TableDef &def = unitModelPointTable();
    QList<int> keys;
    for (int i = 0; i < kind.keyColumns.size(); ++i) {
        const int column = def.indexOf(kind.keyColumns.at(i));
        if (column >= 0) {
            keys.append(column);
        }
    }
    QList<int> lines;
    for (int r = 0; r < rows.size(); ++r) {
        for (int i = 0; i < keys.size(); ++i) {
            if (!rows.at(r).value(keys.at(i)).trimmed().isEmpty()) {
                lines.append(r);
                break;
            }
        }
    }
    return lines;
}

QStringList modelPointColumns(const ModelPointKind &kind, const QVector<RecordRow> &rows,
                              const QList<int> &lines) {
    const TableDef &def = unitModelPointTable();
    QStringList shown = kind.columns;
    for (int i = 0; i < kind.optionalColumns.size(); ++i) {
        const int column = def.indexOf(kind.optionalColumns.at(i));
        for (int l = 0; column >= 0 && l < lines.size(); ++l) {
            if (!rows.value(lines.at(l)).value(column).trimmed().isEmpty()) {
                shown.append(kind.optionalColumns.at(i));
                break;
            }
        }
    }
    return shown;
}

}  // namespace studio
}  // namespace arp
