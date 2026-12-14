#ifndef ARP_STUDIO_STUDIO_REGISTRY_H
#define ARP_STUDIO_STUDIO_REGISTRY_H

#include "arp/studio/export.h"

#include <QHash>
#include <QList>
#include <QString>

#include <functional>

class QWidget;

namespace arp {
namespace studio {

class ConfigPage;
class NavigatorSection;
class StudioContext;

/* 按键建页的工厂。key 是完整的 pageKey；不认识的键返回 nullptr。 */
typedef std::function<ConfigPage *(const QString &key, StudioContext *context, QWidget *parent)>
    PageFactory;

/* 全库/跨模块校验钩子：由各分道注册，在「检查 → 全库与通讯检查」时按 order 依次执行。 */
typedef std::function<void(StudioContext *context)> FullCheckHook;

/* 自动纠偏/序号重算钩子：由各分道注册，在「检查 → 自动修复序号与关联」时按 order 依次执行。 */
typedef std::function<bool(StudioContext *context)> RepairHook;

/* 导航分区的排列次序，和参考图一致。各分道注册时用这里的值。 */
struct SectionOrder {
    static const int kDatabase = 100;
    static const int kGraphics = 200;
    static const int kComm = 300;
    static const int kSequence = 400;
    static const int kAgvc = 450;
    static const int kMaintenance = 500;
};

/*
 * 各模块在自己的库里提供 void registerStudio(arp::studio::StudioRegistry *registry)，
 * 由 arp_studio 的 main 显式调用。没有注册页面的分区不显示。
 * 注册表拥有加进来的分区，析构时删除。
 */
class ARP_STUDIO_CORE_EXPORT StudioRegistry {
public:
    StudioRegistry();
    ~StudioRegistry();

    /* 同一 order 按加入次序排。section 为空时忽略。 */
    void addSection(int order, NavigatorSection *section);
    /* keyPrefix 是 pageKey 冒号前的部分，例如 "db.unit"。重复的前缀返回 false，不替换。 */
    bool addPageFactory(const QString &keyPrefix, const PageFactory &factory);
    /* 注册全库/通讯静态校验钩子；按 order 升序执行。 */
    void addFullCheck(int order, const FullCheckHook &hook);
    /* 注册自动修复钩子（如重算 SEQINNODE、同步 61850 关联表、修复转发通道漂移）；按 order 升序执行。 */
    void addRepairHook(int order, const RepairHook &hook);

    QList<NavigatorSection *> sections() const;
    QList<FullCheckHook> fullChecks() const;
    QList<RepairHook> repairHooks() const;
    QStringList keyPrefixes() const;
    bool canCreate(const QString &pageKey) const;
    /* 前缀没有工厂或工厂返回空时返回 nullptr，并在 error 给出原因。 */
    ConfigPage *createPage(const QString &pageKey, StudioContext *context, QWidget *parent,
                           QString *error) const;

    static QString prefixOf(const QString &pageKey);

private:
    StudioRegistry(const StudioRegistry &) = delete;
    StudioRegistry &operator=(const StudioRegistry &) = delete;

    struct Entry {
        int order;
        int serial;
        NavigatorSection *section;
    };
    struct CheckEntry {
        int order;
        int serial;
        FullCheckHook hook;
    };
    struct RepairEntry {
        int order;
        int serial;
        RepairHook hook;
    };
    QList<Entry> m_sections;
    QList<CheckEntry> m_fullChecks;
    QList<RepairEntry> m_repairs;
    QHash<QString, PageFactory> m_factories;
};

}  // namespace studio
}  // namespace arp

#endif
