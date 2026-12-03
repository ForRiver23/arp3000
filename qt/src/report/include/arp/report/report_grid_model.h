#ifndef ARP_REPORT_REPORT_GRID_MODEL_H
#define ARP_REPORT_REPORT_GRID_MODEL_H

#include "arp/report/export.h"
#include "arp/report/report_document.h"

#include <QAbstractTableModel>
#include <QColor>

namespace arp {
namespace report {

/*
 * 报表网格的表格模型。编辑模式显示设计内容（公式原文、信号名与取值类型、时间单元格的时段），
 * 运行模式显示运行结果（缺数为 *）。编辑时在格里输入：以 = 开头是公式，其余是文字；
 * 在信号、时间单元格上输入会把它改成文字单元格。
 * 底色（docs/ui/rpt-window.md 第 2、5 节）：运行时时段格用表头底色，缺数和出错的格用通讯中断
 * 色调的淡底；设计时时间、信号、公式格各一种淡底色（kindColor），时间、信号格另带小图标。
 * 设计时查询时段格（ISQUERYSHOW 打开时运行写起止时间的那一格）空着时用浅色字写「查询时段」。
 */
class ARP_REPORT_EXPORT ReportGridModel : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Mode { EditMode, RunMode };

    explicit ReportGridModel(QObject *parent = nullptr);

    void setDocument(ReportDocument *document);
    void setMode(Mode mode);
    Mode mode() const { return m_mode; }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole) override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;

    /* 文档内容或网格大小变了以后调用。 */
    void reload();
    void refresh();

    /* 设计时各类单元格的底色（时间、信号、公式），图例也用它；其他类为无效色。 */
    static QColor kindColor(int cellType);

signals:
    /* 用户在格里改了内容。 */
    void cellEdited(int row, int col);

private:
    QString designText(const ReportCell &cell) const;
    bool isQueryPlaceholder(const ReportCell &cell) const;

    ReportDocument *m_document;
    Mode m_mode;
};

} // namespace report
} // namespace arp

#endif
