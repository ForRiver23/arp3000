#include "arp/ui/page_registry.h"

namespace arp {
namespace ui {

bool PageRegistry::add(const PageSpec &spec)
{
    if (spec.id.isEmpty() || find(spec.id) != nullptr || !spec.create) {
        return false;
    }
    m_pages.append(spec);
    return true;
}

const PageSpec *PageRegistry::find(const QString &id) const
{
    for (int i = 0; i < m_pages.size(); ++i) {
        if (m_pages.at(i).id == id) {
            return &m_pages.at(i);
        }
    }
    return nullptr;
}

QList<PageSpec> PageRegistry::pages() const
{
    return m_pages;
}

QList<PageSpec> PageRegistry::visibleTo(const Session &session) const
{
    QList<PageSpec> visible;
    for (int i = 0; i < m_pages.size(); ++i) {
        if (session.allows(m_pages.at(i).requiredRole)) {
            visible.append(m_pages.at(i));
        }
    }
    return visible;
}

QWidget *PageRegistry::create(const QString &id, const Session &session, QWidget *parent,
                              QString *error) const
{
    const PageSpec *spec = find(id);
    if (spec == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("未知页面：") + id;
        }
        return nullptr;
    }
    if (!session.allows(spec->requiredRole)) {
        if (error != nullptr) {
            *error = QStringLiteral("权限不足：") + id;
        }
        return nullptr;
    }
    QWidget *page = spec->create(parent);
    if (page == nullptr && error != nullptr) {
        *error = QStringLiteral("页面创建失败：") + id;
    }
    return page;
}

} // namespace ui
} // namespace arp
