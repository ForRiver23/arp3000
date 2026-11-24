#include "scl_parser.h"
#include "import_translate.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QVector>
#include <QXmlStreamReader>

namespace arp {
namespace import {

namespace {

// ICD、CID 是单个装置的模型，实测最大的几 MB；整份文件要存进 CFGUNITMODEL.ICDFILE，
// 超过这个大小的多半是选错了文件（如整站 SCD），不读。
const qint64 kMaxSclBytes = 64 * 1024 * 1024;

// 解析时给的是临时编号（从 1 起），写库前 ImportSession 按库里现有的最大号往后重编
// （renumberSclKeys），所以导第二个 ICD 不会把第一个的行或库里已有的模板改掉。
qint64 nextId(int *counter)
{
    ++(*counter);
    return static_cast<qint64>(*counter);
}

QString attribute(const QXmlStreamReader &xml, const char *name)
{
    return xml.attributes().value(QLatin1String(name)).toString();
}

QString clipped(const QString &text, int width)
{
    return text.length() > width ? text.left(width) : text;
}

// 逻辑节点名：前缀 + 类 + 实例号（IEC 61850-6）。LN0 的类是 LLN0，没有实例号。
QString lnNameOf(const QXmlStreamReader &xml)
{
    return attribute(xml, "prefix") + attribute(xml, "lnClass") + attribute(xml, "inst");
}

// 有信息量的说明：不空，不是厂家工具留下的占位词（实测有 dU 写成「undefine」的），
// 也不只是把数据对象名再写一遍（实测有 desc="Mod" 的）。
bool isInformative(const QString &text, const QString &objectName)
{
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

// 一条导入行和它的说明；accessPoint 是所在接入点的序号，不在接入点下的（模板行）为 -1。
struct PendingRow {
    ImportRow row;
    QString note;
    int accessPoint;
};

// 正在读的数据对象（DOI）：desc 属性，和 DAI name="dU" 下 Val 的文本（常用的中文描述）。
// dU 的文字可能分几段字符事件送来（中间有 &amp; 这类实体时），要全部接上。
struct PendingObject {
    bool open = false;
    QString name;
    QString desc;
    QString du;
    bool inDuDai = false;
    bool inDuVal = false;
    ImportRow row;
};

// 接入点：有 Server 并且带报告、定值或日志控制块的才是 MMS 服务端。
struct AccessPointInfo {
    bool server = false;
    bool mms = false;
};

class SclReader {
public:
    SclReader(const QByteArray &bytes, ImportDocument *document)
        : m_xml(bytes), m_bytes(bytes), m_document(document)
    {
    }

    // 读完整个文件；多于一个 IED 时停下，返回 false，原因在 tooManyIeds。
    bool run()
    {
        while (!m_xml.atEnd() && !m_tooManyIeds) {
            m_xml.readNext();
            if (m_xml.isStartElement()) {
                startElement(m_xml.name());
            } else if (m_xml.isEndElement()) {
                endElement(m_xml.name());
            } else if (m_xml.isCharacters() && m_object.inDuVal) {
                m_object.du += m_xml.text().toString();
            }
        }
        return !m_xml.hasError() && !m_tooManyIeds;
    }

    bool tooManyIeds() const { return m_tooManyIeds; }
    QString xmlError() const { return m_xml.errorString(); }

private:
    void startElement(const QStringRef &name);
    void endElement(const QStringRef &name);
    void startIed();
    void startDoi();
    void flushIed();

    QXmlStreamReader m_xml;
    QByteArray m_bytes;
    ImportDocument *m_document;
    int m_idCounter = 0;
    int m_iedCount = 0;
    bool m_tooManyIeds = false;
    qint64 m_modelId = 0;
    QString m_iedName;
    QString m_ldRef;
    QString m_lnName;
    int m_currentAp = -1;
    QVector<AccessPointInfo> m_accessPoints;
    QList<PendingRow> m_pending;
    PendingObject m_object;
};

void SclReader::startElement(const QStringRef &name)
{
    if (name == QLatin1String("IED")) {
        startIed();
    } else if (name == QLatin1String("AccessPoint")) {
        m_currentAp = m_accessPoints.size();
        m_accessPoints.append(AccessPointInfo());
    } else if (name == QLatin1String("Server") && m_currentAp >= 0) {
        m_accessPoints[m_currentAp].server = true;
    } else if ((name == QLatin1String("ReportControl") || name == QLatin1String("SettingControl")
                || name == QLatin1String("LogControl"))
               && m_currentAp >= 0) {
        m_accessPoints[m_currentAp].mms = true;
    } else if (name == QLatin1String("LDevice")) {
        m_ldRef = clipped(m_iedName + attribute(m_xml, "inst"), 80);
        ImportRow ldRow(AllowedTable::LdTable61850);
        ldRow.setValue(QLatin1String("MODELID"), m_modelId);
        ldRow.setValue(QLatin1String("LDREF"), m_ldRef);
        m_pending.append(PendingRow{ldRow, attribute(m_xml, "desc"), m_currentAp});
    } else if (name == QLatin1String("LN") || name == QLatin1String("LN0")) {
        m_lnName = lnNameOf(m_xml);
    } else if (name == QLatin1String("DOI") && !m_ldRef.isEmpty() && !m_lnName.isEmpty()) {
        startDoi();
    } else if (m_object.open && name == QLatin1String("DAI")) {
        m_object.inDuDai = attribute(m_xml, "name") == QLatin1String("dU");
    } else if (m_object.open && name == QLatin1String("Val")) {
        m_object.inDuVal = m_object.inDuDai;
    }
}

void SclReader::endElement(const QStringRef &name)
{
    if (name == QLatin1String("Val")) {
        m_object.inDuVal = false;
    } else if (name == QLatin1String("DAI")) {
        m_object.inDuDai = false;
        m_object.inDuVal = false;
    } else if (name == QLatin1String("DOI") && m_object.open) {
        // 说明取 desc；desc 没有信息量（空、占位词、只写了对象名）时取 dU。
        const QString du = m_object.du.trimmed();
        const QString note = isInformative(m_object.desc, m_object.name) || du.isEmpty()
                                 ? m_object.desc
                                 : du;
        m_pending.append(PendingRow{m_object.row, note, m_currentAp});
        m_object = PendingObject();
    } else if (name == QLatin1String("LN") || name == QLatin1String("LN0")) {
        m_lnName.clear();
    } else if (name == QLatin1String("LDevice")) {
        m_ldRef.clear();
    } else if (name == QLatin1String("AccessPoint")) {
        m_currentAp = -1;
    } else if (name == QLatin1String("IED")) {
        flushIed();
    }
}

void SclReader::startIed()
{
    // ICD、CID 描述一个装置（IEC 61850-6）。多个 IED 是 SCD 一类的文件：每个模板都存一份整个文件，
    // 库里会重复存很多遍，不导。
    if (++m_iedCount > 1) {
        m_tooManyIeds = true;
        return;
    }
    m_iedName = attribute(m_xml, "name");
    m_modelId = nextId(&m_idCounter);
    ImportRow modelRow(AllowedTable::CfgUnitModel);
    modelRow.setValue(QLatin1String("UNITMODELID"), m_modelId);
    modelRow.setValue(QLatin1String("UNITMODELNAME"), clipped(m_iedName, 80));
    modelRow.setValue(QLatin1String("BHEVENTTERMINALSTART"), 0);
    modelRow.setValue(QLatin1String("BHSELFTERMINALSTART"), 0);
    modelRow.setValue(QLatin1String("UNITTYPE"), 1);
    modelRow.setValue(QLatin1String("SUPPORTOPERPROP"), 0);
    modelRow.setValue(QLatin1String("VIRTUALFLAG"), 0);
    // 厂家取 IED 的 manufacturer，没有时写「导入」。
    const QString manufacturer = attribute(m_xml, "manufacturer").trimmed();
    modelRow.setValue(QLatin1String("COMPANYNAME"),
                      manufacturer.isEmpty() ? importTr("导入") : clipped(manufacturer, 80));
    // ICDFILE 是 BLOB：存原文件的字节，原系统和以后的 61850 进程按文件读。
    modelRow.setValue(QLatin1String("ICDFILE"), m_bytes);
    m_pending.append(PendingRow{modelRow, attribute(m_xml, "desc"), -1});
}

void SclReader::startDoi()
{
    // 数据对象属于外层的逻辑节点（LN、LN0 元素），标准 SCL 的 DOI 上没有 ln 属性。
    m_object = PendingObject();
    m_object.open = true;
    m_object.name = attribute(m_xml, "name");
    m_object.desc = attribute(m_xml, "desc");
    const QString mms =
        clipped(m_ldRef + QLatin1Char('/') + m_lnName + QLatin1Char('.') + m_object.name, 80);
    ImportRow &row = m_object.row;
    row = ImportRow(AllowedTable::VarAssocTable61850);
    row.setValue(QLatin1String("SCADALINKID"), 1);
    row.setValue(QLatin1String("DEVICEID"), 1);
    row.setValue(QLatin1String("MODELID"), m_modelId);
    row.setValue(QLatin1String("APPDATATYPE"), 1);
    row.setValue(QLatin1String("MMSVARNAME"), mms);
    row.setValue(QLatin1String("MMSDATATYPE"), 0);
    row.setValue(QLatin1String("DATASETNAME"), QString::fromUtf8("ds1"));
    row.setValue(QLatin1String("MMSLEVEL"), QLatin1String("MMS"));
}

// 一个 IED 读完：GOOSE（G1）、采样值（M1）接入点下的逻辑设备和变量 MMS 客户端读不到，不导；
// 一个 MMS 服务端接入点都没有时（简单模型）全部导入。逻辑设备和变量的临时编号在这里给。
void SclReader::flushIed()
{
    bool anyMms = false;
    for (int i = 0; i < m_accessPoints.size(); ++i) {
        anyMms = anyMms || (m_accessPoints.at(i).server && m_accessPoints.at(i).mms);
    }
    for (int i = 0; i < m_pending.size(); ++i) {
        PendingRow &pending = m_pending[i];
        const int ap = pending.accessPoint;
        if (ap >= 0 && anyMms && !m_accessPoints.at(ap).mms) {
            continue;
        }
        if (pending.row.targetTable() != AllowedTable::CfgUnitModel) {
            pending.row.setValue(QLatin1String("ID"), nextId(&m_idCounter));
        }
        m_document->appendRow(pending.row, pending.note);
    }
    m_pending.clear();
    m_accessPoints.clear();
}

}  // namespace

bool SclParser::parseFile(const QString &path, ImportDocument *document, QString *errorMessage)
{
    if (document == 0) {
        if (errorMessage != 0) {
            *errorMessage = importTr("文档指针为空");
        }
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorMessage != 0) {
            *errorMessage = importTr("无法打开 SCL 文件");
        }
        return false;
    }
    if (file.size() > kMaxSclBytes) {
        if (errorMessage != 0) {
            *errorMessage = importTr("文件超过 64 MB，不像单个装置的 ICD、CID");
        }
        return false;
    }

    const QByteArray sclBytes = file.readAll();
    const QFileInfo info(path);
    const bool isCid = info.suffix().compare(QLatin1String("cid"), Qt::CaseInsensitive) == 0;

    document->clearRows();
    document->setSourcePath(path);
    document->setSourceKind(isCid ? ImportSourceKind::Cid : ImportSourceKind::Icd);
    // 预览按目标列显示（一行是模板、逻辑设备或变量之一），再加一列说明（ICD 里的 desc、dU）。
    document->setSourceColumns(QStringList() << QStringLiteral("UNITMODELNAME")
                                             << QStringLiteral("LDREF")
                                             << QStringLiteral("MMSVARNAME")
                                             << ImportDocument::noteColumn());

    SclReader reader(sclBytes, document);
    if (!reader.run()) {
        document->clearRows();
        if (errorMessage != 0) {
            *errorMessage = reader.tooManyIeds()
                                ? importTr("文件里有多个 IED（像整站 SCD），请导入单个装置的 ICD 或 CID")
                                : importTr("SCL 解析错误：") + reader.xmlError();
        }
        return false;
    }
    if (document->rows().isEmpty()) {
        if (errorMessage != 0) {
            *errorMessage = importTr("未解析到 IED 或变量");
        }
        return false;
    }
    return true;
}

} // namespace import
} // namespace arp
