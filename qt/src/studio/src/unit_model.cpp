#include "unit_model.h"

#include "arp/studio/schema.h"
#include "arp/ui/csv_text.h"
#include "studio_ui.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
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

const char *const kAnalogCopies[] = {
    "YCPROPERTYNAME", "YCPROPERTYNAME", "YCMAXVALUE", "YCMAXVALUE", "YCSCOPE", "SCOPE",
    "YCSCALE", "SCALE", "YCFUN", "FUN", "YCINF", "INF", "YCCPUADR", "CPUADR",
    "YCMMSVARNAME61850", "MMSVARNAME", "YCSADDR61850", "SHORTADDR61850", nullptr};
const char *const kDigitalCopies[] = {
    "YXFUN", "FUN", "YXINF", "INF", "YXCPUADR", "CPUADR", "ALWAYSONOFF", "ALWAYSONOFF",
    "YXMMSVARNAME61850", "MMSVARNAME", "YXSADDR61850", "SHORTADDR61850", nullptr};
const char *const kControlCopies[] = {
    "YKMMSVARNAME61850", "MMSVARNAME", "YKSADDR61850", "SHORTADDR61850", nullptr};
const char *const kSetCopies[] = {
    "YSCPUADR", "CPUADR", "YSMMSVARNAME61850", "MMSVARNAME", "YSSADDR61850", "SHORTADDR61850",
    nullptr};
const char *const kPowerCopies[] = {"YMSCALE", "SCALE", "YMSADDR61850", "SHORTADDR61850", nullptr};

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

struct SclNode {
    QString tag;
    QString name;
    QString desc;
    QString sAddr;
    QString ix;
    QString val;
    QVector<int> children;
};

struct SclFcda {
    QString ownerLd;
    QString dataSet;
    QString ldInst;
    QString lnName;
    QString lnClass;
    QString baseDo;
    QString subDo;
    QString daName;
    QString fc;
};

struct SclDoi {
    QString ldInst;
    QString ldRef;
    QString lnName;
    QString lnClass;
    QString lnType;
    int accessPoint = -1;
    QVector<SclNode> nodes;
};

/* IED 里的一个逻辑设备：所在接入点决定 MMS 客户端读不读得到它。 */
struct SclLogicalDevice {
    QString ldInst;
    QString ldRef;
    int accessPoint;
};

struct SclDoDef {
    QString type;
    QString desc;
};

struct SclTypeMember {
    bool isSdo;
    QString name;
    QString fc;
    QString bType;
    QString type;
};

struct SclDoType {
    QString cdc;
    QVector<SclTypeMember> members;
};

struct SclAccessPoint {
    QString name;
    bool hasServer;
    bool hasReport;
    bool hasSetting;
    bool hasGoose;
    bool hasLog;
};

struct SclDocument {
    bool iedFound = false;
    QString iedName;
    QString iedType;
    QString iedDesc;
    QString manufacturer;
    QVector<SclAccessPoint> accessPoints;
    QVector<SclLogicalDevice> allLogicalDevices;
    /* MMS 服务端接入点下的逻辑设备（ldRef），点表和 LDTABLE61850 只取这些；mmsLdInsts 是它们的 inst。 */
    QStringList logicalDevices;
    QSet<QString> mmsLdInsts;
    QVector<SclFcda> fcdas;
    QSet<QString> reportDataSets;
    QSet<QString> gooseDataSets;
    QSet<QString> logDataSets;
    QVector<SclDoi> dois;
    QHash<QString, QString> lnTypesByPath;
    QHash<QString, QHash<QString, SclDoDef> > lnTypes;
    QHash<QString, SclDoType> doTypes;
    QHash<QString, QVector<SclTypeMember> > daTypes;
};

struct FcdaBinding {
    QString mmsDataSet;
    QString mmsFc;
    QString mmsDaName;
    int mmsPriority = 0;  // 3=Report/Setting, 2=Normal, 1=Log-only
    QString gooseDataSet;
    QString gooseFc;
    QString gooseDaName;
};

struct IcdSignalItem {
    QString ldInst;
    QString ldRef;
    QString lnName;
    QString lnClass;
    QString baseDo;
    QString subDo;
    QString doTypeId;
    QString cdc;
    QString desc;
    QString mmsDataSet;
    QString mmsFc;
    QString mmsDaName;
    QString gooseDataSet;
    QString gooseDaName;
    QString sAddr;
    QString ctlModel;
    QString unitText;
    QString numHar;
    QString scaleFactor;
    QString offset;
    QString deadband;
    QString zeroDeadband;
    QString rangeMax;
    QString rangeMin;
    QString hLim;
    QString hhLim;
    QString lLim;
    QString llLim;
    QString stepSize;
    bool hasCoMember = false;
    bool hasOperNode = false;
    bool hasQMember = false;
    bool hasTMember = false;
    bool hasPhsMembers = false;
    bool isDirectional = false;
};

enum class IcdPointCategory {
    Analog,
    Measure,
    Digital,
    Control,
    Setpoint,
    Power,
    Event,
    SoftSwitch,
    Setting,
    Wave,
    UnitInfo
};

bool isPureInteger(const QString &text) {
    bool ok = false;
    text.trimmed().toLongLong(&ok);
    return ok && !text.trimmed().isEmpty();
}

QString dsKey(const QString &ldInst, const QString &dsName) {
    return ldInst + QLatin1Char('/') + dsName;
}

QString icdSignalKey(const QString &ldInst, const QString &lnName, const QString &baseDo,
                     const QString &subDo) {
    QString key = ldInst + QLatin1Char('/') + lnName + QLatin1Char('.') + baseDo;
    if (!subDo.isEmpty()) {
        key += QLatin1Char('.') + subDo;
    }
    return key;
}

bool isMetaDoName(const QString &doName) {
    return doName == QLatin1String("NamPlt") || doName == QLatin1String("PhyNam") ||
           doName == QLatin1String("Mod") || doName == QLatin1String("Beh") ||
           doName == QLatin1String("Health") || doName == QLatin1String("PhyHealth") ||
           doName == QLatin1String("Proxy");
}

bool isPhaseOrSeqName(const QString &name) {
    return name == QLatin1String("phsA") || name == QLatin1String("phsB") ||
           name == QLatin1String("phsC") || name == QLatin1String("neut") ||
           name == QLatin1String("net") || name == QLatin1String("res") ||
           name == QLatin1String("phsAB") || name == QLatin1String("phsBC") ||
           name == QLatin1String("phsCA") || name == QLatin1String("c1") ||
           name == QLatin1String("c2") || name == QLatin1String("c3");
}

bool isHarmonicPhaseName(const QString &name) {
    return name == QLatin1String("phsAHar") || name == QLatin1String("phsBHar") ||
           name == QLatin1String("phsCHar") || name == QLatin1String("phsABHar") ||
           name == QLatin1String("phsBCHar") || name == QLatin1String("phsCAHar");
}

QString phaseLabel(const QString &subDo) {
    if (subDo == QLatin1String("phsA") || subDo == QLatin1String("phsAHar")) {
        return StudioUi::tr("A相");
    }
    if (subDo == QLatin1String("phsB") || subDo == QLatin1String("phsBHar")) {
        return StudioUi::tr("B相");
    }
    if (subDo == QLatin1String("phsC") || subDo == QLatin1String("phsCHar")) {
        return StudioUi::tr("C相");
    }
    if (subDo == QLatin1String("neut")) {
        return StudioUi::tr("零序/中性点");
    }
    if (subDo == QLatin1String("phsAB") || subDo == QLatin1String("phsABHar")) {
        return StudioUi::tr("AB相");
    }
    if (subDo == QLatin1String("phsBC") || subDo == QLatin1String("phsBCHar")) {
        return StudioUi::tr("BC相");
    }
    if (subDo == QLatin1String("phsCA") || subDo == QLatin1String("phsCAHar")) {
        return StudioUi::tr("CA相");
    }
    if (subDo == QLatin1String("c1")) {
        return StudioUi::tr("正序");
    }
    if (subDo == QLatin1String("c2")) {
        return StudioUi::tr("负序");
    }
    if (subDo == QLatin1String("c3")) {
        return StudioUi::tr("零序");
    }
    return subDo;
}

QString directDaiValue(const QVector<SclNode> &nodes, int nodeIdx, const QString &daiName) {
    const QVector<int> &kids = nodes.at(nodeIdx).children;
    for (int i = 0; i < kids.size(); ++i) {
        const SclNode &child = nodes.at(kids.at(i));
        if (child.tag == QLatin1String("DAI") && child.name == daiName && !child.val.isEmpty()) {
            return child.val;
        }
    }
    return QString();
}

int findDirectChild(const QVector<SclNode> &nodes, int nodeIdx, const QString &tag,
                    const QString &name) {
    const QVector<int> &kids = nodes.at(nodeIdx).children;
    for (int i = 0; i < kids.size(); ++i) {
        const SclNode &child = nodes.at(kids.at(i));
        if (child.tag == tag && child.name == name) {
            return kids.at(i);
        }
    }
    return -1;
}

bool hasCjk(const QString &text) {
    for (int i = 0; i < text.size(); ++i) {
        const ushort u = text.at(i).unicode();
        if ((u >= 0x3400 && u <= 0x9FFF) || (u >= 0xF900 && u <= 0xFAFF)) {
            return true;
        }
    }
    return false;
}

/* 有信息量的描述：不空，不是厂家工具留下的占位词（实测有 dU 写成「undefine」的），
 * 也不只是把数据对象名再写一遍（实测有 desc="Mod"、dU 为「TotHyd」的）。 */
bool isInformativeText(const QString &text, const QString &objectName) {
    const QString t = text.trimmed();
    if (t.isEmpty() || t.compare(objectName, Qt::CaseInsensitive) == 0) {
        return false;
    }
    static const char *const kPlaceholders[] = {"undefine", "undefined", "null", "none",
                                               "unknown", "-", "--", "?", nullptr};
    for (int i = 0; kPlaceholders[i] != nullptr; ++i) {
        if (t.compare(QLatin1String(kPlaceholders[i]), Qt::CaseInsensitive) == 0) {
            return false;
        }
    }
    return true;
}

/* 候选里第一条有信息量的描述；cjkOnly 时只取带汉字的。 */
QString firstInformative(const QStringList &candidates, const QString &objectName, bool cjkOnly) {
    for (int i = 0; i < candidates.size(); ++i) {
        const QString text = candidates.at(i).trimmed();
        if (isInformativeText(text, objectName) && (!cjkOnly || hasCjk(text))) {
            return text;
        }
    }
    return QString();
}

/*
 * 数据对象的描述：实例上的（dU、DOI 的 desc）优先，其中带汉字的优先；实例上都没有信息量时才取类型模板里
 * DO 的 desc，再取 d。实例上的英文缩写（如开入的「TWJ」）比模板里的通用名（「开入4」）具体，照用。
 */
QString pickObjectDescription(const QVector<SclNode> &nodes, const SclDoDef &doDef) {
    const SclNode &root = nodes.at(0);
    const QStringList instance =
        QStringList() << directDaiValue(nodes, 0, QStringLiteral("dU")) << root.desc;
    QString text = firstInformative(instance, root.name, true);
    if (text.isEmpty()) {
        text = firstInformative(instance, root.name, false);
    }
    if (text.isEmpty()) {
        text = firstInformative(QStringList() << doDef.desc
                                              << directDaiValue(nodes, 0, QStringLiteral("d")),
                                root.name, false);
    }
    return text;
}

/* 相别节点下幅值（mag，或 cVal 下的 mag）上写的描述，如「Ua幅值」。 */
QString nestedMagnitudeDescription(const QVector<SclNode> &nodes, int nodeIdx) {
    int mag = findDirectChild(nodes, nodeIdx, QStringLiteral("SDI"), QStringLiteral("mag"));
    if (mag < 0) {
        const int cVal = findDirectChild(nodes, nodeIdx, QStringLiteral("SDI"), QStringLiteral("cVal"));
        if (cVal >= 0) {
            mag = findDirectChild(nodes, cVal, QStringLiteral("SDI"), QStringLiteral("mag"));
        }
    }
    return mag >= 0 ? nodes.at(mag).desc : QString();
}

/*
 * 分相子通道的描述。相别节点自己的 dU、desc 带汉字就用它；否则数据对象的描述带汉字时，接上相别节点的英文
 * 标签（实测「保护_Ⅰ母相电压」下各相只写「Ua1」，拼成「保护_Ⅰ母相电压 Ua1」），没有标签时接「A相」这类相名；
 * 再不行取幅值上的中文描述，最后才用英文标签或「对象名.相别」。
 */
QString pickPhaseDescription(const QVector<SclNode> &nodes, int childIdx, const QString &doiDesc) {
    const SclNode &child = nodes.at(childIdx);
    const QStringList own =
        QStringList() << directDaiValue(nodes, childIdx, QStringLiteral("dU")) << child.desc;
    const QString cjk = firstInformative(own, child.name, true);
    if (!cjk.isEmpty()) {
        return cjk;
    }
    const QString label = firstInformative(own, child.name, false);
    if (hasCjk(doiDesc)) {
        return doiDesc + QLatin1Char(' ') + (label.isEmpty() ? phaseLabel(child.name) : label);
    }
    const QString magDesc = nestedMagnitudeDescription(nodes, childIdx);
    if (hasCjk(magDesc)) {
        return magDesc.trimmed();
    }
    if (!label.isEmpty()) {
        return label;
    }
    return doiDesc.isEmpty() ? (nodes.at(0).name + QLatin1Char('.') + child.name)
                             : (doiDesc + QLatin1Char(' ') + phaseLabel(child.name));
}

QString extractUnitText(const QVector<SclNode> &nodes, int nodeIdx) {
    const QVector<int> &kids = nodes.at(nodeIdx).children;
    for (int i = 0; i < kids.size(); ++i) {
        const SclNode &child = nodes.at(kids.at(i));
        if (child.tag == QLatin1String("SDI") && child.name == QLatin1String("units")) {
            QString mult = directDaiValue(nodes, kids.at(i), QStringLiteral("multiplier"));
            if (mult.isEmpty()) {
                mult = directDaiValue(nodes, kids.at(i), QStringLiteral("mult"));
            }
            if (mult.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0) {
                mult.clear();
            }
            const QString si = directDaiValue(nodes, kids.at(i), QStringLiteral("SIUnit"));
            return (mult + si).trimmed();
        }
    }
    return QString();
}

/* 取数值属性：兼容 <DAI name="x"><Val>...</Val></DAI> 与 <SDI name="x"><DAI name="f|i"><Val>...</Val></DAI></SDI>。 */
QString extractAnalogueValue(const QVector<SclNode> &nodes, int nodeIdx, const QString &name) {
    const QString direct = directDaiValue(nodes, nodeIdx, name);
    if (!direct.isEmpty()) {
        return direct;
    }
    const int sdiIdx = findDirectChild(nodes, nodeIdx, QStringLiteral("SDI"), name);
    if (sdiIdx < 0) {
        return QString();
    }
    const QString fVal = directDaiValue(nodes, sdiIdx, QStringLiteral("f"));
    if (!fVal.isEmpty()) {
        return fVal;
    }
    return directDaiValue(nodes, sdiIdx, QStringLiteral("i"));
}

/* 提取遥测/定值参数：sVC/magSVC（scaleFactor/offset）、db/zeroDb（死区/零漂死区）、rangeC 与上下限/步长。 */
void extractAnalogConfig(const QVector<SclNode> &nodes, int nodeIdx, IcdSignalItem *sig) {
    int svcIdx = findDirectChild(nodes, nodeIdx, QStringLiteral("SDI"), QStringLiteral("sVC"));
    if (svcIdx < 0) {
        svcIdx = findDirectChild(nodes, nodeIdx, QStringLiteral("SDI"), QStringLiteral("magSVC"));
    }
    if (svcIdx >= 0) {
        if (sig->scaleFactor.isEmpty()) {
            sig->scaleFactor = directDaiValue(nodes, svcIdx, QStringLiteral("scaleFactor"));
        }
        if (sig->offset.isEmpty()) {
            sig->offset = directDaiValue(nodes, svcIdx, QStringLiteral("offset"));
        }
    }
    if (sig->deadband.isEmpty()) {
        sig->deadband = directDaiValue(nodes, nodeIdx, QStringLiteral("db"));
    }
    if (sig->zeroDeadband.isEmpty()) {
        sig->zeroDeadband = directDaiValue(nodes, nodeIdx, QStringLiteral("zeroDb"));
    }
    const int rangeIdx = findDirectChild(nodes, nodeIdx, QStringLiteral("SDI"), QStringLiteral("rangeC"));
    if (rangeIdx >= 0) {
        if (sig->rangeMax.isEmpty()) {
            sig->rangeMax = extractAnalogueValue(nodes, rangeIdx, QStringLiteral("max"));
        }
        if (sig->rangeMin.isEmpty()) {
            sig->rangeMin = extractAnalogueValue(nodes, rangeIdx, QStringLiteral("min"));
        }
        if (sig->hLim.isEmpty()) {
            sig->hLim = extractAnalogueValue(nodes, rangeIdx, QStringLiteral("hLim"));
        }
        if (sig->hhLim.isEmpty()) {
            sig->hhLim = extractAnalogueValue(nodes, rangeIdx, QStringLiteral("hhLim"));
        }
        if (sig->lLim.isEmpty()) {
            sig->lLim = extractAnalogueValue(nodes, rangeIdx, QStringLiteral("lLim"));
        }
        if (sig->llLim.isEmpty()) {
            sig->llLim = extractAnalogueValue(nodes, rangeIdx, QStringLiteral("llLim"));
        }
    }
    if (sig->rangeMin.isEmpty()) {
        sig->rangeMin = extractAnalogueValue(nodes, nodeIdx, QStringLiteral("minVal"));
    }
    if (sig->rangeMax.isEmpty()) {
        sig->rangeMax = extractAnalogueValue(nodes, nodeIdx, QStringLiteral("maxVal"));
    }
    if (sig->stepSize.isEmpty()) {
        sig->stepSize = extractAnalogueValue(nodes, nodeIdx, QStringLiteral("stepSize"));
    }
}

bool isValidNumber(const QString &text) {
    bool ok = false;
    text.trimmed().toDouble(&ok);
    return ok && !text.trimmed().isEmpty();
}

bool subtreeHasTagName(const QVector<SclNode> &nodes, int nodeIdx, const QString &targetName) {
    const QVector<int> &kids = nodes.at(nodeIdx).children;
    for (int i = 0; i < kids.size(); ++i) {
        const SclNode &child = nodes.at(kids.at(i));
        if (child.name == targetName || subtreeHasTagName(nodes, kids.at(i), targetName)) {
            return true;
        }
    }
    return false;
}

/* 在子树里收集短地址：优先取控制/定值/数值/状态叶子，避免被 q/t 的 sAddr 抢占。 */
QString extractPreferredSAddr(const QVector<SclNode> &nodes, int nodeIdx, bool preferControl) {
    QString best;
    int bestRank = -1;
    QVector<int> stack;
    stack.append(nodeIdx);
    while (!stack.isEmpty()) {
        const int idx = stack.last();
        stack.removeLast();
        const SclNode &node = nodes.at(idx);
        if (!node.sAddr.isEmpty()) {
            int rank = 1;
            if (preferControl && node.name == QLatin1String("ctlVal")) {
                rank = 4;
            } else if (node.name == QLatin1String("f") || node.name == QLatin1String("i") ||
                       node.name == QLatin1String("stVal") || node.name == QLatin1String("general") ||
                       node.name == QLatin1String("setVal")) {
                rank = 3;
            } else if (node.name != QLatin1String("q") && node.name != QLatin1String("t")) {
                rank = 2;
            }
            if (rank > bestRank) {
                bestRank = rank;
                best = node.sAddr;
            }
        }
        for (int i = node.children.size() - 1; i >= 0; --i) {
            stack.append(node.children.at(i));
        }
    }
    return best;
}

/*
 * 只留 MMS 服务端的逻辑设备和数据对象。GOOSE（G1）、采样值（M1）接入点下的 Server 只供发布订阅，
 * MMS 客户端读不到，里面的 LD（如 PIGO、MU）进了点表就是读不到的点；实测几份厂家改过的 CID 正是删掉了
 * 这些 LD 才恢复通讯。带报告、定值或日志控制块的接入点算 MMS 服务端；一个都没有时（简单模型）全部保留。
 */
void keepMmsAccessPoints(SclDocument *doc) {
    QSet<int> mms;
    for (int i = 0; i < doc->accessPoints.size(); ++i) {
        const SclAccessPoint &ap = doc->accessPoints.at(i);
        if (ap.hasServer && (ap.hasReport || ap.hasSetting || ap.hasLog)) {
            mms.insert(i);
        }
    }
    const bool keepAll = mms.isEmpty();
    for (int i = 0; i < doc->allLogicalDevices.size(); ++i) {
        const SclLogicalDevice &ld = doc->allLogicalDevices.at(i);
        if (keepAll || mms.contains(ld.accessPoint)) {
            doc->logicalDevices.append(ld.ldRef);
            doc->mmsLdInsts.insert(ld.ldInst);
        }
    }
    if (keepAll) {
        return;
    }
    QVector<SclDoi> kept;
    for (int i = 0; i < doc->dois.size(); ++i) {
        if (mms.contains(doc->dois.at(i).accessPoint)) {
            kept.append(doc->dois.at(i));
        }
    }
    doc->dois = kept;
}

bool parseSclDocument(const QByteArray &bytes, const QString &fallbackName, SclDocument *doc,
                      QString *error) {
    QXmlStreamReader xml(bytes);
    bool inFirstIed = false;
    bool inDtt = false;
    int currentAp = -1;
    QString ldInst;
    QString ldRef;
    QString lnName;
    QString lnClass;
    QString lnType;
    QString currentDataSet;
    QSet<QString> seenLds;

    bool inDoi = false;
    bool inVal = false;
    SclDoi pendingDoi;
    QVector<int> doiStack;
    QString valBuf;

    QString curLnTypeId;
    QString curDoTypeId;
    QString curDaTypeId;

    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement()) {
            const QStringRef tag = xml.name();
            if (tag == QLatin1String("IED") && inFirstIed) {
                inFirstIed = false;
                currentAp = -1;
            } else if (tag == QLatin1String("AccessPoint") && inFirstIed) {
                currentAp = -1;
            } else if (tag == QLatin1String("LDevice") && inFirstIed) {
                ldInst.clear();
                ldRef.clear();
            } else if ((tag == QLatin1String("LN") || tag == QLatin1String("LN0")) && inFirstIed) {
                lnName.clear();
                lnClass.clear();
                lnType.clear();
                currentDataSet.clear();
            } else if (tag == QLatin1String("DataSet") && inFirstIed) {
                currentDataSet.clear();
            } else if (tag == QLatin1String("Val") && inVal) {
                if (!doiStack.isEmpty()) {
                    const QString trimmed = valBuf.trimmed();
                    if (!trimmed.isEmpty()) {
                        pendingDoi.nodes[doiStack.last()].val = trimmed;
                    }
                }
                valBuf.clear();
                inVal = false;
            } else if ((tag == QLatin1String("DAI") || tag == QLatin1String("SDI")) && inDoi) {
                if (doiStack.size() > 1) {
                    doiStack.removeLast();
                }
            } else if (tag == QLatin1String("DOI") && inDoi) {
                doc->dois.append(pendingDoi);
                pendingDoi = SclDoi();
                doiStack.clear();
                inDoi = false;
                inVal = false;
            } else if (tag == QLatin1String("DataTypeTemplates")) {
                inDtt = false;
                curLnTypeId.clear();
                curDoTypeId.clear();
                curDaTypeId.clear();
            } else if (tag == QLatin1String("LNodeType")) {
                curLnTypeId.clear();
            } else if (tag == QLatin1String("DOType")) {
                curDoTypeId.clear();
            } else if (tag == QLatin1String("DAType")) {
                curDaTypeId.clear();
            }
            continue;
        }
        if (xml.isCharacters() && inVal) {
            valBuf += xml.text().toString();
            continue;
        }
        if (!xml.isStartElement()) {
            continue;
        }
        const QStringRef tag = xml.name();
        if (tag == QLatin1String("DataTypeTemplates")) {
            inDtt = true;
            continue;
        }
        if (inDtt) {
            if (tag == QLatin1String("LNodeType")) {
                curLnTypeId = xmlAttr(xml, "id");
            } else if (tag == QLatin1String("DO") && !curLnTypeId.isEmpty()) {
                SclDoDef def;
                def.type = xmlAttr(xml, "type");
                def.desc = xmlAttr(xml, "desc");
                const QString name = xmlAttr(xml, "name");
                if (!name.isEmpty()) {
                    doc->lnTypes[curLnTypeId].insert(name, def);
                }
            } else if (tag == QLatin1String("DOType")) {
                curDoTypeId = xmlAttr(xml, "id");
                if (!curDoTypeId.isEmpty()) {
                    doc->doTypes[curDoTypeId].cdc = xmlAttr(xml, "cdc");
                }
            } else if ((tag == QLatin1String("SDO") || tag == QLatin1String("DA")) &&
                       !curDoTypeId.isEmpty()) {
                SclTypeMember m;
                m.isSdo = (tag == QLatin1String("SDO"));
                m.name = xmlAttr(xml, "name");
                m.fc = xmlAttr(xml, "fc");
                m.bType = xmlAttr(xml, "bType");
                m.type = xmlAttr(xml, "type");
                if (!m.name.isEmpty()) {
                    doc->doTypes[curDoTypeId].members.append(m);
                }
            } else if (tag == QLatin1String("DAType")) {
                curDaTypeId = xmlAttr(xml, "id");
            } else if (tag == QLatin1String("BDA") && !curDaTypeId.isEmpty()) {
                SclTypeMember m;
                m.isSdo = false;
                m.name = xmlAttr(xml, "name");
                m.bType = xmlAttr(xml, "bType");
                m.type = xmlAttr(xml, "type");
                if (!m.name.isEmpty()) {
                    doc->daTypes[curDaTypeId].append(m);
                }
            }
            continue;
        }
        if (tag == QLatin1String("IED") && !doc->iedFound) {
            doc->iedFound = true;
            inFirstIed = true;
            doc->iedName = xmlAttr(xml, "name");
            if (doc->iedName.isEmpty()) {
                doc->iedName = fallbackName.trimmed();
            }
            doc->iedType = xmlAttr(xml, "type");
            doc->iedDesc = xmlAttr(xml, "desc");
            doc->manufacturer = xmlAttr(xml, "manufacturer");
            continue;
        }
        if (!inFirstIed) {
            continue;
        }
        if (tag == QLatin1String("AccessPoint")) {
            SclAccessPoint ap;
            ap.name = xmlAttr(xml, "name");
            ap.hasServer = false;
            ap.hasReport = false;
            ap.hasSetting = false;
            ap.hasGoose = false;
            ap.hasLog = false;
            currentAp = doc->accessPoints.size();
            doc->accessPoints.append(ap);
        } else if (tag == QLatin1String("Server") && currentAp >= 0) {
            doc->accessPoints[currentAp].hasServer = true;
        } else if (tag == QLatin1String("LDevice")) {
            ldInst = xmlAttr(xml, "inst");
            ldRef = clipText(doc->iedName + ldInst, 80);
            if (!ldRef.isEmpty() && !seenLds.contains(ldRef)) {
                seenLds.insert(ldRef);
                SclLogicalDevice ld;
                ld.ldInst = ldInst;
                ld.ldRef = ldRef;
                ld.accessPoint = currentAp;
                doc->allLogicalDevices.append(ld);
            }
        } else if (tag == QLatin1String("LN") || tag == QLatin1String("LN0")) {
            lnClass = xmlAttr(xml, "lnClass");
            if (lnClass.isEmpty() && tag == QLatin1String("LN0")) {
                lnClass = QStringLiteral("LLN0");
            }
            lnType = xmlAttr(xml, "lnType");
            lnName = xmlAttr(xml, "prefix") + lnClass + xmlAttr(xml, "inst");
            if (!ldInst.isEmpty() && !lnName.isEmpty() && !lnType.isEmpty()) {
                doc->lnTypesByPath.insert(ldInst + QLatin1Char('/') + lnName, lnType);
            }
        } else if (tag == QLatin1String("DataSet")) {
            currentDataSet = xmlAttr(xml, "name");
        } else if (tag == QLatin1String("ReportControl")) {
            const QString ds = xmlAttr(xml, "datSet");
            if (!ds.isEmpty()) {
                doc->reportDataSets.insert(dsKey(ldInst, ds));
            }
            if (currentAp >= 0) {
                doc->accessPoints[currentAp].hasReport = true;
            }
        } else if (tag == QLatin1String("GSEControl")) {
            const QString ds = xmlAttr(xml, "datSet");
            if (!ds.isEmpty()) {
                doc->gooseDataSets.insert(dsKey(ldInst, ds));
            }
            if (currentAp >= 0) {
                doc->accessPoints[currentAp].hasGoose = true;
            }
        } else if (tag == QLatin1String("LogControl")) {
            const QString ds = xmlAttr(xml, "datSet");
            if (!ds.isEmpty()) {
                doc->logDataSets.insert(dsKey(ldInst, ds));
            }
            if (currentAp >= 0) {
                doc->accessPoints[currentAp].hasLog = true;
            }
        } else if (tag == QLatin1String("SettingControl")) {
            if (currentAp >= 0) {
                doc->accessPoints[currentAp].hasSetting = true;
            }
        } else if (tag == QLatin1String("FCDA") && !currentDataSet.isEmpty()) {
            SclFcda fcda;
            fcda.ownerLd = ldInst;
            fcda.dataSet = currentDataSet;
            fcda.fc = xmlAttr(xml, "fc");
            fcda.ldInst = xmlAttr(xml, "ldInst");
            if (fcda.ldInst.isEmpty()) {
                fcda.ldInst = ldInst;
            }
            fcda.lnClass = xmlAttr(xml, "lnClass");
            fcda.lnName = xmlAttr(xml, "prefix") + fcda.lnClass + xmlAttr(xml, "lnInst");
            const QString fullDo = xmlAttr(xml, "doName");
            fcda.baseDo = fullDo.section(QLatin1Char('.'), 0, 0);
            if (fullDo.contains(QLatin1Char('.'))) {
                fcda.subDo = fullDo.section(QLatin1Char('.'), 1);
            }
            fcda.daName = xmlAttr(xml, "daName");
            if (!fcda.ldInst.isEmpty() && !fcda.lnName.isEmpty() && !fcda.baseDo.isEmpty()) {
                doc->fcdas.append(fcda);
            }
        } else if (tag == QLatin1String("DOI") && !ldRef.isEmpty() && !lnName.isEmpty()) {
            const QString doName = xmlAttr(xml, "name");
            if (!doName.isEmpty()) {
                pendingDoi = SclDoi();
                pendingDoi.ldInst = ldInst;
                pendingDoi.ldRef = ldRef;
                pendingDoi.lnName = lnName;
                pendingDoi.lnClass = lnClass;
                pendingDoi.lnType = lnType;
                pendingDoi.accessPoint = currentAp;
                SclNode root;
                root.tag = QStringLiteral("DOI");
                root.name = doName;
                root.desc = xmlAttr(xml, "desc");
                pendingDoi.nodes.append(root);
                doiStack.clear();
                doiStack.append(0);
                inDoi = true;
                inVal = false;
            }
        } else if (inDoi && (tag == QLatin1String("SDI") || tag == QLatin1String("DAI"))) {
            SclNode node;
            node.tag = tag.toString();
            node.name = xmlAttr(xml, "name");
            node.desc = xmlAttr(xml, "desc");
            node.sAddr = xmlAttr(xml, "sAddr");
            node.ix = xmlAttr(xml, "ix");
            const int idx = pendingDoi.nodes.size();
            pendingDoi.nodes.append(node);
            if (!doiStack.isEmpty()) {
                pendingDoi.nodes[doiStack.last()].children.append(idx);
            }
            doiStack.append(idx);
        } else if (inDoi && tag == QLatin1String("Val")) {
            inVal = true;
            valBuf.clear();
        }
    }

    if (xml.hasError()) {
        setError(error, StudioUi::tr("SCL/ICD 解析错误：%1").arg(xml.errorString()));
        return false;
    }
    if (!doc->iedFound || doc->iedName.isEmpty()) {
        setError(error, StudioUi::tr("文件中未找到有效的 IED 节点"));
        return false;
    }
    keepMmsAccessPoints(doc);
    return true;
}

void mergeBinding(FcdaBinding *target, const SclDocument &doc, const SclFcda &fcda) {
    const QString key = dsKey(fcda.ownerLd, fcda.dataSet);
    const QString dsLower = fcda.dataSet.toLower();
    const bool isGoose = doc.gooseDataSets.contains(key) || dsLower.contains(QLatin1String("goose"));
    if (isGoose) {
        if (target->gooseDataSet.isEmpty()) {
            target->gooseDataSet = fcda.dataSet;
            target->gooseFc = fcda.fc;
            target->gooseDaName = fcda.daName;
        }
        return;
    }
    int priority = 2;
    if (doc.reportDataSets.contains(key) || fcda.fc == QLatin1String("SG") ||
        fcda.fc == QLatin1String("SE") || dsLower.contains(QLatin1String("setting"))) {
        priority = 3;
    } else if (doc.logDataSets.contains(key) || dsLower.startsWith(QLatin1String("dslog"))) {
        priority = 1;
    }
    if (target->mmsDataSet.isEmpty() || priority > target->mmsPriority) {
        target->mmsDataSet = fcda.dataSet;
        target->mmsFc = fcda.fc;
        target->mmsDaName = fcda.daName;
        target->mmsPriority = priority;
    }
}

void populateTypeTraits(const SclDocument &doc, const QString &doTypeId, IcdSignalItem *sig) {
    sig->doTypeId = doTypeId;
    if (doTypeId.isEmpty() || !doc.doTypes.contains(doTypeId)) {
        return;
    }
    const SclDoType &dt = doc.doTypes.value(doTypeId);
    sig->cdc = dt.cdc;
    for (int i = 0; i < dt.members.size(); ++i) {
        const SclTypeMember &m = dt.members.at(i);
        if (!m.isSdo) {
            if (m.fc == QLatin1String("CO") || m.name == QLatin1String("Oper") ||
                m.name == QLatin1String("SBOw")) {
                sig->hasCoMember = true;
            }
            if (m.name == QLatin1String("q")) {
                sig->hasQMember = true;
            } else if (m.name == QLatin1String("t")) {
                sig->hasTMember = true;
            } else if (m.name == QLatin1String("phsA") || m.name == QLatin1String("phsB") ||
                       m.name == QLatin1String("phsC")) {
                sig->hasPhsMembers = true;
            } else if (m.name == QLatin1String("dirGeneral") || m.name == QLatin1String("dirPhsA")) {
                sig->isDirectional = true;
            }
        }
    }
    if (sig->cdc == QLatin1String("ACD")) {
        sig->isDirectional = true;
    }
}

void applyFcdaBinding(const QHash<QString, FcdaBinding> &exactMap,
                      const QHash<QString, FcdaBinding> &baseMap, IcdSignalItem *sig) {
    const QString exactKey = icdSignalKey(sig->ldInst, sig->lnName, sig->baseDo, sig->subDo);
    const QString baseKey = icdSignalKey(sig->ldInst, sig->lnName, sig->baseDo, QString());
    if (exactMap.contains(exactKey)) {
        const FcdaBinding b = exactMap.value(exactKey);
        sig->mmsDataSet = b.mmsDataSet;
        sig->mmsFc = b.mmsFc;
        sig->mmsDaName = b.mmsDaName;
        sig->gooseDataSet = b.gooseDataSet;
        sig->gooseDaName = b.gooseDaName;
        return;
    }
    if (baseMap.contains(baseKey)) {
        const FcdaBinding b = baseMap.value(baseKey);
        sig->mmsDataSet = b.mmsDataSet;
        sig->mmsFc = b.mmsFc;
        sig->mmsDaName = b.mmsDaName;
        sig->gooseDataSet = b.gooseDataSet;
        sig->gooseDaName = b.gooseDaName;
    }
}

void expandDoiSignals(const SclDocument &doc, const SclDoi &doi,
                      const QHash<QString, FcdaBinding> &exactMap,
                      const QHash<QString, FcdaBinding> &baseMap,
                      QVector<IcdSignalItem> *signalsList, QSet<QString> *seenKeys) {
    if (doi.nodes.isEmpty()) {
        return;
    }
    const SclNode &root = doi.nodes.at(0);
    const SclDoDef doDef = doc.lnTypes.value(doi.lnType).value(root.name);
    const QHash<QString, SclDoType>::const_iterator doTypeIt = doc.doTypes.constFind(doDef.type);
    const SclDoType *doType = doTypeIt != doc.doTypes.constEnd() ? &doTypeIt.value() : nullptr;

    const QString doiDesc = pickObjectDescription(doi.nodes, doDef);
    const QString doiCtlModel = directDaiValue(doi.nodes, 0, QStringLiteral("ctlModel"));
    const QString doiUnits = extractUnitText(doi.nodes, 0);
    const QString doiNumHar = directDaiValue(doi.nodes, 0, QStringLiteral("numHar"));

    QHash<QString, QString> sdoTypeMap;
    if (doType != nullptr) {
        for (int i = 0; i < doType->members.size(); ++i) {
            if (doType->members.at(i).isSdo) {
                sdoTypeMap.insert(doType->members.at(i).name, doType->members.at(i).type);
            }
        }
    }

    // 识别复合相别/序分量/谐波相别 SDI（如 WYE 的 phsA/B/C、DEL 的 phsAB/BC/CA、SEQ 的 c1/c2/c3、HWYE 的 phsAHar/BHar/CHar）。
    QVector<int> subNodeIndices;
    QSet<QString> seenSubNames;
    for (int i = 0; i < root.children.size(); ++i) {
        const int childIdx = root.children.at(i);
        const SclNode &child = doi.nodes.at(childIdx);
        if (child.tag != QLatin1String("SDI") || child.name.isEmpty()) {
            continue;
        }
        const bool isSubChannel = sdoTypeMap.contains(child.name) || isPhaseOrSeqName(child.name) ||
                                  isHarmonicPhaseName(child.name);
        if (isSubChannel && !seenSubNames.contains(child.name)) {
            seenSubNames.insert(child.name);
            subNodeIndices.append(childIdx);
        }
    }

    if (!subNodeIndices.isEmpty()) {
        for (int i = 0; i < subNodeIndices.size(); ++i) {
            const int childIdx = subNodeIndices.at(i);
            const SclNode &child = doi.nodes.at(childIdx);
            IcdSignalItem sig;
            sig.ldInst = doi.ldInst;
            sig.ldRef = doi.ldRef;
            sig.lnName = doi.lnName;
            sig.lnClass = doi.lnClass;
            sig.baseDo = root.name;
            sig.subDo = child.name;
            const QString subTypeId = sdoTypeMap.value(child.name);
            populateTypeTraits(doc, subTypeId.isEmpty() ? doDef.type : subTypeId, &sig);
            if (sig.cdc.isEmpty() && doType != nullptr) {
                sig.cdc = doType->cdc;
            }
            sig.desc = pickPhaseDescription(doi.nodes, childIdx, doiDesc);
            sig.unitText = extractUnitText(doi.nodes, childIdx);
            if (sig.unitText.isEmpty()) {
                sig.unitText = doiUnits;
            }
            extractAnalogConfig(doi.nodes, childIdx, &sig);
            extractAnalogConfig(doi.nodes, 0, &sig);
            sig.numHar = doiNumHar;
            sig.ctlModel = doiCtlModel;
            sig.sAddr = extractPreferredSAddr(doi.nodes, childIdx, false);
            applyFcdaBinding(exactMap, baseMap, &sig);
            signalsList->append(sig);
            seenKeys->insert(icdSignalKey(sig.ldInst, sig.lnName, sig.baseDo, sig.subDo));
        }
        seenKeys->insert(icdSignalKey(doi.ldInst, doi.lnName, root.name, QString()));
        return;
    }

    // 若 DOI 未显式展开 SDI，但 DOType 声明了 SDO（如 WYE/DEL/SEQ），按 SDO 顺序补齐各相别子通道。
    if (subNodeIndices.isEmpty() && doType != nullptr && !sdoTypeMap.isEmpty()) {
        const QString baseSAddr = extractPreferredSAddr(doi.nodes, 0, false);
        for (int i = 0; i < doType->members.size(); ++i) {
            const SclTypeMember &m = doType->members.at(i);
            if (!m.isSdo) {
                continue;
            }
            IcdSignalItem sig;
            sig.ldInst = doi.ldInst;
            sig.ldRef = doi.ldRef;
            sig.lnName = doi.lnName;
            sig.lnClass = doi.lnClass;
            sig.baseDo = root.name;
            sig.subDo = m.name;
            populateTypeTraits(doc, m.type.isEmpty() ? doDef.type : m.type, &sig);
            if (sig.cdc.isEmpty()) {
                sig.cdc = doType->cdc;
            }
            sig.desc = doiDesc.isEmpty() ? (root.name + QLatin1Char('.') + m.name)
                                         : (doiDesc + QLatin1Char(' ') + phaseLabel(m.name));
            sig.unitText = doiUnits;
            extractAnalogConfig(doi.nodes, 0, &sig);
            sig.numHar = doiNumHar;
            sig.ctlModel = doiCtlModel;
            sig.sAddr = baseSAddr;
            applyFcdaBinding(exactMap, baseMap, &sig);
            signalsList->append(sig);
            seenKeys->insert(icdSignalKey(sig.ldInst, sig.lnName, sig.baseDo, sig.subDo));
        }
        seenKeys->insert(icdSignalKey(doi.ldInst, doi.lnName, root.name, QString()));
        return;
    }

    IcdSignalItem sig;
    sig.ldInst = doi.ldInst;
    sig.ldRef = doi.ldRef;
    sig.lnName = doi.lnName;
    sig.lnClass = doi.lnClass;
    sig.baseDo = root.name;
    populateTypeTraits(doc, doDef.type, &sig);
    sig.desc = doiDesc;
    sig.ctlModel = doiCtlModel;
    sig.unitText = doiUnits;
    extractAnalogConfig(doi.nodes, 0, &sig);
    sig.numHar = doiNumHar;
    sig.hasOperNode = subtreeHasTagName(doi.nodes, 0, QStringLiteral("Oper")) ||
                      subtreeHasTagName(doi.nodes, 0, QStringLiteral("SBOw"));
    const bool preferControl = sig.hasCoMember || sig.hasOperNode ||
                               sig.cdc == QLatin1String("SPC") || sig.cdc == QLatin1String("DPC");
    sig.sAddr = extractPreferredSAddr(doi.nodes, 0, preferControl);
    applyFcdaBinding(exactMap, baseMap, &sig);
    signalsList->append(sig);
    seenKeys->insert(icdSignalKey(sig.ldInst, sig.lnName, sig.baseDo, QString()));
}

bool matchesAny(const QString &value, const char *const *names) {
    for (int i = 0; names[i] != nullptr; ++i) {
        if (value == QLatin1String(names[i])) {
            return true;
        }
    }
    return false;
}

const char *const kStatusCdcs[] = {"SPS", "DPS", "INS", "ENS", nullptr};
/* 可控的 CDC；ctlModel 为 status-only 时只能读状态，按遥信处理。 */
const char *const kControllableCdcs[] = {"SPC", "DPC", "INC", "ENC", "BSC", "ISC", nullptr};
const char *const kSettingCdcs[] = {"ASG", "ING", "SPG", "STG", "ENG", "CURVE", "CSG", "ORG", nullptr};

/*
 * 软压板：数据集名标明是压板（dsRelayEna、dsRelayFunEn……），或名称、描述是压板而所在数据集不是开入、告警。
 * 开入、告警数据集里的「XX硬压板」「软压板错」是遥信。定值类 CDC 只有描述明写「软压板」才算（PTOC 的 Enable
 * 这类投退是控制字定值）；CILO 的 EnaOpn/EnaCls 是允许分合的状态。名称按 IEC 61850-7-4 的习惯：Ena 开头，
 * 或以 Ena、Strp（出口压板，如 PTRC 的 TrStrp）加序号结尾。
 */
bool isSoftSwitchSignal(const IcdSignalItem &sig, const QString &cdcUpper, const QString &dsLower,
                        const QString &lnUpper) {
    static const QRegularExpression strapDataSet(QStringLiteral("relayena|funen|strap|ena\\d*$"));
    if (strapDataSet.match(dsLower).hasMatch()) {
        return true;
    }
    if (dsLower.contains(QLatin1String("din")) || dsLower.contains(QLatin1String("alarm")) ||
        dsLower.contains(QLatin1String("warn"))) {
        return false;
    }
    if (matchesAny(cdcUpper, kSettingCdcs) || lnUpper == QLatin1String("CILO")) {
        return sig.desc.contains(QStringLiteral("软压板"));
    }
    static const QRegularExpression strapName(QStringLiteral("^Ena|Ena\\d*$|Strp\\d*$"));
    if (strapName.match(sig.baseDo).hasMatch()) {
        return true;
    }
    return sig.desc.contains(QStringLiteral("压板")) && !sig.desc.contains(QStringLiteral("硬压板"));
}

bool isSettingSignal(const QString &cdcUpper, const QString &dsLower) {
    return matchesAny(cdcUpper, kSettingCdcs) || dsLower.contains(QLatin1String("setting")) ||
           dsLower.contains(QLatin1String("dssg")) || dsLower.contains(QLatin1String("setgrp")) ||
           (dsLower.contains(QLatin1String("parameter")) && cdcUpper != QLatin1String("SPS") &&
            cdcUpper != QLatin1String("DPS"));
}

bool isControlSignal(const IcdSignalItem &sig, const QString &cdcUpper, const QString &fcUpper,
                     const QString &lnUpper, bool statusOnly) {
    if (fcUpper == QLatin1String("CO")) {
        return true;
    }
    if (!statusOnly &&
        (cdcUpper == QLatin1String("SPC") || cdcUpper == QLatin1String("DPC") ||
         cdcUpper == QLatin1String("BSC") || cdcUpper == QLatin1String("ISC") ||
         (cdcUpper == QLatin1String("INC") && (sig.hasCoMember || sig.hasOperNode)))) {
        return true;
    }
    return (lnUpper == QLatin1String("CSWI") || lnUpper == QLatin1String("XCBR") ||
            lnUpper == QLatin1String("XSWI")) &&
           (sig.baseDo == QLatin1String("OpOpn") || sig.baseDo == QLatin1String("OpCls"));
}

/*
 * 遥测：功能约束是 MX，或 CDC 是测量类。只凭 LN 类（MMXU、ZBAT、SIML……）判遥测时，排除 ST 功能约束和
 * 状态类 CDC：这些 LN 里也有告警、健康状态（实测油色谱 SIML 的 H2Alm、蓄电池 ZBAT 的单体故障、MMXU 的
 * 外部健康），原先被当成遥测读 mag$f。
 */
bool isAnalogSignal(const QString &cdcUpper, const QString &fcUpper, const QString &lnUpper) {
    static const char *const kAnalogCdcs[] = {"MV",   "CMV",  "WYE", "DEL", "SEQ",
                                              "HWYE", "HDEL", "HMV", "SAV", nullptr};
    static const char *const kAnalogLns[] = {"MMXU", "MMXN", "MSQI", "MHAI", "MSTA", "MFLK",
                                             "ZBAT", "ZINV", "STMP", "SIML", nullptr};
    if (fcUpper == QLatin1String("MX") || matchesAny(cdcUpper, kAnalogCdcs)) {
        return true;
    }
    if (fcUpper == QLatin1String("ST") || matchesAny(cdcUpper, kStatusCdcs) ||
        matchesAny(cdcUpper, kControllableCdcs)) {
        return false;
    }
    return matchesAny(lnUpper, kAnalogLns);
}

/* 遥信：ST 功能约束、状态类 CDC，以及 ctlModel 为 status-only 的可控 CDC（实测 PTRC 的出口压板 TrStrp、
 * RREC 的 StopRecEna 是 status-only 的 SPC，原先落到装置信息里，读不到状态）。 */
bool isDigitalSignal(const QString &cdcUpper, const QString &fcUpper, const QString &lnUpper) {
    static const char *const kStatusLns[] = {"GGIO", "XCBR", "XSWI", "CSWI", "CILO", "CALH",
                                             "LPHD", "LLN0", "SCLI", "LTSM", "GAPC", nullptr};
    return fcUpper == QLatin1String("ST") || matchesAny(cdcUpper, kStatusCdcs) ||
           matchesAny(cdcUpper, kControllableCdcs) || matchesAny(lnUpper, kStatusLns);
}

IcdPointCategory classifyIcdSignal(const IcdSignalItem &sig) {
    const QString cdcUpper = sig.cdc.toUpper();
    if (isMetaDoName(sig.baseDo) || cdcUpper == QLatin1String("DPL") ||
        cdcUpper == QLatin1String("LPL")) {
        return IcdPointCategory::UnitInfo;
    }
    const QString dsLower = sig.mmsDataSet.toLower();
    const QString fcUpper = sig.mmsFc.toUpper();
    const QString lnUpper = sig.lnClass.toUpper();
    const bool statusOnly = sig.ctlModel.compare(QLatin1String("status-only"), Qt::CaseInsensitive) == 0;

    // 定值组里的（SG、SE）一律是定值：保护功能的 Enable 投退名字像压板，其实是控制字定值。
    if (fcUpper == QLatin1String("SG") || fcUpper == QLatin1String("SE")) {
        return IcdPointCategory::Setting;
    }
    if (isSoftSwitchSignal(sig, cdcUpper, dsLower, lnUpper)) {
        return IcdPointCategory::SoftSwitch;
    }
    if (isSettingSignal(cdcUpper, dsLower)) {
        return IcdPointCategory::Setting;
    }
    if (!statusOnly && (cdcUpper == QLatin1String("APC") || cdcUpper == QLatin1String("BAC"))) {
        return IcdPointCategory::Setpoint;
    }
    if (isControlSignal(sig, cdcUpper, fcUpper, lnUpper, statusOnly)) {
        return IcdPointCategory::Control;
    }
    if (lnUpper == QLatin1String("MMTR") || cdcUpper == QLatin1String("BCR") ||
        dsLower.contains(QLatin1String("energy")) || dsLower.contains(QLatin1String("meter"))) {
        return IcdPointCategory::Power;
    }
    if (dsLower.contains(QLatin1String("relayrec")) || dsLower.contains(QLatin1String("everdre")) ||
        lnUpper == QLatin1String("RDRE") || lnUpper == QLatin1String("RFLO") ||
        lnUpper == QLatin1String("RADR") || lnUpper == QLatin1String("RBDR")) {
        return IcdPointCategory::Wave;
    }
    if (cdcUpper == QLatin1String("ACT") || cdcUpper == QLatin1String("ACD") ||
        dsLower.contains(QLatin1String("trip")) ||
        (lnUpper.startsWith(QLatin1Char('P')) &&
         (sig.baseDo == QLatin1String("Op") || sig.baseDo == QLatin1String("Str") ||
          sig.baseDo == QLatin1String("Tr"))) ||
        (dsLower.contains(QLatin1String("eveqvvr")) && fcUpper != QLatin1String("MX") &&
         cdcUpper != QLatin1String("MV"))) {
        return IcdPointCategory::Event;
    }
    if (isAnalogSignal(cdcUpper, fcUpper, lnUpper)) {
        if (dsLower.contains(QLatin1String("relayain"))) {
            return IcdPointCategory::Measure;
        }
        return IcdPointCategory::Analog;
    }
    if (isDigitalSignal(cdcUpper, fcUpper, lnUpper)) {
        return IcdPointCategory::Digital;
    }
    return IcdPointCategory::UnitInfo;
}

int appDataTypeOf(IcdPointCategory cat) {
    switch (cat) {
    case IcdPointCategory::Analog:
    case IcdPointCategory::Measure:
        return 1;
    case IcdPointCategory::Digital:
        return 2;
    case IcdPointCategory::Control:
    case IcdPointCategory::Setpoint:
        return 3;
    case IcdPointCategory::Setting:
        return 4;
    case IcdPointCategory::Power:
        return 5;
    case IcdPointCategory::Event:
    case IcdPointCategory::Wave:
        return 6;
    case IcdPointCategory::SoftSwitch:
        return 7;
    case IcdPointCategory::UnitInfo:
        break;
    }
    return 1;
}

/* MMS 变量名里的功能约束。遥控、遥调一律是 CO：对象同时在报告数据集里时数据集给的是 ST、MX，
 * 拿它拼出来的 LN$ST$Pos$Oper$ctlVal 在装置上不存在。 */
QString defaultFcOf(IcdPointCategory cat, const QString &mmsFc) {
    if (cat == IcdPointCategory::Control || cat == IcdPointCategory::Setpoint) {
        return QStringLiteral("CO");
    }
    if (!mmsFc.isEmpty()) {
        return mmsFc;
    }
    switch (cat) {
    case IcdPointCategory::Analog:
    case IcdPointCategory::Measure:
        return QStringLiteral("MX");
    case IcdPointCategory::Control:
    case IcdPointCategory::Setpoint:
        return QStringLiteral("CO");
    case IcdPointCategory::Setting:
        return QStringLiteral("SG");
    case IcdPointCategory::UnitInfo:
        return QStringLiteral("DC");
    case IcdPointCategory::Digital:
    case IcdPointCategory::Power:
    case IcdPointCategory::Event:
    case IcdPointCategory::SoftSwitch:
    case IcdPointCategory::Wave:
        return QStringLiteral("ST");
    }
    return QStringLiteral("ST");
}

QString resolveAttributeLevel(const IcdSignalItem &sig, IcdPointCategory cat, int *mmsDataType) {
    // 数据集里的属性名（stVal、mag.f）是状态的层级，遥控、遥调要用 Oper 下的层级。
    const bool control = cat == IcdPointCategory::Control || cat == IcdPointCategory::Setpoint;
    if (!sig.mmsDaName.isEmpty() && !control) {
        QString da = sig.mmsDaName;
        da.replace(QLatin1Char('.'), QLatin1Char('$'));
        *mmsDataType = (cat == IcdPointCategory::Analog || cat == IcdPointCategory::Measure) ? 4 : 1;
        return da;
    }
    const QString cdc = sig.cdc.toUpper();
    if (cdc == QLatin1String("CMV") || cdc == QLatin1String("WYE") ||
        cdc == QLatin1String("DEL") || cdc == QLatin1String("SEQ")) {
        *mmsDataType = 4;
        return QStringLiteral("cVal$mag$f");
    }
    if (cdc == QLatin1String("MV") || cdc == QLatin1String("SAV")) {
        *mmsDataType = 4;
        return QStringLiteral("mag$f");
    }
    if (cdc == QLatin1String("HWYE") || cdc == QLatin1String("HDEL")) {
        *mmsDataType = 4;
        return QStringLiteral("mag$f");
    }
    if (cdc == QLatin1String("HMV")) {
        *mmsDataType = 4;
        return QStringLiteral("har$mag$f");
    }
    if (cdc == QLatin1String("ASG")) {
        *mmsDataType = 4;
        return QStringLiteral("setMag$f");
    }
    if (cdc == QLatin1String("ING")) {
        *mmsDataType = 3;
        return QStringLiteral("setVal");
    }
    if (cdc == QLatin1String("SPG")) {
        *mmsDataType = 1;
        return QStringLiteral("setVal");
    }
    if (cdc == QLatin1String("STG")) {
        *mmsDataType = 5;
        return QStringLiteral("setVal");
    }
    if (cdc == QLatin1String("ACT") || cdc == QLatin1String("ACD")) {
        *mmsDataType = 1;
        return QStringLiteral("general");
    }
    if (cdc == QLatin1String("DPS") || cdc == QLatin1String("DPC")) {
        *mmsDataType = 2;
        return cat == IcdPointCategory::Control ? QStringLiteral("Oper$ctlVal")
                                                : QStringLiteral("stVal");
    }
    if (cdc == QLatin1String("INS") || cdc == QLatin1String("ENS") ||
        cdc == QLatin1String("INC") || cdc == QLatin1String("BSC") ||
        cdc == QLatin1String("ISC") || cdc == QLatin1String("BCR")) {
        *mmsDataType = 3;
        return cat == IcdPointCategory::Control ? QStringLiteral("Oper$ctlVal")
                                                : QStringLiteral("stVal");
    }
    if (cdc == QLatin1String("APC") || cdc == QLatin1String("BAC")) {
        *mmsDataType = 4;
        return QStringLiteral("Oper$ctlVal$f");
    }
    if (cdc == QLatin1String("DPL") || cdc == QLatin1String("LPL")) {
        *mmsDataType = 5;
        return QStringLiteral("dU");
    }
    if (cat == IcdPointCategory::Control) {
        *mmsDataType = 1;
        return QStringLiteral("Oper$ctlVal");
    }
    if (cat == IcdPointCategory::Analog || cat == IcdPointCategory::Measure) {
        *mmsDataType = 4;
        return QStringLiteral("mag$f");
    }
    if (cat == IcdPointCategory::Setting) {
        *mmsDataType = 4;
        return QStringLiteral("setMag$f");
    }
    *mmsDataType = 1;
    return QStringLiteral("stVal");
}

QString pickServerAccessPoint(const SclDocument &doc) {
    for (int i = 0; i < doc.accessPoints.size(); ++i) {
        const SclAccessPoint &ap = doc.accessPoints.at(i);
        if (ap.hasServer && (ap.hasReport || ap.hasSetting)) {
            return ap.name;
        }
    }
    for (int i = 0; i < doc.accessPoints.size(); ++i) {
        const SclAccessPoint &ap = doc.accessPoints.at(i);
        if (ap.hasServer && !ap.hasGoose) {
            return ap.name;
        }
    }
    for (int i = 0; i < doc.accessPoints.size(); ++i) {
        if (doc.accessPoints.at(i).hasServer) {
            return doc.accessPoints.at(i).name;
        }
    }
    return doc.iedName;
}

QString resolveModelName(const SclDocument &doc, const QString &fallbackName) {
    const bool isGenericIed =
        doc.iedName.isEmpty() || doc.iedName.compare(QLatin1String("TEMPLATE"), Qt::CaseInsensitive) == 0;
    if (!isGenericIed) {
        return clipText(doc.iedName, 80);
    }
    const bool hasGoodType =
        !doc.iedType.isEmpty() &&
        doc.iedType.compare(QLatin1String("TEMPLATE"), Qt::CaseInsensitive) != 0 &&
        doc.iedType.compare(QLatin1String("generalType"), Qt::CaseInsensitive) != 0;
    if (hasGoodType) {
        return clipText(doc.iedType, 80);
    }
    const QString stem = fallbackName.trimmed();
    return clipText(stem.isEmpty() ? doc.iedName : stem, 80);
}

QString buildExtInfo(const IcdSignalItem &sig) {
    QStringList parts;
    if (!sig.unitText.isEmpty()) {
        parts.append(QStringLiteral("单位=%1").arg(sig.unitText));
    }
    if (!sig.scaleFactor.isEmpty()) {
        parts.append(QStringLiteral("系数=%1").arg(sig.scaleFactor));
    }
    if (!sig.offset.isEmpty()) {
        parts.append(QStringLiteral("偏移=%1").arg(sig.offset));
    }
    if (!sig.deadband.isEmpty()) {
        parts.append(QStringLiteral("死区=%1").arg(sig.deadband));
    }
    if (!sig.zeroDeadband.isEmpty()) {
        parts.append(QStringLiteral("零漂死区=%1").arg(sig.zeroDeadband));
    }
    if (!sig.hhLim.isEmpty()) {
        parts.append(QStringLiteral("上上限=%1").arg(sig.hhLim));
    }
    if (!sig.hLim.isEmpty()) {
        parts.append(QStringLiteral("上限=%1").arg(sig.hLim));
    }
    if (!sig.lLim.isEmpty()) {
        parts.append(QStringLiteral("下限=%1").arg(sig.lLim));
    }
    if (!sig.llLim.isEmpty()) {
        parts.append(QStringLiteral("下下限=%1").arg(sig.llLim));
    }
    if (!sig.rangeMax.isEmpty()) {
        parts.append(QStringLiteral("最大=%1").arg(sig.rangeMax));
    }
    if (!sig.rangeMin.isEmpty()) {
        parts.append(QStringLiteral("最小=%1").arg(sig.rangeMin));
    }
    if (!sig.stepSize.isEmpty()) {
        parts.append(QStringLiteral("步长=%1").arg(sig.stepSize));
    }
    if (!sig.numHar.isEmpty()) {
        parts.append(QStringLiteral("谐波=%1").arg(sig.numHar));
    }
    return parts.join(QStringLiteral("; "));
}

QHash<QString, QString> parseExtInfo(const QString &text) {
    QHash<QString, QString> map;
    const QStringList parts = text.split(QLatin1Char(';'));
    for (int i = 0; i < parts.size(); ++i) {
        const QString item = parts.at(i).trimmed();
        const int eq = item.indexOf(QLatin1Char('='));
        if (eq > 0) {
            map.insert(item.left(eq).trimmed(), item.mid(eq + 1).trimmed());
        }
    }
    return map;
}

QString preferredMaxValue(const IcdSignalItem &sig) {
    if (isValidNumber(sig.rangeMax)) {
        return sig.rangeMax;
    }
    if (isValidNumber(sig.hhLim)) {
        return sig.hhLim;
    }
    if (isValidNumber(sig.hLim)) {
        return sig.hLim;
    }
    return QString();
}

RecordRow buildIcdPointRow(const TableDef &pointDef, int pointId, int waveSeq,
                           const IcdSignalItem &sig, IcdPointCategory cat, const QString &mmsVar,
                           const QString &dataSet, const QString &level, int mmsDataType) {
    RecordRow row(pointDef.columns.size());
    setCell(pointDef, &row, "ID", QString::number(pointId));
    const QString fallbackName =
        sig.subDo.isEmpty() ? sig.baseDo : (sig.baseDo + QLatin1Char('.') + sig.subDo);
    const QString desc = sig.desc.isEmpty() ? fallbackName : sig.desc;
    const QString sAddr = clipText(sig.sAddr, 80);
    const QString extInfo = clipText(buildExtInfo(sig), 1200);
    const QString typeCode = QString::number(mmsDataType);
    const QString gooseDs = clipText(sig.gooseDataSet, 80);
    const QString gooseLevel =
        sig.gooseDataSet.isEmpty()
            ? QString()
            : clipText(sig.gooseDaName.isEmpty() ? level : sig.gooseDaName, 80);
    const QString maxVal = preferredMaxValue(sig);

    switch (cat) {
    case IcdPointCategory::Analog:
        setCell(pointDef, &row, "YCTYPE", QStringLiteral("1"));
        setCell(pointDef, &row, "YCPROPERTYNAME", clipText(desc, 120));
        if (isValidNumber(sig.scaleFactor)) {
            setCell(pointDef, &row, "YCSCALE", sig.scaleFactor);
        }
        if (!maxVal.isEmpty()) {
            setCell(pointDef, &row, "YCMAXVALUE", maxVal);
        }
        setCell(pointDef, &row, "YCMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "YCMMSDATATYPE61850", typeCode);
        setCell(pointDef, &row, "YCDATASETNAME61850", dataSet);
        setCell(pointDef, &row, "YCLEVEL61850", level);
        setCell(pointDef, &row, "YCGOOSEDATASETNAME", gooseDs);
        setCell(pointDef, &row, "YCGOOSELEVEL61850", gooseLevel);
        setCell(pointDef, &row, "YCSADDR61850", sAddr);
        if (!extInfo.isEmpty()) {
            setCell(pointDef, &row, "YCEXTINFO", extInfo);
        }
        break;
    case IcdPointCategory::Measure:
        setCell(pointDef, &row, "MEASURETYPENAME", clipText(desc, 200));
        if (isValidNumber(sig.scaleFactor)) {
            setCell(pointDef, &row, "MEASURESCALE", sig.scaleFactor);
        }
        setCell(pointDef, &row, "MEASUREMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "MEASUREMMSDATATYPE61850", typeCode);
        setCell(pointDef, &row, "MEASUREDATASETNAME61850", dataSet);
        setCell(pointDef, &row, "MEASURELEVEL61850", level);
        setCell(pointDef, &row, "MEASURESADDR61850", sAddr);
        if (!extInfo.isEmpty()) {
            setCell(pointDef, &row, "BHYCEXTINFO", extInfo);
        }
        break;
    case IcdPointCategory::Digital:
        setCell(pointDef, &row, "YXTYPE", clipText(desc, 200));
        setCell(pointDef, &row, "YXMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "YXMMSDATATYPE61850", typeCode);
        setCell(pointDef, &row, "YXDATASETNAME61850", dataSet);
        setCell(pointDef, &row, "YXLEVEL61850", level);
        setCell(pointDef, &row, "YXSOESTVALLEVEL61850", level);
        if (sig.hasQMember) {
            setCell(pointDef, &row, "YXSOEQLEVEL61850", QStringLiteral("q"));
        }
        if (sig.hasTMember) {
            setCell(pointDef, &row, "YXSOETLEVEL61850", QStringLiteral("t"));
        }
        setCell(pointDef, &row, "YXGOOSEDATASETNAME", gooseDs);
        setCell(pointDef, &row, "YXGOOSELEVEL61850", gooseLevel);
        setCell(pointDef, &row, "YXSADDR61850", sAddr);
        break;
    case IcdPointCategory::Control:
        setCell(pointDef, &row, "YKTYPE", clipText(desc, 200));
        setCell(pointDef, &row, "YKMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "YKMMSDATATYPE61850", typeCode);
        setCell(pointDef, &row, "YKSADDR61850", sAddr);
        break;
    case IcdPointCategory::Setpoint:
        setCell(pointDef, &row, "YSTYPE", QStringLiteral("1"));
        setCell(pointDef, &row, "YSNAME", clipText(desc, 200));
        setCell(pointDef, &row, "YSMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "YSMMSDATATYPE61850", typeCode);
        setCell(pointDef, &row, "YSSADDR61850", sAddr);
        break;
    case IcdPointCategory::Power:
        setCell(pointDef, &row, "YMTYPE", clipText(desc, 200));
        setCell(pointDef, &row, "YMSADDR61850", sAddr);
        setCell(pointDef, &row, "YMEXTINFO", mmsVar);
        break;
    case IcdPointCategory::Event:
        setCell(pointDef, &row, "EVENTTYPENAME", clipText(desc, 200));
        setCell(pointDef, &row, "EVENTDATASETNAME61850", dataSet);
        setCell(pointDef, &row, "EVENTMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "EVENTGENERALLEVEL61850", level);
        if (sig.hasPhsMembers) {
            setCell(pointDef, &row, "EVENTPHSALEVEL61850", QStringLiteral("phsA"));
            setCell(pointDef, &row, "EVENTPHSBLEVEL61850", QStringLiteral("phsB"));
            setCell(pointDef, &row, "EVENTPHSCLEVEL61850", QStringLiteral("phsC"));
            setCell(pointDef, &row, "EVENTNEUTLEVEL61850", QStringLiteral("neut"));
        }
        if (sig.isDirectional) {
            setCell(pointDef, &row, "EVENTISDIRECTION61850", QStringLiteral("1"));
            setCell(pointDef, &row, "EVENTDIRPHSALEVEL61850", QStringLiteral("dirPhsA"));
            setCell(pointDef, &row, "EVENTDIRPHSBLEVEL61850", QStringLiteral("dirPhsB"));
            setCell(pointDef, &row, "EVENTDIRPHSCLEVEL61850", QStringLiteral("dirPhsC"));
            setCell(pointDef, &row, "EVENTDIRNEUTLEVEL61850", QStringLiteral("dirNeut"));
        }
        if (sig.hasQMember) {
            setCell(pointDef, &row, "EVENTQLEVEL61850", QStringLiteral("q"));
        }
        if (sig.hasTMember) {
            setCell(pointDef, &row, "EVENTTLEVEL61850", QStringLiteral("t"));
        }
        setCell(pointDef, &row, "EVENTSADDR61850", sAddr);
        break;
    case IcdPointCategory::SoftSwitch:
        setCell(pointDef, &row, "SOFTSWITCHNAME", clipText(desc, 200));
        setCell(pointDef, &row, "SOFTSWITCHSADDR61850", sAddr);
        break;
    case IcdPointCategory::Setting:
        setCell(pointDef, &row, "DEFTYPENAME", clipText(desc, 200));
        if (isValidNumber(sig.scaleFactor)) {
            setCell(pointDef, &row, "DEFSCALE", sig.scaleFactor);
        }
        setCell(pointDef, &row, "DEFDATASETNAME61850", dataSet);
        setCell(pointDef, &row, "DEFMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "DEFLEVEL61850", level);
        setCell(pointDef, &row, "DEFDATATYPE61850", typeCode);
        setCell(pointDef, &row, "DEFSADDR61850", sAddr);
        if (!extInfo.isEmpty()) {
            setCell(pointDef, &row, "DZEXTINFO", extInfo);
        }
        break;
    case IcdPointCategory::Wave:
        setCell(pointDef, &row, "ACCNAME", clipText(desc, 200));
        setCell(pointDef, &row, "ACC", QString::number(waveSeq));
        if (!sig.subDo.isEmpty()) {
            setCell(pointDef, &row, "ACCPHASE", phaseLabel(sig.subDo));
        }
        break;
    case IcdPointCategory::UnitInfo:
        setCell(pointDef, &row, "UNITINFONAME61850", clipText(desc, 80));
        setCell(pointDef, &row, "UNITINFOREF61850", mmsVar);
        setCell(pointDef, &row, "UNITINFOMMSDATATYPE61850", typeCode);
        break;
    }
    return row;
}

/* 点表里的一行：哪个信号、按哪一类写。 */
struct IcdPointPlan {
    int signal;
    IcdPointCategory category;
};

/*
 * 每个信号一行；可控对象同时在报告数据集里（如 CSWI 的 Pos 在开入数据集）时多出一行状态：
 * 遥控行按 CO 写控制，状态行按数据集写遥信（遥调对应遥测），断路器位置这类遥信不再因为可控而丢掉。
 */
QVector<IcdPointPlan> planIcdPoints(const QVector<IcdSignalItem> &signalsList) {
    QVector<IcdPointPlan> plan;
    for (int i = 0; i < signalsList.size(); ++i) {
        const IcdSignalItem &sig = signalsList.at(i);
        const IcdPointCategory cat = classifyIcdSignal(sig);
        const QString fc = sig.mmsFc.toUpper();
        const bool reported = !sig.mmsDataSet.isEmpty() &&
                              (fc == QLatin1String("ST") || fc == QLatin1String("MX"));
        if (reported && cat == IcdPointCategory::Control) {
            plan.append(IcdPointPlan{i, IcdPointCategory::Digital});
        } else if (reported && cat == IcdPointCategory::Setpoint) {
            plan.append(IcdPointPlan{i, IcdPointCategory::Analog});
        }
        plan.append(IcdPointPlan{i, cat});
    }
    return plan;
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

    SclDocument doc;
    if (!parseSclDocument(bytes, fallbackName, &doc, error)) {
        return false;
    }

    QHash<QString, FcdaBinding> exactMap;
    QHash<QString, FcdaBinding> baseMap;
    for (int i = 0; i < doc.fcdas.size(); ++i) {
        const SclFcda &fcda = doc.fcdas.at(i);
        const QString exactKey = icdSignalKey(fcda.ldInst, fcda.lnName, fcda.baseDo, fcda.subDo);
        mergeBinding(&exactMap[exactKey], doc, fcda);
        if (fcda.subDo.isEmpty()) {
            const QString baseKey = icdSignalKey(fcda.ldInst, fcda.lnName, fcda.baseDo, QString());
            mergeBinding(&baseMap[baseKey], doc, fcda);
        }
    }

    out->logicalDevices = doc.logicalDevices;

    QVector<IcdSignalItem> signalsList;
    QSet<QString> seenKeys;
    for (int i = 0; i < doc.dois.size(); ++i) {
        expandDoiSignals(doc, doc.dois.at(i), exactMap, baseMap, &signalsList, &seenKeys);
    }

    // 补充只在 DataSet/FCDA 里声明（含带点子对象如 A.phsA）、但未在 LN 下展开 DOI 的信号。
    // 只补 MMS 服务端逻辑设备里的：GOOSE、采样值数据集引用的 LD 读不到，引用文件里没有的 LD 更不能编出来。
    for (int i = 0; i < doc.fcdas.size(); ++i) {
        const SclFcda &fcda = doc.fcdas.at(i);
        const QString key = icdSignalKey(fcda.ldInst, fcda.lnName, fcda.baseDo, fcda.subDo);
        if (seenKeys.contains(key) || !doc.mmsLdInsts.contains(fcda.ldInst)) {
            continue;
        }
        IcdSignalItem sig;
        sig.ldInst = fcda.ldInst;
        sig.ldRef = clipText(doc.iedName + fcda.ldInst, 80);
        sig.lnName = fcda.lnName;
        sig.lnClass = fcda.lnClass;
        sig.baseDo = fcda.baseDo;
        sig.subDo = fcda.subDo;
        const QString fcdaLnType =
            doc.lnTypesByPath.value(fcda.ldInst + QLatin1Char('/') + fcda.lnName);
        const SclDoDef doDef = doc.lnTypes.value(fcdaLnType).value(fcda.baseDo);
        QString targetType = doDef.type;
        if (!fcda.subDo.isEmpty()) {
            const QHash<QString, SclDoType>::const_iterator parentIt = doc.doTypes.constFind(doDef.type);
            if (parentIt != doc.doTypes.constEnd()) {
                const SclDoType &parentDt = parentIt.value();
                for (int m = 0; m < parentDt.members.size(); ++m) {
                    if (parentDt.members.at(m).isSdo && parentDt.members.at(m).name == fcda.subDo) {
                        targetType = parentDt.members.at(m).type;
                        break;
                    }
                }
            }
        }
        populateTypeTraits(doc, targetType, &sig);
        if (!doDef.desc.isEmpty()) {
            sig.desc = fcda.subDo.isEmpty()
                           ? doDef.desc
                           : (doDef.desc + QLatin1Char(' ') + phaseLabel(fcda.subDo));
        }
        applyFcdaBinding(exactMap, baseMap, &sig);
        signalsList.append(sig);
        seenKeys.insert(key);
    }

    out->model.fill(QString(), modelDef->columns.size());
    setCell(*modelDef, &out->model, "UNITMODELNAME", resolveModelName(doc, fallbackName));
    setCell(*modelDef, &out->model, "BHEVENTTERMINALSTART", QStringLiteral("0"));
    setCell(*modelDef, &out->model, "BHSELFTERMINALSTART", QStringLiteral("0"));
    setCell(*modelDef, &out->model, "UNITTYPE", QStringLiteral("1"));
    setCell(*modelDef, &out->model, "SUPPORTOPERPROP", QStringLiteral("0"));
    setCell(*modelDef, &out->model, "VIRTUALFLAG", QStringLiteral("0"));
    setCell(*modelDef, &out->model, "COMPANYNAME",
            doc.manufacturer.isEmpty() ? StudioUi::tr("导入") : clipText(doc.manufacturer, 80));
    setCell(*modelDef, &out->model, "SERVERNAME61850", clipText(pickServerAccessPoint(doc), 80));
    QStringList resParts;
    if (!doc.iedType.isEmpty()) {
        resParts.append(doc.iedType);
    }
    if (!doc.iedDesc.isEmpty()) {
        resParts.append(doc.iedDesc);
    }
    if (!resParts.isEmpty()) {
        setCell(*modelDef, &out->model, "RESINFO", clipText(resParts.join(QStringLiteral(" / ")), 480));
    }

    const TableDef &pointDef = unitModelPointTable();
    const QVector<IcdPointPlan> plan = planIcdPoints(signalsList);
    int waveSeq = 0;
    for (int i = 0; i < plan.size(); ++i) {
        const IcdSignalItem &sig = signalsList.at(plan.at(i).signal);
        const IcdPointCategory cat = plan.at(i).category;
        const QString fc = defaultFcOf(cat, sig.mmsFc);
        QString ref = sig.ldRef + QLatin1Char('/') + sig.lnName + QLatin1Char('$') + fc +
                      QLatin1Char('$') + sig.baseDo;
        if (!sig.subDo.isEmpty()) {
            QString sub = sig.subDo;
            sub.replace(QLatin1Char('.'), QLatin1Char('$'));
            ref += QLatin1Char('$') + sub;
        }
        const QString mmsVar = clipText(ref, 80);
        const QString dataSet =
            clipText(sig.mmsDataSet.isEmpty() ? QStringLiteral("ds1") : sig.mmsDataSet, 80);
        int mmsDataType = 1;
        const QString level = clipText(resolveAttributeLevel(sig, cat, &mmsDataType), 80);

        IcdVarAssoc assoc;
        assoc.appDataType = appDataTypeOf(cat);
        assoc.mmsVarName = mmsVar;
        assoc.mmsDataType = mmsDataType;
        assoc.dataSetName = dataSet;
        assoc.mmsLevel = level;
        out->varAssocs.append(assoc);

        if (cat == IcdPointCategory::Wave) {
            ++waveSeq;
        }
        out->points.append(
            buildIcdPointRow(pointDef, i + 1, waveSeq, sig, cat, mmsVar, dataSet, level, mmsDataType));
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
            if (generated.table == QLatin1String("RTANALOG")) {
                const QString scale = source.value(pointDef.indexOf(QStringLiteral("YCSCALE"))).trimmed();
                if (isValidNumber(scale)) {
                    setCell(*def, &row, "TIMESPARA", scale);
                }
                const QHash<QString, QString> ext =
                    parseExtInfo(source.value(pointDef.indexOf(QStringLiteral("YCEXTINFO"))));
                const QString offsetVal = ext.value(QStringLiteral("偏移"));
                if (isValidNumber(offsetVal)) {
                    setCell(*def, &row, "ADDPARA", offsetVal);
                }
                const QString dbVal = ext.value(QStringLiteral("死区"));
                if (isValidNumber(dbVal)) {
                    setCell(*def, &row, "SENSITY", dbVal);
                }
                const QString topVal = ext.value(QStringLiteral("上限"));
                if (isValidNumber(topVal)) {
                    setCell(*def, &row, "ALARMTOP", topVal);
                }
                const QString bottomVal = ext.value(QStringLiteral("下限"));
                if (isValidNumber(bottomVal)) {
                    setCell(*def, &row, "ALARMBOTTOM", bottomVal);
                }
                const QString hiTopVal = ext.value(QStringLiteral("上上限"));
                if (isValidNumber(hiTopVal)) {
                    setCell(*def, &row, "ALARMHITOP", hiTopVal);
                }
                const QString lowBottomVal = ext.value(QStringLiteral("下下限"));
                if (isValidNumber(lowBottomVal)) {
                    setCell(*def, &row, "ALARMLOWBOTTOM", lowBottomVal);
                }
                const QString unitVal = ext.value(QStringLiteral("单位"));
                if (!unitVal.isEmpty()) {
                    const int unitRow = store->findRow(QStringLiteral("STDVALUNIT"),
                                                       QStringLiteral("VALUNITNAME"), unitVal);
                    if (unitRow >= 0) {
                        setCell(*def, &row, "SIGUNITNAMEID",
                                store->cell(QStringLiteral("STDVALUNIT"), unitRow,
                                            QStringLiteral("VALUNITID")));
                    }
                }
            }
            const int nameColumn = def->indexOf(QLatin1String(kinds[k].nameColumn));
            if (nameColumn >= 0) {
                QString name;
                if (generated.table == QLatin1String("RTANALOG")) {
                    name = source.value(pointDef.indexOf(QStringLiteral("YCPROPERTYNAME")));
                } else if (generated.table == QLatin1String("ARPSET")) {
                    name = source.value(pointDef.indexOf(QStringLiteral("YSNAME")));
                } else {
                    const QString typeText = source.value(typeColumn).trimmed();
                    if (!typeText.isEmpty() && !isPureInteger(typeText)) {
                        name = typeText;
                    }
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
