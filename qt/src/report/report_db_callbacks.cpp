#include "report_db_callbacks.h"

#include <QByteArray>
#include <QString>

namespace arp {
namespace report {

bool reportDbExec(const ReportDbCallbacks *callbacks, const QString &sql, QString *error)
{
    if (callbacks == 0 || callbacks->exec == 0) {
        if (error != 0) {
            *error = QString::fromUtf8("Database callbacks are not registered.");
        }
        return false;
    }
    char errBuf[512];
    errBuf[0] = '\0';
    const QByteArray sqlUtf8 = sql.toUtf8();
    const int code = callbacks->exec(callbacks->context, sqlUtf8.constData(), errBuf, static_cast<int>(sizeof(errBuf)));
    if (code != 0) {
        if (error != 0) {
            *error = QString::fromUtf8(errBuf);
        }
        return false;
    }
    return true;
}

bool reportDbQuery(const ReportDbCallbacks *callbacks, const QString &sql,
                   ReportDbQueryRowFn rowFn, QString *error)
{
    if (callbacks == 0 || callbacks->query == 0) {
        if (error != 0) {
            *error = QString::fromUtf8("Database callbacks are not registered.");
        }
        return false;
    }
    char errBuf[512];
    errBuf[0] = '\0';
    const QByteArray sqlUtf8 = sql.toUtf8();
    const int code = callbacks->query(callbacks->context, sqlUtf8.constData(), rowFn, errBuf,
                                      static_cast<int>(sizeof(errBuf)));
    if (code != 0) {
        if (error != 0) {
            *error = QString::fromUtf8(errBuf);
        }
        return false;
    }
    return true;
}

} // namespace report
} // namespace arp
