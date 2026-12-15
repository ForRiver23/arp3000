#include "arp/proto_page/monitor_record_file.h"

#include "arp/proto_page/port_directory.h"
#include "arp/proto_page/proto_page_ui.h"
#include "arp/ui/csv_text.h"

#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QTextStream>

namespace arp {
namespace proto_page {
namespace {

const char kTextFormatV1[] = "# arp3000 报文记录 1";
const char kTextFormat[] = "# arp3000 报文记录 2";
const char kTimeFormat[] = "yyyy-MM-dd HH:mm:ss.zzz";
// 解析状态两种写法，固定，不随界面语言变。
const char kParseOk[] = "正常";
const char kParseFailed[] = "解析失败";
const int kTextFieldsV1 = 8;
const int kTextFieldsV2 = 11;

QString oneLine(const QString &text) {
    QString line = text;
    line.replace(QLatin1Char('\t'), QLatin1Char(' '));
    line.replace(QLatin1Char('\r'), QLatin1Char(' '));
    line.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return line;
}

bool openForWrite(QFile *file, QString *error) {
    if (file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return true;
    }
    if (error != nullptr) {
        *error = MonitorRecordFile::tr("写不了 %1：%2")
                     .arg(QFileInfo(*file).fileName(), file->errorString());
    }
    return false;
}

/* 固定名称反查枚举值：proto_debug 的名称表从 0 数到 count。 */
template <typename Enum>
bool lookupName(const QString &text, int count, const char *(*nameOf)(Enum), Enum *value) {
    for (int i = 0; i < count; ++i) {
        if (text == QString::fromUtf8(nameOf(static_cast<Enum>(i)))) {
            *value = static_cast<Enum>(i);
            return true;
        }
    }
    return false;
}

QString formatDualNet(const proto_debug::DualNetChannel &dual) {
    QStringList parts;
    parts << QString::number(dual.bDoubleNet) << QString::number(dual.abFlag)
          << QString::number(dual.card1Status) << QString::number(dual.card2Status)
          << QString::number(dual.boundNet) << QString::number(dual.ifOpened);
    return parts.join(QLatin1Char(','));
}

bool parseDualNet(const QString &text, proto_debug::DualNetChannel *dual) {
    if (text.isEmpty()) {
        return true;
    }
    const QStringList parts = text.split(QLatin1Char(','));
    if (parts.size() != 6) {
        return false;
    }
    bool ok0 = false, ok1 = false, ok2 = false, ok3 = false, ok4 = false, ok5 = false;
    dual->bDoubleNet = parts.at(0).toLongLong(&ok0);
    dual->abFlag = parts.at(1).toLongLong(&ok1);
    dual->card1Status = parts.at(2).toLongLong(&ok2);
    dual->card2Status = parts.at(3).toLongLong(&ok3);
    dual->boundNet = parts.at(4).toLongLong(&ok4);
    dual->ifOpened = parts.at(5).toLongLong(&ok5);
    return ok0 && ok1 && ok2 && ok3 && ok4 && ok5;
}

bool parseHeader(const QStringList &fields, MonitorRecord *record) {
    if (fields.size() != kTextFieldsV1 && fields.size() != kTextFieldsV2) {
        return false;
    }
    record->time = QDateTime::fromString(fields.at(0), QLatin1String(kTimeFormat)).toUTC();
    bool portOk = true;
    record->endpoint.portId = fields.at(3).isEmpty() ? kNoPortId : fields.at(3).toLongLong(&portOk);
    const bool known =
        lookupName(fields.at(1), 2, &proto_debug::directionName, &record->direction) &&
        lookupName(fields.at(2), kModuleCount, &proto_debug::moduleName, &record->module) &&
        lookupName(fields.at(5), proto_debug::kCatCount, &proto_debug::categoryName,
                   &record->category);
    const QString state = fields.at(6);
    record->parseOk = state == QString::fromUtf8(kParseOk);
    record->briefParse = fields.at(7);
    bool extOk = true;
    if (fields.size() == kTextFieldsV2) {
        bool protoOk = true;
        record->endpoint.protocolId =
            fields.at(8).isEmpty() ? -1 : fields.at(8).toLongLong(&protoOk);
        record->peerEndpoint = fields.at(9);
        extOk = protoOk && parseDualNet(fields.at(10), &record->dualNet);
    }
    return record->time.isValid() && portOk && known && extOk &&
           (record->parseOk || state == QString::fromUtf8(kParseFailed));
}

}  // namespace

bool MonitorRecordFile::writeText(const QString &path, const MonitorRecordList &records,
                                  const PortDirectory *directory, QString *error) {
    QFile file(path);
    if (!openForWrite(&file, error)) {
        return false;
    }
    QTextStream out(&file);
    out.setCodec("UTF-8");
    out << QString::fromUtf8(kTextFormat) << '\n';
    out << MonitorRecordFile::tr(
               "# 每条两行：时间、方向、模块、端口编号、端口名、类别、解析状态、解析、规约编号、"
               "对端地址、双网状态（制表符分隔）；下一行是十六进制原文")
        << '\n';
    for (int i = 0; i < records.size(); ++i) {
        const MonitorRecord &record = records.at(i);
        QStringList fields;
        fields << record.time.toLocalTime().toString(QLatin1String(kTimeFormat))
               << QString::fromUtf8(proto_debug::directionName(record.direction))
               << QString::fromUtf8(proto_debug::moduleName(record.module))
               << ProtoPageUi::portText(record.endpoint.portId)
               << (hasPort(record.endpoint.portId)
                       ? oneLine(ProtoPageUi::recordPortText(record, directory))
                       : QString())
               << QString::fromUtf8(proto_debug::categoryName(record.category))
               << QString::fromUtf8(record.parseOk ? kParseOk : kParseFailed)
               << oneLine(record.briefParse)
               << (record.endpoint.protocolId >= 0 ? QString::number(record.endpoint.protocolId)
                                                   : QString())
               << oneLine(record.peerEndpoint) << formatDualNet(record.dualNet);
        out << fields.join(QLatin1Char('\t')) << '\n' << formatHexText(record.raw) << '\n';
    }
    out.flush();
    if (file.error() != QFileDevice::NoError) {
        if (error != nullptr) {
            *error = file.errorString();
        }
        return false;
    }
    return true;
}

bool MonitorRecordFile::writeCsv(const QString &path, const MonitorRecordList &records,
                                 const PortDirectory *directory, QString *error) {
    QFile file(path);
    if (!openForWrite(&file, error)) {
        return false;
    }
    QTextStream out(&file);
    out.setCodec("UTF-8");
    out.setGenerateByteOrderMark(true);
    const QStringList header =
        QStringList() << MonitorRecordFile::tr("时间") << MonitorRecordFile::tr("方向")
                      << MonitorRecordFile::tr("模块") << MonitorRecordFile::tr("端口")
                      << MonitorRecordFile::tr("类别") << MonitorRecordFile::tr("解析")
                      << MonitorRecordFile::tr("长度") << MonitorRecordFile::tr("十六进制原文");
    out << header.join(QLatin1Char(',')) << "\r\n";
    for (int i = 0; i < records.size(); ++i) {
        const MonitorRecord &record = records.at(i);
        QStringList fields;
        fields << ProtoPageUi::recordFullTimeText(record.time)
               << ProtoPageUi::directionText(record.direction)
               << ProtoPageUi::moduleText(record.module)
               << ProtoPageUi::recordPortText(record, directory)
               << ProtoPageUi::categoryText(record.category) << ProtoPageUi::parseText(record)
               << QString::number(record.raw.size()) << formatHexText(record.raw);
        for (int f = 0; f < fields.size(); ++f) {
            fields[f] = arp::ui::csvField(fields.at(f));
        }
        out << fields.join(QLatin1Char(',')) << "\r\n";
    }
    out.flush();
    return file.error() == QFileDevice::NoError;
}

bool MonitorRecordFile::readText(const QString &path, MonitorRecordList *records, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error != nullptr) {
            *error = MonitorRecordFile::tr("打不开 %1：%2")
                         .arg(QFileInfo(file).fileName(), file.errorString());
        }
        return false;
    }
    QTextStream in(&file);
    in.setCodec("UTF-8");
    const QStringList lines = in.readAll().split(QLatin1Char('\n'));
    const QString firstLine = lines.isEmpty() ? QString() : lines.first().trimmed();
    if (firstLine != QString::fromUtf8(kTextFormat) &&
        firstLine != QString::fromUtf8(kTextFormatV1)) {
        if (error != nullptr) {
            *error = MonitorRecordFile::tr("不是报文监视保存的文本文件");
        }
        return false;
    }
    MonitorRecordList loaded;
    for (int i = 1; i < lines.size(); ++i) {
        const QString line = lines.at(i);
        if (line.trimmed().isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        MonitorRecord record = makeEmptyRecord();
        const bool headerOk = parseHeader(line.split(QLatin1Char('\t')), &record);
        const QString hex = i + 1 < lines.size() ? lines.at(i + 1) : QString();
        record.raw = QByteArray::fromHex(hex.toLatin1());
        if (!headerOk || formatHexText(record.raw) != hex.trimmed()) {
            if (error != nullptr) {
                *error = MonitorRecordFile::tr("第 %1 行格式不对").arg(headerOk ? i + 2 : i + 1);
            }
            return false;
        }
        record.hexText = formatHexText(record.raw);
        loaded << record;
        ++i;
    }
    *records = loaded;
    return true;
}

}  // namespace proto_page
}  // namespace arp
