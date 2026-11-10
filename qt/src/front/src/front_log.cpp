#include "arp/front/front_log.h"

#include <QtCore/QDateTime>
#include <QtCore/QTextStream>
#include <cstdio>

namespace arp {
namespace front {

namespace {

void writeLine(FILE* stream, const QString& text)
{
    const QString line =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss.zzz")) +
        QStringLiteral(" arp_front: ") + text + QStringLiteral("\n");
    QTextStream out(stream);
    out.setCodec("UTF-8");
    out << line;
    out.flush();
}

}  // namespace

void logInfo(const QString& text)
{
    writeLine(stdout, text);
}

void logError(const QString& text)
{
    writeLine(stderr, text);
}

}  // namespace front
}  // namespace arp
