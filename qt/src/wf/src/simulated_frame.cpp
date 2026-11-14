#include "simulated_frame.h"

namespace arp {
namespace wf {
namespace simulated_frame {

namespace {

const char kMagic[] = "ARPWFSIM/1";
const int kMaxLine = 4096;

QByteArray encodeText(const QString &text) {
    if (text.isEmpty()) {
        return QByteArray("-");
    }
    // 「-」也编码，免得与空串的写法混淆。
    return text.toUtf8().toPercentEncoding(QByteArray(), QByteArray("-"));
}

QString decodeText(const QByteArray &field) {
    if (field == "-") {
        return QString();
    }
    return QString::fromUtf8(QByteArray::fromPercentEncoding(field));
}

bool toInteger(const QByteArray &field, qint64 *out) {
    bool ok = false;
    *out = field.toLongLong(&ok);
    return ok;
}

bool toSequence(const QByteArray &field, quint32 *out) {
    bool ok = false;
    *out = field.toUInt(&ok);
    return ok;
}

}  // namespace

QByteArray encodeRequest(const DeviceRequest &request) {
    QByteArray line(kMagic);
    line += " REQ ";
    line += QByteArray::number(request.sequence) + ' ';
    line += QByteArray::number(request.EQUIPID) + ' ';
    line += QByteArray::number(request.YXID) + ' ';
    line += QByteArray::number(request.CTRLSIGNALID) + ' ';
    line += QByteArray::number(request.OPERTYPE) + ' ';
    line += request.rehearsal ? "R " : "E ";
    line += encodeText(request.WFEQUIPSN);
    line += '\n';
    return line;
}

QByteArray encodeAnswer(const DeviceAnswer &answer) {
    QByteArray line(kMagic);
    line += " ANS ";
    line += QByteArray::number(answer.sequence) + ' ';
    line += answer.allowed ? "ALLOW " : "DENY ";
    line += QByteArray::number(answer.code) + ' ';
    line += encodeText(answer.text);
    line += '\n';
    return line;
}

bool decodeRequest(const QByteArray &line, DeviceRequest *out) {
    const QList<QByteArray> fields = line.trimmed().split(' ');
    if (fields.size() != 9 || fields.at(0) != kMagic || fields.at(1) != "REQ") {
        return false;
    }
    DeviceRequest request;
    if (!toSequence(fields.at(2), &request.sequence) ||
        !toInteger(fields.at(3), &request.EQUIPID) || !toInteger(fields.at(4), &request.YXID) ||
        !toInteger(fields.at(5), &request.CTRLSIGNALID) ||
        !toInteger(fields.at(6), &request.OPERTYPE)) {
        return false;
    }
    if (fields.at(7) != "R" && fields.at(7) != "E") {
        return false;
    }
    request.rehearsal = fields.at(7) == "R";
    request.WFEQUIPSN = decodeText(fields.at(8));
    *out = request;
    return true;
}

bool decodeAnswer(const QByteArray &line, DeviceAnswer *out) {
    const QList<QByteArray> fields = line.trimmed().split(' ');
    if (fields.size() != 6 || fields.at(0) != kMagic || fields.at(1) != "ANS") {
        return false;
    }
    DeviceAnswer answer;
    if (!toSequence(fields.at(2), &answer.sequence) || !toInteger(fields.at(4), &answer.code)) {
        return false;
    }
    if (fields.at(3) != "ALLOW" && fields.at(3) != "DENY") {
        return false;
    }
    answer.allowed = fields.at(3) == "ALLOW";
    answer.text = decodeText(fields.at(5));
    *out = answer;
    return true;
}

QList<QByteArray> takeLines(QByteArray *buffer, const QByteArray &received) {
    buffer->append(received);
    QList<QByteArray> lines;
    int start = 0;
    for (;;) {
        const int end = buffer->indexOf('\n', start);
        if (end < 0) {
            break;
        }
        lines.append(buffer->mid(start, end - start));
        start = end + 1;
    }
    buffer->remove(0, start);
    if (buffer->size() > kMaxLine) {
        buffer->clear();
    }
    return lines;
}

}  // namespace simulated_frame
}  // namespace wf
}  // namespace arp
