#ifndef ARP_UI_PAGE_REGISTRY_H
#define ARP_UI_PAGE_REGISTRY_H

#include "arp/ui/role.h"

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

class PageRegistry {
public:
    /* 重复或空 id 返回 false，不加入。 */
    bool add(const PageSpec &spec);
    const PageSpec *find(const QString &id) const;
    QList<PageSpec> pages() const;

private:
    QList<PageSpec> m_pages;
};

} // namespace ui
} // namespace arp

#endif
