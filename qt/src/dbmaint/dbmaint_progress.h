#ifndef ARP_DBMAINT_PROGRESS_H
#define ARP_DBMAINT_PROGRESS_H

#include <QString>

namespace arp {
namespace dbmaint {

/* 后台任务（历史清理等）的进度与取消。 */
class ProgressSink {
public:
    virtual ~ProgressSink() {}
    virtual void report(int done, int total, const QString &text) = 0;
    virtual bool cancelled() const = 0;
};

} // namespace dbmaint
} // namespace arp

#endif
