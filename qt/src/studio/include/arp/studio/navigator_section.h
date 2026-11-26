#ifndef ARP_STUDIO_NAVIGATOR_SECTION_H
#define ARP_STUDIO_NAVIGATOR_SECTION_H

#include "arp/studio/export.h"

#include <QString>

class QUndoStack;
class QWidget;

namespace arp {
namespace studio {

class StudioContext;

/*
 * 左侧配置导航的一个分区，对应 QToolBox 的一页。
 * 分区控件要打开文档时调用 StudioContext::requestOpen(pageKey)，外框按 pageKey 找工厂建页。
 */
class ARP_STUDIO_CORE_EXPORT NavigatorSection {
public:
    virtual ~NavigatorSection();

    virtual QString title() const = 0;
    virtual QWidget *createWidget(StudioContext *context, QWidget *parent) = 0;

    /* 常用工具条的「打开」按导航里当前选中的节点打开；没有选中可打开的节点时返回空串。 */
    virtual QString selectedPageKey(QWidget *widget) const;

    /* 导航分区自带撤销栈时（如通讯组态树）返回该栈，交由外框并入「编辑 → 撤销/重做」。 */
    virtual QUndoStack *undoStack(QWidget *widget) const;
};

}  // namespace studio
}  // namespace arp

#endif
