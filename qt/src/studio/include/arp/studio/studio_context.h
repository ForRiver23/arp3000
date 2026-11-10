#ifndef ARP_STUDIO_STUDIO_CONTEXT_H
#define ARP_STUDIO_STUDIO_CONTEXT_H

#include "arp/studio/message_log.h"
#include "arp/ui/session.h"

#include <QObject>
#include <QString>

namespace arp {
namespace db {
class Database;
}
}  // namespace arp

namespace arp {
namespace studio {

class StudioStore;

/* 当前身份从哪来：任务栏的会话通道，或组态工具自己的登录框。 */
enum class SessionOrigin { None, Taskbar, Local };

/*
 * 外框交给页面和导航分区用的环境：配置库缓存、当前用户、信息输出。
 * 编辑要维护角色（arp::ui::Role::Maintenance）：canEdit() 为假时页面只读。
 * 身份变化时发出 sessionChanged()，外框据此把页面切成可编辑或只读。
 */
class StudioContext : public QObject {
    Q_OBJECT
public:
    /* store 与 log 都不转让所有权，也不能为空。 */
    StudioContext(StudioStore *store, MessageLog *log, QObject *parent = nullptr);

    StudioStore *store() const;
    /* 配置库连接；没有接库（显示合成数据）时为 nullptr。 */
    arp::db::Database *database() const;
    MessageLog *messages() const;

    const arp::ui::Session &session() const;
    SessionOrigin sessionOrigin() const;
    void setSession(const arp::ui::Session &session, SessionOrigin origin);
    bool canEdit() const;

    void report(MessageLevel level, const QString &module, const QString &text,
                const QString &pageKey = QString(), const QString &objectKey = QString());

    /* 导航分区请求打开一页。已经打开的页由外框切到它的页签，不重复打开。 */
    void requestOpen(const QString &pageKey);
    /* 页面保存或改名后通知导航刷新（例如画面改名、新建画面）。 */
    void notifyPagesChanged(const QString &keyPrefix);

signals:
    void sessionChanged();
    void openRequested(const QString &pageKey);
    void pagesChanged(const QString &keyPrefix);

private:
    StudioStore *m_store;
    MessageLog *m_log;
    arp::ui::Session m_session;
    SessionOrigin m_origin;
};

}  // namespace studio
}  // namespace arp

#endif
