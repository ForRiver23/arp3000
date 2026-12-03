#ifndef ARP_FRONT_FRONT_LOG_H
#define ARP_FRONT_FRONT_LOG_H

#include "arp/front/export.h"

#include <QtCore/QString>

namespace arp {
namespace front {

// 前置进程的日志：一行一条，带毫秒时间，按 UTF-8 写出。信息写 stdout，错误写 stderr。
ARP_FRONT_IO_EXPORT void logInfo(const QString& text);
ARP_FRONT_IO_EXPORT void logError(const QString& text);

}  // namespace front
}  // namespace arp

#endif
