#ifndef ARP_STUDIO_RECORD_PAGE_H
#define ARP_STUDIO_RECORD_PAGE_H

#include "arp/studio/export.h"

#include "arp/studio/config_page.h"
#include "arp/studio/param_spec.h"
#include "arp/studio/studio_validator.h"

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
    /* 列的说明（键是原列名）：鼠标停在这一列的格子上时显示，讲清这一列填什么、和别处同名的项
     * 有什么区别。页上不写固定说明（studio-frame.md 第 2.1 节），规则放在悬停提示里。 */
    QHash<QString, QString> columnNotes;
    /* 按选项显示、下拉编辑的列（原列名 → 选项），例如所属设备、单位、存储方式、控制类别。 */
    QHash<QString, std::function<QVector<ParamChoice>()> > choices;
    /* 能不能在这张表里直接新增、复制行。 */
    bool allowAdd = true;
    /* 一页里各表的保存次序，小的先存（例如先清点上的设备引用，再删一次设备）。参数表单是 0。 */
    int saveOrder = 0;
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
class ARP_STUDIO_CORE_EXPORT RecordPage : public ConfigPage {
    Q_OBJECT
public:
    RecordPage(const QString &pageKey, const QString &title, const QString &module,
               StudioContext *context, QWidget *parent = nullptr);
    ~RecordPage() override;

    ParamForm *addForm(const RecordFormSpec &spec);
    RecordGrid *addGrid(const RecordGridSpec &spec);
    /* 额外的页签（例如模板点表、导入导出说明），所有权交给本页。 */
    void addTab(QWidget *widget, const QString &title);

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
    bool supportsEdit(EditAction action) const override;
    void triggerEdit(EditAction action) override;
    void focusObject(const QString &objectKey) override;
    void runCheck(StudioContext *context) override;
    QList<const RecordBuffer *> checkBuffers() const override;
    void setEditable(bool editable) override;
    QString statusHint() const override;

    typedef std::function<QVector<ValidationIssue>(const RecordPage *, StudioContext *)>
        ExtraCheckHook;
    /* 挂载本页所属领域的跨字段/跨表业务校验（例如端口规约参数、装置双机/61850、顺控票步骤引用）。 */
    void setExtraCheck(const ExtraCheckHook &hook);

    /* 逐项校验；problems 每条是「对象键\t原因」。 */
    bool collectProblems(QStringList *problems) const;
    /* 这一页的参数表单对应的记录（装置、间隔、厂站……）已经不在库里了：页面只读，不能保存。 */
    bool recordDeleted() const;

protected:
    void setPageTitle(const QString &title);
    /* 保存时在同一个事务里先做的附加改动（例如装置换了间隔时连带移动它的点）。返回假时整页不保存。
     */
    virtual bool beforeSave(QString *error);
    /* 保存时各缓冲区写回之后、事务提交之前的附加同步（例如重算 61850 装置变量与 SOE 关联）。 */
    virtual bool afterBuffersSaved(QString *error);
    /* 保存成功后的附加动作，例如通知导航刷新。 */
    virtual void afterSave();

private slots:
    void onStoreChanged();
    void refreshModified();
    void exportCurrent();

private:
    void buildToolBar();
    void updateActions();
    bool formRecordGone() const;
    void markDeleted();

    QString m_key;
    QString m_title;
    QString m_module;
    StudioContext *m_context;
    QUndoStack *m_undo;
    QTabWidget *m_tabs;
    QToolBar *m_toolbar;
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
    /* 带主键的参数表单对应的记录（表名、主键）；任何一条不在库里了，这一页就算已删除。 */
    QList<QPair<QString, QString> > m_formRecords;
    QHash<RecordBuffer *, int> m_saveOrder;
    ExtraCheckHook m_extraCheck;
    bool m_deleted;
};

}  // namespace studio
}  // namespace arp

#endif
