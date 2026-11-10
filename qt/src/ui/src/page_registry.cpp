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

} // namespace ui
} // namespace arp
