#include "table_config_panel.h"

#include "arp/ui/metrics.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"
#include "color_swatch.h"
#include "signal_picker.h"
#include "store_point_catalog.h"

#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace arp {
namespace canvas {

namespace {

QString trTable(const char *text) {
    return QCoreApplication::translate("arp::canvas::TableConfigPanel", text);
}

// 列表的列。
enum ColumnColumn { ColRole = 0, ColTitle, ColRatio, ColumnColumnCount };
// 行表的列。
enum RowColumn { RowName = 0, RowUnit, RowSignal, RowColumnCount };

// 表头两种颜色在 m_colors 里的次序。
enum TableColorSlot { HeaderBackground = 0, HeaderText };

const int kMaxRatio = 20;

QColor *tableColor(TableStyle *style, int which) {
    return which == HeaderBackground ? &style->headerBackground : &style->headerText;
}

QString tableColorTitle(int which) {
    return which == HeaderBackground ? trTable("表头底色") : trTable("表头文字");
}

QPushButton *addButton(QHBoxLayout *line, const QString &text, const QString &name,
                       QWidget *parent) {
    QPushButton *button = new QPushButton(text, parent);
    button->setObjectName(name);
    line->addWidget(button);
    return button;
}

}  // namespace

TableConfigPanel::TableConfigPanel(const arp::studio::StudioStore *store,
                                   const StorePointCatalog *catalog, QWidget *parent)
    : QWidget(parent), m_store(store), m_catalog(catalog), m_filling(false) {
    setObjectName(QStringLiteral("table.config"));
    const int gap = arp::ui::Metrics::gap();
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    layout->setSpacing(gap * 2);
    buildTableGroup(this);
    buildColumnGroup(this);
    buildRowGroup(this);
}

void TableConfigPanel::buildTableGroup(QWidget *page) {
    QGroupBox *group = new QGroupBox(trTable("表格"), page);
    QGridLayout *grid = new QGridLayout(group);
    m_type = new QLabel(group);
    m_type->setObjectName(QStringLiteral("table.type"));
    m_rowCount = new QSpinBox(group);
    m_rowCount->setObjectName(QStringLiteral("table.rowCount"));
    m_rowCount->setRange(kTableMinRows, kTableMaxRows);
    m_rowCount->setKeyboardTracking(false);
    m_font = new QSpinBox(group);
    m_font->setObjectName(QStringLiteral("table.font"));
    m_font->setRange(0, 48);
    m_font->setSpecialValueText(trTable("缺省"));
    m_font->setKeyboardTracking(false);
    grid->addWidget(new QLabel(trTable("表格类型"), group), 0, 0);
    grid->addWidget(m_type, 0, 1);
    grid->addWidget(new QLabel(trTable("行数"), group), 0, 2);
    grid->addWidget(m_rowCount, 0, 3);
    grid->addWidget(new QLabel(trTable("字号"), group), 1, 0);
    grid->addWidget(m_font, 1, 1);
    for (int i = 0; i < 2; ++i) {
        m_colors[i] = new QToolButton(group);
        m_colors[i]->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        m_colors[i]->setObjectName(QStringLiteral("table.color%1").arg(i));
        grid->addWidget(new QLabel(tableColorTitle(i), group), 2, i * 2);
        grid->addWidget(m_colors[i], 2, i * 2 + 1);
        connect(m_colors[i], &QToolButton::clicked, this, [this, i]() { pickColor(i); });
    }
    QPushButton *reset = new QPushButton(trTable("恢复缺省颜色"), group);
    reset->setObjectName(QStringLiteral("table.resetColors"));
    grid->addWidget(reset, 1, 3);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 1);
    connect(reset, &QPushButton::clicked, this, [this]() {
        m_style = tableStyle();
        m_style.headerBackground = QColor();
        m_style.headerText = QColor();
        showColors();
        emit edited();
    });
    connect(m_rowCount, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), this,
            [this](int count) {
                if (m_filling) {
                    return;
                }
                m_style = tableStyle();
                resizeTableRows(&m_style, count);
                fillRows();
                emit edited();
            });
    connect(m_font, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), this,
            [this](int) {
                if (!m_filling) {
                    emit edited();
                }
            });
    page->layout()->addWidget(group);
}

void TableConfigPanel::buildColumnGroup(QWidget *page) {
    QGroupBox *group = new QGroupBox(trTable("列"), page);
    QVBoxLayout *box = new QVBoxLayout(group);
    m_columns = new QTableWidget(0, ColumnColumnCount, group);
    m_columns->setObjectName(QStringLiteral("table.columns"));
    m_columns->setHorizontalHeaderLabels(QStringList() << trTable("显示内容") << trTable("表头文字")
                                                       << trTable("宽度比例"));
    m_columns->horizontalHeader()->setStretchLastSection(false);
    m_columns->horizontalHeader()->setSectionResizeMode(ColTitle, QHeaderView::Stretch);
    m_columns->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_columns->setSelectionMode(QAbstractItemView::SingleSelection);
    box->addWidget(m_columns, 1);
    QHBoxLayout *line = new QHBoxLayout;
    QPushButton *add = addButton(line, trTable("加列"), QStringLiteral("table.addColumn"), group);
    QPushButton *remove =
        addButton(line, trTable("删列"), QStringLiteral("table.removeColumn"), group);
    QPushButton *up = addButton(line, trTable("左移"), QStringLiteral("table.columnUp"), group);
    QPushButton *down = addButton(line, trTable("右移"), QStringLiteral("table.columnDown"), group);
    line->addStretch(1);
    box->addLayout(line);
    connect(add, &QPushButton::clicked, this, [this]() {
        // 新加的列取这类表格里还没放的第一种内容；都放了就再放一列信号点描述。
        const QList<TableColumnRole> roles = tableColumnRoles(m_style.type);
        TableColumnRole role = TableColumnRole::Description;
        const TableStyle now = tableStyle();
        for (int i = 0; i < roles.size(); ++i) {
            if (!tableHasColumn(now, roles.at(i))) {
                role = roles.at(i);
                break;
            }
        }
        addColumn(role);
    });
    connect(remove, &QPushButton::clicked, this,
            [this]() { removeColumn(currentRow(m_columns)); });
    connect(up, &QPushButton::clicked, this, [this]() {
        const int row = currentRow(m_columns);
        moveColumn(row, row - 1);
    });
    connect(down, &QPushButton::clicked, this, [this]() {
        const int row = currentRow(m_columns);
        moveColumn(row, row + 1);
    });
    connect(m_columns, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *) {
        if (!m_filling) {
            emit edited();
        }
    });
    page->layout()->addWidget(group);
}

void TableConfigPanel::buildRowGroup(QWidget *page) {
    QGroupBox *group = new QGroupBox(trTable("行"), page);
    QVBoxLayout *box = new QVBoxLayout(group);
    m_rows = new QTableWidget(0, RowColumnCount, group);
    m_rows->setObjectName(QStringLiteral("table.rows"));
    m_rows->setHorizontalHeaderLabels(QStringList() << trTable("信号点描述") << trTable("单位")
                                                    << trTable("关联信号"));
    m_rows->horizontalHeader()->setSectionResizeMode(RowName, QHeaderView::Stretch);
    m_rows->horizontalHeader()->setSectionResizeMode(RowSignal, QHeaderView::Stretch);
    m_rows->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_rows->setSelectionMode(QAbstractItemView::SingleSelection);
    box->addWidget(m_rows, 1);
    QHBoxLayout *line = new QHBoxLayout;
    QPushButton *pick =
        addButton(line, trTable("选择信号…"), QStringLiteral("table.pickSignal"), group);
    QPushButton *up = addButton(line, trTable("上移"), QStringLiteral("table.rowUp"), group);
    QPushButton *down = addButton(line, trTable("下移"), QStringLiteral("table.rowDown"), group);
    QPushButton *remove =
        addButton(line, trTable("删除"), QStringLiteral("table.removeRow"), group);
    line->addStretch(1);
    box->addLayout(line);
    arp::ui::WrapLabel *note = new arp::ui::WrapLabel(
        trTable("也可以从信号页把信号拖到画面上的表格里，按拖的次序排在后面。"
                "信号点描述和单位按点表自动填入，可以改；清空后按点表显示。"
                "行排满后要先加大行数。"),
        group);
    arp::ui::TextRoles::apply(note, arp::ui::TextRole::Hint);
    box->addWidget(note);
    connect(pick, &QPushButton::clicked, this, &TableConfigPanel::pickSignal);
    connect(up, &QPushButton::clicked, this, [this]() {
        const int row = currentRow(m_rows);
        moveRow(row, row - 1);
    });
    connect(down, &QPushButton::clicked, this, [this]() {
        const int row = currentRow(m_rows);
        moveRow(row, row + 1);
    });
    connect(remove, &QPushButton::clicked, this, [this]() { removeRow(currentRow(m_rows)); });
    connect(m_rows, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *) {
        if (!m_filling) {
            emit edited();
        }
    });
    static_cast<QVBoxLayout *>(page->layout())->addWidget(group, 1);
}

void TableConfigPanel::setTableStyle(const TableStyle &style) {
    m_filling = true;
    m_style = style;
    if (m_style.columns.isEmpty()) {
        m_style.columns = defaultTableColumns(m_style.type);
    }
    m_type->setText(m_style.type == SignalTableType::Telemetry ? trTable("遥测表格")
                                                               : trTable("遥信表格"));
    m_rowCount->setValue(m_style.rowCount);
    m_font->setValue(m_style.fontPixelSize);
    m_rows->setColumnHidden(RowUnit, m_style.type != SignalTableType::Telemetry);
    showColors();
    fillColumns();
    fillRows();
    m_filling = false;
}

TableStyle TableConfigPanel::tableStyle() const {
    TableStyle style = m_style;
    style.rowCount = m_rowCount->value();
    style.fontPixelSize = m_font->value();
    collectColumns(&style);
    collectRows(&style);
    resizeTableRows(&style, style.rowCount);
    return style;
}

void TableConfigPanel::collectColumns(TableStyle *style) const {
    style->columns.clear();
    for (int row = 0; row < m_columns->rowCount(); ++row) {
        TableColumn column;
        const QComboBox *role = qobject_cast<QComboBox *>(m_columns->cellWidget(row, ColRole));
        const QSpinBox *ratio = qobject_cast<QSpinBox *>(m_columns->cellWidget(row, ColRatio));
        if (role != nullptr) {
            column.role = static_cast<TableColumnRole>(role->currentData().toInt());
        }
        if (ratio != nullptr) {
            column.widthRatio = ratio->value();
        }
        // 表头文字和缺省名称一样时不存，换了内容时表头跟着换。
        const QTableWidgetItem *title = m_columns->item(row, ColTitle);
        const QString text = title != nullptr ? title->text().trimmed() : QString();
        column.title = text == tableColumnTitle(column.role) ? QString() : text;
        style->columns.append(column);
    }
}

void TableConfigPanel::collectRows(TableStyle *style) const {
    for (int row = 0; row < m_rows->rowCount() && row < style->rows.size(); ++row) {
        const QTableWidgetItem *name = m_rows->item(row, RowName);
        const QTableWidgetItem *unit = m_rows->item(row, RowUnit);
        if (name != nullptr) {
            style->rows[row].name = name->text().trimmed();
        }
        if (unit != nullptr && style->type == SignalTableType::Telemetry) {
            style->rows[row].unit = unit->text().trimmed();
        }
    }
}

void TableConfigPanel::fillColumns() {
    const bool wasFilling = m_filling;
    m_filling = true;
    const QList<TableColumnRole> roles = tableColumnRoles(m_style.type);
    m_columns->setRowCount(0);
    m_columns->setRowCount(m_style.columns.size());
    for (int row = 0; row < m_style.columns.size(); ++row) {
        const TableColumn &column = m_style.columns.at(row);
        QComboBox *role = new QComboBox(m_columns);
        role->setObjectName(QStringLiteral("table.columnRole%1").arg(row));
        for (int r = 0; r < roles.size(); ++r) {
            role->addItem(tableColumnTitle(roles.at(r)), static_cast<int>(roles.at(r)));
        }
        role->setCurrentIndex(qMax(0, role->findData(static_cast<int>(column.role))));
        m_columns->setCellWidget(row, ColRole, role);
        const QString title =
            column.title.isEmpty() ? tableColumnTitle(column.role) : column.title;
        m_columns->setItem(row, ColTitle, new QTableWidgetItem(title));
        QSpinBox *ratio = new QSpinBox(m_columns);
        ratio->setRange(1, kMaxRatio);
        ratio->setValue(qBound(1, column.widthRatio, kMaxRatio));
        m_columns->setCellWidget(row, ColRatio, ratio);
        role->setProperty("role", static_cast<int>(column.role));
        connect(role, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
                [this, row, role](int) {
                    // 换了显示内容：表头还是原内容的缺省名称时跟着换成新内容的名称。
                    const TableColumnRole before =
                        static_cast<TableColumnRole>(role->property("role").toInt());
                    const TableColumnRole after =
                        static_cast<TableColumnRole>(role->currentData().toInt());
                    role->setProperty("role", static_cast<int>(after));
                    QTableWidgetItem *title = m_columns->item(row, ColTitle);
                    if (title != nullptr && title->text().trimmed() == tableColumnTitle(before)) {
                        m_filling = true;
                        title->setText(tableColumnTitle(after));
                        m_filling = false;
                    }
                    emit edited();
                });
        connect(ratio, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), this,
                [this](int) {
                    if (!m_filling) {
                        emit edited();
                    }
                });
    }
    m_columns->resizeColumnToContents(ColRole);
    m_columns->resizeColumnToContents(ColRatio);
    m_filling = wasFilling;
}

void TableConfigPanel::fillRows() {
    const bool wasFilling = m_filling;
    m_filling = true;
    m_rows->setRowCount(0);
    m_rows->setRowCount(m_style.rows.size());
    const PointTableKind kind = tablePointKind(m_style.type);
    for (int row = 0; row < m_style.rows.size(); ++row) {
        // 描述、单位留空的行（老画面、拖入时点表还没填的）按点表当前的值填上，照样可以改
        // （用户 2026-11-23「信号描述与单位都应该从拖动数据关联时自动填入」）。
        TableRow bound = m_style.rows.at(row);
        if (m_catalog != nullptr && bound.name.trimmed().isEmpty()) {
            bound.name = m_catalog->signalName(kind, bound.signalId);
        }
        if (m_catalog != nullptr && kind == PointTableKind::RtAnalog &&
            bound.unit.trimmed().isEmpty()) {
            bound.unit = m_catalog->analogUnit(bound.signalId);
        }
        m_rows->setItem(row, RowName, new QTableWidgetItem(bound.name));
        m_rows->setItem(row, RowUnit, new QTableWidgetItem(bound.unit));
        QTableWidgetItem *signal = new QTableWidgetItem(signalText(bound.signalId));
        signal->setFlags(signal->flags() & ~Qt::ItemIsEditable);
        m_rows->setItem(row, RowSignal, signal);
    }
    m_filling = wasFilling;
}

void TableConfigPanel::showColors() {
    for (int i = 0; i < 2; ++i) {
        paintSwatch(m_colors[i], *tableColor(&m_style, i), trTable("缺省"));
    }
}

void TableConfigPanel::pickColor(int which) {
    m_style = tableStyle();
    QColor *target = tableColor(&m_style, which);
    const QColor color = QColorDialog::getColor(target->isValid() ? *target : QColor(Qt::white),
                                                this, tableColorTitle(which));
    if (!color.isValid()) {
        return;
    }
    *target = color;
    showColors();
    emit edited();
}

QSpinBox *TableConfigPanel::rowCountBox() const { return m_rowCount; }

QTableWidget *TableConfigPanel::columnTable() const { return m_columns; }

QTableWidget *TableConfigPanel::rowTable() const { return m_rows; }

void TableConfigPanel::addColumn(TableColumnRole role) {
    m_style = tableStyle();
    if (m_style.columns.size() >= kTableMaxColumns) {
        return;
    }
    TableColumn column;
    column.role = role;
    column.widthRatio = role == TableColumnRole::Description ? 5 : 2;
    m_style.columns.append(column);
    fillColumns();
    emit edited();
}

void TableConfigPanel::removeColumn(int index) {
    m_style = tableStyle();
    // 至少留一列，表格才画得出来。
    if (index < 0 || index >= m_style.columns.size() || m_style.columns.size() <= 1) {
        return;
    }
    m_style.columns.removeAt(index);
    fillColumns();
    emit edited();
}

void TableConfigPanel::moveColumn(int from, int to) {
    m_style = tableStyle();
    if (from < 0 || to < 0 || from >= m_style.columns.size() || to >= m_style.columns.size()) {
        return;
    }
    m_style.columns.move(from, to);
    fillColumns();
    m_columns->selectRow(to);
    emit edited();
}

void TableConfigPanel::moveRow(int from, int to) {
    m_style = tableStyle();
    if (from < 0 || to < 0 || from >= m_style.rows.size() || to >= m_style.rows.size()) {
        return;
    }
    m_style.rows.move(from, to);
    fillRows();
    m_rows->selectRow(to);
    emit edited();
}

void TableConfigPanel::removeRow(int index) {
    m_style = tableStyle();
    if (index < 0 || index >= m_style.rows.size()) {
        return;
    }
    m_style.rows.removeAt(index);
    fillRows();
    emit edited();
}

TableDropResult TableConfigPanel::appendSignal(qint64 signalId) {
    m_style = tableStyle();
    const PointTableKind kind = tablePointKind(m_style.type);
    const QString name = m_catalog != nullptr ? m_catalog->signalName(kind, signalId) : QString();
    const QString unit = m_catalog != nullptr && kind == PointTableKind::RtAnalog
                             ? m_catalog->analogUnit(signalId)
                             : QString();
    const TableDropResult result = appendTableSignal(&m_style, kind, signalId, name, unit);
    if (result == TableDropResult::Added) {
        fillRows();
        emit edited();
    }
    return result;
}

void TableConfigPanel::pickSignal() {
    const PointTableKind kind = tablePointKind(m_style.type);
    SignalPickerDialog *picker =
        new SignalPickerDialog(m_store, QList<PointTableKind>() << kind, this);
    picker->setAttribute(Qt::WA_DeleteOnClose, true);
    picker->setWindowModality(Qt::WindowModal);
    connect(picker, &QDialog::accepted, this, [this, picker, kind]() {
        PointTableKind picked = kind;
        qint64 signalId = 0;
        if (picker->selected(&picked, &signalId) && picked == kind) {
            appendSignal(signalId);
        }
    });
    picker->open();
}

QString TableConfigPanel::signalText(qint64 signalId) const {
    const PointTableKind kind = tablePointKind(m_style.type);
    const QString name = m_catalog != nullptr ? m_catalog->signalName(kind, signalId) : QString();
    const QString prefix =
        kind == PointTableKind::RtAnalog ? trTable("遥测 %1") : trTable("遥信 %1");
    return name.isEmpty() ? prefix.arg(signalId)
                          : prefix.arg(signalId) + QStringLiteral("  ") + name;
}

int TableConfigPanel::currentRow(const QTableWidget *table) const {
    const QList<QTableWidgetItem *> selected = table->selectedItems();
    return selected.isEmpty() ? table->currentRow() : selected.first()->row();
}

}  // namespace canvas
}  // namespace arp
