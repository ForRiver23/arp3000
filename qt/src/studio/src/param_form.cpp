#include "arp/studio/param_form.h"

#include "arp/studio/record_buffer.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/metrics.h"
#include "arp/ui/widgets.h"
#include "studio_ui.h"

#include <QAbstractItemView>
#include <QAbstractTableModel>
#include <QApplication>
#include <QComboBox>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QPointer>
#include <QStyle>
#include <QStyleOptionComboBox>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QUndoStack>
#include <QVBoxLayout>

#include <functional>

namespace arp {
namespace studio {

class ParamFormModel : public QAbstractTableModel {
public:
    enum Column { ColumnName, ColumnValue, ColumnCount };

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
                return item.unit.isEmpty() ? item.label
                                           : StudioUi::tr("%1（%2）").arg(item.label, item.unit);
            case ColumnValue:
                return displayText(item, m_buffer->store(), rawValue(index.row()));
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
        // 单位和取值范围不单占列，悬停在取值格上可看规则提示，保存时统一校验提示。
        if (role == Qt::ToolTipRole && index.column() == ColumnValue) {
            QStringList tips;
            if (!item.unit.isEmpty()) {
                tips.append(StudioUi::tr("单位：%1").arg(item.unit));
            }
            const QString range = rangeText(item, column);
            if (!range.isEmpty()) {
                tips.append(range);
            }
            return tips.join(QStringLiteral("；"));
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
            m_specs.at(index.row()).kind != ParamKind::ReadOnly &&
            !m_specs.at(index.row()).readOnly) {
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

/* 下拉列表收起时通知代理关闭临时编辑器，避免点空白处取消后焦点框留在格内。 */
class ParamComboBox : public QComboBox {
public:
    explicit ParamComboBox(QWidget *parent) : QComboBox(parent), m_closed(false) {}

    void setPopupHiddenHandler(const std::function<void()> &handler) { m_onPopupHidden = handler; }
    void markClosed() { m_closed = true; }

    void hidePopup() override {
        QComboBox::hidePopup();
        if (!m_closed && m_onPopupHidden) {
            QPointer<ParamComboBox> self(this);
            std::function<void()> handler = m_onPopupHidden;
            QTimer::singleShot(0, this, [self, handler]() {
                if (!self.isNull() && !self->m_closed) {
                    self->m_closed = true;
                    handler();
                }
            });
        }
    }

private:
    std::function<void()> m_onPopupHidden;
    bool m_closed;
};

/* 选项类参数始终按原生下拉框外观绘制，单击即展开选择；其余用行编辑框。 */
class ParamDelegate : public QStyledItemDelegate {
public:
    ParamDelegate(ParamFormModel *model, QObject *parent)
        : QStyledItemDelegate(parent), m_model(model) {}

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override {
        if (!isChoice(index)) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QWidget *widget = opt.widget;
        QStyle *style = widget != nullptr ? widget->style() : QApplication::style();

        painter->save();
        style->drawPrimitive(QStyle::PE_PanelItemViewItem, &opt, painter, widget);

        QStyleOptionComboBox combo;
        combo.rect = opt.rect.adjusted(1, 1, -1, -1);
        combo.palette = opt.palette;
        combo.fontMetrics = opt.fontMetrics;
        combo.editable = false;
        combo.frame = true;
        combo.subControls = QStyle::SC_All;
        combo.activeSubControls = QStyle::SC_None;
        const bool editable = (index.flags() & Qt::ItemIsEditable) != 0;
        combo.state = editable ? (QStyle::State_Enabled | QStyle::State_Raised) : QStyle::State_None;
        if (opt.state & QStyle::State_Active) {
            combo.state |= QStyle::State_Active;
        }
        if (editable && (opt.state & QStyle::State_MouseOver)) {
            combo.state |= QStyle::State_MouseOver;
            combo.activeSubControls = QStyle::SC_ComboBoxArrow;
        }
        if (editable && (opt.state & QStyle::State_HasFocus)) {
            combo.state |= QStyle::State_HasFocus;
        }
        const QRect editRect =
            style->subControlRect(QStyle::CC_ComboBox, &combo, QStyle::SC_ComboBoxEditField, widget);
        combo.currentText =
            opt.fontMetrics.elidedText(opt.text, Qt::ElideRight, qMax(0, editRect.width()));

        painter->setFont(opt.font);
        style->drawComplexControl(QStyle::CC_ComboBox, &combo, painter, widget);
        style->drawControl(QStyle::CE_ComboBoxLabel, &combo, painter, widget);
        painter->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        const QSize base = QStyledItemDelegate::sizeHint(option, index);
        if (!isChoice(index)) {
            return base;
        }
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QWidget *widget = opt.widget;
        QStyle *style = widget != nullptr ? widget->style() : QApplication::style();
        QStyleOptionComboBox combo;
        combo.palette = opt.palette;
        combo.fontMetrics = opt.fontMetrics;
        combo.editable = false;
        combo.frame = true;
        const QSize textSize(opt.fontMetrics.horizontalAdvance(opt.text) + 8,
                             opt.fontMetrics.height());
        const QSize boxSize =
            style->sizeFromContents(QStyle::CT_ComboBox, &combo, textSize, widget) + QSize(2, 2);
        return QSize(qMax(base.width(), boxSize.width()), qMax(base.height(), boxSize.height()));
    }

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
                          const QModelIndex &index) const override {
        if (!isChoice(index)) {
            return QStyledItemDelegate::createEditor(parent, option, index);
        }
        const ParamSpec &spec = m_model->spec(index.row());
        ParamComboBox *box = new ParamComboBox(parent);
        const QVector<ParamChoice> choices = choicesOf(spec, m_model->buffer()->store());
        int widest = 0;
        const QFontMetrics fm(box->font());
        for (int i = 0; i < choices.size(); ++i) {
            box->addItem(choices.at(i).text, choices.at(i).value);
            widest = qMax(widest, fm.horizontalAdvance(choices.at(i).text));
        }
        if (box->view() != nullptr && widest > 0) {
            const int scrollW = box->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, box);
            box->view()->setMinimumWidth(widest + scrollW + fm.averageCharWidth() * 3);
        }
        ParamDelegate *self = const_cast<ParamDelegate *>(this);
        connect(box, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), self,
                [self, box](int) {
                    box->markClosed();
                    emit self->commitData(box);
                    emit self->closeEditor(box);
                });
        box->setPopupHiddenHandler([self, box]() { emit self->closeEditor(box); });
        QPointer<ParamComboBox> guard(box);
        QTimer::singleShot(0, box, [guard]() {
            if (!guard.isNull() && guard->isVisible()) {
                guard->showPopup();
            }
        });
        return box;
    }

    void updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option,
                              const QModelIndex &index) const override {
        if (isChoice(index)) {
            editor->setGeometry(option.rect.adjusted(1, 1, -1, -1));
            return;
        }
        QStyledItemDelegate::updateEditorGeometry(editor, option, index);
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
    bool isChoice(const QModelIndex &index) const {
        return index.isValid() && index.column() == ParamFormModel::ColumnValue &&
               index.row() >= 0 && index.row() < m_model->rowCount() &&
               m_model->spec(index.row()).kind == ParamKind::Choice;
    }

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
    m_view->setMouseTracking(true);
    // 行高要放得下格内绘制的下拉框和展开时的 QComboBox。
    QStyleOptionComboBox comboOption;
    comboOption.fontMetrics = m_view->fontMetrics();
    comboOption.editable = false;
    comboOption.frame = true;
    const int comboHeight =
        m_view->style()
            ->sizeFromContents(QStyle::CT_ComboBox, &comboOption,
                               QSize(0, m_view->fontMetrics().height()), m_view)
            .height() +
        2;
    m_view->verticalHeader()->setDefaultSectionSize(
        qMax(arp::ui::Metrics::rowHeight(m_view->fontMetrics()), comboHeight));
    connect(m_view, &QAbstractItemView::clicked, this, [this](const QModelIndex &index) {
        if (index.column() == ParamFormModel::ColumnValue &&
            index.row() >= 0 && index.row() < m_model->rowCount() &&
            m_model->spec(index.row()).kind == ParamKind::Choice &&
            (index.flags() & Qt::ItemIsEditable) != 0) {
            m_view->edit(index);
        }
    });
    // 列宽按内容，表格右边多出来的宽度留空：名称随内容展开，取值列至少留 16 个字宽。
    QHeaderView *header = m_view->horizontalHeader();
    header->setStretchLastSection(false);
    header->setSectionResizeMode(ParamFormModel::ColumnName, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(ParamFormModel::ColumnValue, QHeaderView::Interactive);
    fitColumns();
    connect(m_model, &QAbstractItemModel::dataChanged, this, [this]() { fitColumns(); });
    connect(m_model, &QAbstractItemModel::modelReset, this, [this]() { fitColumns(); });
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

void ParamForm::fitColumns() {
    arp::ui::DataTable::fitColumns(m_view, 10, 48);
    // 取值列至少 28 个字宽：下拉名称、IP 地址和长路径都能完整展开，右侧留白更均衡。
    QHeaderView *header = m_view->horizontalHeader();
    const int least = fontMetrics().averageCharWidth() * 28;
    if (header->sectionSize(ParamFormModel::ColumnValue) < least) {
        header->resizeSection(ParamFormModel::ColumnValue, least);
    }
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
        if (spec.kind == ParamKind::ReadOnly || spec.readOnly) {
            continue;
        }
        const QString reason = checkParam(spec, m_buffer->table(), m_model->rawValue(r));
        if (!reason.isEmpty()) {
            result.append(spec.column + QStringLiteral(": ") + reason);
        }
    }
    return result;
}

QList<QPair<QString, QString> > ParamForm::currentFieldDetails() const {
    QList<QPair<QString, QString> > rows;
    if (m_model->rowCount() == 0) {
        return rows;
    }
    int row = m_view->currentIndex().isValid() ? m_view->currentIndex().row() : 0;
    if (row < 0 || row >= m_model->rowCount()) {
        row = 0;
    }
    const ParamSpec &item = m_model->spec(row);
    const TableDef *def = m_buffer->definition();
    const ColumnDef *column =
        def == nullptr ? nullptr : &def->columns.at(m_model->tableColumn(row));
    rows.append(qMakePair(StudioUi::tr("参数名称"), item.label));
    rows.append(qMakePair(StudioUi::tr("数据库列"), item.column));
    const QString shown = displayText(item, m_buffer->store(), m_model->rawValue(row));
    rows.append(qMakePair(StudioUi::tr("当前取值"),
                          shown.isEmpty() ? StudioUi::tr("（空）") : shown));
    if (!item.unit.isEmpty()) {
        rows.append(qMakePair(StudioUi::tr("单位"), item.unit));
    }
    const QString range = rangeText(item, column);
    if (!range.isEmpty()) {
        rows.append(qMakePair(StudioUi::tr("取值范围"), range));
    }
    if (!item.note.isEmpty()) {
        rows.append(qMakePair(StudioUi::tr("说明"), item.note));
    }
    const bool ro = item.kind == ParamKind::ReadOnly || item.readOnly;
    rows.append(qMakePair(StudioUi::tr("编辑属性"),
                          ro ? StudioUi::tr("只读") : StudioUi::tr("可编辑")));
    return rows;
}

void ParamForm::refreshNotice() {
    m_notice->setVisible(m_buffer->count() == 0);
    m_notice->setText(StudioUi::tr("库里还没有这一行参数。用「新建」建一行后再填写。"));
    m_model->refreshValues();
}

}  // namespace studio
}  // namespace arp
