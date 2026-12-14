#ifndef ARP_STUDIO_CONFIG_PAGE_H
#define ARP_STUDIO_CONFIG_PAGE_H

#include "arp/studio/export.h"

#include <QList>
#include <QString>
#include <QWidget>

class QMenu;
class QToolBar;
class QUndoStack;

namespace arp {
namespace studio {

class RecordBuffer;
class StudioContext;

/* 编辑菜单里由外框转给当前页的动作。撤销、重做走 undoStack()，不在这里。 */
enum class EditAction { New, Cut, Copy, Paste, Delete, SelectAll };

/* 当前页提供的菜单：「插入」「排列」占外框的同名菜单；View 的内容接在外框「视图」菜单的末尾。 */
enum class PageMenu { Insert, Arrange, View };

/*
 * 中间的一个文档页。pageKey 全局唯一，例如 "db.unit:12"、"picture:12"。
 * 冒号前是键前缀，外框按前缀找注册的工厂建页。
 * 页面只经 StudioContext 读身份、写信息输出；外框按 setEditable() 切换只读。
 */
class ARP_STUDIO_CORE_EXPORT ConfigPage : public QWidget {
    Q_OBJECT
public:
    explicit ConfigPage(QWidget *parent = nullptr);
    ~ConfigPage() override;

    virtual QString pageKey() const = 0;
    virtual QString pageTitle() const = 0;

    virtual bool isModified() const;
    /* 保存失败时返回 false 并在 error 给出原因，页面保持已修改。 */
    virtual bool save(QString *error);
    /* 没有撤销的页返回 nullptr。外框把各页的栈放进一个 QUndoGroup。 */
    virtual QUndoStack *undoStack();

    /* 页面激活时显示的工具条，所有权仍在页面。 */
    virtual QList<QToolBar *> pageToolBars();
    /* 「插入」「排列」菜单的内容；没有就返回 nullptr，外框隐藏该菜单。 */
    virtual QMenu *pageMenu(PageMenu which);
    virtual bool supportsEdit(EditAction action) const;
    virtual void triggerEdit(EditAction action);

    /* 信息输出双击定位。objectKey 的写法由页面自己定，例如 "RTDIGITAL:12"、"column:OPERTIMEOUT"。 */
    virtual void focusObject(const QString &objectKey);
    /* 检查(K)：结果写到 context 的信息输出。 */
    virtual void runCheck(StudioContext *context);
    /* 本页持有的表编辑缓冲（未保存改动在全库检查时叠加到只读内存快照中一并校验）。 */
    virtual QList<const RecordBuffer *> checkBuffers() const;

    /* 当前身份没有维护权限时外框传 false，页面切成只读。 */
    virtual void setEditable(bool editable);
    bool isEditable() const;

    /* 状态栏里当前页的提示，例如画面坐标、缩放比例、选中行。 */
    virtual QString statusHint() const;

signals:
    void modifiedChanged(bool modified);
    void titleChanged();
    void editStateChanged();
    void statusHintChanged();

private:
    bool m_editable;
};

}  // namespace studio
}  // namespace arp

#endif
