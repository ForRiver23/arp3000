#ifndef ARP_DBMAINT_ARCHIVE_RUNNER_H
#define ARP_DBMAINT_ARCHIVE_RUNNER_H

#include "arp/dbmaint/archive_types.h"

#include <QString>

class QProgressDialog;
class QWidget;

namespace arp {
namespace dbmaint {

/*
 * 导入、导出、备份、恢复在界面线程里跑（连接只在打开它的线程里用），期间弹出模态进度框：
 * 进度回调里更新进度并处理界面事件，「取消」按下后操作停下并回滚。
 */
class ArchiveRunner : public ArchiveProgress {
public:
    ArchiveRunner(QWidget *parent, const QString &title);
    ~ArchiveRunner() override;

    void report(qint64 done, qint64 total, const QString &text) override;
    bool cancelled() const override;

private:
    ArchiveRunner(const ArchiveRunner &) = delete;
    ArchiveRunner &operator=(const ArchiveRunner &) = delete;

    QProgressDialog *m_dialog;
    QString m_title;
};

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_ARCHIVE_RUNNER_H
