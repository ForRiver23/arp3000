#include "arp/studio/param_form.h"

#include "arp/studio/record_buffer.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/metrics.h"
#include "arp/ui/widgets.h"
#include "studio_ui.h"

#include <QAbstractTableModel>
#include <QComboBox>
#include <QEvent>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QPalette>
#include <QStyledItemDelegate>
#include <QUndoStack>
#include <QVBoxLayout>

namespace arp {
namespace studio {

class ParamFormModel : public QAbstractTableModel {
public:
    enum Column { ColumnName, ColumnValue, ColumnUnit, ColumnRange, ColumnCount };

    ParamFormModel(RecordBuffer *buffer, const QVector<ParamSpec> &specs, QUndoStack *undo,
                   QObject *parent)
        : QAbstractTableModel(parent), m_buffer(buffer), m_undo(undo), m_editable(false) {
        const TableDef *def = buffer->definition();
        for (int i = 0; def != nullptr && i < specs.size(); ++i) {
            const int column = def->indexOf(specs.at(i).column);
            if (column >= 0) {
                m_specs.append(specs.at(i));
                m_columns.append(column);
            }
        }
    }

    const ParamSpec &spec(int row) const { return m_specs.at(row); }
    bool hasUnits() const {
        for (int i = 0; i < m_specs.size(); ++i) {
            if (!m_specs.at(i).unit.isEmpty()) {
                return true;
            }
        }
        return false;
    }
    int tableColumn(int row) const { return m_columns.at(row); }
    int rowOfColumn(int column) const { return m_columns.indexOf(column); }
    RecordBuffer *buffer() const { return m_buffer; }

    void setEditable(bool editable) {
        beginResetModel();
        m_editable = editable;
        endResetModel();
    }

    void refreshValues() {
        if (!m_specs.isEmpty()) {
            emit dataChanged(index(0, ColumnValue), index(m_specs.size() - 1, ColumnValue));
        }
    }

    QString rawValue(int row) const {
        return m_buffer->count() == 0 ? QString() : m_buffer->value(0, m_columns.at(row));
    }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : m_specs.size();
    }
    int columnCount(const QModelIndex &parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : int(ColumnCount);
    }

    QVariant data(const QModelIndex &index, int role) const override {
        if (!index.isValid() || index.row() >= m_specs.size()) {
            return QVariant();
        }
        const ParamSpec &item = m_specs.at(index.row());
        const TableDef *def = m_buffer->definition();
        const ColumnDef *column = def == nullptr ? nullptr : &def->columns.at(m_columns.at(index.row()));
        if (role == Qt::DisplayRole) {
            switch (index.column()) {
            case ColumnName:
                return item.label;
            case ColumnValue:
                return displayText(item, m_buffer->store(), rawValue(index.row()));
            case ColumnUnit:
                return item.unit;
            case ColumnRange:
                return rangeText(item, column);
            default:
                return QVariant();
            }
        }
        if (role == Qt::EditRole && index.column() == ColumnValue) {
            return rawValue(index.row());
        }
        if (role == Qt::ToolTipRole && index.column() == ColumnName) {
            return item.column;
        }
        // 选项多的取值范围在窄屏上会被截短，悬停给出全文。
        if (role == Qt::ToolTipRole && index.column() == ColumnRange) {
            return rangeText(item, column);
        }
        // 单位和取值范围是说明，用弱化色，让眼睛落在名称和取值上。
        if (role == Qt::ForegroundRole &&
            (index.column() == ColumnUnit || index.column() == ColumnRange)) {
            return QGuiApplication::palette().color(QPalette::PlaceholderText);
        }
        if (role == Qt::FontRole && index.column() == ColumnValue && m_buffer->count() > 0 &&
            m_buffer->cellChanged(0, m_columns.at(index.row()))) {
            QFont font;
            font.setBold(true);
            return font;
        }
        return QVariant();
    }

    bool setData(const QModelIndex &index, const QVariant &value, int role) override {
        if (role != Qt::EditRole || !(flags(index) & Qt::ItemIsEditable)) {
            return false;
        }
        const QString text = value.toString().trimmed();
        if (text == rawValue(index.row())) {
            return false;
        }
        m_undo->push(RecordBuffer::makeSetCell(m_buffer, 0, m_columns.at(index.row()), text));
        return true;
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
            return QVariant();
        }
        switch (section) {
        case ColumnName:
            return StudioUi::tr("名称");
        case ColumnValue:
            return StudioUi::tr("取值");
        case ColumnUnit:
            return StudioUi::tr("单位");
        case ColumnRange:
            return StudioUi::tr("取值范围");
        default:
            return QVariant();
        }
    }

    Qt::ItemFlags flags(const QModelIndex &index) const override {
        if (!index.isValid()) {
            return Qt::NoItemFlags;
        }
        Qt::ItemFlags result = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        if (m_editable && index.column() == ColumnValue && m_buffer->count() > 0 &&
            m_specs.at(index.row()).kind != ParamKind::ReadOnly) {
            result |= Qt::ItemIsEditable;
        }
        return result;
    }

private:
    RecordBuffer *m_buffer;
    QUndoStack *m_undo;
    QVector<ParamSpec> m_specs;
    QVector<int> m_columns;
    bool m_editable;
};

namespace {

/* 选项类参数用下拉框编辑，其余用行编辑框。 */
class ParamDelegate : public QStyledItemDelegate {
public:
    ParamDelegate(ParamFormModel *model, QObject *parent)
        : QStyledItemDelegate(parent), m_model(model) {}

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
                          const QModelIndex &index) const override {
        const ParamSpec &spec = m_model->spec(index.row());
        if (spec.kind != ParamKind::Choice) {
            return QStyledItemDelegate::createEditor(parent, option, index);
        }
        QComboBox *box = new QComboBox(parent);
        const QVector<ParamChoice> choices = choicesOf(spec, m_model->buffer()->store());
        for (int i = 0; i < choices.size(); ++i) {
            box->addItem(choices.at(i).text, choices.at(i).value);
        }
        return box;
    }

    void setEditorData(QWidget *editor, const QModelIndex &index) const override {
        QComboBox *box = qobject_cast<QComboBox *>(editor);
        if (box == nullptr) {
            QStyledItemDelegate::setEditorData(editor, index);
            return;
        }
        const QString value = index.data(Qt::EditRole).toString();
        for (int i = 0; i < box->count(); ++i) {
            if (sameKey(box->itemData(i).toString(), value)) {
                box->setCurrentIndex(i);
                return;
            }
        }
        box->setCurrentIndex(-1);
    }

    void setModelData(QWidget *editor, QAbstractItemModel *model,
                      const QModelIndex &index) const override {
        QComboBox *box = qobject_cast<QComboBox *>(editor);
        if (box == nullptr) {
            QStyledItemDelegate::setModelData(editor, model, index);
            return;
        }
        if (box->currentIndex() >= 0) {
            model->setData(index, box->currentData(), Qt::EditRole);
        }
    }

private:
    ParamFormModel *m_model;
};

}  // namespace

ParamForm::ParamForm(RecordBuffer *buffer, const QVector<ParamSpec> &specs, QUndoStack *undo,
                     QWidget *parent)
    : QWidget(parent),
      m_buffer(buffer),
      m_model(new ParamFormModel(buffer, specs, undo, this)),
      m_view(new arp::ui::DataTable(this)),
      m_notice(new QLabel(this)) {
    setObjectName(QStringLiteral("form.") + buffer->table());
    m_view->setObjectName(QStringLiteral("formGrid.") + buffer->table());
    m_view->setModel(m_model);
    m_view->setItemDelegateForColumn(ParamFormModel::ColumnValue, new ParamDelegate(m_model, this));
    m_view->setSelectionBehavior(QAbstractItemView::SelectRows);
    // 取值一列占余下的宽度，长文本参数编辑时也宽；整张表都没有单位时不留空的单位列；
    // 取值范围按内容量宽，选项很多时封顶，悬停看全文。
    QHeaderView *header = m_view->horizontalHeader();
    header->setStretchLastSection(false);
    header->setSectionResizeMode(ParamFormModel::ColumnName, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(ParamFormModel::ColumnValue, QHeaderView::Stretch);
    header->setSectionResizeMode(ParamFormModel::ColumnUnit, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(ParamFormModel::ColumnRange, QHeaderView::Interactive);
    m_view->setColumnHidden(ParamFormModel::ColumnUnit, !m_model->hasUnits());
    fitColumns();
    m_view->installEventFilter(this);
    m_notice->setWordWrap(true);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(arp::ui::Metrics::gap(), arp::ui::Metrics::gap(),
                             arp::ui::Metrics::gap(), arp::ui::Metrics::gap());
    root->setSpacing(arp::ui::Metrics::gap());
    root->addWidget(m_notice);
    root->addWidget(m_view, 1);

    connect(buffer, &RecordBuffer::cellUpdated, m_model, [this](int, int) { m_model->refreshValues(); });
    connect(buffer, &RecordBuffer::reloaded, this, &ParamForm::refreshNotice);
    connect(buffer, &RecordBuffer::inserted, this, &ParamForm::refreshNotice);
    connect(buffer, &RecordBuffer::removed, this, &ParamForm::refreshNotice);
    refreshNotice();
    setEditable(false);
}

bool ParamForm::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_view && event->type() == QEvent::Resize) {
        fitColumns();
    }
    return QWidget::eventFilter(watched, event);
}

void ParamForm::fitColumns() {
    QHeaderView *header = m_view->horizontalHeader();
    const QAbstractItemView *items = m_view;
    const int chars = fontMetrics().averageCharWidth();
    const int rangeWant = qMin(qMax(items->sizeHintForColumn(ParamFormModel::ColumnRange),
                                    header->sectionSizeHint(ParamFormModel::ColumnRange)),
                               chars * 40);
    const int valueNeed = qMax(items->sizeHintForColumn(ParamFormModel::ColumnValue),
                               header->sectionSizeHint(ParamFormModel::ColumnValue));
    int others = header->sectionSize(ParamFormModel::ColumnName);
    if (!m_view->isColumnHidden(ParamFormModel::ColumnUnit)) {
        others += header->sectionSize(ParamFormModel::ColumnUnit);
    }
    const int spare = m_view->viewport()->width() - others - valueNeed;
    header->resizeSection(ParamFormModel::ColumnRange, qMax(chars * 8, qMin(rangeWant, spare)));
}

RecordBuffer *ParamForm::buffer() const {
    return m_buffer;
}

QTableView *ParamForm::view() const {
    return m_view;
}

void ParamForm::setEditable(bool editable) {
    m_model->setEditable(editable);
    m_view->setEditTriggers(editable ? QAbstractItemView::DoubleClicked |
                                           QAbstractItemView::EditKeyPressed |
                                           QAbstractItemView::SelectedClicked
                                     : QAbstractItemView::NoEditTriggers);
}

bool ParamForm::focusColumn(const QString &column) {
    const TableDef *def = m_buffer->definition();
    const int row = def == nullptr ? -1 : m_model->rowOfColumn(def->indexOf(column));
    if (row < 0) {
        return false;
    }
    const QModelIndex index = m_model->index(row, ParamFormModel::ColumnValue);
    m_view->setCurrentIndex(index);
    m_view->scrollTo(index);
    return true;
}

QStringList ParamForm::problems() const {
    QStringList result;
    if (m_buffer->count() == 0) {
        return result;
    }
    for (int r = 0; r < m_model->rowCount(); ++r) {
        const ParamSpec &spec = m_model->spec(r);
        if (spec.kind == ParamKind::ReadOnly) {
            continue;
        }
        const QString reason = checkParam(spec, m_buffer->table(), m_model->rawValue(r));
        if (!reason.isEmpty()) {
            result.append(spec.column + QStringLiteral(": ") + reason);
        }
    }
    return result;
}

void ParamForm::refreshNotice() {
    m_notice->setVisible(m_buffer->count() == 0);
    m_notice->setText(StudioUi::tr("库里还没有这一行参数。用「新建」建一行后再填写。"));
    m_model->refreshValues();
}

}  // namespace studio
}  // namespace arp
