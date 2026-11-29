#include "arp/report/report_grid_model.h"

#include "arp/report/report_constants.h"
#include "arp/report/report_period.h"
#include "arp/ui/icons.h"
#include "arp/ui/status_tone.h"

#include <QBrush>
#include <QDate>
#include <QFont>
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
    case kCellTypeSignal:
        return signalCellLabel(cell);
    case kCellTypeTimeLabel: {
        const QString label = ReportPeriod(m_document->reportType(), QDate::currentDate())
                                  .slotLabel(cell.offsetTime);
        return label.isEmpty() ? tr("时段 %1").arg(cell.offsetTime) : label;
    }
    default:
        return cell.text;
    }
}

bool ReportGridModel::isQueryPlaceholder(const ReportCell &cell) const
{
    const QPoint query = m_document->queryRangeCell();
    return m_mode == EditMode && m_document->showQueryRange() && cell.row == query.y()
           && cell.col == query.x() && cell.isBlank();
}

QVariant ReportGridModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || m_document == nullptr) {
        return QVariant();
    }
    const ReportCell &cell = m_document->cellAt(index.row(), index.column());
    if (role == Qt::DisplayRole) {
        if (isQueryPlaceholder(cell)) {
            return tr("查询时段");
        }
        return m_mode == RunMode ? cell.runDisplay() : designText(cell);
    }
    if (role == Qt::ForegroundRole && isQueryPlaceholder(cell)) {
        return QBrush(
            QGuiApplication::palette().color(QPalette::Active, QPalette::PlaceholderText));
    }
    if (role == Qt::EditRole) {
        if (cell.cellType == kCellTypeFormula) {
            return cell.formula;
        }
        return cell.cellType == kCellTypeSignal || cell.cellType == kCellTypeTimeLabel ? QString() : cell.text;
    }
    if (role == Qt::ToolTipRole) {
        if (m_mode == RunMode) {
            return cell.runMessage.isEmpty() ? QVariant() : QVariant(cell.runMessage);
        }
        if (isQueryPlaceholder(cell)) {
            return tr("运行时在这一格写查询的起止时间");
        }
        if (cell.cellType == kCellTypeSignal) {
            const QString kind = isStatCellType(cell.statType) ? statTypeTitle(cell.statType)
                                                               : valueTypeTitle(cell.valueType);
            QString tip = tr("登记 %1，信号 %2，%3").arg(cell.linkId).arg(cell.signalId).arg(kind);
            if (isStatCellType(cell.statType) && statTypeNeedsOffset(cell.statType)) {
                tip += tr("，偏移 %1").arg(cell.offsetTime);
            }
            if (isStatCellType(cell.statType) && statTypeUsesUpLow(cell.statType)) {
                tip += tr("，下限 %1 / 上限 %2").arg(cell.lowLimit).arg(cell.upLimit);
            }
            return tip;
        }
        return QVariant();
    }
    if (role == Qt::FontRole && (cell.bold || cell.italic || cell.underline || cell.fontSize > 0)) {
        QFont font = QGuiApplication::font();
        font.setBold(cell.bold);
        font.setItalic(cell.italic);
        font.setUnderline(cell.underline);
        if (cell.fontSize > 0) {
            font.setPointSize(cell.fontSize);
        }
        return font;
    }
    if (role == Qt::BackgroundRole) {
        if (m_mode == EditMode) {
            const QColor color = kindColor(cell.cellType);
            return color.isValid() ? QVariant(QBrush(color)) : QVariant();
        }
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
    if (role == Qt::TextAlignmentRole) {
        if (cell.hAlign != 0 || cell.vAlign != 0) {
            int align = 0;
            align |= cell.hAlign == 1 ? Qt::AlignLeft
                   : cell.hAlign == 2 ? Qt::AlignHCenter
                   : cell.hAlign == 3 ? Qt::AlignRight : Qt::AlignLeft;
            align |= cell.vAlign == 1 ? Qt::AlignTop
                   : cell.vAlign == 3 ? Qt::AlignBottom : Qt::AlignVCenter;
            return QVariant(align);
        }
        if (m_mode == RunMode && cell.cellType == kCellTypeTimeLabel) {
            return QVariant(Qt::AlignCenter);
        }
        if (m_mode == RunMode && cell.hasRunText) {
            return QVariant(Qt::AlignCenter);
        }
        if (m_mode == RunMode
            && (cell.cellType == kCellTypeSignal || cell.cellType == kCellTypeFormula
                || cell.cellType == kCellTypeStaticNumber)) {
            return QVariant(Qt::AlignRight | Qt::AlignVCenter);
        }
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
        const int row = cell.row;
        const int col = cell.col;
        const qint64 cellId = cell.cellId;
        const int decimals = cell.decimalPlaces;
        const bool bold = cell.bold;
        const bool italic = cell.italic;
        const bool underline = cell.underline;
        const int hAlign = cell.hAlign;
        const int vAlign = cell.vAlign;
        const int fontSize = cell.fontSize;
        cell = ReportCell();
        cell.row = row;
        cell.col = col;
        cell.cellId = cellId;
        cell.decimalPlaces = decimals;
        cell.bold = bold;
        cell.italic = italic;
        cell.underline = underline;
        cell.hAlign = hAlign;
        cell.vAlign = vAlign;
        cell.fontSize = fontSize;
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
