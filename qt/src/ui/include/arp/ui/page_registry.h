#ifndef ARP_UI_PAGE_REGISTRY_H
#define ARP_UI_PAGE_REGISTRY_H

#include "arp/ui/export.h"

#include "arp/ui/role.h"
#include "arp/ui/session.h"

#include <QList>
#include <QString>

#include <functional>

class QWidget;

namespace arp {
namespace ui {

/* 页面工厂：传入父控件，返回新建的页。 */
using PageFactory = std::function<QWidget *(QWidget *parent)>;

/* 一个挂进 arp_client 的页面。id 用点分小写，如 "sld.main"；作为截图文件名和菜单查找键。 */
struct PageSpec {
    QString id;
    QString menuGroup;
    QString menuTitle;
    Role requiredRole;
    PageFactory create;
};

class ARP_UI_EXPORT PageRegistry {
public:
    /* 重复或空 id 返回 false，不加入。 */
    bool add(const PageSpec &spec);
    const PageSpec *find(const QString &id) const;
    QList<PageSpec> pages() const;

    /* 会话允许看到的页（菜单只列这些）。 */
    QList<PageSpec> visibleTo(const Session &session) const;

    /* 按 id 创建页。id 不存在、权限不足或工厂返回空时返回 nullptr，并在 error 给出原因。 */
    QWidget *create(const QString &id, const Session &session, QWidget *parent,
                    QString *error) const;

private:
    QList<PageSpec> m_pages;
};

} // namespace ui
} // namespace arp

#endif
