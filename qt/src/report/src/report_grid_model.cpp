#include "arp/report/report_grid_model.h"

#include "arp/report/report_constants.h"

namespace arp {
namespace report {

ReportGridModel::ReportGridModel(QObject *parent)
    : QAbstractTableModel(parent)
    , m_document(0)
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
    if (parent.isValid() || m_document == 0) {
        return 0;
    }
    return m_document->rowCount();
}

int ReportGridModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid() || m_document == 0) {
        return 0;
    }
    return m_document->colCount();
}

QVariant ReportGridModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || m_document == 0) {
        return QVariant();
    }
    const ReportCell cell = m_document->cellAt(index.row(), index.column());
    if (role == Qt::DisplayRole || role == Qt::EditRole) {
        if (m_mode == RunMode) {
            return cell.runDisplay();
        }
        if (cell.cellType == kCellTypeFormula) {
            return cell.formula.isEmpty() ? cell.text : cell.formula;
        }
        if (cell.cellType == kCellTypeSignal && cell.text.isEmpty()) {
            return cell.signalName;
        }
        return cell.text;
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
    if (role != Qt::EditRole || m_mode != EditMode || m_document == 0) {
        return false;
    }
    ReportCell &cell = m_document->cellAt(index.row(), index.column());
    const QString text = value.toString();
    if (text.startsWith(QLatin1Char('='))) {
        cell.cellType = kCellTypeFormula;
        cell.formula = text;
    } else {
        if (cell.cellType == kCellTypeFormula) {
            cell.cellType = kCellTypeText;
            cell.formula.clear();
        }
        cell.text = text;
    }
    emit dataChanged(index, index);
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

void ReportGridModel::refresh()
{
    if (m_document == 0) {
        return;
    }
    emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
}

} // namespace report
} // namespace arp
