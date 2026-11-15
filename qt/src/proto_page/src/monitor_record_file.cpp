#include "arp/proto_page/monitor_record_file.h"

#include "arp/proto_page/proto_page_ui.h"

#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QTextStream>

namespace arp {
namespace proto_page {
namespace {

const char kTextFormat[] = "# arp3000 报文记录 1";
const char kTimeFormat[] = "yyyy-MM-dd HH:mm:ss.zzz";
// 解析状态两种写法，固定，不随界面语言变。
const char kParseOk[] = "正常";
const char kParseFailed[] = "解析失败";
const int kTextFields = 8;

QString oneLine(const QString &text) {
    QString line = text;
    line.replace(QLatin1Char('\t'), QLatin1Char(' '));
    line.replace(QLatin1Char('\r'), QLatin1Char(' '));
    line.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return line;
}

QString csvField(const QString &text) {
    if (!text.contains(QLatin1Char(',')) && !text.contains(QLatin1Char('"')) &&
        !text.contains(QLatin1Char('\n')) && !text.contains(QLatin1Char('\r'))) {
        return text;
    }
    QString quoted = text;
    quoted.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + quoted + QLatin1Char('"');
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

bool parseHeader(const QStringList &fields, MonitorRecord *record) {
    if (fields.size() != kTextFields) {
        return false;
    }
    record->time = QDateTime::fromString(fields.at(0), QLatin1String(kTimeFormat)).toUTC();
    bool portOk = true;
    record->endpoint.portId = fields.at(3).isEmpty() ? -1 : fields.at(3).toLongLong(&portOk);
    const bool known =
        lookupName(fields.at(1), 2, &proto_debug::directionName, &record->direction) &&
        lookupName(fields.at(2), kModuleCount, &proto_debug::moduleName, &record->module) &&
        lookupName(fields.at(5), proto_debug::kCatCount, &proto_debug::categoryName,
                   &record->category);
    const QString state = fields.at(6);
    record->parseOk = state == QString::fromUtf8(kParseOk);
    record->briefParse = fields.at(7);
    return record->time.isValid() && portOk && known &&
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
               "# "
               "每条两行：时间、方向、模块、端口编号、端口名、类别、解析状态、解析（制表符分隔）；"
               "下一行是十六进制原文")
        << '\n';
    for (int i = 0; i < records.size(); ++i) {
        const MonitorRecord &record = records.at(i);
        QStringList fields;
        fields << record.time.toLocalTime().toString(QLatin1String(kTimeFormat))
               << QString::fromUtf8(proto_debug::directionName(record.direction))
               << QString::fromUtf8(proto_debug::moduleName(record.module))
               << ProtoPageUi::portText(record.endpoint.portId)
               << (record.endpoint.portId >= 0
                       ? oneLine(ProtoPageUi::portLabel(record.endpoint.portId, directory))
                       : QString())
               << QString::fromUtf8(proto_debug::categoryName(record.category))
               << QString::fromUtf8(record.parseOk ? kParseOk : kParseFailed)
               << oneLine(record.briefParse);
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
            fields[f] = csvField(fields.at(f));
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
    if (lines.isEmpty() || lines.first().trimmed() != QString::fromUtf8(kTextFormat)) {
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
