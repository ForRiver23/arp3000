#include "arp/report/report_grid_model.h"

#include "arp/report/report_constants.h"
#include "arp/report/report_period.h"
#include "arp/ui/icons.h"
#include "arp/ui/status_tone.h"

#include <QBrush>
#include <QDate>
#include <QGuiApplication>
#include <QPalette>

namespace arp {
namespace report {

ReportGridModel::ReportGridModel(QObject *parent)
    : QAbstractTableModel(parent)
    , m_document(nullptr)
    , m_mode(EditMode)
{
}

void ReportGridModel::setDocument(ReportDocument *document)
{
    beginResetModel();
    m_document = document;
    endResetModel();
}

void ReportGridModel::setMode(Mode mode)
{
    m_mode = mode;
    refresh();
}

int ReportGridModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid() || m_document == nullptr) {
        return 0;
    }
    return m_document->rowCount();
}

int ReportGridModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid() || m_document == nullptr) {
        return 0;
    }
    return m_document->colCount();
}

QString ReportGridModel::designText(const ReportCell &cell) const
{
    switch (cell.cellType) {
    case kCellTypeFormula:
        return cell.formula;
    case kCellTypeSignal: {
        const QString name = cell.signalName.isEmpty() ? tr("登记 %1").arg(cell.linkId) : cell.signalName;
        return tr("%1·%2").arg(name, valueTypeTitle(cell.valueType));
    }
    case kCellTypeTimeLabel: {
        /* 按今天所在的周期给出时段文字，让设计者看到这一格对应哪个时段。 */
        const QString label = ReportPeriod(m_document->reportType(), QDate::currentDate())
                                  .slotLabel(cell.offsetTime);
        return label.isEmpty() ? tr("时段 %1").arg(cell.offsetTime) : label;
    }
    default:
        return cell.text;
    }
}

QVariant ReportGridModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || m_document == nullptr) {
        return QVariant();
    }
    const ReportCell &cell = m_document->cellAt(index.row(), index.column());
    if (role == Qt::DisplayRole) {
        return m_mode == RunMode ? cell.runDisplay() : designText(cell);
    }
    if (role == Qt::EditRole) {
        /* 编辑器里显示可以直接改的原文；信号、时间单元格输入后变成文字，所以从空白开始。 */
        if (cell.cellType == kCellTypeFormula) {
            return cell.formula;
        }
        return cell.cellType == kCellTypeSignal || cell.cellType == kCellTypeTimeLabel ? QString() : cell.text;
    }
    if (role == Qt::ToolTipRole) {
        if (m_mode == RunMode) {
            return cell.runMessage.isEmpty() ? QVariant() : QVariant(cell.runMessage);
        }
        if (cell.cellType == kCellTypeSignal) {
            return tr("登记 %1，信号 %2，%3").arg(cell.linkId).arg(cell.signalId).arg(valueTypeTitle(cell.valueType));
        }
        return QVariant();
    }
    if (role == Qt::BackgroundRole) {
        if (m_mode == EditMode) {
            const QColor color = kindColor(cell.cellType);
            return color.isValid() ? QVariant(QBrush(color)) : QVariant();
        }
        // 缺数格用通讯中断同色调的淡底：都是「没有数」，与设计时公式格的提醒色分开。
        if (cell.missing || cell.hasError) {
            return QBrush(ui::StatusColors::background(QGuiApplication::palette(),
                                                       ui::StatusTone::CommBreak, true));
        }
        if (cell.cellType == kCellTypeTimeLabel) {
            return QBrush(QGuiApplication::palette().color(QPalette::Button));
        }
        return QVariant();
    }
    if (role == Qt::DecorationRole && m_mode == EditMode) {
        if (cell.cellType == kCellTypeTimeLabel) {
            return ui::Icons::icon(ui::IconKind::History);
        }
        if (cell.cellType == kCellTypeSignal) {
            return ui::Icons::icon(ui::IconKind::Monitor);
        }
        return QVariant();
    }
    if (role == Qt::TextAlignmentRole && m_mode == RunMode && cell.cellType == kCellTypeTimeLabel) {
        return QVariant(Qt::AlignCenter);
    }
    if (role == Qt::TextAlignmentRole && m_mode == RunMode
        && (cell.cellType == kCellTypeSignal || cell.cellType == kCellTypeFormula
            || cell.cellType == kCellTypeStaticNumber)) {
        return QVariant(Qt::AlignRight | Qt::AlignVCenter);
    }
    return QVariant();
}

QVariant ReportGridModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role != Qt::DisplayRole) {
        return QVariant();
    }
    if (orientation == Qt::Horizontal) {
        return ReportCell::colLetter(section);
    }
    return QString::number(section + 1);
}

bool ReportGridModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (role != Qt::EditRole || m_mode != EditMode || m_document == nullptr || !index.isValid()) {
        return false;
    }
    ReportCell &cell = m_document->cellAt(index.row(), index.column());
    const QString text = value.toString();
    const bool keepNumber = cell.cellType == kCellTypeStaticNumber && !text.startsWith(QLatin1Char('='));
    if (!keepNumber) {
        /* 换类型时清掉信号绑定等旧内容，只留编号，保存时按 UPDATE 处理。 */
        const int row = cell.row;
        const int col = cell.col;
        const qint64 cellId = cell.cellId;
        const int decimals = cell.decimalPlaces;
        cell = ReportCell();
        cell.row = row;
        cell.col = col;
        cell.cellId = cellId;
        cell.decimalPlaces = decimals;
    }
    if (text.startsWith(QLatin1Char('='))) {
        cell.cellType = kCellTypeFormula;
        cell.formula = text;
    } else {
        cell.text = text;
    }
    emit dataChanged(index, index);
    emit cellEdited(index.row(), index.column());
    return true;
}

Qt::ItemFlags ReportGridModel::flags(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    Qt::ItemFlags f = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
    if (m_mode == EditMode) {
        f |= Qt::ItemIsEditable;
    }
    return f;
}

QColor ReportGridModel::kindColor(int cellType)
{
    const QPalette palette = QGuiApplication::palette();
    switch (cellType) {
    case kCellTypeTimeLabel:
        return palette.color(QPalette::Button);
    case kCellTypeSignal:
        return ui::StatusColors::background(palette, ui::StatusTone::Maintenance, true);
    case kCellTypeFormula:
        return ui::StatusColors::background(palette, ui::StatusTone::LowAlarm, true);
    default:
        break;
    }
    return QColor();
}

void ReportGridModel::reload()
{
    beginResetModel();
    endResetModel();
}

void ReportGridModel::refresh()
{
    if (m_document == nullptr || rowCount() == 0 || columnCount() == 0) {
        return;
    }
    emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
}

} // namespace report
} // namespace arp
