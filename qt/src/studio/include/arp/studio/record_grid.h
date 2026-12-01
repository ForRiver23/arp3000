#ifndef ARP_STUDIO_RECORD_GRID_H
#define ARP_STUDIO_RECORD_GRID_H

#include "arp/studio/export.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include <functional>

#include "arp/studio/param_spec.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QSortFilterProxyModel;
class QTableView;
class QUndoStack;

namespace arp {
namespace studio {

class RecordBuffer;
class RecordModel;

/*
 * 一张点表的表格：上面是筛选（列 + 关键字），下面是可排序的表格，右上角是行数。
 * 增、删、改、复制行都经撤销栈；保存由所在的页统一做。
 */
class ARP_STUDIO_CORE_EXPORT RecordGrid : public QWidget {
    Q_OBJECT
public:
    RecordGrid(RecordBuffer *buffer, QUndoStack *undo, QWidget *parent = nullptr);

    RecordBuffer *buffer() const;
    RecordModel *model() const;
    QTableView *view() const;

    void setEditable(bool editable);
    /* 新增行时的缺省列值，例如装置页给 UNITID、SITEID、BAYID。 */
    void setRowDefaults(const QHash<QString, QString> &defaults);
    /* 按选项显示、下拉编辑的列：provider
     * 在建表时和库里有变化时重算（选项随数据变，例如本间隔的一次设备）。 */
    typedef std::function<QVector<ParamChoice>()> ChoiceProvider;
    void setColumnChoices(const QString &column, const ChoiceProvider &provider);
    void refreshChoices();
    /* 能不能在这张表里直接新增、复制行（端口上的装置不能：直接加的装置没有点表）。 */
    void setAllowAdd(bool allow);
    bool allowAdd() const;
    /* 只列这几列（原列名，按给出的顺序），titles 按原列名另给列标题；列宽随后按内容。 */
    void setColumns(const QStringList &columns, const QHash<QString, QString> &titles);
    /* 列的说明（原列名 → 文字），鼠标停在这一列的格子上时显示。 */
    void setColumnNotes(const QHash<QString, QString> &notes);
    /* 自定义筛选框占位提示文字。 */
    void setFilterPlaceholder(const QString &text);

    void addRow();
    void copyRows();
    void removeRows();
    void editRecord();
    bool exportCsv(const QString &path, QString *error) const;

    QString selectionText() const;
    void pasteText(const QString &text);
    void clearSelectedCells();
    void selectAll();

    /* 选中主键为 key 的行；行不在当前筛选里时先清掉筛选。 */
    bool focusKey(const QString &key);
    QString currentKey() const;
    QList<int> selectedLines() const;
    QHash<QString, QString> rowDefaults() const;

    /* 接受从导航树拖来的 mimeType 数据（见 drag_mime.h），放下时交给 handler。只在可编辑时接受。 */
    typedef std::function<void(const QByteArray &data)> DropHandler;
    void acceptDrops(const QString &mimeType, const DropHandler &handler);

    /* 双击不能编辑的格子时交给 handler（参数是这一行的主键），不再弹记录详情。
     * 例如模板列表双击打开模板。 */
    typedef std::function<void(const QString &key)> ActivateHandler;
    void setActivateHandler(const ActivateHandler &handler);

signals:
    void selectionChanged();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void onFilterChanged();
    void updateCount();

private:
    int lineOfProxyRow(int row) const;
    int proxyRowOfLine(int line) const;
    void fillFilterColumns();
    void fitColumns();

    QString m_dropMime;
    DropHandler m_dropHandler;
    ActivateHandler m_activateHandler;

    RecordBuffer *m_buffer;
    QUndoStack *m_undo;
    RecordModel *m_model;
    QSortFilterProxyModel *m_proxy;
    QTableView *m_view;
    QComboBox *m_filterColumn;
    QLineEdit *m_filterText;
    QLabel *m_count;
    QHash<QString, QString> m_defaults;
    QHash<QString, ChoiceProvider> m_choiceProviders;
    /* 只列几列的表（setColumns）列宽按内容，模型重置后再量一次。 */
    bool m_fitColumns;
    bool m_allowAdd;
};

}  // namespace studio
}  // namespace arp

#endif
