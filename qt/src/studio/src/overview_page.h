#ifndef ARP_STUDIO_OVERVIEW_PAGE_H
#define ARP_STUDIO_OVERVIEW_PAGE_H

#include "arp/studio/export.h"

#include "arp/studio/config_page.h"

#include <QList>
#include <QModelIndex>
#include <QPair>
#include <QString>
#include <QStringList>

class QMenu;
class QTableView;
class QUndoStack;

namespace arp {
namespace ui {
class ToolBar;
}  // namespace ui

namespace studio {

class OverviewModel;
class StudioContext;

/*
 * 总览页的共同部分（间隔配置、厂站配置、网络配置）：一张总览表，能改的列在表里就地改（Ctrl/Shift
 * 多选同一列
 * 一起改），改动进本页的撤销栈，保存时校验后一个事务写库；右键菜单和页工具条由子类填。库里有变化时表格
 * 跟着刷新（还有没保存的修改时保存后再跟上）。双击能改的格是编辑，双击其余的格交给 activateRow。
 * 剪切、复制、粘贴（制表符分列的文字，和点表一样）与查找替换各页共用，都只动能改的格、算一步撤销。
 */
class ARP_STUDIO_CORE_EXPORT OverviewPage : public ConfigPage {
public:
    /* model 的父对象改成本页。 */
    OverviewPage(StudioContext *context, OverviewModel *model, const QString &viewName,
                 const QString &barTitle, const QString &barName, QWidget *parent);

    bool isModified() const override;
    QUndoStack *undoStack() override;
    bool save(QString *error) override;
    QList<QToolBar *> pageToolBars() override;
    void setEditable(bool editable) override;
    /* 「xxx:<主键>」或主键：选中这一行。 */
    void focusObject(const QString &objectKey) override;
    void runCheck(StudioContext *context) override;
    QList<const RecordBuffer *> checkBuffers() const override;
    /* 剪切、复制、粘贴、全选；子类先处理新建、删除，其余交给这里。 */
    bool supportsEdit(EditAction action) const override;
    void triggerEdit(EditAction action) override;

    /* 文字粘贴到当前格起的区域；只有一个值时填满选中的格。返回改了几格。 */
    int pasteText(const QString &text);
    /* 能改的文字列（不是下拉的列）里把 needle 全部换成 replacement，算一步撤销。返回改了几格。 */
    int replaceAll(const QString &needle, const QString &replacement);

    QTableView *view() const { return m_view; }
    OverviewModel *model() const { return m_model; }

protected:
    StudioContext *context() const { return m_context; }
    arp::ui::ToolBar *toolBar() const { return m_bar; }
    QString selectedKey() const;
    void selectKey(const QString &key);
    /* 表格里有没保存的修改时提示「先保存或撤销」并返回真：新建、删除、弹框修改直接写库，之后再保存这份
     * 副本会和库对不上。 */
    bool unsavedEdits(const QString &title);
    /* 保存前另外的检查（必填、重名之类），每条一句原因。 */
    virtual QStringList extraProblems() const;
    /* 按选中、可编辑、有没有修改启用动作；子类改写时先调这里。 */
    virtual void updateActions();
    /* 右键菜单（点到的行已经选中）。 */
    virtual void fillMenu(QMenu *menu);
    /* 双击了不能就地改的格。 */
    virtual void activateRow(const QString &key);
    /* 右键菜单里的剪切、复制、粘贴、查找替换。 */
    void addEditActions(QMenu *menu);

private:
    void refreshModified();
    void onStoreChanged();
    void showMenu(const QPoint &pos);
    QString selectionText() const;
    void copySelection();
    void cutSelection();
    void openFindReplace();
    /* 从当前格往后找显示文字含 needle 的格并选中；找不到返回假。 */
    bool findNext(const QString &needle);
    /* 把 changes 里各格改成对应的值：不止一格时合成一步撤销（名称是 text）。返回改了几格。 */
    int applyCells(const QList<QPair<QModelIndex, QString> > &changes, const QString &text);

    StudioContext *m_context;
    OverviewModel *m_model;
    QTableView *m_view;
    QUndoStack *m_undo;
    arp::ui::ToolBar *m_bar;
    bool m_modified;
};

}  // namespace studio
}  // namespace arp

#endif
