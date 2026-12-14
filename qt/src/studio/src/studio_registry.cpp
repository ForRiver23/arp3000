#include "arp/studio/studio_registry.h"

#include "arp/studio/config_page.h"
#include "arp/studio/navigator_section.h"

#include <QCoreApplication>
#include <QStringList>

#include <algorithm>

namespace arp {
namespace studio {

const int SectionOrder::kDatabase;
const int SectionOrder::kGraphics;
const int SectionOrder::kComm;
const int SectionOrder::kSequence;
const int SectionOrder::kAgvc;
const int SectionOrder::kMaintenance;

namespace {

QString trRegistry(const char *text) {
    return QCoreApplication::translate("arp::studio::StudioRegistry", text);
}

}  // namespace

StudioRegistry::StudioRegistry() {}

StudioRegistry::~StudioRegistry() {
    for (int i = 0; i < m_sections.size(); ++i) {
        delete m_sections.at(i).section;
    }
}

void StudioRegistry::addSection(int order, NavigatorSection *section) {
    if (section == nullptr) {
        return;
    }
    Entry entry;
    entry.order = order;
    entry.serial = m_sections.size();
    entry.section = section;
    m_sections.append(entry);
}

bool StudioRegistry::addPageFactory(const QString &keyPrefix, const PageFactory &factory) {
    if (keyPrefix.isEmpty() || !factory || m_factories.contains(keyPrefix)) {
        return false;
    }
    m_factories.insert(keyPrefix, factory);
    return true;
}

void StudioRegistry::addFullCheck(int order, const FullCheckHook &hook) {
    if (!hook) {
        return;
    }
    CheckEntry entry;
    entry.order = order;
    entry.serial = m_fullChecks.size();
    entry.hook = hook;
    m_fullChecks.append(entry);
}

void StudioRegistry::addRepairHook(int order, const RepairHook &hook) {
    if (!hook) {
        return;
    }
    RepairEntry entry;
    entry.order = order;
    entry.serial = m_repairs.size();
    entry.hook = hook;
    m_repairs.append(entry);
}

QList<NavigatorSection *> StudioRegistry::sections() const {
    QList<Entry> sorted = m_sections;
    std::stable_sort(sorted.begin(), sorted.end(), [](const Entry &a, const Entry &b) {
        return a.order != b.order ? a.order < b.order : a.serial < b.serial;
    });
    QList<NavigatorSection *> result;
    for (int i = 0; i < sorted.size(); ++i) {
        result.append(sorted.at(i).section);
    }
    return result;
}

QList<FullCheckHook> StudioRegistry::fullChecks() const {
    QList<CheckEntry> sorted = m_fullChecks;
    std::stable_sort(sorted.begin(), sorted.end(), [](const CheckEntry &a, const CheckEntry &b) {
        return a.order != b.order ? a.order < b.order : a.serial < b.serial;
    });
    QList<FullCheckHook> result;
    for (int i = 0; i < sorted.size(); ++i) {
        result.append(sorted.at(i).hook);
    }
    return result;
}

QList<RepairHook> StudioRegistry::repairHooks() const {
    QList<RepairEntry> sorted = m_repairs;
    std::stable_sort(sorted.begin(), sorted.end(), [](const RepairEntry &a, const RepairEntry &b) {
        return a.order != b.order ? a.order < b.order : a.serial < b.serial;
    });
    QList<RepairHook> result;
    for (int i = 0; i < sorted.size(); ++i) {
        result.append(sorted.at(i).hook);
    }
    return result;
}

QStringList StudioRegistry::keyPrefixes() const {
    QStringList keys = m_factories.keys();
    keys.sort();
    return keys;
}

bool StudioRegistry::canCreate(const QString &pageKey) const {
    return m_factories.contains(prefixOf(pageKey));
}

ConfigPage *StudioRegistry::createPage(const QString &pageKey, StudioContext *context,
                                       QWidget *parent, QString *error) const {
    const QString prefix = prefixOf(pageKey);
    if (!m_factories.contains(prefix)) {
        if (error != nullptr) {
            *error = trRegistry("没有注册键前缀 %1 的页面").arg(prefix);
        }
        return nullptr;
    }
    ConfigPage *page = m_factories.value(prefix)(pageKey, context, parent);
    if (page == nullptr && error != nullptr) {
        *error = trRegistry("无法打开 %1：对象不存在或已删除").arg(pageKey);
    }
    return page;
}

QString StudioRegistry::prefixOf(const QString &pageKey) {
    const int colon = pageKey.indexOf(QLatin1Char(':'));
    return colon < 0 ? pageKey : pageKey.left(colon);
}

}  // namespace studio
}  // namespace arp
