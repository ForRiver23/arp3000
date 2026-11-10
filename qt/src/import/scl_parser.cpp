#include "scl_parser.h"
#include "import_translate.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QXmlStreamReader>

namespace arp {
namespace import {

static qint64 nextId(int *counter)
{
    ++(*counter);
    return static_cast<qint64>(*counter);
}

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
    document->setSourceColumns(QStringList()
                               << importTr("逻辑节点")
                               << importTr("数据对象")
                               << importTr("MMS 名"));

    QXmlStreamReader xml(sclBytes);
    int idCounter = 1000;
    qint64 modelId = 0;
    QString iedName;
    QString ldRef;

    ImportRow modelRow(AllowedTable::CfgUnitModel);
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement()) {
            continue;
        }
        const QString name = xml.name().toString();
        if (name == QLatin1String("IED")) {
            iedName = xml.attributes().value(QLatin1String("name")).toString();
            modelId = nextId(&idCounter);
            modelRow = ImportRow(AllowedTable::CfgUnitModel);
            modelRow.setValue(QLatin1String("UNITMODELID"), modelId);
            modelRow.setValue(QLatin1String("UNITMODELNAME"), iedName.left(80));
            modelRow.setValue(QLatin1String("BHEVENTTERMINALSTART"), 0);
            modelRow.setValue(QLatin1String("BHSELFTERMINALSTART"), 0);
            modelRow.setValue(QLatin1String("UNITTYPE"), 1);
            modelRow.setValue(QLatin1String("SUPPORTOPERPROP"), 0);
            modelRow.setValue(QLatin1String("VIRTUALFLAG"), 0);
            modelRow.setValue(QLatin1String("COMPANYNAME"), importTr("导入"));
            modelRow.setValue(QLatin1String("ICDFILE"), sclBytes.toBase64());
            document->appendRow(modelRow);
        } else if (name == QLatin1String("LDevice")) {
            const QString inst = xml.attributes().value(QLatin1String("inst")).toString();
            ldRef = iedName + inst;
            if (ldRef.length() > 80) {
                ldRef = ldRef.left(80);
            }
            ImportRow ldRow(AllowedTable::LdTable61850);
            ldRow.setValue(QLatin1String("ID"), nextId(&idCounter));
            ldRow.setValue(QLatin1String("MODELID"), modelId);
            ldRow.setValue(QLatin1String("LDREF"), ldRef);
            document->appendRow(ldRow);
        } else if (name == QLatin1String("DOI")) {
            const QString doName = xml.attributes().value(QLatin1String("name")).toString();
            const QString lnName = xml.attributes().value(QLatin1String("ln")).toString();
            QString mms = ldRef + QLatin1Char('/') + lnName + QLatin1Char('.') + doName;
            if (mms.length() > 80) {
                mms = mms.left(80);
            }
            ImportRow varRow(AllowedTable::VarAssocTable61850);
            varRow.setValue(QLatin1String("ID"), nextId(&idCounter));
            varRow.setValue(QLatin1String("SCADALINKID"), 1);
            varRow.setValue(QLatin1String("DEVICEID"), 1);
            varRow.setValue(QLatin1String("MODELID"), modelId);
            varRow.setValue(QLatin1String("APPDATATYPE"), 1);
            varRow.setValue(QLatin1String("MMSVARNAME"), mms);
            varRow.setValue(QLatin1String("MMSDATATYPE"), 0);
            varRow.setValue(QLatin1String("DATASETNAME"), QString::fromUtf8("ds1"));
            varRow.setValue(QLatin1String("MMSLEVEL"), QLatin1String("MMS"));
            document->appendRow(varRow);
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
