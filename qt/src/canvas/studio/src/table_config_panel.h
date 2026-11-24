#ifndef ARP_CANVAS_TABLE_CONFIG_PANEL_H
#define ARP_CANVAS_TABLE_CONFIG_PANEL_H

#include "arp/canvas/table_style.h"

#include <QWidget>

class QLabel;
class QSpinBox;
class QTableWidget;
class QToolButton;

namespace arp {
namespace studio {
class StudioStore;
}
}  // namespace arp

namespace arp {
namespace canvas {

class StorePointCatalog;

/*
 * 信号表格属性窗的「表格配置」页（用户 2026-11-23「设置一个表格元件用于遥测 遥信显示 …
 * 由用户定义列与行数量 按拖动到表格上顺序显示」）：
 *   - 表格：类型（跟着图元，遥测表格或遥信表格）、行数、字号、表头底色和文字颜色；
 *   - 列：每列一行：显示什么（遥测可选序号、信号点描述、实时值、单位，遥信可选序号、信号点描述、
 *     信号灯、状态）、表头文字、宽度比例；可加列、删列、上移、下移；
 *   - 行：已关联的信号按拖进来的次序排：信号点描述、单位（遥测）可改，可上移、下移、删除，
 *     也可「选择信号」排到后面。行数改小时排在后面的信号去掉。
 * 改的是一份副本，tableStyle() 取回。
 */
class TableConfigPanel : public QWidget {
    Q_OBJECT
public:
    TableConfigPanel(const arp::studio::StudioStore *store, const StorePointCatalog *catalog,
                     QWidget *parent = nullptr);

    void setTableStyle(const TableStyle &style);
    TableStyle tableStyle() const;

    /* 自检用。 */
    QSpinBox *rowCountBox() const;
    QTableWidget *columnTable() const;
    QTableWidget *rowTable() const;
    void addColumn(TableColumnRole role);
    void removeColumn(int index);
    void moveRow(int from, int to);
    void removeRow(int index);
    /* 把信号排到下一个空行，返回结果（与拖到表格上一样）。 */
    TableDropResult appendSignal(qint64 signalId);

signals:
    void edited();

private:
    void buildTableGroup(QWidget *page);
    void buildColumnGroup(QWidget *page);
    void buildRowGroup(QWidget *page);
    void fillColumns();
    void fillRows();
    void collectColumns(TableStyle *style) const;
    void collectRows(TableStyle *style) const;
    void showColors();
    void pickColor(int which);
    void moveColumn(int from, int to);
    void pickSignal();
    QString signalText(qint64 signalId) const;
    int currentRow(const QTableWidget *table) const;

    const arp::studio::StudioStore *m_store;
    const StorePointCatalog *m_catalog;
    TableStyle m_style;
    bool m_filling;
    QLabel *m_type;
    QSpinBox *m_rowCount;
    QSpinBox *m_font;
    QToolButton *m_colors[2];
    QTableWidget *m_columns;
    QTableWidget *m_rows;
};

}  // namespace canvas
}  // namespace arp

#endif
