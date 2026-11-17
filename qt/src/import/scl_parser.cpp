#include "scl_parser.h"
#include "import_translate.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QXmlStreamReader>

namespace arp {
namespace import {

namespace {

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

// 一个数据对象（DOI）正在读：desc 属性，或其下 DAI name="dU" 的 Val 文本（常用的中文描述）。
struct PendingObject {
    bool open = false;
    ImportRow row;
    QString note;
    bool inDu = false;
};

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

    QXmlStreamReader xml(sclBytes);
    int idCounter = 0;
    qint64 modelId = 0;
    QString iedName;
    QString ldRef;
    QString lnName;
    PendingObject object;

    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isEndElement()) {
            const QStringRef name = xml.name();
            if (name == QLatin1String("DOI") && object.open) {
                document->appendRow(object.row, object.note);
                object = PendingObject();
            } else if (name == QLatin1String("LN") || name == QLatin1String("LN0")) {
                lnName.clear();
            } else if (name == QLatin1String("LDevice")) {
                ldRef.clear();
            }
            continue;
        }
        if (xml.isCharacters() && object.inDu && object.note.isEmpty()) {
            object.note = xml.text().toString().trimmed();
            continue;
        }
        if (!xml.isStartElement()) {
            continue;
        }
        const QStringRef name = xml.name();
        if (name == QLatin1String("IED")) {
            iedName = attribute(xml, "name");
            modelId = nextId(&idCounter);
            ImportRow modelRow(AllowedTable::CfgUnitModel);
            modelRow.setValue(QLatin1String("UNITMODELID"), modelId);
            modelRow.setValue(QLatin1String("UNITMODELNAME"), clipped(iedName, 80));
            modelRow.setValue(QLatin1String("BHEVENTTERMINALSTART"), 0);
            modelRow.setValue(QLatin1String("BHSELFTERMINALSTART"), 0);
            modelRow.setValue(QLatin1String("UNITTYPE"), 1);
            modelRow.setValue(QLatin1String("SUPPORTOPERPROP"), 0);
            modelRow.setValue(QLatin1String("VIRTUALFLAG"), 0);
            // 厂家取 IED 的 manufacturer，没有时写「导入」。
            const QString manufacturer = attribute(xml, "manufacturer").trimmed();
            modelRow.setValue(QLatin1String("COMPANYNAME"),
                              manufacturer.isEmpty() ? importTr("导入") : clipped(manufacturer, 80));
            // ICDFILE 是 BLOB：存原文件的字节，原系统和以后的 61850 进程按文件读。
            modelRow.setValue(QLatin1String("ICDFILE"), sclBytes);
            document->appendRow(modelRow, attribute(xml, "desc"));
        } else if (name == QLatin1String("LDevice")) {
            ldRef = clipped(iedName + attribute(xml, "inst"), 80);
            ImportRow ldRow(AllowedTable::LdTable61850);
            ldRow.setValue(QLatin1String("ID"), nextId(&idCounter));
            ldRow.setValue(QLatin1String("MODELID"), modelId);
            ldRow.setValue(QLatin1String("LDREF"), ldRef);
            document->appendRow(ldRow, attribute(xml, "desc"));
        } else if (name == QLatin1String("LN") || name == QLatin1String("LN0")) {
            lnName = lnNameOf(xml);
        } else if (name == QLatin1String("DOI") && !ldRef.isEmpty() && !lnName.isEmpty()) {
            // 数据对象属于外层的逻辑节点（LN、LN0 元素），标准 SCL 的 DOI 上没有 ln 属性。
            const QString mms = clipped(ldRef + QLatin1Char('/') + lnName + QLatin1Char('.')
                                            + attribute(xml, "name"),
                                        80);
            object = PendingObject();
            object.open = true;
            object.note = attribute(xml, "desc");
            object.row = ImportRow(AllowedTable::VarAssocTable61850);
            object.row.setValue(QLatin1String("ID"), nextId(&idCounter));
            object.row.setValue(QLatin1String("SCADALINKID"), 1);
            object.row.setValue(QLatin1String("DEVICEID"), 1);
            object.row.setValue(QLatin1String("MODELID"), modelId);
            object.row.setValue(QLatin1String("APPDATATYPE"), 1);
            object.row.setValue(QLatin1String("MMSVARNAME"), mms);
            object.row.setValue(QLatin1String("MMSDATATYPE"), 0);
            object.row.setValue(QLatin1String("DATASETNAME"), QString::fromUtf8("ds1"));
            object.row.setValue(QLatin1String("MMSLEVEL"), QLatin1String("MMS"));
        } else if (object.open && name == QLatin1String("DAI")) {
            object.inDu = attribute(xml, "name") == QLatin1String("dU");
        } else if (object.open && name != QLatin1String("Val")) {
            object.inDu = object.inDu && name == QLatin1String("Val");
        }
    }

    if (xml.hasError()) {
        if (errorMessage != 0) {
            *errorMessage = importTr("SCL 解析错误：") + xml.errorString();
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
