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
const int kMaxSclTypeDepth = 16;
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
const Qt::SplitBehavior kSkipEmptyParts = Qt::SkipEmptyParts;
#else
const QString::SplitBehavior kSkipEmptyParts = QString::SkipEmptyParts;
#endif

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
    "YKCPUADR", "CLOSECPUADR", "YKCPUADR", "TRIPCPUADR",
    "YKFUN", "CLOSEFUN", "YKFUN", "TRIPFUN",
    "YKINF", "CLOSEINF", "YKINF", "TRIPINF",
    "YKMMSVARNAME61850", "MMSVARNAME", "YKSADDR61850", "SHORTADDR61850", nullptr};
const char *const kSetCopies[] = {
    "YSCPUADR", "CPUADR", "YSMMSVARNAME61850", "MMSVARNAME", "YSSADDR61850", "SHORTADDR61850",
    nullptr};
const char *const kPowerCopies[] = {"YMSCALE",      "SCALE",          "YMEXTINFO", "MMSVARNAME",
                                    "YMSADDR61850", "SHORTADDR61850", nullptr};

struct PointKindText {
    const char *id;
    const char *title;
    const char *keys;
    const char *columns;
    const char *optional;
};

/* 页签次序按 NS3000 模板页（用户 2026-11-25 截图）：五遥配置、事件、保护测量值、软压板、定值、录波通道、
 * CPU地址、（谐波系数、保留参数，见模板页）、装置信息。五遥配置是一张表：一行是一个点号，同一行的遥测、
 * 遥信、遥控、遥调、遥脉各占自己的一组列。 */
const PointKindText kPointKinds[] = {
    {"five", QT_TRANSLATE_NOOP("StudioUi", "五遥配置"), "YCTYPE YXTYPE YKTYPE YSTYPE YMTYPE",
     "ID YCTYPE YCPROPERTYNAME YCPROPERTY YCSCOPE YCMAXVALUE YCSCALE YCCPUADR YCFUN YCINF "
     "YXTYPE YXPROPERTY ALWAYSONOFF YXCPUADR YXFUN YXINF YKTYPE YKPROPERTY YKCPUADR YKFUN YKINF "
     "YSNAME YSTYPE YSCPUADR YSFUN YSINF YMTYPE YMSCALE",
     "YCISRLYYC YCZFB1SCALE YCZFB2SCALE YCZFB3SCALE YCZFB4SCALE YCDDSQ YCMMSVARNAME61850 "
     "YCMMSDATATYPE61850 YCLEVEL61850 YCDATASETNAME61850 YCGOOSEDATASETNAME YCGOOSELEVEL61850 "
     "YCSADDR61850 YCEXTINFO YX61850SHOWASEVENT YXMMSVARNAME61850 YXMMSDATATYPE61850 YXLEVEL61850 "
     "YXDATASETNAME61850 YXSOESTVALLEVEL61850 YXSOEQLEVEL61850 YXSOETLEVEL61850 YXGOOSEDATASETNAME "
     "YXGOOSELEVEL61850 YXSADDR61850 YXEXTINFO YKMMSVARNAME61850 YKMMSDATATYPE61850 YKSADDR61850 "
     "YSMMSVARNAME61850 YSMMSDATATYPE61850 YSSADDR61850 YMSADDR61850 YMEXTINFO"},
    {"event", QT_TRANSLATE_NOOP("StudioUi", "事件"), "EVENTTYPENAME",
     "ID EVENTTYPENAME EVENTTYPEID EVENTFUNID EVENTCODE EVENTKIND EVENTRETURNTYPE EVENTCPUADR",
     "EVENTISDIRECTION61850 EVENTDATASETNAME61850 EVENTMMSVARNAME61850 EVENTGENERALLEVEL61850 "
     "EVENTRECOVERLEVEL61850 EVENTPHSALEVEL61850 EVENTPHSBLEVEL61850 EVENTPHSCLEVEL61850 "
     "EVENTNEUTLEVEL61850 EVENTMEASURELEVEL61850 EVENTDIRPHSALEVEL61850 EVENTDIRPHSBLEVEL61850 "
     "EVENTDIRPHSCLEVEL61850 EVENTDIRNEUTLEVEL61850 EVENTTLEVEL61850 EVENTQLEVEL61850 "
     "EVENTSADDR61850"},
    {"measure", QT_TRANSLATE_NOOP("StudioUi", "保护测量值"), "MEASURETYPENAME",
     "ID MEASURETYPENAME MEASURETYPEID MEASURESCALE MEASUREUNITID MEASURECPUADR MEASUREFUN "
     "MEASUREINF",
     "MEASUREMMSVARNAME61850 MEASUREMMSDATATYPE61850 MEASUREDATASETNAME61850 MEASURELEVEL61850 "
     "MEASURESADDR61850 BHYCEXTINFO"},
    {"softswitch", QT_TRANSLATE_NOOP("StudioUi", "软压板"), "SOFTSWITCHNAME",
     "ID SOFTSWITCHNAME SOFTSWITCHCPUADR SOFTSWITCHFUN SOFTSWITCHINF", "SOFTSWITCHSADDR61850"},
    {"setting", QT_TRANSLATE_NOOP("StudioUi", "定值"), "DEFTYPENAME",
     "ID DEFTYPENAME DEFGROUP DEFTYPEID DEFTYPE DEFSCALE DEFUNITID DEFTYPECPUADR",
     "DEFTAGCTRLWORD DEFDATASETNAME61850 DEFMMSVARNAME61850 DEFLEVEL61850 DEFDATATYPE61850 "
     "DEFSADDR61850 DZEXTINFO"},
    {"wave", QT_TRANSLATE_NOOP("StudioUi", "录波通道"), "ACCNAME",
     "ID ACCNAME ACC ACCPHASE ACCTYPE ACCUNITID ACCCPUADR ACCFUN ACCINF", ""},
    {"cpu", QT_TRANSLATE_NOOP("StudioUi", "CPU地址"), "CPUADR CPUNAME", "ID CPUADR CPUNAME", ""},
    {"unitinfo", QT_TRANSLATE_NOOP("StudioUi", "装置信息"), "UNITINFONAME61850 UNITINFOREF61850",
     "ID UNITINFONAME61850 UNITINFOREF61850 UNITINFOMMSDATATYPE61850", ""},
};

QStringList splitNames(const char *text) {
    const QString names = QLatin1String(text);
    return names.isEmpty() ? QStringList() : names.split(QLatin1Char(' '));
}

/* 命名空间兼容的属性读取：优先无前缀属性，未命中时回退按 localName 匹配（兼容 esg:sAddr、nr:sAddr
 * 等）。 */
QString xmlAttr(const QXmlStreamReader &xml, const char *name) {
    const QXmlStreamAttributes attrs = xml.attributes();
    const QLatin1String target(name);
    const QStringRef direct = attrs.value(target);
    if (!direct.isEmpty()) {
        return direct.toString().trimmed();
    }
    for (int i = 0; i < attrs.size(); ++i) {
        if (attrs.at(i).name() == target) {
            return attrs.at(i).value().toString().trimmed();
        }
    }
    return QString();
}

void setCell(const TableDef &def, RecordRow *row, const char *column, const QString &value) {
    const int c = def.indexOf(QLatin1String(column));
    if (c >= 0 && c < row->size()) {
        (*row)[c] = value;
    }
}

/* ---------------- UTF-8 / GB18030 SCL XML 预处理 ---------------- */

struct Utf8ScanResult {
    bool valid = true;
    int twoByteCount = 0;
    int cjk3ByteCount = 0;
};

Utf8ScanResult scanUtf8Bytes(const QByteArray &bytes, int offset) {
    Utf8ScanResult res;
    const int size = bytes.size();
    int i = offset;
    while (i < size) {
        const unsigned char lead = static_cast<unsigned char>(bytes.at(i));
        if (lead < 0x80u) {
            ++i;
            continue;
        }
        int trailing = 0;
        unsigned int code = 0;
        unsigned int minimum = 0;
        if (lead >= 0xC2u && lead <= 0xDFu) {
            trailing = 1;
            code = lead & 0x1Fu;
            minimum = 0x80u;
        } else if (lead >= 0xE0u && lead <= 0xEFu) {
            trailing = 2;
            code = lead & 0x0Fu;
            minimum = 0x800u;
        } else if (lead >= 0xF0u && lead <= 0xF4u) {
            trailing = 3;
            code = lead & 0x07u;
            minimum = 0x10000u;
        } else {
            res.valid = false;
            return res;
        }
        if (i + trailing >= size) {
            res.valid = false;
            return res;
        }
        for (int k = 1; k <= trailing; ++k) {
            const unsigned char b = static_cast<unsigned char>(bytes.at(i + k));
            if ((b & 0xC0u) != 0x80u) {
                res.valid = false;
                return res;
            }
            code = (code << 6) | (b & 0x3Fu);
        }
        if (code < minimum || (code >= 0xD800u && code <= 0xDFFFu) || code > 0x10FFFFu) {
            res.valid = false;
            return res;
        }
        if (trailing == 1) {
            ++res.twoByteCount;
        } else if (trailing == 2 &&
                   ((code >= 0x2000u && code <= 0x9FFFu) || (code >= 0xF900u && code <= 0xFFEFu))) {
            ++res.cjk3ByteCount;
        }
        i += trailing + 1;
    }
    return res;
}

/* 在 XML 声明（前 256 字节 <?xml ...?>）中替换或补齐 encoding 属性。 */
QByteArray rewriteXmlDeclarationEncoding(const QByteArray &data, const QByteArray &targetEncoding) {
    const int headLen = qMin(data.size(), 256);
    const QByteArray head = data.left(headLen);
    const int declStart = head.indexOf("<?xml");
    if (declStart < 0) {
        return QByteArray("<?xml version=\"1.0\" encoding=\"") + targetEncoding +
               QByteArray("\"?>\n") + data;
    }
    const int declEnd = head.indexOf("?>", declStart + 5);
    if (declEnd < 0) {
        return data;
    }
    const QString decl = QString::fromLatin1(head.mid(declStart, declEnd - declStart));
    static const QRegularExpression encRe(QStringLiteral("\\bencoding\\s*=\\s*(['\"])([^'\"]*)\\1"),
                                          QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = encRe.match(decl);
    QString updatedDecl = decl;
    if (m.hasMatch()) {
        const QString quote = m.captured(1);
        updatedDecl.replace(
            m.capturedStart(0), m.capturedLength(0),
            QStringLiteral("encoding=") + quote + QString::fromLatin1(targetEncoding) + quote);
    } else {
        updatedDecl +=
            QStringLiteral(" encoding=\"") + QString::fromLatin1(targetEncoding) + QLatin1Char('"');
    }
    return data.left(declStart) + updatedDecl.toLatin1() + data.mid(declEnd);
}

/*
 * 规范化国产 ICD/CID/SCD 字节流编码以供 QXmlStreamReader 无乱码解析：
 * 1. UTF-8 BOM + encoding="GB2312"/"GBK" 伪声明：剥离 BOM 并改写为 encoding="UTF-8"；
 * 2. UTF-16 LE/BE BOM：交由 QXmlStreamReader 原生解码；
 * 3. 无 BOM 且声明为 GB2312/GBK/GB18030：
 *    - 若实为合法 UTF-8 中文（误留 GB2312 头）则改写为 UTF-8；
 *    - 否则统一升级声明为 GB18030（兼容 GB2312 与 GBK 扩展字符 Ⅰ/Ⅱ/～，Qt5 内置解码器直接支持）；
 * 4. 无声明且非合法 UTF-8：补齐 encoding="GB18030"。
 */
QByteArray normalizeSclXmlForReader(const QByteArray &raw) {
    if (raw.size() >= 2) {
        const unsigned char b0 = static_cast<unsigned char>(raw.at(0));
        const unsigned char b1 = static_cast<unsigned char>(raw.at(1));
        if ((b0 == 0xFFu && b1 == 0xFEu) || (b0 == 0xFEu && b1 == 0xFFu)) {
            return raw;
        }
    }
    if (raw.size() >= 3 && static_cast<unsigned char>(raw.at(0)) == 0xEFu &&
        static_cast<unsigned char>(raw.at(1)) == 0xBBu &&
        static_cast<unsigned char>(raw.at(2)) == 0xBFu) {
        const QByteArray stripped = raw.mid(3);
        return rewriteXmlDeclarationEncoding(stripped, QByteArray("UTF-8"));
    }

    const QByteArray head = raw.left(qMin(raw.size(), 256));
    QString declared;
    const int declStart = head.indexOf("<?xml");
    const int declEnd = declStart >= 0 ? head.indexOf("?>", declStart + 5) : -1;
    if (declStart >= 0 && declEnd > declStart) {
        const QString decl = QString::fromLatin1(head.mid(declStart, declEnd - declStart));
        static const QRegularExpression encRe(
            QStringLiteral("\\bencoding\\s*=\\s*['\"]([^'\"]*)['\"]"),
            QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch m = encRe.match(decl);
        if (m.hasMatch()) {
            declared = m.captured(1).trimmed().toUpper();
        }
    }

    const Utf8ScanResult scan = scanUtf8Bytes(raw, 0);
    const bool declaredGb =
        declared == QLatin1String("GB2312") || declared == QLatin1String("GBK") ||
        declared == QLatin1String("GB18030") || declared == QLatin1String("GB_2312-80");
    if (declaredGb) {
        if (scan.valid && scan.cjk3ByteCount > 0 && scan.twoByteCount == 0) {
            return rewriteXmlDeclarationEncoding(raw, QByteArray("UTF-8"));
        }
        if (declared != QLatin1String("GB18030")) {
            return rewriteXmlDeclarationEncoding(raw, QByteArray("GB18030"));
        }
        return raw;
    }
    if (declared.isEmpty() && !scan.valid) {
        return rewriteXmlDeclarationEncoding(raw, QByteArray("GB18030"));
    }
    return raw;
}

/* ---------------- SCL 内存结构 ---------------- */

struct SclNode {
    QString tag;
    QString name;
    QString desc;
    QString sAddr;
    QString ix;
    QString val;
    QVector<int> children;
};

struct SclConnectedAp {
    QString subNetworkName;
    QString subNetworkType;
    QString iedName;
    QString apName;
    QString ip;
    QString subnet;
    QString gateway;
    int port = 102;
    QString apTitle;
    QString aeQualifier;
    QString psel;
    QString ssel;
    QString tsel;
};

struct SclFcda {
    int accessPoint = -1;
    int fcdaIndex0 = 0;
    int ix = -1;
    QString ownerLd;
    QString ownerLn;
    QString dataSet;
    QString ldInst;
    QString lnName;
    QString lnClass;
    QString baseDo;
    QString subDo;
    QString daName;
    QString fc;
};

struct SclRawRcb {
    int accessPoint = -1;
    QString ldInst;
    QString lnName;
    QString name;
    QString dataSet;
    bool buffered = false;
    bool indexed = true;
    int maxInstances = 1;
};

struct SclRawSgcb {
    int accessPoint = -1;
    QString ldInst;
    QString lnName;
    QString name;
};

struct SclRawGocb {
    int accessPoint = -1;
    QString ldInst;
    QString lnName;
    QString name;
    QString dataSet;
    QString appId;
};

struct SclLnInstance {
    int accessPoint = -1;
    QString ldInst;
    QString ldRef;
    QString lnName;
    QString lnClass;
    QString lnType;
    QString desc;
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

struct SclLogicalDevice {
    QString ldInst;
    QString ldRef;
    int accessPoint = -1;
};

struct SclDoDef {
    QString name;
    QString type;
    QString desc;
};

struct SclLnTypeDef {
    QString lnClass;
    QVector<SclDoDef> dos;
    QHash<QString, int> byName;
};

struct SclTypeMember {
    bool isSdo = false;
    int count = 0;
    QString name;
    QString fc;
    QString bType;
    QString type;
    QString sAddr;
    QString desc;
};

struct SclDoType {
    QString cdc;
    QVector<SclTypeMember> members;
};

struct SclAccessPoint {
    QString name;
    QString serverAt;
    bool hasServer = false;
    bool hasReport = false;
    bool hasSetting = false;
    bool hasGoose = false;
    bool hasLog = false;
    bool hasSmv = false;
};

struct SclDocument {
    bool iedFound = false;
    QString iedName;
    QString iedType;
    QString iedDesc;
    QString manufacturer;
    QVector<SclConnectedAp> connectedAps;
    QVector<SclAccessPoint> accessPoints;
    QSet<int> mmsAccessPoints;
    QVector<SclLogicalDevice> allLogicalDevices;
    QStringList logicalDevices;
    QSet<QString> mmsLdInsts;
    QVector<SclLnInstance> allLns;
    QVector<SclLnInstance> lns;
    QHash<QString, QString> lnTypesByPath;
    QVector<SclFcda> allFcdas;
    QVector<SclFcda> fcdas;
    QSet<QString> reportDataSets;
    QSet<QString> gooseDataSets;
    QSet<QString> logDataSets;
    QVector<SclRawRcb> rawRcbs;
    QVector<SclRawSgcb> rawSgcbs;
    QVector<SclRawGocb> rawGocbs;
    QVector<StudioStore::IcdRcbRecord> rcbs;
    QVector<StudioStore::IcdSgcbRecord> sgcbs;
    QVector<StudioStore::IcdGocbRecord> gocbs;
    IcdNetworkInfo network;
    QVector<SclDoi> dois;
    QHash<QString, SclLnTypeDef> lnTypes;
    QHash<QString, SclDoType> doTypes;
    QHash<QString, QVector<SclTypeMember> > daTypes;
};

/* ---------------- 61850 编码与类型映射 ---------------- */

/* 原版 NS3000-S MMSDATATYPE 0..16 枚举（Dbpos/Quality/Tcmd -> 16, Check -> 12）。 */
int mmsDataTypeFromBType(const QString &bType) {
    const QString t = bType.trimmed();
    if (t.compare(QLatin1String("BOOLEAN"), Qt::CaseInsensitive) == 0) {
        return 0;
    }
    if (t.compare(QLatin1String("INT8"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("INT16"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("INT24"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("INT32"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("INT64"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("INT128"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("INT8S"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("INT16S"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("INT24S"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("INT32S"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("INT64S"), Qt::CaseInsensitive) == 0) {
        return 1;
    }
    if (t.compare(QLatin1String("INT8U"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("INT16U"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("INT24U"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("INT32U"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("INT64U"), Qt::CaseInsensitive) == 0) {
        return 2;
    }
    if (t.compare(QLatin1String("FLOAT32"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("FLOAT64"), Qt::CaseInsensitive) == 0) {
        return 3;
    }
    if (t.startsWith(QLatin1String("Octet"), Qt::CaseInsensitive)) {
        return 4;
    }
    if (t.startsWith(QLatin1String("VisString"), Qt::CaseInsensitive)) {
        return 7;
    }
    if (t.compare(QLatin1String("EntryTime"), Qt::CaseInsensitive) == 0) {
        return 9;
    }
    if (t.compare(QLatin1String("Timestamp"), Qt::CaseInsensitive) == 0) {
        return 10;
    }
    if (t.compare(QLatin1String("Btime6"), Qt::CaseInsensitive) == 0) {
        return 11;
    }
    if (t.compare(QLatin1String("Enum"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("Check"), Qt::CaseInsensitive) == 0) {
        return 12;
    }
    if (t.compare(QLatin1String("BCD"), Qt::CaseInsensitive) == 0) {
        return 14;
    }
    if (t.startsWith(QLatin1String("Unicode"), Qt::CaseInsensitive)) {
        return 15;
    }
    if (t.compare(QLatin1String("Dbpos"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("Quality"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("Tcmd"), Qt::CaseInsensitive) == 0 ||
        t.startsWith(QLatin1String("BitString"), Qt::CaseInsensitive)) {
        return 16;
    }
    return -1;
}

/* 原版 *LEVEL61850 编码：idx1 = fcdaIndex0 + 1，L0 = idx1 & 0xFF，L1 = idx1 >> 8，
 * 后续为 FCDA 结构内部按 FC 过滤的 1-based ASN.1 成员序号。 */
QString formatLevel(int fcdaIndex0, const QVector<int> &relIndices) {
    if (fcdaIndex0 < 0) {
        return QString();
    }
    const int idx1 = fcdaIndex0 + 1;
    QStringList parts;
    parts.append(QString::number(idx1 & 0xFF));
    parts.append(QString::number(idx1 >> 8));
    for (int i = 0; i < relIndices.size(); ++i) {
        parts.append(QString::number(relIndices.at(i)));
    }
    return parts.join(QLatin1Char(','));
}

QString dsKey(const QString &ldInst, const QString &lnName, const QString &dsName) {
    return ldInst + QLatin1Char('/') + lnName + QLatin1Char('$') + dsName;
}

QString fullDataSetRef(const QString &iedName, const QString &ldInst, const QString &lnName,
                       const QString &dsName) {
    if (dsName.isEmpty()) {
        return QString();
    }
    const QString ln = lnName.isEmpty() ? QStringLiteral("LLN0") : lnName;
    return clipUtf8Bytes(iedName + ldInst + QLatin1Char('/') + ln + QLatin1Char('$') + dsName, 80);
}

QString objectPathKey(const QString &ldInst, const QString &lnName, const QString &baseDo,
                      const QString &sdoPath) {
    QString key = ldInst + QLatin1Char('/') + lnName + QLatin1Char('.') + baseDo;
    if (!sdoPath.isEmpty()) {
        key += QLatin1Char('.') + sdoPath;
    }
    return key;
}

bool isPureInteger(const QString &text) {
    bool ok = false;
    text.trimmed().toLongLong(&ok);
    return ok && !text.trimmed().isEmpty();
}

bool isValidNumber(const QString &text) {
    bool ok = false;
    text.trimmed().toDouble(&ok);
    return ok && !text.trimmed().isEmpty();
}

bool matchesAny(const QString &value, const char *const *names) {
    for (int i = 0; names[i] != nullptr; ++i) {
        if (value == QLatin1String(names[i])) {
            return true;
        }
    }
    return false;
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

void stripArraySubscript(const QString &seg, QString *baseName, QString *ixOut = nullptr) {
    const int lb = seg.indexOf(QLatin1Char('['));
    const int rb = lb > 0 ? seg.indexOf(QLatin1Char(']'), lb + 1) : -1;
    if (lb > 0 && rb > lb + 1) {
        *baseName = seg.left(lb);
        if (ixOut != nullptr) {
            *ixOut = seg.mid(lb + 1, rb - lb - 1);
        }
        return;
    }
    *baseName = seg;
    if (ixOut != nullptr) {
        ixOut->clear();
    }
}

QString phaseLabel(const QString &subDo) {
    QString base;
    QString ix;
    stripArraySubscript(subDo, &base, &ix);
    const QString suffix =
        ix.isEmpty() ? QString() : (QLatin1Char('[') + ix + QLatin1Char(']'));
    if (base == QLatin1String("phsA") || base == QLatin1String("phsAHar")) {
        return StudioUi::tr("A相") + suffix;
    }
    if (base == QLatin1String("phsB") || base == QLatin1String("phsBHar")) {
        return StudioUi::tr("B相") + suffix;
    }
    if (base == QLatin1String("phsC") || base == QLatin1String("phsCHar")) {
        return StudioUi::tr("C相") + suffix;
    }
    if (base == QLatin1String("neut")) {
        return StudioUi::tr("零序/中性点") + suffix;
    }
    if (base == QLatin1String("phsAB") || base == QLatin1String("phsABHar")) {
        return StudioUi::tr("AB相") + suffix;
    }
    if (base == QLatin1String("phsBC") || base == QLatin1String("phsBCHar")) {
        return StudioUi::tr("BC相") + suffix;
    }
    if (base == QLatin1String("phsCA") || base == QLatin1String("phsCAHar")) {
        return StudioUi::tr("CA相") + suffix;
    }
    if (base == QLatin1String("c1")) {
        return StudioUi::tr("正序") + suffix;
    }
    if (base == QLatin1String("c2")) {
        return StudioUi::tr("负序") + suffix;
    }
    if (base == QLatin1String("c3")) {
        return StudioUi::tr("零序") + suffix;
    }
    return subDo;
}

QString formatSdoPathLabel(const QString &sdoPath) {
    const QStringList segs = sdoPath.split(QLatin1Char('.'), kSkipEmptyParts);
    QStringList labels;
    for (int i = 0; i < segs.size(); ++i) {
        labels.append(phaseLabel(segs.at(i)));
    }
    return labels.join(QLatin1Char(' '));
}

/* ---------------- DOI / SDI / DAI 节点辅助 ---------------- */

QString directDaiValue(const QVector<SclNode> &nodes, int nodeIdx, const QString &daiName) {
    if (nodeIdx < 0 || nodeIdx >= nodes.size()) {
        return QString();
    }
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
    if (nodeIdx < 0 || nodeIdx >= nodes.size()) {
        return -1;
    }
    const QVector<int> &kids = nodes.at(nodeIdx).children;
    for (int i = 0; i < kids.size(); ++i) {
        const SclNode &child = nodes.at(kids.at(i));
        if (child.tag == tag && child.name == name) {
            return kids.at(i);
        }
    }
    return -1;
}

/* 按点分路径（如 "phsA"、"phsAHar.h1" 或 "phsAHar[3]"）逐层查找嵌套 SDI。 */
int findNestedSdi(const QVector<SclNode> &nodes, const QString &sdoPath) {
    if (nodes.isEmpty()) {
        return -1;
    }
    if (sdoPath.isEmpty()) {
        return 0;
    }
    const QStringList segs = sdoPath.split(QLatin1Char('.'), kSkipEmptyParts);
    int cur = 0;
    for (int i = 0; i < segs.size(); ++i) {
        QString segName;
        QString segIx;
        stripArraySubscript(segs.at(i), &segName, &segIx);
        int matched = -1;
        const QVector<int> &kids = nodes.at(cur).children;
        if (!segIx.isEmpty()) {
            for (int k = 0; k < kids.size(); ++k) {
                const SclNode &child = nodes.at(kids.at(k));
                if (child.tag == QLatin1String("SDI") && child.name == segName &&
                    child.ix == segIx) {
                    matched = kids.at(k);
                    break;
                }
            }
            if (matched < 0) {
                for (int k = 0; k < kids.size(); ++k) {
                    const SclNode &child = nodes.at(kids.at(k));
                    if (child.tag == QLatin1String("SDI") && child.name == segName &&
                        child.ix.isEmpty()) {
                        matched = kids.at(k);
                        break;
                    }
                }
            }
        } else {
            matched = findDirectChild(nodes, cur, QStringLiteral("SDI"), segName);
        }
        if (matched < 0) {
            return -1;
        }
        cur = matched;
    }
    return cur;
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

bool isInformativeText(const QString &text, const QString &objectName) {
    const QString t = text.trimmed();
    if (t.isEmpty() || t.compare(objectName, Qt::CaseInsensitive) == 0) {
        return false;
    }
    static const char *const kPlaceholders[] = {"undefine", "undefined", "null", "none", "unknown",
                                                "-",        "--",        "?",    nullptr};
    for (int i = 0; kPlaceholders[i] != nullptr; ++i) {
        if (t.compare(QLatin1String(kPlaceholders[i]), Qt::CaseInsensitive) == 0) {
            return false;
        }
    }
    return true;
}

QString firstInformative(const QStringList &candidates, const QString &objectName, bool cjkOnly) {
    for (int i = 0; i < candidates.size(); ++i) {
        const QString text = candidates.at(i).trimmed();
        if (isInformativeText(text, objectName) && (!cjkOnly || hasCjk(text))) {
            return text;
        }
    }
    return QString();
}

QString pickObjectDescription(const QVector<SclNode> &nodes, const SclDoDef &doDef) {
    if (nodes.isEmpty()) {
        return doDef.desc.trimmed();
    }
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

QString pickPhaseDescription(const QVector<SclNode> &nodes, int childIdx, const QString &doiDesc,
                             const QString &baseDo, const QString &sdoPath,
                             const QString &sdoDefDesc) {
    if (childIdx >= 0 && childIdx < nodes.size()) {
        const SclNode &child = nodes.at(childIdx);
        const QStringList own =
            QStringList() << directDaiValue(nodes, childIdx, QStringLiteral("dU")) << child.desc;
        const QString cjk = firstInformative(own, child.name, true);
        if (!cjk.isEmpty()) {
            return cjk;
        }
        const QString label = firstInformative(own, child.name, false);
        if (hasCjk(doiDesc)) {
            return doiDesc + QLatin1Char(' ') +
                   (label.isEmpty() ? formatSdoPathLabel(sdoPath) : label);
        }
        const QString magDesc = nestedMagnitudeDescription(nodes, childIdx);
        if (hasCjk(magDesc)) {
            return magDesc.trimmed();
        }
        if (!label.isEmpty()) {
            return label;
        }
    }
    if (!sdoDefDesc.isEmpty() && isInformativeText(sdoDefDesc, sdoPath)) {
        return sdoDefDesc;
    }
    if (!doiDesc.isEmpty()) {
        return doiDesc + QLatin1Char(' ') + formatSdoPathLabel(sdoPath);
    }
    return baseDo + QLatin1Char('.') + sdoPath;
}

QString extractUnitText(const QVector<SclNode> &nodes, int nodeIdx) {
    if (nodeIdx < 0 || nodeIdx >= nodes.size()) {
        return QString();
    }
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

/* 按精确 DA 路径（如 "cVal$mag$f" 或 "SBOw$ctlVal"）在 DOI/SDI 子树查找 sAddr。 */
QString findExactSAddr(const QVector<SclNode> &nodes, int nodeIdx, const QString &daPath) {
    if (nodeIdx < 0 || nodeIdx >= nodes.size() || daPath.isEmpty()) {
        return QString();
    }
    const QStringList segs = daPath.split(QLatin1Char('$'), kSkipEmptyParts);
    int cur = nodeIdx;
    QString found = nodes.at(cur).sAddr;
    for (int i = 0; i < segs.size(); ++i) {
        const QString &seg = segs.at(i);
        int next = findDirectChild(nodes, cur, QStringLiteral("DAI"), seg);
        if (next < 0) {
            next = findDirectChild(nodes, cur, QStringLiteral("SDI"), seg);
        }
        if (next < 0) {
            break;
        }
        cur = next;
        if (!nodes.at(cur).sAddr.isEmpty()) {
            found = nodes.at(cur).sAddr;
        }
    }
    return found;
}

QString extractPreferredSAddr(const QVector<SclNode> &nodes, int nodeIdx, const QString &daPath,
                              bool preferControl) {
    if (nodeIdx < 0 || nodeIdx >= nodes.size()) {
        return QString();
    }
    const QString exact = findExactSAddr(nodes, nodeIdx, daPath);
    if (!exact.isEmpty()) {
        return exact;
    }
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
                       node.name == QLatin1String("stVal") ||
                       node.name == QLatin1String("general") ||
                       node.name == QLatin1String("setVal") ||
                       node.name == QLatin1String("actVal")) {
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

/* ---------------- 接入点过滤、控制块与网络参数提取 ---------------- */

void buildControlBlocksAndNetwork(SclDocument *doc) {
    // 1) 解析 <ServerAt apName="..."> 并确定 MMS 服务端接入点集合。
    QHash<QString, int> apByName;
    for (int i = 0; i < doc->accessPoints.size(); ++i) {
        if (!doc->accessPoints.at(i).name.isEmpty()) {
            apByName.insert(doc->accessPoints.at(i).name, i);
        }
    }
    QSet<int> mms;
    for (int i = 0; i < doc->accessPoints.size(); ++i) {
        const SclAccessPoint &ap = doc->accessPoints.at(i);
        if (ap.hasServer && (ap.hasReport || ap.hasSetting || ap.hasLog)) {
            mms.insert(i);
        }
    }
    if (mms.isEmpty()) {
        for (int i = 0; i < doc->accessPoints.size(); ++i) {
            const SclAccessPoint &ap = doc->accessPoints.at(i);
            if (ap.hasServer && !ap.hasGoose && !ap.hasSmv) {
                mms.insert(i);
            }
        }
    }
    if (mms.isEmpty()) {
        for (int i = 0; i < doc->accessPoints.size(); ++i) {
            if (doc->accessPoints.at(i).hasServer) {
                mms.insert(i);
            }
        }
    }
    // 若存在通过 <ServerAt> 引用有效 MMS AP 的接入点，也记入 MMS 接入点名集合（用于 <ConnectedAP>
    // 匹配）。
    QSet<QString> mmsApNames;
    for (int i = 0; i < doc->accessPoints.size(); ++i) {
        const SclAccessPoint &ap = doc->accessPoints.at(i);
        if (mms.contains(i)) {
            mmsApNames.insert(ap.name);
        } else if (!ap.serverAt.isEmpty() && apByName.contains(ap.serverAt) &&
                   mms.contains(apByName.value(ap.serverAt))) {
            mmsApNames.insert(ap.name);
        }
    }
    doc->mmsAccessPoints = mms;
    const bool keepAll = mms.isEmpty();

    // 2) 过滤非 MMS AP 后再对 LDevice 去重（防止过程层 G1 的同名 LD 吞掉站控层 S1 的 LD）。
    QSet<QString> seenLdRefs;
    for (int i = 0; i < doc->allLogicalDevices.size(); ++i) {
        const SclLogicalDevice &ld = doc->allLogicalDevices.at(i);
        if ((keepAll || mms.contains(ld.accessPoint)) && !seenLdRefs.contains(ld.ldRef)) {
            seenLdRefs.insert(ld.ldRef);
            doc->logicalDevices.append(ld.ldRef);
            doc->mmsLdInsts.insert(ld.ldInst);
        }
    }

    // 3) 过滤 LN 与 DOI。
    for (int i = 0; i < doc->allLns.size(); ++i) {
        const SclLnInstance &ln = doc->allLns.at(i);
        if (keepAll || mms.contains(ln.accessPoint)) {
            doc->lns.append(ln);
            if (!ln.ldInst.isEmpty() && !ln.lnName.isEmpty() && !ln.lnType.isEmpty()) {
                doc->lnTypesByPath.insert(ln.ldInst + QLatin1Char('/') + ln.lnName, ln.lnType);
            }
        }
    }
    if (!keepAll) {
        QVector<SclDoi> keptDois;
        for (int i = 0; i < doc->dois.size(); ++i) {
            if (mms.contains(doc->dois.at(i).accessPoint)) {
                keptDois.append(doc->dois.at(i));
            }
        }
        doc->dois = keptDois;
    }

    // 4) 过滤 FCDA：MMS 数据集只保留 MMS AP 下的；GOOSE 数据集跨 AP 保留（供 YXGOOSEDATASETNAME
    // 绑定）。
    for (int i = 0; i < doc->allFcdas.size(); ++i) {
        const SclFcda &f = doc->allFcdas.at(i);
        const QString key = dsKey(f.ownerLd, f.ownerLn, f.dataSet);
        const bool isGoose = doc->gooseDataSets.contains(key) ||
                             f.dataSet.toLower().contains(QLatin1String("goose"));
        if (keepAll || mms.contains(f.accessPoint) || isGoose) {
            doc->fcdas.append(f);
        }
    }

    // 5) 生成 RCBTABLE61850 行（仅 MMS AP，跳过无 datSet 的 RCB）。
    QSet<QString> seenRcbs;
    for (int i = 0; i < doc->rawRcbs.size(); ++i) {
        const SclRawRcb &r = doc->rawRcbs.at(i);
        if ((!keepAll && !mms.contains(r.accessPoint)) || r.dataSet.isEmpty() || r.name.isEmpty()) {
            continue;
        }
        const QString ldName = clipUtf8Bytes(doc->iedName + r.ldInst, 80);
        const QString ln = r.lnName.isEmpty() ? QStringLiteral("LLN0") : r.lnName;
        const QString dsRef = fullDataSetRef(doc->iedName, r.ldInst, ln, r.dataSet);
        const QString kind = r.buffered ? QStringLiteral("BR") : QStringLiteral("RP");
        const int count = r.indexed ? qBound(1, r.maxInstances, 64) : 1;
        for (int k = 1; k <= count; ++k) {
            const QString suffix =
                r.indexed ? QString::number(k).rightJustified(2, QLatin1Char('0')) : QString();
            const QString rcbRef = clipUtf8Bytes(ldName + QLatin1Char('/') + ln + QLatin1Char('$') +
                                                     kind + QLatin1Char('$') + r.name + suffix,
                                                 80);
            if (seenRcbs.contains(rcbRef)) {
                continue;
            }
            seenRcbs.insert(rcbRef);
            StudioStore::IcdRcbRecord rec;
            rec.ldName = ldName;
            rec.rcbName = rcbRef;
            rec.dataSetName = dsRef;
            doc->rcbs.append(rec);
        }
    }

    // 6) 生成 SGCBTABLE61850 行（仅 MMS AP）。
    QSet<QString> seenSgcbs;
    for (int i = 0; i < doc->rawSgcbs.size(); ++i) {
        const SclRawSgcb &s = doc->rawSgcbs.at(i);
        if (!keepAll && !mms.contains(s.accessPoint)) {
            continue;
        }
        const QString ldName = clipUtf8Bytes(doc->iedName + s.ldInst, 80);
        const QString ln = s.lnName.isEmpty() ? QStringLiteral("LLN0") : s.lnName;
        const QString cbName = s.name.isEmpty() ? QStringLiteral("SGCB") : s.name;
        const QString sgcbRef =
            clipUtf8Bytes(ldName + QLatin1Char('/') + ln + QStringLiteral("$SP$") + cbName, 80);
        if (seenSgcbs.contains(sgcbRef)) {
            continue;
        }
        seenSgcbs.insert(sgcbRef);
        StudioStore::IcdSgcbRecord rec;
        rec.ldName = ldName;
        rec.sgcbName = sgcbRef;
        doc->sgcbs.append(rec);
    }

    // 7) 生成 GOCBTABLE61850 行（全 AP 收集该 IED 发布的 GOOSE 控制块）。
    QSet<QString> seenGocbs;
    for (int i = 0; i < doc->rawGocbs.size(); ++i) {
        const SclRawGocb &g = doc->rawGocbs.at(i);
        if (g.dataSet.isEmpty()) {
            continue;
        }
        const QString ldName = clipUtf8Bytes(doc->iedName + g.ldInst, 80);
        const QString ln = g.lnName.isEmpty() ? QStringLiteral("LLN0") : g.lnName;
        const QString cbName = g.name.isEmpty() ? QStringLiteral("GoCB") : g.name;
        const QString gocbRef =
            clipUtf8Bytes(ldName + QLatin1Char('/') + ln + QStringLiteral("$GO$") + cbName, 80);
        if (seenGocbs.contains(gocbRef)) {
            continue;
        }
        seenGocbs.insert(gocbRef);
        StudioStore::IcdGocbRecord rec;
        rec.ldName = ldName;
        rec.gocbName = gocbRef;
        rec.dataSetName = fullDataSetRef(doc->iedName, g.ldInst, ln, g.dataSet);
        rec.appId = clipUtf8Bytes(g.appId.isEmpty() ? cbName : g.appId, 80);
        doc->gocbs.append(rec);
    }

    // 8) 提取 <Communication> A/B 双网参数：优先匹配 MMS AP 或 8-MMS 子网。
    QVector<SclConnectedAp> primaryCands;
    QVector<SclConnectedAp> fallbackCands;
    for (int i = 0; i < doc->connectedAps.size(); ++i) {
        const SclConnectedAp &cap = doc->connectedAps.at(i);
        if (cap.iedName != doc->iedName || cap.ip.isEmpty()) {
            continue;
        }
        const QString subType = cap.subNetworkType.toUpper();
        const bool nonMmsSub = subType.contains(QLatin1String("GOOSE")) ||
                               subType.contains(QLatin1String("SMV")) ||
                               subType.contains(QLatin1String("SV"));
        const bool isMmsAp = mmsApNames.isEmpty() || mmsApNames.contains(cap.apName);
        if (!nonMmsSub && (subType == QLatin1String("8-MMS") || isMmsAp)) {
            primaryCands.append(cap);
        } else if (!nonMmsSub) {
            fallbackCands.append(cap);
        }
    }
    const QVector<SclConnectedAp> &selected = primaryCands.isEmpty() ? fallbackCands : primaryCands;
    QStringList seenIps;
    for (int i = 0; i < selected.size(); ++i) {
        const SclConnectedAp &cap = selected.at(i);
        if (seenIps.contains(cap.ip)) {
            continue;
        }
        seenIps.append(cap.ip);
        if (doc->network.ipA.isEmpty()) {
            doc->network.ipA = cap.ip;
            doc->network.subnetA = cap.subnet;
            doc->network.gatewayA = cap.gateway;
            doc->network.portA = cap.port > 0 ? cap.port : 102;
            doc->network.apTitle = cap.apTitle;
            doc->network.aeQualifier = cap.aeQualifier;
            doc->network.psel = cap.psel;
            doc->network.ssel = cap.ssel;
            doc->network.tsel = cap.tsel;
        } else if (doc->network.ipB.isEmpty()) {
            doc->network.ipB = cap.ip;
            doc->network.subnetB = cap.subnet;
            doc->network.gatewayB = cap.gateway;
            doc->network.portB = cap.port > 0 ? cap.port : 102;
            doc->network.doubleNet = true;
            break;
        }
    }
}

/* ---------------- SCL 流式解析 ---------------- */

bool parseSclDocument(const QByteArray &rawBytes, const QString &fallbackName,
                      const QString &targetIedName, SclDocument *doc, QString *error) {
    const QByteArray normalized = normalizeSclXmlForReader(rawBytes);
    QXmlStreamReader xml(normalized);
    const QString wantedIed = targetIedName.trimmed();

    bool inComm = false;
    QString curSubNetName;
    QString curSubNetType;
    bool inConnAp = false;
    bool inAddress = false;
    QString curPType;
    QString pBuf;
    SclConnectedAp pendingCap;

    bool inTargetIed = false;
    bool inDtt = false;
    int currentAp = -1;
    QString ldInst;
    QString ldRef;
    QString lnName;
    QString lnClass;
    QString lnType;
    QString currentDataSet;
    int currentFcdaIndex = 0;

    bool inRcb = false;
    SclRawRcb pendingRcb;

    bool inDoi = false;
    bool inVal = false;
    SclDoi pendingDoi;
    QVector<int> doiStack;
    QString valBuf;

    QString curLnTypeId;
    QString curDoTypeId;
    QString curDaTypeId;
    QSet<QString> seenApLdKeys;

    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement()) {
            const QStringRef tag = xml.name();
            if (inComm) {
                if (tag == QLatin1String("P") && inAddress && !curPType.isEmpty()) {
                    const QString val = pBuf.trimmed();
                    if (curPType == QLatin1String("IP")) {
                        pendingCap.ip = val;
                    } else if (curPType == QLatin1String("IP-SUBNET")) {
                        pendingCap.subnet = val;
                    } else if (curPType == QLatin1String("IP-GATEWAY")) {
                        pendingCap.gateway = val;
                    } else if (curPType == QLatin1String("OSI-AP-Title")) {
                        pendingCap.apTitle = val;
                    } else if (curPType == QLatin1String("OSI-AE-Qualifier")) {
                        pendingCap.aeQualifier = val;
                    } else if (curPType == QLatin1String("OSI-PSEL")) {
                        pendingCap.psel = val;
                    } else if (curPType == QLatin1String("OSI-SSEL")) {
                        pendingCap.ssel = val;
                    } else if (curPType == QLatin1String("OSI-TSEL")) {
                        pendingCap.tsel = val;
                    } else if (curPType.compare(QLatin1String("MMS-Port"), Qt::CaseInsensitive) ==
                                   0 ||
                               curPType.compare(QLatin1String("TCP-PORT"), Qt::CaseInsensitive) ==
                                   0) {
                        bool ok = false;
                        const int p = val.toInt(&ok);
                        if (ok && p > 0) {
                            pendingCap.port = p;
                        }
                    }
                    curPType.clear();
                    pBuf.clear();
                } else if (tag == QLatin1String("Address")) {
                    inAddress = false;
                } else if (tag == QLatin1String("ConnectedAP") && inConnAp) {
                    if (!pendingCap.iedName.isEmpty() && !pendingCap.ip.isEmpty()) {
                        doc->connectedAps.append(pendingCap);
                    }
                    pendingCap = SclConnectedAp();
                    inConnAp = false;
                } else if (tag == QLatin1String("SubNetwork")) {
                    curSubNetName.clear();
                    curSubNetType.clear();
                } else if (tag == QLatin1String("Communication")) {
                    inComm = false;
                }
                continue;
            }
            if (tag == QLatin1String("IED") && inTargetIed) {
                inTargetIed = false;
                currentAp = -1;
            } else if (tag == QLatin1String("AccessPoint") && inTargetIed) {
                currentAp = -1;
            } else if (tag == QLatin1String("LDevice") && inTargetIed) {
                ldInst.clear();
                ldRef.clear();
            } else if ((tag == QLatin1String("LN") || tag == QLatin1String("LN0")) && inTargetIed) {
                lnName.clear();
                lnClass.clear();
                lnType.clear();
                currentDataSet.clear();
                currentFcdaIndex = 0;
            } else if (tag == QLatin1String("DataSet") && inTargetIed) {
                currentDataSet.clear();
                currentFcdaIndex = 0;
            } else if (tag == QLatin1String("ReportControl") && inRcb) {
                doc->rawRcbs.append(pendingRcb);
                pendingRcb = SclRawRcb();
                inRcb = false;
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
        if (xml.isCharacters()) {
            if (inVal) {
                valBuf += xml.text().toString();
            } else if (inComm && inAddress && !curPType.isEmpty()) {
                pBuf += xml.text().toString();
            }
            continue;
        }
        if (!xml.isStartElement()) {
            continue;
        }
        const QStringRef tag = xml.name();
        if (tag == QLatin1String("Communication")) {
            inComm = true;
            continue;
        }
        if (inComm) {
            if (tag == QLatin1String("SubNetwork")) {
                curSubNetName = xmlAttr(xml, "name");
                curSubNetType = xmlAttr(xml, "type");
            } else if (tag == QLatin1String("ConnectedAP")) {
                pendingCap = SclConnectedAp();
                pendingCap.subNetworkName = curSubNetName;
                pendingCap.subNetworkType = curSubNetType;
                pendingCap.iedName = xmlAttr(xml, "iedName");
                pendingCap.apName = xmlAttr(xml, "apName");
                inConnAp = true;
            } else if (inConnAp && tag == QLatin1String("Address")) {
                inAddress = true;
            } else if (inConnAp && inAddress && tag == QLatin1String("P")) {
                curPType = xmlAttr(xml, "type");
                pBuf.clear();
            }
            continue;
        }
        if (tag == QLatin1String("DataTypeTemplates")) {
            inDtt = true;
            continue;
        }
        if (inDtt) {
            if (tag == QLatin1String("LNodeType")) {
                curLnTypeId = xmlAttr(xml, "id");
                if (!curLnTypeId.isEmpty()) {
                    doc->lnTypes[curLnTypeId].lnClass = xmlAttr(xml, "lnClass");
                }
            } else if (tag == QLatin1String("DO") && !curLnTypeId.isEmpty()) {
                SclDoDef def;
                def.name = xmlAttr(xml, "name");
                def.type = xmlAttr(xml, "type");
                def.desc = xmlAttr(xml, "desc");
                if (!def.name.isEmpty()) {
                    SclLnTypeDef &lnDef = doc->lnTypes[curLnTypeId];
                    if (!lnDef.byName.contains(def.name)) {
                        lnDef.byName.insert(def.name, lnDef.dos.size());
                        lnDef.dos.append(def);
                    }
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
                bool cntOk = false;
                const int cnt = xmlAttr(xml, "count").toInt(&cntOk);
                if (cntOk && cnt > 0) {
                    m.count = qMin(cnt, 64);
                }
                m.name = xmlAttr(xml, "name");
                m.fc = xmlAttr(xml, "fc");
                m.bType = xmlAttr(xml, "bType");
                m.type = xmlAttr(xml, "type");
                m.sAddr = xmlAttr(xml, "sAddr");
                m.desc = xmlAttr(xml, "desc");
                if (!m.name.isEmpty()) {
                    doc->doTypes[curDoTypeId].members.append(m);
                }
            } else if (tag == QLatin1String("DAType")) {
                curDaTypeId = xmlAttr(xml, "id");
            } else if (tag == QLatin1String("BDA") && !curDaTypeId.isEmpty()) {
                SclTypeMember m;
                m.isSdo = false;
                bool cntOk = false;
                const int cnt = xmlAttr(xml, "count").toInt(&cntOk);
                if (cntOk && cnt > 0) {
                    m.count = qMin(cnt, 64);
                }
                m.name = xmlAttr(xml, "name");
                m.bType = xmlAttr(xml, "bType");
                m.type = xmlAttr(xml, "type");
                m.sAddr = xmlAttr(xml, "sAddr");
                m.desc = xmlAttr(xml, "desc");
                if (!m.name.isEmpty()) {
                    doc->daTypes[curDaTypeId].append(m);
                }
            }
            continue;
        }
        if (tag == QLatin1String("IED")) {
            const QString thisName = xmlAttr(xml, "name");
            const bool match = !doc->iedFound && (wantedIed.isEmpty() || thisName == wantedIed);
            if (match) {
                doc->iedFound = true;
                inTargetIed = true;
                doc->iedName = thisName.isEmpty() ? fallbackName.trimmed() : thisName;
                doc->iedType = xmlAttr(xml, "type");
                doc->iedDesc = xmlAttr(xml, "desc");
                doc->manufacturer = xmlAttr(xml, "manufacturer");
            } else {
                // 流式跳过非目标 IED 子树，大 SCD 导入时无需遍历无关装置。
                xml.skipCurrentElement();
            }
            continue;
        }
        if (!inTargetIed) {
            continue;
        }
        if (tag == QLatin1String("AccessPoint")) {
            SclAccessPoint ap;
            ap.name = xmlAttr(xml, "name");
            currentAp = doc->accessPoints.size();
            doc->accessPoints.append(ap);
        } else if (tag == QLatin1String("Server") && currentAp >= 0) {
            doc->accessPoints[currentAp].hasServer = true;
        } else if (tag == QLatin1String("ServerAt") && currentAp >= 0) {
            doc->accessPoints[currentAp].serverAt = xmlAttr(xml, "apName");
        } else if (tag == QLatin1String("LDevice")) {
            ldInst = xmlAttr(xml, "inst");
            ldRef = clipUtf8Bytes(doc->iedName + ldInst, 80);
            const QString apLdKey = QString::number(currentAp) + QLatin1Char(':') + ldInst;
            if (!ldRef.isEmpty() && !seenApLdKeys.contains(apLdKey)) {
                seenApLdKeys.insert(apLdKey);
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
            if (!ldInst.isEmpty() && !lnName.isEmpty()) {
                SclLnInstance inst;
                inst.accessPoint = currentAp;
                inst.ldInst = ldInst;
                inst.ldRef = ldRef;
                inst.lnName = lnName;
                inst.lnClass = lnClass;
                inst.lnType = lnType;
                inst.desc = xmlAttr(xml, "desc");
                doc->allLns.append(inst);
            }
        } else if (tag == QLatin1String("DataSet")) {
            currentDataSet = xmlAttr(xml, "name");
            currentFcdaIndex = 0;
        } else if (tag == QLatin1String("ReportControl")) {
            const QString ds = xmlAttr(xml, "datSet");
            if (!ds.isEmpty()) {
                doc->reportDataSets.insert(dsKey(ldInst, lnName, ds));
            }
            if (currentAp >= 0) {
                doc->accessPoints[currentAp].hasReport = true;
            }
            pendingRcb = SclRawRcb();
            pendingRcb.accessPoint = currentAp;
            pendingRcb.ldInst = ldInst;
            pendingRcb.lnName = lnName.isEmpty() ? QStringLiteral("LLN0") : lnName;
            pendingRcb.name = xmlAttr(xml, "name");
            pendingRcb.dataSet = ds;
            pendingRcb.buffered =
                xmlAttr(xml, "buffered").compare(QLatin1String("true"), Qt::CaseInsensitive) == 0;
            const QString idxAttr = xmlAttr(xml, "indexed");
            pendingRcb.indexed = idxAttr.isEmpty() ||
                                 idxAttr.compare(QLatin1String("false"), Qt::CaseInsensitive) != 0;
            pendingRcb.maxInstances = 1;
            inRcb = true;
        } else if (tag == QLatin1String("RptEnabled") && inRcb) {
            bool ok = false;
            const int maxVal = xmlAttr(xml, "max").toInt(&ok);
            if (ok && maxVal >= 1) {
                pendingRcb.maxInstances = maxVal;
            }
        } else if (tag == QLatin1String("GSEControl")) {
            const QString ds = xmlAttr(xml, "datSet");
            if (!ds.isEmpty()) {
                doc->gooseDataSets.insert(dsKey(ldInst, lnName, ds));
            }
            if (currentAp >= 0) {
                doc->accessPoints[currentAp].hasGoose = true;
            }
            SclRawGocb gocb;
            gocb.accessPoint = currentAp;
            gocb.ldInst = ldInst;
            gocb.lnName = lnName.isEmpty() ? QStringLiteral("LLN0") : lnName;
            gocb.name = xmlAttr(xml, "name");
            gocb.dataSet = ds;
            gocb.appId = xmlAttr(xml, "appID");
            doc->rawGocbs.append(gocb);
        } else if (tag == QLatin1String("SampledValueControl")) {
            if (currentAp >= 0) {
                doc->accessPoints[currentAp].hasSmv = true;
            }
        } else if (tag == QLatin1String("LogControl")) {
            const QString ds = xmlAttr(xml, "datSet");
            if (!ds.isEmpty()) {
                doc->logDataSets.insert(dsKey(ldInst, lnName, ds));
            }
            if (currentAp >= 0) {
                doc->accessPoints[currentAp].hasLog = true;
            }
        } else if (tag == QLatin1String("SettingControl")) {
            if (currentAp >= 0) {
                doc->accessPoints[currentAp].hasSetting = true;
            }
            SclRawSgcb sgcb;
            sgcb.accessPoint = currentAp;
            sgcb.ldInst = ldInst;
            sgcb.lnName = lnName.isEmpty() ? QStringLiteral("LLN0") : lnName;
            sgcb.name = xmlAttr(xml, "name");
            doc->rawSgcbs.append(sgcb);
        } else if (tag == QLatin1String("FCDA") && !currentDataSet.isEmpty()) {
            SclFcda fcda;
            fcda.accessPoint = currentAp;
            fcda.fcdaIndex0 = currentFcdaIndex++;
            fcda.ownerLd = ldInst;
            fcda.ownerLn = lnName.isEmpty() ? QStringLiteral("LLN0") : lnName;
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
            const QString ixText = xmlAttr(xml, "ix");
            bool ixOk = false;
            const int parsedIx = ixText.toInt(&ixOk);
            if (ixOk && parsedIx >= 0) {
                fcda.ix = parsedIx;
                const QString ixSuffix =
                    QLatin1Char('[') + QString::number(parsedIx) + QLatin1Char(']');
                if (!fcda.daName.isEmpty()) {
                    fcda.daName += ixSuffix;
                } else if (!fcda.subDo.isEmpty()) {
                    fcda.subDo += ixSuffix;
                }
            }
            if (!fcda.ldInst.isEmpty() && !fcda.lnName.isEmpty() && !fcda.baseDo.isEmpty()) {
                doc->allFcdas.append(fcda);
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
                root.sAddr = xmlAttr(xml, "sAddr");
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
        setError(error, wantedIed.isEmpty()
                            ? StudioUi::tr("文件中未找到有效的 IED 节点")
                            : StudioUi::tr("文件中未找到名为 %1 的 IED 节点").arg(wantedIed));
        return false;
    }
    buildControlBlocksAndNetwork(doc);
    return true;
}

/* ---------------- DataTypeTemplates 递归叶子展开与层级计算 ---------------- */

struct SclLeafRef {
    QString sdoPath;      // 点分 SDO 路径（如 "phsA"、"phsAHar.h1" 或 ""）
    QString sdoDesc;      // 最内层 SDO 的模板描述
    QString doTypeId;     // 叶子所属 DOType id
    QString cdc;          // 叶子所属 DOType 的 CDC
    QString fc;           // 功能约束
    QString daPath;       // $ 分隔 DA/BDA 叶子路径（如 "cVal$mag$f"、"SBOw$ctlVal"、"stVal"）
    QString bType;        // 叶子基本类型（BOOLEAN/FLOAT32/Dbpos/Quality/Timestamp...）
    QString sAddr;        // 模板 DA/BDA 上的 sAddr
    QVector<int> relIdx;  // 从展开起点起按 FC 过滤的 1-based ASN.1 成员序号
};

bool doTypeHasFc(const SclDocument &doc, const QString &doTypeId, const QString &fc, int depth) {
    if (depth > kMaxSclTypeDepth || doTypeId.isEmpty() || !doc.doTypes.contains(doTypeId)) {
        return false;
    }
    const SclDoType &dt = doc.doTypes.value(doTypeId);
    for (int i = 0; i < dt.members.size(); ++i) {
        const SclTypeMember &m = dt.members.at(i);
        if (m.isSdo) {
            if (doTypeHasFc(doc, m.type, fc, depth + 1)) {
                return true;
            }
        } else if (m.fc == fc) {
            return true;
        }
    }
    return false;
}

/* 对省略 DAType 的极简 bType="Struct" 补全 IEC 61850-7-3 缺省叶子结构。 */
void appendFallbackStructLeaves(const QString &doTypeId, const QString &cdc, const QString &fc,
                                const QString &sdoPath, const QString &sdoDesc,
                                const QString &daName, const QString &prefixDaPath,
                                const QString &sAddr, const QVector<int> &baseIdx,
                                QVector<SclLeafRef> *out) {
    const auto push = [&](const QString &tail, const QVector<int> &extraIdx, const char *bType) {
        SclLeafRef leaf;
        leaf.sdoPath = sdoPath;
        leaf.sdoDesc = sdoDesc;
        leaf.doTypeId = doTypeId;
        leaf.cdc = cdc;
        leaf.fc = fc;
        leaf.daPath = prefixDaPath.isEmpty() ? tail : (prefixDaPath + QLatin1Char('$') + tail);
        leaf.bType = QLatin1String(bType);
        leaf.sAddr = sAddr;
        leaf.relIdx = baseIdx;
        for (int k = 0; k < extraIdx.size(); ++k) {
            leaf.relIdx.append(extraIdx.at(k));
        }
        out->append(leaf);
    };
    const QString cdcUpper = cdc.toUpper();
    if (daName == QLatin1String("cVal")) {
        push(QStringLiteral("mag$f"), QVector<int>() << 1 << 1, "FLOAT32");
        return;
    }
    if (daName == QLatin1String("mag") || daName == QLatin1String("instMag") ||
        daName == QLatin1String("setMag") || daName == QLatin1String("ctlMag") ||
        daName == QLatin1String("ang")) {
        push(QStringLiteral("f"), QVector<int>() << 1, "FLOAT32");
        return;
    }
    if (daName == QLatin1String("valWTr")) {
        push(QStringLiteral("posVal"), QVector<int>() << 1, "INT8");
        return;
    }
    if (daName == QLatin1String("Oper") || daName == QLatin1String("SBOw")) {
        if (cdcUpper == QLatin1String("APC") || cdcUpper == QLatin1String("BAC")) {
            push(QStringLiteral("ctlVal$f"), QVector<int>() << 1 << 1, "FLOAT32");
        } else if (cdcUpper == QLatin1String("BSC")) {
            push(QStringLiteral("ctlVal"), QVector<int>() << 1, "Tcmd");
        } else if (cdcUpper == QLatin1String("INC") || cdcUpper == QLatin1String("ISC")) {
            push(QStringLiteral("ctlVal"), QVector<int>() << 1, "INT32");
        } else {
            push(QStringLiteral("ctlVal"), QVector<int>() << 1, "BOOLEAN");
        }
        return;
    }
    SclLeafRef leaf;
    leaf.sdoPath = sdoPath;
    leaf.sdoDesc = sdoDesc;
    leaf.doTypeId = doTypeId;
    leaf.cdc = cdc;
    leaf.fc = fc;
    leaf.daPath = prefixDaPath;
    leaf.bType = QStringLiteral("FLOAT32");
    leaf.sAddr = sAddr;
    leaf.relIdx = baseIdx;
    out->append(leaf);
}

void expandDaMember(const SclDocument &doc, const QString &doTypeId, const QString &cdc,
                    const SclTypeMember &m, const QString &fc, const QString &sdoPath,
                    const QString &sdoDesc, const QString &daPath, const QString &inheritedSAddr,
                    const QVector<int> &indices, QVector<SclLeafRef> *out, int depth) {
    const QString effSAddr = m.sAddr.isEmpty() ? inheritedSAddr : m.sAddr;
    if (m.bType.compare(QLatin1String("Struct"), Qt::CaseInsensitive) != 0) {
        SclLeafRef leaf;
        leaf.sdoPath = sdoPath;
        leaf.sdoDesc = sdoDesc;
        leaf.doTypeId = doTypeId;
        leaf.cdc = cdc;
        leaf.fc = fc;
        leaf.daPath = daPath;
        leaf.bType = m.bType;
        leaf.sAddr = effSAddr;
        leaf.relIdx = indices;
        out->append(leaf);
        return;
    }
    if (depth >= kMaxSclTypeDepth || m.type.isEmpty() || !doc.daTypes.contains(m.type) ||
        doc.daTypes.value(m.type).isEmpty()) {
        appendFallbackStructLeaves(doTypeId, cdc, fc, sdoPath, sdoDesc, m.name, daPath, effSAddr,
                                   indices, out);
        return;
    }
    const QVector<SclTypeMember> &bdas = doc.daTypes.value(m.type);
    for (int i = 0; i < bdas.size(); ++i) {
        const SclTypeMember &bda = bdas.at(i);
        QVector<int> nextIdx = indices;
        nextIdx.append(i + 1);
        const QString nextPath =
            daPath.isEmpty() ? bda.name : (daPath + QLatin1Char('$') + bda.name);
        if (bda.count > 0) {
            for (int elem = 0; elem < bda.count; ++elem) {
                QVector<int> elemIdx = nextIdx;
                elemIdx.append(elem + 1);
                const QString elemPath =
                    nextPath + QLatin1Char('[') + QString::number(elem) + QLatin1Char(']');
                expandDaMember(doc, doTypeId, cdc, bda, fc, sdoPath, sdoDesc, elemPath, effSAddr,
                               elemIdx, out, depth + 1);
            }
        } else {
            expandDaMember(doc, doTypeId, cdc, bda, fc, sdoPath, sdoDesc, nextPath, effSAddr,
                           nextIdx, out, depth + 1);
        }
    }
}

void expandDoTypeLeaves(const SclDocument &doc, const QString &doTypeId, const QString &fc,
                        const QString &curSdoPath, const QString &curSdoDesc,
                        const QVector<int> &curIdx, QVector<SclLeafRef> *out, int depth) {
    if (depth > kMaxSclTypeDepth || doTypeId.isEmpty() || !doc.doTypes.contains(doTypeId)) {
        return;
    }
    const SclDoType &dt = doc.doTypes.value(doTypeId);
    int fcMemberOrd = 0;
    for (int i = 0; i < dt.members.size(); ++i) {
        const SclTypeMember &m = dt.members.at(i);
        if (m.isSdo) {
            if (!doTypeHasFc(doc, m.type, fc, depth + 1)) {
                continue;
            }
            ++fcMemberOrd;
            QVector<int> nextIdx = curIdx;
            nextIdx.append(fcMemberOrd);
            const QString nextSdo =
                curSdoPath.isEmpty() ? m.name : (curSdoPath + QLatin1Char('.') + m.name);
            const QString nextDesc = m.desc.isEmpty() ? curSdoDesc : m.desc;
            if (m.count > 0) {
                for (int elem = 0; elem < m.count; ++elem) {
                    QVector<int> elemIdx = nextIdx;
                    elemIdx.append(elem + 1);
                    const QString elemSdo =
                        nextSdo + QLatin1Char('[') + QString::number(elem) + QLatin1Char(']');
                    expandDoTypeLeaves(doc, m.type, fc, elemSdo, nextDesc, elemIdx, out, depth + 1);
                }
            } else {
                expandDoTypeLeaves(doc, m.type, fc, nextSdo, nextDesc, nextIdx, out, depth + 1);
            }
        } else if (m.fc == fc) {
            ++fcMemberOrd;
            QVector<int> nextIdx = curIdx;
            nextIdx.append(fcMemberOrd);
            if (m.count > 0) {
                for (int elem = 0; elem < m.count; ++elem) {
                    QVector<int> elemIdx = nextIdx;
                    elemIdx.append(elem + 1);
                    const QString elemDa =
                        m.name + QLatin1Char('[') + QString::number(elem) + QLatin1Char(']');
                    expandDaMember(doc, doTypeId, dt.cdc, m, fc, curSdoPath, curSdoDesc, elemDa,
                                   QString(), elemIdx, out, depth + 1);
                }
            } else {
                expandDaMember(doc, doTypeId, dt.cdc, m, fc, curSdoPath, curSdoDesc, m.name,
                               QString(), nextIdx, out, depth + 1);
            }
        }
    }
}

/* 按点分 SDO 路径解析目标 DOType（任意层嵌套，兼容数组下标 [ix]）。 */
QString resolveSdoDoType(const SclDocument &doc, const QString &rootDoTypeId,
                         const QString &sdoPath, QString *outDesc = nullptr) {
    QString cur = rootDoTypeId;
    if (sdoPath.isEmpty()) {
        return cur;
    }
    const QStringList segs = sdoPath.split(QLatin1Char('.'), kSkipEmptyParts);
    for (int i = 0; i < segs.size(); ++i) {
        if (!doc.doTypes.contains(cur)) {
            return QString();
        }
        QString segName;
        stripArraySubscript(segs.at(i), &segName);
        const SclDoType &dt = doc.doTypes.value(cur);
        QString next;
        for (int m = 0; m < dt.members.size(); ++m) {
            if (dt.members.at(m).isSdo && dt.members.at(m).name == segName) {
                next = dt.members.at(m).type;
                if (outDesc != nullptr && !dt.members.at(m).desc.isEmpty()) {
                    *outDesc = dt.members.at(m).desc;
                }
                break;
            }
        }
        if (next.isEmpty()) {
            return QString();
        }
        cur = next;
    }
    return cur;
}

/* 展开一条 FCDA（支持 DO 级、SDO 级、Struct DA 级与叶子 DA 级）产生的所有叶子及其相对层级序号。 */
QVector<SclLeafRef> expandFcdaLeaves(const SclDocument &doc, const SclFcda &fcda) {
    QVector<SclLeafRef> out;
    const QString lnTypeId = doc.lnTypesByPath.value(fcda.ldInst + QLatin1Char('/') + fcda.lnName);
    const SclLnTypeDef lnDef = doc.lnTypes.value(lnTypeId);
    const int doIdx = lnDef.byName.value(fcda.baseDo, -1);
    const QString rootDoTypeId = doIdx >= 0 ? lnDef.dos.at(doIdx).type : QString();
    QString sdoDesc;
    QString effectiveSubDo = fcda.subDo;
    QString targetDoTypeId = resolveSdoDoType(doc, rootDoTypeId, effectiveSubDo, &sdoDesc);
    QString effectiveDaName = fcda.daName;
    if (!targetDoTypeId.isEmpty() && doc.doTypes.contains(targetDoTypeId) &&
        !effectiveDaName.isEmpty()) {
        // 兼容厂商 ICD 把 SDO 子对象误写进 FCDA.daName（如 doName="PhV" daName="phsA"）：
        // 若当前 DOType 中首段是 SDO 而非 DA，则将其归入 effectiveSubDo 再继续解析。
        QStringList daSegs = effectiveDaName.split(QLatin1Char('.'), kSkipEmptyParts);
        while (!daSegs.isEmpty() && doc.doTypes.contains(targetDoTypeId)) {
            QString candBase;
            stripArraySubscript(daSegs.first(), &candBase);
            const SclDoType &candDt = doc.doTypes.value(targetDoTypeId);
            bool hasDa = false;
            QString matchedSdoType;
            QString matchedSdoDesc;
            for (int m = 0; m < candDt.members.size(); ++m) {
                const SclTypeMember &mem = candDt.members.at(m);
                if (!mem.isSdo && mem.name == candBase &&
                    (fcda.fc.isEmpty() || mem.fc == fcda.fc)) {
                    hasDa = true;
                    break;
                }
                if (mem.isSdo && mem.name == candBase && matchedSdoType.isEmpty()) {
                    matchedSdoType = mem.type;
                    matchedSdoDesc = mem.desc;
                }
            }
            if (hasDa || matchedSdoType.isEmpty()) {
                break;
            }
            const QString shifted = daSegs.takeFirst();
            effectiveSubDo =
                effectiveSubDo.isEmpty() ? shifted : (effectiveSubDo + QLatin1Char('.') + shifted);
            targetDoTypeId = matchedSdoType;
            if (!matchedSdoDesc.isEmpty()) {
                sdoDesc = matchedSdoDesc;
            }
        }
        effectiveDaName = daSegs.join(QLatin1Char('.'));
    }

    if (targetDoTypeId.isEmpty() || !doc.doTypes.contains(targetDoTypeId)) {
        // 极简文件无 DataTypeTemplates 时：生成兜底叶子（relIdx 为空，层级为 L0,L1）。
        SclLeafRef leaf;
        leaf.sdoPath = effectiveSubDo;
        leaf.fc = fcda.fc;
        if (!effectiveDaName.isEmpty()) {
            leaf.daPath = effectiveDaName;
            leaf.daPath.replace(QLatin1Char('.'), QLatin1Char('$'));
        } else if (fcda.fc == QLatin1String("MX")) {
            leaf.daPath = QStringLiteral("mag$f");
            leaf.bType = QStringLiteral("FLOAT32");
        } else if (fcda.fc == QLatin1String("CO")) {
            leaf.daPath = QStringLiteral("Oper$ctlVal");
            leaf.bType = QStringLiteral("BOOLEAN");
        } else if (fcda.fc == QLatin1String("SG") || fcda.fc == QLatin1String("SE")) {
            leaf.daPath = QStringLiteral("setMag$f");
            leaf.bType = QStringLiteral("FLOAT32");
        } else if (fcda.lnClass == QLatin1String("PTRC")) {
            leaf.daPath = QStringLiteral("general");
            leaf.bType = QStringLiteral("BOOLEAN");
        } else if (fcda.lnClass == QLatin1String("MMTR")) {
            leaf.daPath = QStringLiteral("actVal");
            leaf.bType = QStringLiteral("INT32");
        } else {
            leaf.daPath = QStringLiteral("stVal");
            leaf.bType = QStringLiteral("BOOLEAN");
        }
        out.append(leaf);
        return out;
    }

    if (effectiveDaName.isEmpty()) {
        expandDoTypeLeaves(doc, targetDoTypeId, fcda.fc, effectiveSubDo, sdoDesc, QVector<int>(),
                           &out, 0);
        if (out.isEmpty()) {
            // 兼容厂商 FCDA.fc 与 DOType.DA.fc 轻微不一致（如 Ed1/Ed2 的 SG/SE 互写、SPG 在
            // dsRelayEna 中标 fc="ST"）。
            const QString altFc = (fcda.fc == QLatin1String("SG"))   ? QStringLiteral("SE")
                                  : (fcda.fc == QLatin1String("SE")) ? QStringLiteral("SG")
                                  : (fcda.fc == QLatin1String("ST")) ? QStringLiteral("SP")
                                                                     : QString();
            if (!altFc.isEmpty()) {
                expandDoTypeLeaves(doc, targetDoTypeId, altFc, effectiveSubDo, sdoDesc,
                                   QVector<int>(), &out, 0);
            }
        }
        return out;
    }

    // 带 daName：先沿 DA/BDA 定位到 FCDA 所指成员，再以该成员为起点（relIdx=[]）展开。
    const QStringList segs = effectiveDaName.split(QLatin1Char('.'), kSkipEmptyParts);
    QString firstDaName;
    stripArraySubscript(segs.first(), &firstDaName);
    const SclDoType &dt = doc.doTypes.value(targetDoTypeId);
    const SclTypeMember *curMember = nullptr;
    for (int i = 0; i < dt.members.size(); ++i) {
        const SclTypeMember &m = dt.members.at(i);
        if (!m.isSdo && m.name == firstDaName && (fcda.fc.isEmpty() || m.fc == fcda.fc)) {
            curMember = &m;
            break;
        }
    }
    if (curMember == nullptr) {
        SclLeafRef leaf;
        leaf.sdoPath = effectiveSubDo;
        leaf.sdoDesc = sdoDesc;
        leaf.doTypeId = targetDoTypeId;
        leaf.cdc = dt.cdc;
        leaf.fc = fcda.fc;
        leaf.daPath = effectiveDaName;
        leaf.daPath.replace(QLatin1Char('.'), QLatin1Char('$'));
        leaf.bType =
            fcda.fc == QLatin1String("MX") ? QStringLiteral("FLOAT32") : QStringLiteral("BOOLEAN");
        out.append(leaf);
        return out;
    }
    QString inheritedSAddr = curMember->sAddr;
    QString daPath = segs.first();
    for (int s = 1; s < segs.size(); ++s) {
        QString bdaName;
        stripArraySubscript(segs.at(s), &bdaName);
        if (curMember->type.isEmpty() || !doc.daTypes.contains(curMember->type)) {
            SclLeafRef leaf;
            leaf.sdoPath = effectiveSubDo;
            leaf.sdoDesc = sdoDesc;
            leaf.doTypeId = targetDoTypeId;
            leaf.cdc = dt.cdc;
            leaf.fc = fcda.fc;
            leaf.daPath = effectiveDaName;
            leaf.daPath.replace(QLatin1Char('.'), QLatin1Char('$'));
            leaf.bType = bdaName == QLatin1String("f") ? QStringLiteral("FLOAT32")
                                                       : QStringLiteral("INT32");
            leaf.sAddr = inheritedSAddr;
            out.append(leaf);
            return out;
        }
        const QVector<SclTypeMember> &bdas = doc.daTypes.value(curMember->type);
        const SclTypeMember *next = nullptr;
        for (int b = 0; b < bdas.size(); ++b) {
            if (bdas.at(b).name == bdaName) {
                next = &bdas.at(b);
                break;
            }
        }
        if (next == nullptr) {
            SclLeafRef leaf;
            leaf.sdoPath = effectiveSubDo;
            leaf.sdoDesc = sdoDesc;
            leaf.doTypeId = targetDoTypeId;
            leaf.cdc = dt.cdc;
            leaf.fc = fcda.fc;
            leaf.daPath = effectiveDaName;
            leaf.daPath.replace(QLatin1Char('.'), QLatin1Char('$'));
            leaf.bType = bdaName == QLatin1String("f") ? QStringLiteral("FLOAT32")
                                                       : QStringLiteral("INT32");
            leaf.sAddr = inheritedSAddr;
            out.append(leaf);
            return out;
        }
        curMember = next;
        if (!curMember->sAddr.isEmpty()) {
            inheritedSAddr = curMember->sAddr;
        }
        daPath += QLatin1Char('$') + segs.at(s);
    }
    expandDaMember(doc, targetDoTypeId, dt.cdc, *curMember, fcda.fc, effectiveSubDo, sdoDesc,
                   daPath, inheritedSAddr, QVector<int>(), &out, 0);
    return out;
}

/* ---------------- 数据集叶子索引与信号分类 ---------------- */

struct LeafBinding {
    QString daPath;
    QString bType;
    QString level;
    QString sAddr;
};

struct ObjectDataSetBinding {
    QString fullDsName;
    QString rawDsName;
    QString fc;
    QString doTypeId;
    QString cdc;
    QString sdoDesc;
    int priority = 0;  // 3=Report/Setting, 2=Normal, 1=Log
    QVector<LeafBinding> leaves;
    QHash<QString, int> leafByDa;
};

struct GooseBinding {
    QString fullDsName;
    QString rawDsName;
    QString level;
};

struct IcdSignalItem {
    QString ldInst;
    QString ldRef;
    QString lnName;
    QString lnClass;
    QString baseDo;
    QString sdoPath;
    QString doTypeId;
    QString cdc;
    QString desc;
    QString fc;
    QString daPath;  // 精确叶子属性路径（如 cVal$mag$f、stVal、actVal、SBOw$ctlVal）
    QString bType;
    QString mmsDataSet;                   // 完整 <IED><LD>/<LN>$<DataSet>，无数据集为空串
    QString rawDataSet;                   // 仅用于数据集命名规则分类
    QString level;                        // "<L0>,<L1>[,...]"，无数据集为空串
    QString soeQLevel;                    // 遥信 q 层级，无则 "-1"
    QString soeTLevel;                    // 遥信 t 层级，无则 "-1"
    QHash<QString, QString> eventLevels;  // general/phsA/phsB/phsC/neut/dirPhsA..C/dirNeut/q/t
    QString gooseDataSet;
    QString gooseLevel;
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
    bool isSoftSwitch = false;
    bool isDirectional = false;
    bool isVirtualStop = false;
    QString yxProperty;
    QString ykProperty;
};

enum class IcdPointCategory {
    Analog,
    Measure,
    Digital,
    Control,
    Setpoint,
    Power,
    Event,
    Setting,
    Wave,
    UnitInfo
};

const char *const kStatusCdcs[] = {"SPS", "DPS", "INS", "ENS", nullptr};
const char *const kControlCdcs[] = {"SPC", "DPC", "BSC", nullptr};
const char *const kSetpointCdcs[] = {"APC", "BAC", "INC", "ISC", nullptr};
const char *const kSettingCdcs[] = {"ASG", "ING", "SPG", "STG", "ENG", "CURVE", "CSG", "ORG", nullptr};

void extractAnalogConfig(const QVector<SclNode> &nodes, int nodeIdx, IcdSignalItem *sig) {
    if (nodeIdx < 0 || nodeIdx >= nodes.size()) {
        return;
    }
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
    if (sig->scaleFactor.isEmpty()) {
        sig->scaleFactor = directDaiValue(nodes, nodeIdx, QStringLiteral("pulsQty"));
    }
    if (sig->deadband.isEmpty()) {
        sig->deadband = directDaiValue(nodes, nodeIdx, QStringLiteral("db"));
    }
    if (sig->zeroDeadband.isEmpty()) {
        sig->zeroDeadband = directDaiValue(nodes, nodeIdx, QStringLiteral("zeroDb"));
    }
    const int rangeIdx =
        findDirectChild(nodes, nodeIdx, QStringLiteral("SDI"), QStringLiteral("rangeC"));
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

bool isAnalogSignal(const QString &cdcUpper, const QString &fcUpper, const QString &lnUpper) {
    static const char *const kAnalogCdcs[] = {"MV",   "CMV",  "WYE", "DEL", "SEQ",
                                              "HWYE", "HDEL", "HMV", "SAV", nullptr};
    static const char *const kAnalogLns[] = {"MMXU", "MMXN", "MSQI", "MHAI", "MSTA", "MFLK",
                                             "ZBAT", "ZINV", "STMP", "SIML", nullptr};
    if (fcUpper == QLatin1String("MX") || matchesAny(cdcUpper, kAnalogCdcs)) {
        return true;
    }
    if (fcUpper == QLatin1String("ST") || matchesAny(cdcUpper, kStatusCdcs) ||
        matchesAny(cdcUpper, kControlCdcs) || matchesAny(cdcUpper, kSetpointCdcs)) {
        return false;
    }
    return matchesAny(lnUpper, kAnalogLns);
}

bool isDigitalSignal(const QString &cdcUpper, const QString &fcUpper, const QString &lnUpper) {
    static const char *const kStatusLns[] = {"GGIO", "XCBR", "XSWI", "CSWI", "CILO", "CALH",
                                             "LPHD", "LLN0", "SCLI", "LTSM", "GAPC", nullptr};
    return fcUpper == QLatin1String("ST") || matchesAny(cdcUpper, kStatusCdcs) ||
           matchesAny(cdcUpper, kControlCdcs) || matchesAny(cdcUpper, kSetpointCdcs) ||
           matchesAny(lnUpper, kStatusLns);
}

/* 分类一条具体信号（此时 FC 已确定：CO 已单独拆分，ST/MX/SG/DC 互不干扰）。 */
IcdPointCategory classifySignal(IcdSignalItem *sig) {
    const QString cdcUpper = sig->cdc.toUpper();
    const QString dsLower = sig->rawDataSet.toLower();
    const QString fcUpper = sig->fc.toUpper();
    const QString lnUpper = sig->lnClass.toUpper();

    if (fcUpper == QLatin1String("CO")) {
        if (matchesAny(cdcUpper, kSetpointCdcs)) {
            return IcdPointCategory::Setpoint;
        }
        return IcdPointCategory::Control;
    }
    if (isMetaDoName(sig->baseDo) || cdcUpper == QLatin1String("DPL") ||
        cdcUpper == QLatin1String("LPL") || fcUpper == QLatin1String("DC")) {
        // LPHD.PhyHealth / LLN0.Health 等在告警/开入数据集中的状态归遥信或事件，铭牌/Mod
        // 归装置信息。
        if (!dsLower.isEmpty() && fcUpper == QLatin1String("ST") &&
            sig->baseDo != QLatin1String("PhyNam") && sig->baseDo != QLatin1String("NamPlt") &&
            sig->baseDo != QLatin1String("Mod")) {
            return IcdPointCategory::Digital;
        }
        return IcdPointCategory::UnitInfo;
    }
    if (fcUpper == QLatin1String("SG") || fcUpper == QLatin1String("SE")) {
        return IcdPointCategory::Setting;
    }
    // 软压板：绝不掉进孤立黑洞！状态（dsRelayEna / ST / status-only 压板）必进 Digital 且标记
    // isSoftSwitch。
    if (isSoftSwitchSignal(*sig, cdcUpper, dsLower, lnUpper)) {
        sig->isSoftSwitch = true;
        return IcdPointCategory::Digital;
    }
    if (isSettingSignal(cdcUpper, dsLower) || fcUpper == QLatin1String("SP")) {
        return IcdPointCategory::Setting;
    }
    if (lnUpper == QLatin1String("MMTR") || cdcUpper == QLatin1String("BCR") ||
        dsLower.contains(QLatin1String("dsym")) || dsLower.contains(QLatin1String("pulse")) ||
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
         (sig->baseDo == QLatin1String("Op") || sig->baseDo == QLatin1String("Str") ||
          sig->baseDo == QLatin1String("Tr"))) ||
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

QString yxPropertyOfCdc(const QString &cdc) {
    const QString u = cdc.toUpper();
    if (u == QLatin1String("DPS") || u == QLatin1String("DPC")) {
        return QStringLiteral("1");
    }
    if (u == QLatin1String("INS") || u == QLatin1String("ENS") || u == QLatin1String("BSC") ||
        u == QLatin1String("ISC")) {
        return QStringLiteral("2");
    }
    return QStringLiteral("0");
}

QString ykPropertyOfSignal(const IcdSignalItem &sig) {
    if (sig.isVirtualStop) {
        return QStringLiteral("4");
    }
    const QString lnUpper = sig.lnClass.toUpper();
    const QString cdcUpper = sig.cdc.toUpper();
    if (lnUpper == QLatin1String("ATCC") || cdcUpper == QLatin1String("BSC")) {
        return QStringLiteral("3");
    }
    if (sig.lnName.contains(QLatin1String("BLKYK"), Qt::CaseInsensitive)) {
        return QStringLiteral("1");
    }
    if (sig.lnName.contains(QLatin1String("SKYK"), Qt::CaseInsensitive)) {
        return QStringLiteral("2");
    }
    return QStringLiteral("0");
}

QString defTypeOfCdc(const QString &cdc) {
    const QString u = cdc.toUpper();
    if (u == QLatin1String("SPG")) {
        return QStringLiteral("2");
    }
    if (u == QLatin1String("STG")) {
        return QStringLiteral("5");
    }
    return QStringLiteral("1");
}

QString eventKindOfDataSet(const QString &rawDs) {
    const QString lower = rawDs.toLower();
    if (lower.contains(QLatin1String("alarm"))) {
        return QStringLiteral("3");
    }
    if (lower.contains(QLatin1String("warn"))) {
        return QStringLiteral("1");
    }
    return QStringLiteral("2");
}

int fallbackMmsDataType(IcdPointCategory cat, const QString &cdc) {
    const QString u = cdc.toUpper();
    if (u == QLatin1String("DPS") || u == QLatin1String("DPC")) {
        return cat == IcdPointCategory::Control ? 0 : 16;
    }
    if (u == QLatin1String("BSC")) {
        return cat == IcdPointCategory::Control ? 16 : 1;
    }
    if (u == QLatin1String("INS") || u == QLatin1String("ENS") || u == QLatin1String("INC") ||
        u == QLatin1String("ISC") || u == QLatin1String("BCR") || u == QLatin1String("ING")) {
        return 1;
    }
    if (u == QLatin1String("DPL") || u == QLatin1String("LPL") || u == QLatin1String("STG")) {
        return 7;
    }
    switch (cat) {
    case IcdPointCategory::Analog:
    case IcdPointCategory::Measure:
    case IcdPointCategory::Setpoint:
        return 3;
    case IcdPointCategory::Power:
        return 1;
    case IcdPointCategory::Setting:
        return u == QLatin1String("SPG") ? 0 : 3;
    case IcdPointCategory::UnitInfo:
        return 7;
    case IcdPointCategory::Digital:
    case IcdPointCategory::Control:
    case IcdPointCategory::Event:
    case IcdPointCategory::Wave:
        return 0;
    }
    return 0;
}

/* 在 CO 叶子中选择控制入口（SBOw 优先于 Oper，若 ctlModel 显式指定 direct 则选 Oper）。 */
bool pickControlLeaf(const QVector<SclLeafRef> &coLeaves, const QString &ctlModel,
                     const QString &cdc, SclLeafRef *picked) {
    if (coLeaves.isEmpty()) {
        return false;
    }
    const QString cm = ctlModel.toLower();
    const bool forceDirect = cm.startsWith(QLatin1String("direct"));
    const bool forceSbo = cm.startsWith(QLatin1String("sbo"));
    bool hasSbow = false;
    for (int i = 0; i < coLeaves.size(); ++i) {
        if (coLeaves.at(i).daPath.startsWith(QLatin1String("SBOw$"))) {
            hasSbow = true;
            break;
        }
    }
    const QString prefix =
        (forceSbo || (!forceDirect && hasSbow)) ? QStringLiteral("SBOw$") : QStringLiteral("Oper$");
    const QString altPrefix =
        prefix == QLatin1String("SBOw$") ? QStringLiteral("Oper$") : QStringLiteral("SBOw$");

    const QString cdcUpper = cdc.toUpper();
    QStringList wantedTails;
    if (cdcUpper == QLatin1String("APC") || cdcUpper == QLatin1String("BAC")) {
        wantedTails << QStringLiteral("ctlVal$f") << QStringLiteral("setMag$f")
                    << QStringLiteral("ctlMag$f") << QStringLiteral("ctlVal$i")
                    << QStringLiteral("setMag$i") << QStringLiteral("ctlVal");
    } else {
        wantedTails << QStringLiteral("ctlVal") << QStringLiteral("ctlVal$i")
                    << QStringLiteral("ctlVal$f");
    }

    const QString prefixes[2] = {prefix, altPrefix};
    for (int p = 0; p < 2; ++p) {
        for (int t = 0; t < wantedTails.size(); ++t) {
            const QString target = prefixes[p] + wantedTails.at(t);
            for (int i = 0; i < coLeaves.size(); ++i) {
                if (coLeaves.at(i).daPath == target) {
                    *picked = coLeaves.at(i);
                    return true;
                }
            }
        }
    }
    return false;
}

/* 在数据对象 + DOI 信息之上填充描述、sAddr、单位、死区/系数/上下限。 */
void enrichSignalFromDoi(const SclDoi *doi, const SclDoDef &doDef, const QString &sdoDesc,
                         bool preferControl, IcdSignalItem *sig) {
    if (doi != nullptr && !doi->nodes.isEmpty()) {
        const QString doiDesc = pickObjectDescription(doi->nodes, doDef);
        const int targetNode = sig->sdoPath.isEmpty() ? 0 : findNestedSdi(doi->nodes, sig->sdoPath);
        if (sig->sdoPath.isEmpty()) {
            sig->desc = doiDesc;
        } else {
            sig->desc = pickPhaseDescription(doi->nodes, targetNode, doiDesc, sig->baseDo,
                                             sig->sdoPath, sdoDesc);
        }
        sig->ctlModel = directDaiValue(doi->nodes, targetNode >= 0 ? targetNode : 0,
                                       QStringLiteral("ctlModel"));
        if (sig->ctlModel.isEmpty()) {
            sig->ctlModel = directDaiValue(doi->nodes, 0, QStringLiteral("ctlModel"));
        }
        sig->unitText = extractUnitText(doi->nodes, targetNode >= 0 ? targetNode : 0);
        if (sig->unitText.isEmpty()) {
            sig->unitText = extractUnitText(doi->nodes, 0);
        }
        if (targetNode >= 0) {
            extractAnalogConfig(doi->nodes, targetNode, sig);
        }
        extractAnalogConfig(doi->nodes, 0, sig);
        sig->numHar = directDaiValue(doi->nodes, 0, QStringLiteral("numHar"));
        const QString doiSAddr = extractPreferredSAddr(doi->nodes, targetNode >= 0 ? targetNode : 0,
                                                       sig->daPath, preferControl);
        if (!doiSAddr.isEmpty()) {
            sig->sAddr = doiSAddr;
        }
    } else {
        if (sig->sdoPath.isEmpty()) {
            sig->desc = doDef.desc.trimmed();
        } else if (!sdoDesc.isEmpty() && isInformativeText(sdoDesc, sig->sdoPath)) {
            sig->desc = sdoDesc;
        } else if (!doDef.desc.trimmed().isEmpty()) {
            sig->desc = doDef.desc.trimmed() + QLatin1Char(' ') + formatSdoPathLabel(sig->sdoPath);
        } else {
            sig->desc = sig->baseDo + QLatin1Char('.') + sig->sdoPath;
        }
    }
}

QString resolveModelName(const SclDocument &doc, const QString &fallbackName) {
    const bool isGenericIed =
        doc.iedName.isEmpty() ||
        doc.iedName.compare(QLatin1String("TEMPLATE"), Qt::CaseInsensitive) == 0;
    if (!isGenericIed) {
        return clipUtf8Bytes(doc.iedName, 80);
    }
    const bool hasGoodType =
        !doc.iedType.isEmpty() &&
        doc.iedType.compare(QLatin1String("TEMPLATE"), Qt::CaseInsensitive) != 0 &&
        doc.iedType.compare(QLatin1String("generalType"), Qt::CaseInsensitive) != 0;
    if (hasGoodType) {
        return clipUtf8Bytes(doc.iedType, 80);
    }
    const QString stem = fallbackName.trimmed();
    return clipUtf8Bytes(stem.isEmpty() ? doc.iedName : stem, 80);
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

QString buildMmsLeafRef(const IcdSignalItem &sig) {
    QString ref = sig.ldRef + QLatin1Char('/') + sig.lnName + QLatin1Char('$') + sig.fc +
                  QLatin1Char('$') + sig.baseDo;
    if (!sig.sdoPath.isEmpty()) {
        QString sdo = sig.sdoPath;
        sdo.replace(QLatin1Char('.'), QLatin1Char('$'));
        ref += QLatin1Char('$') + sdo;
    }
    if (!sig.daPath.isEmpty()) {
        ref += QLatin1Char('$') + sig.daPath;
    }
    return clipUtf8Bytes(ref, 80);
}

QString levelOrMissing(const QString &val) {
    return val.trimmed().isEmpty() ? QStringLiteral("-1") : clipUtf8Bytes(val.trimmed(), 80);
}

RecordRow buildIcdPointRow(const TableDef &pointDef, int pointId, int waveSeq,
                           const IcdSignalItem &sig, IcdPointCategory cat) {
    RecordRow row(pointDef.columns.size());
    setCell(pointDef, &row, "ID", QString::number(pointId));
    const QString fallbackName =
        sig.sdoPath.isEmpty() ? sig.baseDo : (sig.baseDo + QLatin1Char('.') + sig.sdoPath);
    const QString desc = sig.desc.isEmpty() ? fallbackName : sig.desc;
    const QString mmsVar = buildMmsLeafRef(sig);
    const QString dataSet = clipUtf8Bytes(sig.mmsDataSet, 80);
    const QString level = clipUtf8Bytes(sig.level, 80);
    const QString sAddr = clipUtf8Bytes(sig.sAddr, 80);
    const QString extInfo = clipUtf8Bytes(buildExtInfo(sig), 1200);
    int mmsType = mmsDataTypeFromBType(sig.bType);
    if (mmsType < 0) {
        mmsType = fallbackMmsDataType(cat, sig.cdc);
    }
    const QString typeCode = QString::number(mmsType);
    const QString gooseDs = clipUtf8Bytes(sig.gooseDataSet, 80);
    const QString gooseLevel =
        sig.gooseDataSet.isEmpty() ? QString() : clipUtf8Bytes(sig.gooseLevel, 80);
    const QString maxVal = preferredMaxValue(sig);

    switch (cat) {
    case IcdPointCategory::Analog:
        setCell(pointDef, &row, "YCTYPE", QStringLiteral("1"));
        setCell(pointDef, &row, "YCPROPERTYNAME", clipUtf8Bytes(desc, 80));
        setCell(pointDef, &row, "YCPROPERTY",
                (sig.cdc.compare(QLatin1String("INC"), Qt::CaseInsensitive) == 0 ||
                 sig.lnName.contains(QLatin1String("SKYS"), Qt::CaseInsensitive))
                    ? QStringLiteral("1")
                    : QStringLiteral("0"));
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
        // 保护测量值同时写入 YC*（标记 YCISRLYYC=1）与 MEASURE*，既在「保护测量值」页签可见，又可生成
        // RTANALOG + VARASSOCTABLE61850(APPDATATYPE=1) 供运行态实时采集。
        setCell(pointDef, &row, "YCTYPE", QStringLiteral("1"));
        setCell(pointDef, &row, "YCPROPERTYNAME", clipUtf8Bytes(desc, 80));
        setCell(pointDef, &row, "YCPROPERTY", QStringLiteral("0"));
        setCell(pointDef, &row, "YCISRLYYC", QStringLiteral("1"));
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
        setCell(pointDef, &row, "MEASURETYPENAME", clipUtf8Bytes(desc, 120));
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
        setCell(pointDef, &row, "YXTYPE", clipUtf8Bytes(desc, 120));
        setCell(pointDef, &row, "YXPROPERTY",
                sig.yxProperty.isEmpty() ? yxPropertyOfCdc(sig.cdc) : sig.yxProperty);
        setCell(pointDef, &row, "YXMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "YXMMSDATATYPE61850", typeCode);
        setCell(pointDef, &row, "YXDATASETNAME61850", dataSet);
        setCell(pointDef, &row, "YXLEVEL61850", level);
        setCell(pointDef, &row, "YXSOESTVALLEVEL61850",
                level.isEmpty() ? QStringLiteral("-1") : level);
        setCell(pointDef, &row, "YXSOEQLEVEL61850", levelOrMissing(sig.soeQLevel));
        setCell(pointDef, &row, "YXSOETLEVEL61850", levelOrMissing(sig.soeTLevel));
        setCell(pointDef, &row, "YXGOOSEDATASETNAME", gooseDs);
        setCell(pointDef, &row, "YXGOOSELEVEL61850", gooseLevel);
        setCell(pointDef, &row, "YXSADDR61850", sAddr);
        if (sig.isSoftSwitch) {
            // 软压板同时登记到 SOFTSWITCHNAME 供模板页签展示，且不阻断 RTDIGITAL/VARASSOCTABLE61850
            // 生成。
            setCell(pointDef, &row, "SOFTSWITCHNAME", clipUtf8Bytes(desc, 120));
            setCell(pointDef, &row, "SOFTSWITCHSADDR61850", sAddr);
        }
        break;
    case IcdPointCategory::Control: {
        setCell(pointDef, &row, "YKTYPE", clipUtf8Bytes(desc, 120));
        const QString ykProp = sig.ykProperty.isEmpty() ? ykPropertyOfSignal(sig) : sig.ykProperty;
        setCell(pointDef, &row, "YKPROPERTY", ykProp);
        setCell(pointDef, &row, "YKMMSVARNAME61850", mmsVar);
        const QString ctrlMmsType =
            (sig.cdc.compare(QLatin1String("DPC"), Qt::CaseInsensitive) == 0 ||
             sig.cdc.compare(QLatin1String("BSC"), Qt::CaseInsensitive) == 0)
                ? QStringLiteral("16")
                : typeCode;
        setCell(pointDef, &row, "YKMMSDATATYPE61850", ctrlMmsType);
        setCell(pointDef, &row, "YKSADDR61850", sAddr);
        break;
    }
    case IcdPointCategory::Setpoint:
        setCell(pointDef, &row, "YSTYPE", QStringLiteral("1"));
        setCell(pointDef, &row, "YSNAME", clipUtf8Bytes(desc, 120));
        setCell(pointDef, &row, "YSMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "YSMMSDATATYPE61850", typeCode);
        setCell(pointDef, &row, "YSSADDR61850", sAddr);
        break;
    case IcdPointCategory::Power: {
        setCell(pointDef, &row, "YMTYPE", clipUtf8Bytes(desc, 120));
        if (isValidNumber(sig.scaleFactor)) {
            setCell(pointDef, &row, "YMSCALE", sig.scaleFactor);
        }
        setCell(pointDef, &row, "YMSADDR61850", sAddr);
        QString ymExt = mmsVar;
        if (!dataSet.isEmpty() && !level.isEmpty()) {
            ymExt += QStringLiteral("; 数据集=") + dataSet + QStringLiteral("; 层级=") + level +
                     QStringLiteral("; 类型=") + typeCode;
        }
        setCell(pointDef, &row, "YMEXTINFO", clipUtf8Bytes(ymExt, 1200));
        break;
    }
    case IcdPointCategory::Event: {
        // 保护事件（ACT/ACD/dsTripInfo）同时写入 EVENT* 与 YX*（标记 YX61850SHOWASEVENT=1），
        // 确保实例化装置时生成 RTDIGITAL + VARASSOCTABLE61850(2) + SOEASSOCTABLE61850，跳闸报告不丢失。
        const QString genRaw = sig.eventLevels.value(QStringLiteral("general"), level).trimmed();
        const QString genLvl =
            (genRaw.isEmpty() || genRaw == QLatin1String("-1")) ? level : clipUtf8Bytes(genRaw, 80);
        const QString evQLvl = levelOrMissing(
            sig.eventLevels.value(QStringLiteral("q"), sig.soeQLevel));
        const QString evTLvl = levelOrMissing(
            sig.eventLevels.value(QStringLiteral("t"), sig.soeTLevel));
        setCell(pointDef, &row, "YXTYPE", clipUtf8Bytes(desc, 120));
        setCell(pointDef, &row, "YXPROPERTY", QStringLiteral("0"));
        setCell(pointDef, &row, "YX61850SHOWASEVENT", QStringLiteral("1"));
        setCell(pointDef, &row, "YXMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "YXMMSDATATYPE61850", typeCode);
        setCell(pointDef, &row, "YXDATASETNAME61850", dataSet);
        setCell(pointDef, &row, "YXLEVEL61850", genLvl);
        setCell(pointDef, &row, "YXSOESTVALLEVEL61850",
                genLvl.isEmpty() ? QStringLiteral("-1") : genLvl);
        setCell(pointDef, &row, "YXSOEQLEVEL61850", evQLvl);
        setCell(pointDef, &row, "YXSOETLEVEL61850", evTLvl);
        setCell(pointDef, &row, "YXGOOSEDATASETNAME", gooseDs);
        setCell(pointDef, &row, "YXGOOSELEVEL61850", gooseLevel);
        setCell(pointDef, &row, "YXSADDR61850", sAddr);
        setCell(pointDef, &row, "EVENTTYPENAME", clipUtf8Bytes(desc, 120));
        setCell(pointDef, &row, "EVENTKIND", eventKindOfDataSet(sig.rawDataSet));
        setCell(pointDef, &row, "EVENTISDIRECTION61850",
                sig.isDirectional ? QStringLiteral("1") : QStringLiteral("0"));
        setCell(pointDef, &row, "EVENTDATASETNAME61850", dataSet);
        setCell(pointDef, &row, "EVENTMMSVARNAME61850", mmsVar);
        setCell(pointDef, &row, "EVENTGENERALLEVEL61850",
                levelOrMissing(sig.eventLevels.value(QStringLiteral("general"), level)));
        setCell(pointDef, &row, "EVENTRECOVERLEVEL61850",
                levelOrMissing(sig.eventLevels.value(QStringLiteral("recover"))));
        setCell(pointDef, &row, "EVENTPHSALEVEL61850",
                levelOrMissing(sig.eventLevels.value(QStringLiteral("phsA"))));
        setCell(pointDef, &row, "EVENTPHSBLEVEL61850",
                levelOrMissing(sig.eventLevels.value(QStringLiteral("phsB"))));
        setCell(pointDef, &row, "EVENTPHSCLEVEL61850",
                levelOrMissing(sig.eventLevels.value(QStringLiteral("phsC"))));
        setCell(pointDef, &row, "EVENTNEUTLEVEL61850",
                levelOrMissing(sig.eventLevels.value(QStringLiteral("neut"))));
        setCell(pointDef, &row, "EVENTMEASURELEVEL61850",
                levelOrMissing(sig.eventLevels.value(QStringLiteral("measure"))));
        setCell(pointDef, &row, "EVENTDIRPHSALEVEL61850",
                levelOrMissing(sig.eventLevels.value(QStringLiteral("dirPhsA"))));
        setCell(pointDef, &row, "EVENTDIRPHSBLEVEL61850",
                levelOrMissing(sig.eventLevels.value(QStringLiteral("dirPhsB"))));
        setCell(pointDef, &row, "EVENTDIRPHSCLEVEL61850",
                levelOrMissing(sig.eventLevels.value(QStringLiteral("dirPhsC"))));
        setCell(pointDef, &row, "EVENTDIRNEUTLEVEL61850",
                levelOrMissing(sig.eventLevels.value(QStringLiteral("dirNeut"))));
        setCell(pointDef, &row, "EVENTTLEVEL61850", evTLvl);
        setCell(pointDef, &row, "EVENTQLEVEL61850", evQLvl);
        setCell(pointDef, &row, "EVENTSADDR61850", sAddr);
        break;
    }
    case IcdPointCategory::Setting:
        setCell(pointDef, &row, "DEFTYPENAME", clipUtf8Bytes(desc, 120));
        setCell(pointDef, &row, "DEFTYPE", defTypeOfCdc(sig.cdc));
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
        setCell(pointDef, &row, "ACCNAME", clipUtf8Bytes(desc, 120));
        setCell(pointDef, &row, "ACC", QString::number(waveSeq));
        if (!sig.sdoPath.isEmpty()) {
            setCell(pointDef, &row, "ACCPHASE", clipUtf8Bytes(formatSdoPathLabel(sig.sdoPath), 80));
        }
        break;
    case IcdPointCategory::UnitInfo:
        setCell(pointDef, &row, "UNITINFONAME61850", clipUtf8Bytes(desc, 36));
        setCell(pointDef, &row, "UNITINFOREF61850", mmsVar);
        setCell(pointDef, &row, "UNITINFOMMSDATATYPE61850", typeCode);
        break;
    }
    return row;
}

/* 对给定 (LD, LN, baseDo, sdoPath, fc) 的一组叶子，选出需要落表的主叶子（遥测允许 mag+ang
 * 双叶子）。 */
struct EmittedSignal {
    IcdSignalItem sig;
    IcdPointCategory cat;
};

void appendUniqueSignal(QVector<EmittedSignal> *out, QSet<QString> *seenRefs,
                        const IcdSignalItem &sig, IcdPointCategory cat) {
    const QString refKey = buildMmsLeafRef(sig);
    if (seenRefs->contains(refKey)) {
        return;
    }
    seenRefs->insert(refKey);
    EmittedSignal item;
    item.sig = sig;
    item.cat = cat;
    out->append(item);
}

void emitFromDataSetGroup(const SclDocument &doc, const QString &ldInst, const QString &lnName,
                          const QString &lnClass, const QString &baseDo, const QString &sdoPath,
                          const ObjectDataSetBinding &binding,
                          const QHash<QString, GooseBinding> &gooseMap, const SclDoi *doi,
                          const SclDoDef &doDef, QVector<EmittedSignal> *out,
                          QSet<QString> *seenRefs) {
    IcdSignalItem base;
    base.ldInst = ldInst;
    base.ldRef = clipUtf8Bytes(doc.iedName + ldInst, 80);
    base.lnName = lnName;
    base.lnClass = lnClass;
    base.baseDo = baseDo;
    base.sdoPath = sdoPath;
    base.doTypeId = binding.doTypeId;
    base.cdc = binding.cdc;
    base.fc = binding.fc;
    base.mmsDataSet = binding.fullDsName;
    base.rawDataSet = binding.rawDsName;

    const QString objKey = objectPathKey(ldInst, lnName, baseDo, sdoPath);
    const QString rootObjKey = objectPathKey(ldInst, lnName, baseDo, QString());
    if (gooseMap.contains(objKey)) {
        base.gooseDataSet = gooseMap.value(objKey).fullDsName;
        base.gooseLevel = gooseMap.value(objKey).level;
    } else if (gooseMap.contains(rootObjKey)) {
        base.gooseDataSet = gooseMap.value(rootObjKey).fullDsName;
        base.gooseLevel = gooseMap.value(rootObjKey).level;
    }

    enrichSignalFromDoi(doi, doDef, binding.sdoDesc, false, &base);
    const IcdPointCategory cat = classifySignal(&base);

    const auto findLeaf = [&binding](const QString &da) -> const LeafBinding * {
        const int idx = binding.leafByDa.value(da, -1);
        return idx >= 0 ? &binding.leaves.at(idx) : nullptr;
    };

    if (cat == IcdPointCategory::Analog || cat == IcdPointCategory::Measure) {
        // 遥测：先匹配幅值/主测量值叶子，若同相同时配了相角 cVal$ang$f 再独立成一条相角点！
        static const char *const kMagLeaves[] = {"cVal$mag$f",     "cVal$mag$i",     "mag$f",
                                                 "mag$i",          "instMag$f",      "instMag$i",
                                                 "instCVal$mag$f", "instCVal$mag$i", nullptr};
        static const char *const kAngLeaves[] = {"cVal$ang$f", "cVal$ang$i", "ang$f", "ang$i",
                                                 nullptr};
        bool emittedAny = false;
        for (int i = 0; kMagLeaves[i] != nullptr; ++i) {
            const LeafBinding *lb = findLeaf(QLatin1String(kMagLeaves[i]));
            if (lb != nullptr) {
                IcdSignalItem item = base;
                item.daPath = lb->daPath;
                item.bType = lb->bType;
                item.level = lb->level;
                if (item.sAddr.isEmpty()) {
                    item.sAddr = lb->sAddr;
                }
                enrichSignalFromDoi(doi, doDef, binding.sdoDesc, false, &item);
                appendUniqueSignal(out, seenRefs, item, cat);
                emittedAny = true;
                break;
            }
        }
        for (int i = 0; kAngLeaves[i] != nullptr; ++i) {
            const LeafBinding *lb = findLeaf(QLatin1String(kAngLeaves[i]));
            if (lb != nullptr) {
                IcdSignalItem item = base;
                item.daPath = lb->daPath;
                item.bType = lb->bType;
                item.level = lb->level;
                if (item.sAddr.isEmpty()) {
                    item.sAddr = lb->sAddr;
                }
                enrichSignalFromDoi(doi, doDef, binding.sdoDesc, false, &item);
                if (emittedAny && !item.desc.contains(QStringLiteral("相角")) &&
                    !item.desc.contains(QStringLiteral("角度"))) {
                    item.desc = item.desc + QStringLiteral(" 相角");
                }
                appendUniqueSignal(out, seenRefs, item, cat);
                emittedAny = true;
                break;
            }
        }
        if (!emittedAny) {
            // 兜底：取第一个非 q/t 数值叶子（如谐波数组或自定义 MX 属性）。
            for (int i = 0; i < binding.leaves.size(); ++i) {
                const LeafBinding &lb = binding.leaves.at(i);
                if (lb.daPath == QLatin1String("q") || lb.daPath == QLatin1String("t")) {
                    continue;
                }
                IcdSignalItem item = base;
                item.daPath = lb.daPath;
                item.bType = lb.bType;
                item.level = lb.level;
                if (item.sAddr.isEmpty()) {
                    item.sAddr = lb.sAddr;
                }
                appendUniqueSignal(out, seenRefs, item, cat);
                break;
            }
        }
        return;
    }

    if (cat == IcdPointCategory::Power) {
        static const char *const kPowerLeaves[] = {"actVal", "frVal", "stVal", nullptr};
        const LeafBinding *chosen = nullptr;
        for (int i = 0; kPowerLeaves[i] != nullptr && chosen == nullptr; ++i) {
            chosen = findLeaf(QLatin1String(kPowerLeaves[i]));
        }
        if (chosen == nullptr && !binding.leaves.isEmpty()) {
            chosen = &binding.leaves.first();
        }
        if (chosen != nullptr) {
            IcdSignalItem item = base;
            item.daPath = chosen->daPath;
            item.bType = chosen->bType;
            item.level = chosen->level;
            if (item.sAddr.isEmpty()) {
                item.sAddr = chosen->sAddr;
            }
            appendUniqueSignal(out, seenRefs, item, cat);
        }
        return;
    }

    if (cat == IcdPointCategory::Event) {
        const LeafBinding *primary = findLeaf(QStringLiteral("general"));
        if (primary == nullptr) {
            primary = findLeaf(QStringLiteral("stVal"));
        }
        if (primary == nullptr && !binding.leaves.isEmpty()) {
            primary = &binding.leaves.first();
        }
        if (primary != nullptr) {
            IcdSignalItem item = base;
            item.daPath = primary->daPath;
            item.bType = primary->bType;
            item.level = primary->level;
            if (item.sAddr.isEmpty()) {
                item.sAddr = primary->sAddr;
            }
            item.isDirectional = (item.cdc.compare(QLatin1String("ACD"), Qt::CaseInsensitive) == 0);
            item.eventLevels.insert(QStringLiteral("general"), primary->level);
            static const char *const kEventAttrs[] = {"phsA",    "phsB",    "phsC",    "neut",
                                                      "dirPhsA", "dirPhsB", "dirPhsC", "dirNeut",
                                                      "q",       "t",       nullptr};
            for (int i = 0; kEventAttrs[i] != nullptr; ++i) {
                const QString attr = QLatin1String(kEventAttrs[i]);
                const LeafBinding *lb = findLeaf(attr);
                if (lb != nullptr) {
                    item.eventLevels.insert(attr, lb->level);
                    if (attr.startsWith(QLatin1String("dir"))) {
                        item.isDirectional = true;
                    }
                }
            }
            appendUniqueSignal(out, seenRefs, item, cat);
        }
        return;
    }

    if (cat == IcdPointCategory::Setting) {
        static const char *const kSetLeaves[] = {"setMag$f", "setMag$i", "setVal", nullptr};
        const LeafBinding *chosen = nullptr;
        for (int i = 0; kSetLeaves[i] != nullptr && chosen == nullptr; ++i) {
            chosen = findLeaf(QLatin1String(kSetLeaves[i]));
        }
        if (chosen == nullptr && !binding.leaves.isEmpty()) {
            chosen = &binding.leaves.first();
        }
        if (chosen != nullptr) {
            IcdSignalItem item = base;
            item.daPath = chosen->daPath;
            item.bType = chosen->bType;
            item.level = chosen->level;
            if (item.sAddr.isEmpty()) {
                item.sAddr = chosen->sAddr;
            }
            appendUniqueSignal(out, seenRefs, item, cat);
        }
        return;
    }

    // Digital / Wave / UnitInfo
    static const char *const kStatusLeaves[] = {"stVal", "valWTr$posVal", "general", "setVal",
                                                nullptr};
    const LeafBinding *chosen = nullptr;
    for (int i = 0; kStatusLeaves[i] != nullptr && chosen == nullptr; ++i) {
        chosen = findLeaf(QLatin1String(kStatusLeaves[i]));
    }
    if (chosen == nullptr && !binding.leaves.isEmpty()) {
        for (int i = 0; i < binding.leaves.size(); ++i) {
            if (binding.leaves.at(i).daPath != QLatin1String("q") &&
                binding.leaves.at(i).daPath != QLatin1String("t")) {
                chosen = &binding.leaves.at(i);
                break;
            }
        }
    }
    if (chosen != nullptr) {
        IcdSignalItem item = base;
        item.daPath = chosen->daPath;
        item.bType = chosen->bType;
        item.level = chosen->level;
        if (item.sAddr.isEmpty()) {
            item.sAddr = chosen->sAddr;
        }
        const LeafBinding *qLeaf = findLeaf(QStringLiteral("q"));
        const LeafBinding *tLeaf = findLeaf(QStringLiteral("t"));
        item.soeQLevel = qLeaf != nullptr ? qLeaf->level : QStringLiteral("-1");
        item.soeTLevel = tLeaf != nullptr ? tLeaf->level : QStringLiteral("-1");
        item.yxProperty = yxPropertyOfCdc(item.cdc);
        appendUniqueSignal(out, seenRefs, item, cat);
    }
}

/* 展开 LPHD.PhyNam 的 4 个标准铭牌属性（vendor/hwRev/swRev/serNum）。 */
void emitPhyNamUnitInfo(const SclDocument &doc, const QString &ldInst, const QString &lnName,
                        const QString &lnClass, const QString &doTypeId, const SclDoi *doi,
                        QVector<EmittedSignal> *out, QSet<QString> *seenRefs) {
    struct AttrLabel {
        const char *attr;
        const char *label;
    };
    static const AttrLabel kAttrs[] = {
        {"vendor", QT_TRANSLATE_NOOP("StudioUi", "厂家")},
        {"hwRev", QT_TRANSLATE_NOOP("StudioUi", "硬件版本")},
        {"swRev", QT_TRANSLATE_NOOP("StudioUi", "软件版本")},
        {"serNum", QT_TRANSLATE_NOOP("StudioUi", "版本序列号")},
    };
    QSet<QString> definedAttrs;
    if (doc.doTypes.contains(doTypeId)) {
        const SclDoType &dt = doc.doTypes.value(doTypeId);
        for (int i = 0; i < dt.members.size(); ++i) {
            definedAttrs.insert(dt.members.at(i).name);
        }
    }
    bool anyDefined = false;
    for (size_t i = 0; i < sizeof(kAttrs) / sizeof(kAttrs[0]); ++i) {
        if (definedAttrs.contains(QLatin1String(kAttrs[i].attr))) {
            anyDefined = true;
            break;
        }
    }
    for (size_t i = 0; i < sizeof(kAttrs) / sizeof(kAttrs[0]); ++i) {
        const QString attr = QLatin1String(kAttrs[i].attr);
        if (anyDefined && !definedAttrs.contains(attr)) {
            continue;
        }
        IcdSignalItem sig;
        sig.ldInst = ldInst;
        sig.ldRef = clipUtf8Bytes(doc.iedName + ldInst, 80);
        sig.lnName = lnName;
        sig.lnClass = lnClass;
        sig.baseDo = QStringLiteral("PhyNam");
        sig.doTypeId = doTypeId;
        sig.cdc = QStringLiteral("DPL");
        sig.fc = QStringLiteral("DC");
        sig.daPath = attr;
        sig.bType = QStringLiteral("VisString255");
        sig.desc = StudioUi::tr(kAttrs[i].label);
        if (doi != nullptr && !doi->nodes.isEmpty()) {
            sig.sAddr = findExactSAddr(doi->nodes, 0, attr);
        }
        appendUniqueSignal(out, seenRefs, sig, IcdPointCategory::UnitInfo);
    }
}

/* 发出 CO 遥控或遥设点（含 ATCC/BSC 的虚拟急停派生行）。 */
void emitControlOrSetpoint(const SclDocument &doc, const SclLnInstance &ln, const SclDoDef &doDef,
                           const SclDoi *doi, QVector<EmittedSignal> *out,
                           QSet<QString> *seenRefs) {
    if (isMetaDoName(doDef.name)) {
        return;
    }
    const QString doTypeId = doDef.type;
    if (doTypeId.isEmpty() || !doc.doTypes.contains(doTypeId)) {
        return;
    }
    const SclDoType &dt = doc.doTypes.value(doTypeId);
    const QString cdcUpper = dt.cdc.toUpper();
    const bool isCtrlCdc = matchesAny(cdcUpper, kControlCdcs);
    const bool isSetCdc = matchesAny(cdcUpper, kSetpointCdcs);
    const bool hasCo = doTypeHasFc(doc, doTypeId, QStringLiteral("CO"), 0);
    if (!hasCo && !isCtrlCdc && !isSetCdc) {
        return;
    }
    if (!isCtrlCdc && !isSetCdc) {
        return;
    }
    QString ctlModel;
    if (doi != nullptr && !doi->nodes.isEmpty()) {
        ctlModel = directDaiValue(doi->nodes, 0, QStringLiteral("ctlModel"));
    }
    if (ctlModel.compare(QLatin1String("status-only"), Qt::CaseInsensitive) == 0) {
        return;
    }
    QVector<SclLeafRef> coLeaves;
    expandDoTypeLeaves(doc, doTypeId, QStringLiteral("CO"), QString(), QString(), QVector<int>(),
                       &coLeaves, 0);
    SclLeafRef chosen;
    if (!pickControlLeaf(coLeaves, ctlModel, dt.cdc, &chosen)) {
        if (!hasCo) {
            return;
        }
        chosen.daPath = isSetCdc ? QStringLiteral("Oper$ctlVal$f") : QStringLiteral("Oper$ctlVal");
        chosen.bType = isSetCdc ? QStringLiteral("FLOAT32") : QStringLiteral("BOOLEAN");
    }

    IcdSignalItem sig;
    sig.ldInst = ln.ldInst;
    sig.ldRef = ln.ldRef;
    sig.lnName = ln.lnName;
    sig.lnClass = ln.lnClass;
    sig.baseDo = doDef.name;
    sig.doTypeId = doTypeId;
    sig.cdc = dt.cdc;
    sig.fc = QStringLiteral("CO");
    sig.daPath = chosen.daPath;
    sig.bType = chosen.bType;
    sig.sAddr = chosen.sAddr;
    enrichSignalFromDoi(doi, doDef, QString(), true, &sig);

    const IcdPointCategory cat = isSetCdc ? IcdPointCategory::Setpoint : IcdPointCategory::Control;
    if (cat == IcdPointCategory::Control) {
        sig.ykProperty = ykPropertyOfSignal(sig);
    }
    appendUniqueSignal(out, seenRefs, sig, cat);

    // 原版规则（modelcfg.cpp:4120-4154）：有载调压 ATCC / BSC 自动派生一条 (虚拟急停) 遥控行。
    if (cat == IcdPointCategory::Control && sig.ykProperty == QLatin1String("3")) {
        IcdSignalItem stopSig = sig;
        stopSig.isVirtualStop = true;
        stopSig.ykProperty = QStringLiteral("4");
        const QString baseName = stopSig.desc.isEmpty() ? stopSig.baseDo : stopSig.desc;
        stopSig.desc = baseName + StudioUi::tr("(虚拟急停)");
        if (stopSig.daPath.endsWith(QLatin1String("$ctlVal"))) {
            stopSig.daPath =
                stopSig.daPath.left(stopSig.daPath.size() - 6) + QStringLiteral("cStopVal_Ex");
        } else {
            stopSig.daPath = QStringLiteral("Oper$cStopVal_Ex");
        }
        stopSig.bType = QStringLiteral("BOOLEAN");
        appendUniqueSignal(out, seenRefs, stopSig, IcdPointCategory::Control);
    }
}

}  // namespace

/* ---------------- 公开工具函数 ---------------- */

bool isIcdFilePath(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QLatin1String("icd") || suffix == QLatin1String("cid") ||
           suffix == QLatin1String("scd");
}

QString clipUtf8Bytes(const QString &text, int maxBytes) {
    if (maxBytes <= 0 || text.isEmpty()) {
        return QString();
    }
    const QByteArray utf8 = text.toUtf8();
    if (utf8.size() <= maxBytes) {
        return text;
    }
    int len = maxBytes;
    while (len > 0 && (static_cast<unsigned char>(utf8.at(len)) & 0xC0u) == 0x80u) {
        --len;
    }
    return QString::fromUtf8(utf8.constData(), len);
}

QString replaceMmsIedPrefix(const QString &mmsRef, const QString &templateIed,
                            const QString &unitIed) {
    const QString raw = mmsRef.trimmed();
    const QString tpl = templateIed.trimmed();
    const QString dst = unitIed.trimmed();
    if (raw.isEmpty() || tpl.isEmpty() || dst.isEmpty() || tpl == dst) {
        return raw;
    }
    const int slash = raw.indexOf(QLatin1Char('/'));
    const QString domain = slash >= 0 ? raw.left(slash) : raw;
    if (!domain.startsWith(tpl)) {
        return raw;
    }
    // 幂等保护：已替换成目标 IED 前缀（如 IED1 -> IED101 后的 IED101MEAS/...）不得二次替换成 IED10101MEAS/...
    if (dst.startsWith(tpl) && domain.startsWith(dst) &&
        (domain.size() == dst.size() || !domain.at(dst.size()).isDigit())) {
        return raw;
    }
    // 数字尾缀边界保护：模板名以数字结尾（如 IED1）时，IED10MEAS/... 属于另一台 IED10 而非 IED1+LD。
    if (tpl.at(tpl.size() - 1).isDigit() && domain.size() > tpl.size() &&
        domain.at(tpl.size()).isDigit()) {
        return raw;
    }
    return clipUtf8Bytes(dst + raw.mid(tpl.size()), 80);
}

bool listSclIeds(const QByteArray &bytes, QStringList *iedNames, QString *error) {
    if (iedNames == nullptr) {
        return false;
    }
    iedNames->clear();
    const QByteArray normalized = normalizeSclXmlForReader(bytes);
    QXmlStreamReader xml(normalized);
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement()) {
            continue;
        }
        const QStringRef tag = xml.name();
        if (tag == QLatin1String("IED")) {
            const QString name = xmlAttr(xml, "name");
            if (!name.isEmpty() && !iedNames->contains(name)) {
                iedNames->append(name);
            }
            xml.skipCurrentElement();
        } else if (tag == QLatin1String("Communication") ||
                   tag == QLatin1String("DataTypeTemplates") ||
                   tag == QLatin1String("Substation")) {
            xml.skipCurrentElement();
        }
    }
    if (xml.hasError()) {
        setError(error, StudioUi::tr("SCL/SCD 解析错误：%1").arg(xml.errorString()));
        return false;
    }
    return true;
}

bool readIcdNetworkInfo(const QByteArray &bytes, IcdNetworkInfo *out, const QString &targetIedName,
                        QString *error) {
    if (out == nullptr) {
        return false;
    }
    *out = IcdNetworkInfo();
    SclDocument doc;
    if (!parseSclDocument(bytes, QString(), targetIedName, &doc, error)) {
        return false;
    }
    *out = doc.network;
    return true;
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
                           QString *error, const QString &targetIedName) {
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
    if (!parseSclDocument(bytes, fallbackName, targetIedName, &doc, error)) {
        return false;
    }

    out->iedName = doc.iedName;
    out->logicalDevices = doc.logicalDevices;
    out->rcbs = doc.rcbs;
    out->sgcbs = doc.sgcbs;
    out->gocbs = doc.gocbs;
    out->network = doc.network;

    // 1) 建立 DOI 索引：(ldInst/lnName.baseDo) -> SclDoi*
    QHash<QString, const SclDoi *> doiByKey;
    for (int i = 0; i < doc.dois.size(); ++i) {
        const SclDoi &doi = doc.dois.at(i);
        if (!doi.nodes.isEmpty()) {
            doiByKey.insert(
                objectPathKey(doi.ldInst, doi.lnName, doi.nodes.first().name, QString()), &doi);
        }
    }

    // 2) 建立 LN 实例索引
    QHash<QString, const SclLnInstance *> lnByPath;
    for (int i = 0; i < doc.lns.size(); ++i) {
        const SclLnInstance &ln = doc.lns.at(i);
        lnByPath.insert(ln.ldInst + QLatin1Char('/') + ln.lnName, &ln);
    }

    // 3) 展开全部 FCDA，按 (ldInst, lnName, baseDo, sdoPath, fc) 汇总 MMS 数据集与 GOOSE
    // 数据集叶子。
    struct GroupId {
        QString ldInst;
        QString lnName;
        QString lnClass;
        QString baseDo;
        QString sdoPath;
        QString fc;
        QString key;
    };
    QVector<GroupId> mmsOrder;
    QHash<QString, ObjectDataSetBinding> mmsBindings;
    QHash<QString, GooseBinding> gooseBindings;

    for (int i = 0; i < doc.fcdas.size(); ++i) {
        const SclFcda &fcda = doc.fcdas.at(i);
        const QString dKey = dsKey(fcda.ownerLd, fcda.ownerLn, fcda.dataSet);
        const QString dsLower = fcda.dataSet.toLower();
        const bool isGoose =
            doc.gooseDataSets.contains(dKey) || dsLower.contains(QLatin1String("goose"));
        const QString fullDs =
            fullDataSetRef(doc.iedName, fcda.ownerLd, fcda.ownerLn, fcda.dataSet);

        if (isGoose) {
            const QVector<SclLeafRef> leaves = expandFcdaLeaves(doc, fcda);
            for (int l = 0; l < leaves.size(); ++l) {
                const SclLeafRef &leaf = leaves.at(l);
                const QString oKey =
                    objectPathKey(fcda.ldInst, fcda.lnName, fcda.baseDo, leaf.sdoPath);
                if (!gooseBindings.contains(oKey)) {
                    GooseBinding gb;
                    gb.fullDsName = fullDs;
                    gb.rawDsName = fcda.dataSet;
                    gb.level = formatLevel(fcda.fcdaIndex0, leaf.relIdx);
                    gooseBindings.insert(oKey, gb);
                }
            }
            // 若同一 DataSet 同时被 ReportControl 与 GSEControl 引用，仍需继续进入 MMS 绑定。
            if (!doc.reportDataSets.contains(dKey)) {
                continue;
            }
        }
        if (!doc.mmsLdInsts.contains(fcda.ldInst)) {
            continue;
        }

        int priority = 2;
        if (doc.reportDataSets.contains(dKey) || fcda.fc == QLatin1String("SG") ||
            fcda.fc == QLatin1String("SE") || dsLower.contains(QLatin1String("setting"))) {
            priority = 3;
        } else if (doc.logDataSets.contains(dKey) || dsLower.startsWith(QLatin1String("dslog"))) {
            priority = 1;
        }

        const QVector<SclLeafRef> leaves = expandFcdaLeaves(doc, fcda);
        for (int l = 0; l < leaves.size(); ++l) {
            const SclLeafRef &leaf = leaves.at(l);
            const QString gKey =
                objectPathKey(fcda.ldInst, fcda.lnName, fcda.baseDo, leaf.sdoPath) +
                QLatin1Char('$') + fcda.fc;
            const bool existed = mmsBindings.contains(gKey);
            ObjectDataSetBinding &b = mmsBindings[gKey];
            if (!existed) {
                GroupId gid;
                gid.ldInst = fcda.ldInst;
                gid.lnName = fcda.lnName;
                gid.lnClass = fcda.lnClass;
                gid.baseDo = fcda.baseDo;
                gid.sdoPath = leaf.sdoPath;
                gid.fc = fcda.fc;
                gid.key = gKey;
                mmsOrder.append(gid);
                b.fullDsName = fullDs;
                b.rawDsName = fcda.dataSet;
                b.fc = fcda.fc;
                b.doTypeId = leaf.doTypeId;
                b.cdc = leaf.cdc;
                b.sdoDesc = leaf.sdoDesc;
                b.priority = priority;
            } else if (priority > b.priority) {
                // 高优先级数据集（如 Report 优于 Log）替换旧绑定。
                b.fullDsName = fullDs;
                b.rawDsName = fcda.dataSet;
                b.priority = priority;
                b.leaves.clear();
                b.leafByDa.clear();
            } else if (b.fullDsName != fullDs) {
                continue;
            }
            if (!b.leafByDa.contains(leaf.daPath)) {
                LeafBinding lb;
                lb.daPath = leaf.daPath;
                lb.bType = leaf.bType;
                lb.level = formatLevel(fcda.fcdaIndex0, leaf.relIdx);
                lb.sAddr = leaf.sAddr;
                b.leafByDa.insert(lb.daPath, b.leaves.size());
                b.leaves.append(lb);
            }
        }
    }

    QVector<EmittedSignal> emitted;
    QSet<QString> seenRefs;
    QSet<QString> coveredDataSetObjects;

    // 4) 产出所有 MMS DataSet 涵盖的信号（自动覆盖无 <DOI> 的通用 ICD 模板与多层 SDO）。
    for (int i = 0; i < mmsOrder.size(); ++i) {
        const GroupId &gid = mmsOrder.at(i);
        const ObjectDataSetBinding &binding = mmsBindings.value(gid.key);
        const SclDoi *doi =
            doiByKey.value(objectPathKey(gid.ldInst, gid.lnName, gid.baseDo, QString()), nullptr);
        const QString lnTypeId =
            doc.lnTypesByPath.value(gid.ldInst + QLatin1Char('/') + gid.lnName);
        const SclLnTypeDef lnDef = doc.lnTypes.value(lnTypeId);
        const int doIdx = lnDef.byName.value(gid.baseDo, -1);
        const SclDoDef doDef = doIdx >= 0 ? lnDef.dos.at(doIdx) : SclDoDef();
        emitFromDataSetGroup(doc, gid.ldInst, gid.lnName, gid.lnClass, gid.baseDo, gid.sdoPath,
                             binding, gooseBindings, doi, doDef, &emitted, &seenRefs);
        coveredDataSetObjects.insert(
            objectPathKey(gid.ldInst, gid.lnName, gid.baseDo, gid.sdoPath));
        coveredDataSetObjects.insert(objectPathKey(gid.ldInst, gid.lnName, gid.baseDo, QString()));
    }

    // 5) 扫描全部 MMS LN：补齐不入数据集的 CO（遥控/遥设）与 LPHD.PhyNam（4 项装置铭牌），
    //    即使通用 .icd 没有任何 <DOI> 实例也能 100% 提取；已有 <DOI>
    //    的实例化文件仅对实例化或入数据集的对象产出 CO。
    QSet<QString> lnsWithDoi;
    for (int i = 0; i < doc.dois.size(); ++i) {
        lnsWithDoi.insert(doc.dois.at(i).ldInst + QLatin1Char('/') + doc.dois.at(i).lnName);
    }
    const bool bareTemplateNoDoi = doc.dois.isEmpty();
    QSet<QString> handledControls;
    QSet<QString> handledPhyNam;
    for (int i = 0; i < doc.lns.size(); ++i) {
        const SclLnInstance &ln = doc.lns.at(i);
        if (!doc.mmsLdInsts.contains(ln.ldInst)) {
            continue;
        }
        const QString lnPath = ln.ldInst + QLatin1Char('/') + ln.lnName;
        const SclLnTypeDef lnDef = doc.lnTypes.value(ln.lnType);
        for (int d = 0; d < lnDef.dos.size(); ++d) {
            const SclDoDef &doDef = lnDef.dos.at(d);
            const QString objKey = objectPathKey(ln.ldInst, ln.lnName, doDef.name, QString());
            const SclDoi *doi = doiByKey.value(objKey, nullptr);
            if (ln.lnClass == QLatin1String("LPHD") && doDef.name == QLatin1String("PhyNam")) {
                if (!handledPhyNam.contains(objKey)) {
                    handledPhyNam.insert(objKey);
                    emitPhyNamUnitInfo(doc, ln.ldInst, ln.lnName, ln.lnClass, doDef.type, doi,
                                       &emitted, &seenRefs);
                }
                continue;
            }
            const bool allowUninstantiatedCo =
                bareTemplateNoDoi || doi != nullptr || coveredDataSetObjects.contains(objKey) ||
                (!lnsWithDoi.contains(lnPath) && ln.lnClass != QLatin1String("LLN0") &&
                 ln.lnClass != QLatin1String("GGIO"));
            if (allowUninstantiatedCo && !handledControls.contains(objKey)) {
                handledControls.insert(objKey);
                emitControlOrSetpoint(doc, ln, doDef, doi, &emitted, &seenRefs);
            }
        }
    }

    // 6) 扫描不在 MMS DataSet 中的 <DOI> 实例（如非数据集定值、电度、开入、非 PhyNam 铭牌、
    //    或无 DataTypeTemplates 的极简 ICD 里的 DOI）。
    for (int i = 0; i < doc.dois.size(); ++i) {
        const SclDoi &doi = doc.dois.at(i);
        if (doi.nodes.isEmpty() || !doc.mmsLdInsts.contains(doi.ldInst)) {
            continue;
        }
        const QString baseDo = doi.nodes.first().name;
        const QString rootKey = objectPathKey(doi.ldInst, doi.lnName, baseDo, QString());
        if (doi.lnClass == QLatin1String("LPHD") && baseDo == QLatin1String("PhyNam")) {
            if (!handledPhyNam.contains(rootKey)) {
                handledPhyNam.insert(rootKey);
                const SclLnTypeDef lnDef = doc.lnTypes.value(doi.lnType);
                const int doIdx = lnDef.byName.value(baseDo, -1);
                const QString doTypeId = doIdx >= 0 ? lnDef.dos.at(doIdx).type : QString();
                emitPhyNamUnitInfo(doc, doi.ldInst, doi.lnName, doi.lnClass, doTypeId, &doi,
                                   &emitted, &seenRefs);
            }
            continue;
        }
        const SclLnTypeDef lnDef = doc.lnTypes.value(doi.lnType);
        const int doIdx = lnDef.byName.value(baseDo, -1);
        const SclDoDef doDef = doIdx >= 0 ? lnDef.dos.at(doIdx) : SclDoDef();
        const QString doTypeId = doDef.type;
        const SclDoType dt = doc.doTypes.value(doTypeId);

        // 已经在 DataSet 产出状态的 DOI：若可控已在第 5 步产出 CO，不重复生成。
        if (coveredDataSetObjects.contains(rootKey)) {
            continue;
        }
        // 已在第 5 步按 CO 产出的可控非 status-only 对象：如无 DataSet 绑定则跳过重复 ST，
        // 若是 status-only 压板或普通状态则继续走下方逻辑。
        const QString ctlModel = directDaiValue(doi.nodes, 0, QStringLiteral("ctlModel"));
        const bool statusOnly =
            ctlModel.compare(QLatin1String("status-only"), Qt::CaseInsensitive) == 0;
        const QString cdcUpper = dt.cdc.toUpper();
        if (!statusOnly &&
            (matchesAny(cdcUpper, kControlCdcs) || matchesAny(cdcUpper, kSetpointCdcs)) &&
            !isMetaDoName(baseDo) && doTypeHasFc(doc, doTypeId, QStringLiteral("CO"), 0)) {
            continue;
        }

        // 检查是否有 SDO 子通道（无 DataSet 的 WYE/DEL/SEQ DOI）。
        QVector<QString> sdoPaths;
        if (!doTypeId.isEmpty() && doc.doTypes.contains(doTypeId)) {
            QVector<SclLeafRef> mxLeaves;
            expandDoTypeLeaves(doc, doTypeId, QStringLiteral("MX"), QString(), QString(),
                               QVector<int>(), &mxLeaves, 0);
            for (int l = 0; l < mxLeaves.size(); ++l) {
                if (!mxLeaves.at(l).sdoPath.isEmpty() &&
                    !sdoPaths.contains(mxLeaves.at(l).sdoPath)) {
                    sdoPaths.append(mxLeaves.at(l).sdoPath);
                }
            }
        }
        if (sdoPaths.isEmpty()) {
            const SclNode &root = doi.nodes.first();
            for (int c = 0; c < root.children.size(); ++c) {
                const SclNode &child = doi.nodes.at(root.children.at(c));
                if (child.tag == QLatin1String("SDI") &&
                    (isPhaseOrSeqName(child.name) || isHarmonicPhaseName(child.name))) {
                    sdoPaths.append(child.name);
                }
            }
        }
        if (sdoPaths.isEmpty()) {
            sdoPaths.append(QString());
        }

        for (int s = 0; s < sdoPaths.size(); ++s) {
            const QString sdoPath = sdoPaths.at(s);
            const QString subKey = objectPathKey(doi.ldInst, doi.lnName, baseDo, sdoPath);
            if (coveredDataSetObjects.contains(subKey)) {
                continue;
            }
            QString sdoDesc;
            const QString subDoTypeId =
                sdoPath.isEmpty() ? doTypeId : resolveSdoDoType(doc, doTypeId, sdoPath, &sdoDesc);
            const QString subCdc =
                doc.doTypes.contains(subDoTypeId) ? doc.doTypes.value(subDoTypeId).cdc : dt.cdc;

            IcdSignalItem sig;
            sig.ldInst = doi.ldInst;
            sig.ldRef = doi.ldRef;
            sig.lnName = doi.lnName;
            sig.lnClass = doi.lnClass;
            sig.baseDo = baseDo;
            sig.sdoPath = sdoPath;
            sig.doTypeId = subDoTypeId;
            sig.cdc = subCdc;
            if (gooseBindings.contains(subKey)) {
                sig.gooseDataSet = gooseBindings.value(subKey).fullDsName;
                sig.gooseLevel = gooseBindings.value(subKey).level;
            }
            enrichSignalFromDoi(&doi, doDef, sdoDesc, false, &sig);

            // 推断无 DataSet 时的 FC 与叶子路径。
            const QString subCdcUpper = subCdc.toUpper();
            if (isMetaDoName(baseDo) || subCdcUpper == QLatin1String("DPL") ||
                subCdcUpper == QLatin1String("LPL")) {
                sig.fc = QStringLiteral("DC");
                sig.daPath = QStringLiteral("dU");
                sig.bType = QStringLiteral("Unicode255");
            } else if (matchesAny(subCdcUpper, kSettingCdcs)) {
                sig.fc = doTypeHasFc(doc, subDoTypeId, QStringLiteral("SG"), 0)
                             ? QStringLiteral("SG")
                             : (doTypeHasFc(doc, subDoTypeId, QStringLiteral("SE"), 0)
                                    ? QStringLiteral("SE")
                                    : QStringLiteral("SP"));
                sig.daPath = (subCdcUpper == QLatin1String("ASG")) ? QStringLiteral("setMag$f")
                                                                   : QStringLiteral("setVal");
                sig.bType = (subCdcUpper == QLatin1String("ASG"))
                                ? QStringLiteral("FLOAT32")
                                : (subCdcUpper == QLatin1String("SPG") ? QStringLiteral("BOOLEAN")
                                                                       : QStringLiteral("INT32"));
            } else if (subCdcUpper == QLatin1String("BCR") ||
                       doi.lnClass == QLatin1String("MMTR")) {
                sig.fc = QStringLiteral("ST");
                sig.daPath = QStringLiteral("actVal");
                sig.bType = QStringLiteral("INT32");
            } else if (isAnalogSignal(subCdcUpper, QString(), doi.lnClass.toUpper())) {
                sig.fc = QStringLiteral("MX");
                sig.daPath = (subCdcUpper == QLatin1String("CMV") || !sdoPath.isEmpty())
                                 ? QStringLiteral("cVal$mag$f")
                                 : QStringLiteral("mag$f");
                sig.bType = QStringLiteral("FLOAT32");
            } else {
                sig.fc = QStringLiteral("ST");
                sig.daPath =
                    (subCdcUpper == QLatin1String("ACT") || subCdcUpper == QLatin1String("ACD"))
                        ? QStringLiteral("general")
                        : QStringLiteral("stVal");
                sig.bType =
                    (subCdcUpper == QLatin1String("DPS") || subCdcUpper == QLatin1String("DPC"))
                        ? QStringLiteral("Dbpos")
                        : QStringLiteral("BOOLEAN");
            }

            // 若 DOType 实际定义了该 FC 的精确叶子，以模板真实 bType/daPath 为准。
            if (!subDoTypeId.isEmpty() && doc.doTypes.contains(subDoTypeId)) {
                QVector<SclLeafRef> leaves;
                expandDoTypeLeaves(doc, subDoTypeId, sig.fc, sdoPath, sdoDesc, QVector<int>(),
                                   &leaves, 0);
                for (int l = 0; l < leaves.size(); ++l) {
                    if (leaves.at(l).daPath == sig.daPath) {
                        sig.bType = leaves.at(l).bType;
                        if (sig.sAddr.isEmpty()) {
                            sig.sAddr = leaves.at(l).sAddr;
                        }
                        break;
                    }
                }
            }
            const IcdPointCategory cat = classifySignal(&sig);
            if (cat == IcdPointCategory::Digital) {
                sig.yxProperty = yxPropertyOfCdc(sig.cdc);
                sig.soeQLevel = QStringLiteral("-1");
                sig.soeTLevel = QStringLiteral("-1");
            }
            appendUniqueSignal(&emitted, &seenRefs, sig, cat);
        }
    }

    // 7) 填充 CFGUNITMODEL 行：UNITTYPE 固定 6，SERVERNAME61850 固定为 <IED name>。
    out->model.fill(QString(), modelDef->columns.size());
    setCell(*modelDef, &out->model, "UNITMODELNAME", resolveModelName(doc, fallbackName));
    setCell(*modelDef, &out->model, "BHEVENTTERMINALSTART", QStringLiteral("0"));
    setCell(*modelDef, &out->model, "BHSELFTERMINALSTART", QStringLiteral("0"));
    setCell(*modelDef, &out->model, "UNITTYPE", QStringLiteral("6"));
    setCell(*modelDef, &out->model, "SUPPORTOPERPROP", QStringLiteral("0"));
    setCell(*modelDef, &out->model, "VIRTUALFLAG", QStringLiteral("0"));
    setCell(
        *modelDef, &out->model, "COMPANYNAME",
        doc.manufacturer.isEmpty() ? StudioUi::tr("导入") : clipUtf8Bytes(doc.manufacturer, 80));
    setCell(*modelDef, &out->model, "SERVERNAME61850", clipUtf8Bytes(doc.iedName, 80));
    QStringList resParts;
    if (!doc.iedType.isEmpty()) {
        resParts.append(doc.iedType);
    }
    if (!doc.iedDesc.isEmpty()) {
        resParts.append(doc.iedDesc);
    }
    if (!resParts.isEmpty()) {
        setCell(*modelDef, &out->model, "RESINFO",
                clipUtf8Bytes(resParts.join(QStringLiteral(" / ")), 480));
    }

    // 8) 填充 147 列模板点表行。
    const TableDef &pointDef = unitModelPointTable();
    int waveSeq = 0;
    for (int i = 0; i < emitted.size(); ++i) {
        const EmittedSignal &item = emitted.at(i);
        if (item.cat == IcdPointCategory::Wave) {
            ++waveSeq;
        }
        out->points.append(buildIcdPointRow(pointDef, i + 1, waveSeq, item.sig, item.cat));
    }
    return true;
}

bool readIcdUnitModelFile(const QString &path, IcdUnitModel *out, QString *error,
                          const QString &targetIedName) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setError(error, StudioUi::tr("无法读取 %1：%2").arg(path, file.errorString()));
        return false;
    }
    const QByteArray bytes = file.readAll();
    return readIcdUnitModelBytes(bytes, QFileInfo(path).completeBaseName(), out, error,
                                 targetIedName);
}

QString unitPointPrefix(const StudioStore *store, const QHash<QString, QString> &unit) {
    const QString bay = unit.value(QStringLiteral("BAYID")).trimmed();
    if (!bay.isEmpty() && bay != QLatin1String("0")) {
        const int row = store->findRow(QStringLiteral("CFGBAY"), QStringLiteral("BAYID"), bay);
        const QString name =
            row < 0
                ? QString()
                : store->cell(QStringLiteral("CFGBAY"), row, QStringLiteral("BAYNAME")).trimmed();
        if (!name.isEmpty()) {
            return name;
        }
    }
    return unit.value(QStringLiteral("UNITNAME")).trimmed();
}

QString prefixedPointName(const QString &prefix, const QString &baseName) {
    const QString base = baseName.trimmed();
    const QString head = prefix.trimmed();
    if (head.isEmpty() || base.startsWith(head)) {
        return base;
    }
    return (head + QLatin1Char(' ') + base).trimmed();
}

QList<GeneratedPoints> generateUnitPoints(const StudioStore *store,
                                          const QVector<RecordRow> &templatePoints,
                                          const QHash<QString, QString> &unit,
                                          const QString &prefix) {
    const QString head = prefix.isNull() ? unitPointPrefix(store, unit) : prefix;
    QString templateIed;
    const QString modelId = unit.value(QStringLiteral("UNITMODELID")).trimmed();
    if (store != nullptr && !modelId.isEmpty()) {
        const int mRow =
            store->findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELID"), modelId);
        if (mRow >= 0) {
            templateIed =
                store->cell(QStringLiteral("CFGUNITMODEL"), mRow, QStringLiteral("SERVERNAME61850"))
                    .trimmed();
        }
    }
    const QString unitIed = unit.value(QStringLiteral("IEDNAME")).trimmed();

    const char *const mmsColumns[] = {"YCMMSVARNAME61850", "YXMMSVARNAME61850", "YKMMSVARNAME61850",
                                      "YSMMSVARNAME61850", "YMEXTINFO"};
    const PointKind kinds[] = {
        {"RTANALOG", "YCTYPE", "YCSIGNALNAME", "遥测", kAnalogCopies},
        {"RTDIGITAL", "YXTYPE", "YXSIGNALNAME", "遥信", kDigitalCopies},
        {"RTCONTROL", "YKTYPE", "CTRLSIGNALNAME", "遥控", kControlCopies},
        {"ARPSET", "YSTYPE", "YSSIGNALNAME", "遥设", kSetCopies},
        {"RTPOWER", "YMTYPE", "YMSIGNALNAME", "遥脉", kPowerCopies},
    };
    const TableDef &pointDef = unitModelPointTable();
    const int idColumn = pointDef.indexOf(QStringLiteral("ID"));
    const int yxPropColumn = pointDef.indexOf(QStringLiteral("YXPROPERTY"));
    const int ykPropColumn = pointDef.indexOf(QStringLiteral("YKPROPERTY"));
    const int ykVarColumn = pointDef.indexOf(QStringLiteral("YKMMSVARNAME61850"));
    const int ykMmsTypeColumn = pointDef.indexOf(QStringLiteral("YKMMSDATATYPE61850"));

    // 预扫描有载调压步调节（YKPROPERTY=3）与配套虚拟急停（YKPROPERTY=4），合并为单条 RTCONTROL 的 YTSTOPMMSVARNAME。
    const auto ctrlDoStem = [](const QString &ref) -> QString {
        static const char *const kTokens[3] = {"$SBOw", "$Oper", "$Cancel"};
        const QString trimmed = ref.trimmed();
        const int coIdx = trimmed.indexOf(QStringLiteral("$CO$"));
        const int from = coIdx >= 0 ? (coIdx + 3) : 0;
        for (int t = 0; t < 3; ++t) {
            const QString tok = QLatin1String(kTokens[t]);
            const int pos = trimmed.indexOf(tok, from);
            if (pos >= 0 &&
                (pos + tok.size() == trimmed.size() || trimmed.at(pos + tok.size()) == QLatin1Char('$'))) {
                return trimmed.left(pos);
            }
        }
        return trimmed;
    };
    QSet<QString> stepCtrlStems;
    QHash<QString, QString> virtualStopByStem;
    int maxTemplatePointId = 0;
    for (int r = 0; r < templatePoints.size(); ++r) {
        const RecordRow &src = templatePoints.at(r);
        bool pidOk = false;
        const int pid = src.value(idColumn).trimmed().toInt(&pidOk);
        if (pidOk && pid > maxTemplatePointId) {
            maxTemplatePointId = pid;
        }
        if (ykPropColumn < 0 || ykVarColumn < 0) {
            continue;
        }
        const QString prop = src.value(ykPropColumn).trimmed();
        const QString v = src.value(ykVarColumn).trimmed();
        if (v.isEmpty()) {
            continue;
        }
        const QString stem = ctrlDoStem(v);
        if (prop == QLatin1String("3")) {
            stepCtrlStems.insert(stem);
        } else if (prop == QLatin1String("4")) {
            virtualStopByStem.insert(stem, v);
        }
    }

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
        const int mmsColumn = pointDef.indexOf(QLatin1String(mmsColumns[k]));
        const int dstMmsCol = def->indexOf(QStringLiteral("MMSVARNAME"));
        for (int r = 0; r < templatePoints.size(); ++r) {
            const RecordRow &source = templatePoints.at(r);
            if (source.value(typeColumn).trimmed().isEmpty()) {
                continue;
            }
            if (generated.table == QLatin1String("RTCONTROL") && ykPropColumn >= 0 &&
                ykVarColumn >= 0 && source.value(ykPropColumn).trimmed() == QLatin1String("4")) {
                const QString stem = ctrlDoStem(source.value(ykVarColumn));
                if (!stem.isEmpty() && stepCtrlStems.contains(stem)) {
                    continue;
                }
            }
            RecordRow row = store->blankRow(generated.table);
            const QString id = store->suggestId(generated.table, used);
            used.append(id);
            row[def->indexOf(def->primaryKey)] = id;
            const QString pointNo = source.value(idColumn);
            for (QHash<QString, QString>::const_iterator it = unit.constBegin();
                 it != unit.constEnd(); ++it) {
                const int column = def->indexOf(it.key());
                if (column >= 0 && it.key() != def->primaryKey && !it.value().trimmed().isEmpty()) {
                    row[column] = it.value();
                }
            }
            const int pointColumn = def->indexOf(QStringLiteral("POINTID"));
            if (pointColumn >= 0) {
                row[pointColumn] = pointNo;
            } else if (generated.table == QLatin1String("RTCONTROL")) {
                setCell(*def, &row, "CLOSEPOINTID", pointNo);
                setCell(*def, &row, "TRIPPOINTID", pointNo);
            }
            for (int c = 0; kinds[k].copies[c] != nullptr; c += 2) {
                const int from = pointDef.indexOf(QLatin1String(kinds[k].copies[c]));
                const int to = def->indexOf(QLatin1String(kinds[k].copies[c + 1]));
                if (from >= 0 && to >= 0 && !source.value(from).isEmpty()) {
                    const int maxLen = def->columns.at(to).length;
                    QString val = source.value(from);
                    if (generated.table == QLatin1String("RTPOWER") &&
                        QLatin1String(kinds[k].copies[c]) == QLatin1String("YMEXTINFO")) {
                        val = val.section(QLatin1Char(';'), 0, 0).trimmed();
                    }
                    if (maxLen > 0) {
                        val = clipUtf8Bytes(val, maxLen);
                    }
                    row[to] = val;
                }
            }
            // 多装置共用通用 ICD 模板时，把 MMSVARNAME 前导 SERVERNAME61850 替换为该装置的
            // IEDNAME。
            QString finalMms;
            if (dstMmsCol >= 0) {
                QString rawMms =
                    !row.at(dstMmsCol).trimmed().isEmpty()
                        ? row.at(dstMmsCol).trimmed()
                        : (mmsColumn >= 0 ? source.value(mmsColumn).trimmed() : QString());
                if (generated.table == QLatin1String("RTPOWER")) {
                    rawMms = rawMms.section(QLatin1Char(';'), 0, 0).trimmed();
                }
                finalMms = clipUtf8Bytes(replaceMmsIedPrefix(rawMms, templateIed, unitIed), 80);
                row[dstMmsCol] = finalMms;
            } else if (mmsColumn >= 0) {
                finalMms =
                    replaceMmsIedPrefix(source.value(mmsColumn).trimmed(), templateIed, unitIed);
            }
            if (generated.table == QLatin1String("RTDIGITAL") && yxPropColumn >= 0) {
                const QString yxProp = source.value(yxPropColumn).trimmed();
                if (yxProp == QLatin1String("1") || yxProp == QLatin1String("2")) {
                    setCell(*def, &row, "TYPE", yxProp);
                }
            }
            if (generated.table == QLatin1String("RTCONTROL")) {
                const QString ykProp = ykPropColumn >= 0 ? source.value(ykPropColumn).trimmed() : QString();
                const QString ykMmsType =
                    ykMmsTypeColumn >= 0 ? source.value(ykMmsTypeColumn).trimmed() : QString();
                if (ykProp == QLatin1String("3")) {
                    // 7 = arp::scada::control_type::RegulatingStep（IEC 61850 Tcmd 升降档步调节）
                    setCell(*def, &row, "CONTROLTYPE", QStringLiteral("7"));
                    setCell(*def, &row, "YKALLOWSTOP", QStringLiteral("1"));
                    setCell(*def, &row, "STOPPOINTID", pointNo);
                    const QString stem = ykVarColumn >= 0 ? ctrlDoStem(source.value(ykVarColumn)) : QString();
                    const QString stopTpl = virtualStopByStem.value(stem);
                    if (!stopTpl.isEmpty()) {
                        setCell(*def, &row, "YTSTOPMMSVARNAME",
                                clipUtf8Bytes(replaceMmsIedPrefix(stopTpl, templateIed, unitIed), 80));
                    }
                } else if (ykMmsType == QLatin1String("16")) {
                    // 1 = arp::scada::control_type::DoublePoint（DPC 双点开关控制）
                    setCell(*def, &row, "CONTROLTYPE", QStringLiteral("1"));
                }
            }
            if (generated.table == QLatin1String("RTPOWER")) {
                const QString ymScale =
                    source.value(pointDef.indexOf(QStringLiteral("YMSCALE"))).trimmed();
                if (isValidNumber(ymScale)) {
                    setCell(*def, &row, "TIMESPARA", ymScale);
                }
            }
            if (generated.table == QLatin1String("RTANALOG")) {
                const QString scale =
                    source.value(pointDef.indexOf(QStringLiteral("YCSCALE"))).trimmed();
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
                generated.baseNames.append(name.trimmed());
                const int maxNameBytes = def->columns.at(nameColumn).length;
                const QString fullName = prefixedPointName(head, name);
                row[nameColumn] =
                    maxNameBytes > 0 ? clipUtf8Bytes(fullName, maxNameBytes) : fullName;
            } else {
                generated.baseNames.append(QString());
            }
            generated.pointNos.append(pointNo);
            generated.mmsNames.append(finalMms);
            generated.rows.append(row);
        }
        // 若模板登记了 SGCBTABLE61850（<SettingControl>），为 ARPSET 自动补齐 $SP$SGCB$ActSG 定值区切换点。
        if (generated.table == QLatin1String("ARPSET") && store != nullptr && !modelId.isEmpty()) {
            const QString sgTable = QStringLiteral("SGCBTABLE61850");
            const int sgCount = store->rowCount(sgTable);
            QSet<QString> existingMms;
            for (int e = 0; e < generated.mmsNames.size(); ++e) {
                existingMms.insert(generated.mmsNames.at(e));
            }
            int sgIdx = 0;
            for (int sr = 0; sr < sgCount; ++sr) {
                if (!sameKey(store->cell(sgTable, sr, QStringLiteral("MODELID")), modelId)) {
                    continue;
                }
                const QString devId = store->cell(sgTable, sr, QStringLiteral("DEVICEID")).trimmed();
                if (!devId.isEmpty() && devId != QLatin1String("0") &&
                    !sameKey(devId, unit.value(QStringLiteral("UNITID")))) {
                    continue;
                }
                const QString rawLd = store->cell(sgTable, sr, QStringLiteral("LDNAME")).trimmed();
                QString rawSg = store->cell(sgTable, sr, QStringLiteral("SGCBNAME")).trimmed();
                const int slash = rawSg.lastIndexOf(QLatin1Char('/'));
                if (slash >= 0) {
                    rawSg = rawSg.mid(slash + 1).trimmed();
                }
                if (rawLd.isEmpty() || rawSg.isEmpty()) {
                    continue;
                }
                const QString ld = replaceMmsIedPrefix(rawLd, templateIed, unitIed);
                const QString actRef = clipUtf8Bytes(
                    ld + QLatin1Char('/') + rawSg +
                        (rawSg.endsWith(QLatin1String("$ActSG")) ? QString()
                                                                 : QStringLiteral("$ActSG")),
                    80);
                if (existingMms.contains(actRef)) {
                    continue;
                }
                existingMms.insert(actRef);
                ++sgIdx;
                RecordRow sgRow = store->blankRow(generated.table);
                const QString sgId = store->suggestId(generated.table, used);
                used.append(sgId);
                sgRow[def->indexOf(def->primaryKey)] = sgId;
                for (QHash<QString, QString>::const_iterator it = unit.constBegin();
                     it != unit.constEnd(); ++it) {
                    const int col = def->indexOf(it.key());
                    if (col >= 0 && it.key() != def->primaryKey && !it.value().trimmed().isEmpty()) {
                        sgRow[col] = it.value();
                    }
                }
                const QString ptNo = QString::number(maxTemplatePointId + sgIdx);
                const int ptCol = def->indexOf(QStringLiteral("POINTID"));
                if (ptCol >= 0) {
                    sgRow[ptCol] = ptNo;
                }
                if (dstMmsCol >= 0) {
                    sgRow[dstMmsCol] = actRef;
                }
                const QString baseName = sgIdx == 1 ? StudioUi::tr("定值区切换")
                                                    : StudioUi::tr("定值区切换%1").arg(sgIdx);
                const int nameColumn = def->indexOf(QLatin1String(kinds[k].nameColumn));
                if (nameColumn >= 0) {
                    const int maxNameBytes = def->columns.at(nameColumn).length;
                    const QString fullName = prefixedPointName(head, baseName);
                    sgRow[nameColumn] =
                        maxNameBytes > 0 ? clipUtf8Bytes(fullName, maxNameBytes) : fullName;
                }
                generated.baseNames.append(baseName);
                generated.pointNos.append(ptNo);
                generated.mmsNames.append(actRef);
                generated.rows.append(sgRow);
            }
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
