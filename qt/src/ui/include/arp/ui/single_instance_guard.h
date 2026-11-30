#ifndef ARP_UI_SINGLE_INSTANCE_GUARD_H
#define ARP_UI_SINGLE_INSTANCE_GUARD_H

#include "arp/ui/export.h"

#include <QObject>
#include <QString>

#include <memory>

class QLocalServer;
class QLockFile;
class QWidget;

namespace arp {
namespace ui {

/*
 * 图形产品程序单实例守卫（arp_client、arp_studio、arp_maint 共用）：
 * 同一操作系统用户下同一个程序只允许运行一个交互实例。再次启动时自动通知已在运行的主实例
 * 将窗口弹出到前台，然后新进程正常退出（返回 0）。
 * 离屏自检、版面检查、截图、--help、--version 不启用本守卫。
 */
class ARP_UI_EXPORT SingleInstanceGuard : public QObject {
    Q_OBJECT

public:
    explicit SingleInstanceGuard(const QString &programName, QObject *parent = nullptr);
    ~SingleInstanceGuard() override;

    SingleInstanceGuard(const SingleInstanceGuard &) = delete;
    SingleInstanceGuard &operator=(const SingleInstanceGuard &) = delete;

    /* 按程序名与当前操作系统用户名生成本机唯一的单实例键（仅含安全 ASCII 字符）。 */
    static QString defaultKey(const QString &programName);

    /* 覆盖通道与锁键（自检隔离用，避免与本机已运行的正式程序冲突）。 */
    void setKey(const QString &key);
    QString key() const;

    /*
     * 尝试成为主实例；若已有实例运行，则向主实例发送唤起请求并等待确认，返回 false。
     * 返回 true 表示当前进程已持有锁并在监听后续唤起请求。
     */
    bool tryAcquireOrActivate(int timeoutMs = 1500);

    bool isPrimary() const;
    void release();

    /* 将单个主窗口从最小化恢复并置顶激活。 */
    static void bringWindowToFront(QWidget *window);

    /* 将当前进程所有可见顶层窗口恢复并置顶激活（适用于多顶层窗口的客户端）。 */
    static void bringApplicationToFront();

signals:
    void activateRequested();

private slots:
    void onNewConnection();

private:
    bool notifyExistingInstance(int timeoutMs) const;

    QString m_key;
    std::unique_ptr<QLockFile> m_lock;
    QLocalServer *m_server;
    bool m_primary;
};

} // namespace ui
} // namespace arp

#endif
