#ifndef ARP_FRONT_FRONT_LOG_H
#define ARP_FRONT_FRONT_LOG_H

#include <QtCore/QString>

namespace arp {
namespace front {

// 前置进程的日志：一行一条，带毫秒时间，按 UTF-8 写出。信息写 stdout，错误写 stderr。
void logInfo(const QString& text);
void logError(const QString& text);

}  // namespace front
}  // namespace arp

#endif
