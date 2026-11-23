#ifndef ARP_STUDIO_RECORD_PAGE_H
#define ARP_STUDIO_RECORD_PAGE_H

#include "arp/studio/config_page.h"
#include "arp/studio/param_spec.h"

#include <QHash>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

class QAction;
class QTabWidget;
class QTableWidget;
class QToolBar;
class QUndoStack;

namespace arp {
namespace studio {

class ParamForm;
class RecordBuffer;
class RecordGrid;
class StudioContext;
class StudioStore;

/* 一张点表页签：table 里 filterColumn = filterValue 的行；过滤列为空时取整张表。 */
struct RecordGridSpec {
    QString table;
    QString title;
    QString filterColumn;
    QString filterValue;
    /* 同时满足的其他过滤条件（列名、取值）。 */
    QList<QPair<QString, QString> > extraFilters;
    /* 自定义行过滤（与列值过滤同时满足），用于跨列规则（例如装置挂接优先 PORTLOGICID，缺省按板卡+板内口号）。 */
    std::function<bool(const StudioStore *, int)> rowFilter;
    /* 新增行时的缺省列值，例如装置页给 SITEID、BAYID。过滤列的取值自动带上。 */
    QHash<QString, QString> defaults;
    /* 只列这几列（原列名，按给出的顺序）；空时列出全部。记录详情和右侧属性仍列全部列。 */
    QStringList columns;
    /* 列标题（键是原列名），覆盖通用的中文列名。 */
    QHash<QString, QString> columnTitles;
};

/* 一个参数表单页签：table 里主键为 key 的那一行；key 为空时取表的第一行。 */
struct RecordFormSpec {
    QString table;
    QString key;
    QString title;
    QVector<ParamSpec> params;
};

/*
 * 通用的数据库组态文档页：若干参数表单和点表，页签在底部。
 * 全部改动进同一个撤销栈；保存前逐项按字段规则校验，不通过的写到信息输出，双击定位。
 * 对象键的写法：「表名:主键」定位到点表的行，「表名#列名」定位到参数表单的一项。
 */
class RecordPage : public ConfigPage {
    Q_OBJECT
public:
    RecordPage(const QString &pageKey, const QString &title, const QString &module,
               StudioContext *context, QWidget *parent = nullptr);
    ~RecordPage() override;

    ParamForm *addForm(const RecordFormSpec &spec);
    RecordGrid *addGrid(const RecordGridSpec &spec);
    /* 额外的页签（例如模板点表、导入导出说明），所有权交给本页。 */
    void addTab(QWidget *widget, const QString &title);
    /* 页面顶部的一行说明。 */
    void setNote(const QString &text);

    QList<RecordGrid *> grids() const;
    QList<ParamForm *> forms() const;
    RecordGrid *currentGrid() const;
    QTabWidget *tabs() const;
    StudioContext *context() const;
    QToolBar *recordToolBar() const;

    QString pageKey() const override;
    QString pageTitle() const override;
    bool isModified() const override;
    bool save(QString *error) override;
    QUndoStack *undoStack() override;
    QList<QToolBar *> pageToolBars() override;
    QWidget *propertyWidget() override;
    bool supportsEdit(EditAction action) const override;
    void triggerEdit(EditAction action) override;
    void focusObject(const QString &objectKey) override;
    void runCheck(StudioContext *context) override;
    void setEditable(bool editable) override;
    QString statusHint() const override;

    /* 逐项校验；problems 每条是「对象键\t原因」。 */
    bool collectProblems(QStringList *problems) const;

protected:
    void setPageTitle(const QString &title);
    /* 保存成功后的附加动作，例如通知导航刷新。 */
    virtual void afterSave();

private slots:
    void onStoreChanged();
    void refreshModified();
    void refreshInspector();
    void exportCurrent();

private:
    void buildToolBar();
    void updateActions();

    QString m_key;
    QString m_title;
    QString m_module;
    StudioContext *m_context;
    QUndoStack *m_undo;
    QTabWidget *m_tabs;
    QToolBar *m_toolbar;
    QTableWidget *m_inspector;
    QList<RecordBuffer *> m_buffers;
    QList<ParamForm *> m_forms;
    QList<RecordGrid *> m_grids;
    QAction *m_addAction;
    QAction *m_copyRowAction;
    QAction *m_removeAction;
    QAction *m_recordAction;
    QAction *m_exportAction;
    bool m_modified;
    bool m_saving;
};

}  // namespace studio
}  // namespace arp

#endif
