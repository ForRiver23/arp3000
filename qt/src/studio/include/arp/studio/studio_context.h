#ifndef ARP_STUDIO_STUDIO_CONTEXT_H
#define ARP_STUDIO_STUDIO_CONTEXT_H

#include "arp/studio/export.h"

#include "arp/studio/message_log.h"
#include "arp/ui/session.h"

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

namespace arp {
namespace db {
class Database;
}
}  // namespace arp

namespace arp {
namespace studio {

class ConfigPage;
class StudioStore;

/* 当前身份从哪来：任务栏的会话通道，或组态工具自己的登录框。 */
enum class SessionOrigin { None, Taskbar, Local };

/*
 * 外框交给页面和导航分区用的环境：配置库缓存、当前用户、信息输出。
 * 编辑要维护角色（arp::ui::Role::Maintenance）：canEdit() 为假时页面只读。
 * 身份变化时发出 sessionChanged()，外框据此把页面切成可编辑或只读。
 */
class ARP_STUDIO_CORE_EXPORT StudioContext : public QObject {
    Q_OBJECT
public:
    /* store 与 log 都不转让所有权，也不能为空。 */
    StudioContext(StudioStore *store, MessageLog *log, QObject *parent = nullptr);

    StudioStore *store() const;
    /* 校验态下的配置库缓存：缺省等于 store()；全库检查期间由外框挂载叠加了打开页未保存缓冲的临时快照。 */
    const StudioStore *checkStore() const;
    void setCheckStore(const StudioStore *checkStore);
    /* 配置库连接；没有接库（显示合成数据）时为 nullptr。 */
    arp::db::Database *database() const;
    MessageLog *messages() const;

    const arp::ui::Session &session() const;
    SessionOrigin sessionOrigin() const;
    void setSession(const arp::ui::Session &session, SessionOrigin origin);
    bool canEdit() const;

    void report(MessageLevel level, const QString &module, const QString &text,
                const QString &pageKey = QString(), const QString &objectKey = QString());

    /* 导航分区请求打开一页。已经打开的页由外框切到它的页签，不重复打开。objectKey 不空时打开后
     * 定位到这个对象（交给页的 focusObject，例如总览表里的一行）。 */
    void requestOpen(const QString &pageKey, const QString &objectKey = QString());
    /* 页面保存或改名后通知导航刷新（例如画面改名、新建画面）。 */
    void notifyPagesChanged(const QString &keyPrefix);

    /* 删除一条记录、切换配置库之前先关掉相关的页：有未保存修改的页照常问「保存 / 不保存 / 取消」。
     * pageKeys 为空表示除 keepKey 以外的全部页。返回假表示用户取消了（或保存失败），调用方应中止。
     * 外框用 setPageCloser 装上关页的办法；没有外框时（自检里单独用页面）直接返回真。 */
    bool closePages(const QStringList &pageKeys, const QString &keepKey = QString());
    void setPageCloser(const std::function<bool(const QStringList &, const QString &)> &closer);
    /* 查询外框当前已打开的页面（供图形/报表全库检查直接读取打开页中的未保存文档）。 */
    ConfigPage *findOpenPage(const QString &pageKey) const;
    void setPageFinder(const std::function<ConfigPage *(const QString &)> &finder);

signals:
    void sessionChanged();
    void openRequested(const QString &pageKey, const QString &objectKey);
    void pagesChanged(const QString &keyPrefix);

private:
    StudioStore *m_store;
    const StudioStore *m_checkStore;
    MessageLog *m_log;
    arp::ui::Session m_session;
    SessionOrigin m_origin;
    std::function<bool(const QStringList &, const QString &)> m_pageCloser;
    std::function<ConfigPage *(const QString &)> m_pageFinder;
};

}  // namespace studio
}  // namespace arp

#endif
