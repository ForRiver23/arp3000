#ifndef ARP_DBMAINT_ARCHIVE_RUNNER_H
#define ARP_DBMAINT_ARCHIVE_RUNNER_H

#include "arp/dbmaint/archive_types.h"

#include <QPointer>
#include <QProgressDialog>
#include <QString>
#include <QWidget>

namespace arp {
namespace dbmaint {

/*
 * 导入、导出、备份、恢复在界面线程里跑，期间弹出应用级模态进度框：
 * 进度回调里更新进度并处理界面事件，「取消」按下或宿主销毁后立即标记取消并回滚，
 * 使用 QPointer 守护弹窗与父页面生命周期，防止 processEvents 期间悬垂指针 UAF。
 */
class ArchiveRunner : public ArchiveProgress {
public:
    ArchiveRunner(QWidget *parent, const QString &title);
    ~ArchiveRunner() override;

    void report(qint64 done, qint64 total, const QString &text) override;
    bool cancelled() const override;
    void requestCancel();

private:
    ArchiveRunner(const ArchiveRunner &) = delete;
    ArchiveRunner &operator=(const ArchiveRunner &) = delete;

    QPointer<QWidget> m_parent;
    bool m_hadParent;
    QPointer<QProgressDialog> m_dialog;
    QString m_title;
    mutable bool m_cancelled;
};

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_ARCHIVE_RUNNER_H
