#include "bay_dialogs.h"

#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/widgets.h"
#include "column_labels.h"
#include "database_pages.h"
#include "studio_ui.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

namespace arp {
namespace studio {

namespace {

QString cellOf(const StudioStore *store, const QString &table, const QString &key,
               const char *column) {
    const TableDef *def = findTable(table);
    const int row = def == nullptr ? -1 : store->findRow(table, def->primaryKey, key);
    return row < 0 ? QString() : store->cell(table, row, QLatin1String(column));
}

arp::ui::StatusLabel *errorLabel(const QString &name, QWidget *parent) {
    arp::ui::StatusLabel *label = new arp::ui::StatusLabel(QString(), parent);
    label->setObjectName(name);
    label->setTone(arp::ui::StatusTone::Alarm);
    label->setWordWrap(true);
    label->hide();
    return label;
}

void showError(arp::ui::StatusLabel *label, const QString &text) {
    label->setText(text);
    label->show();
}

/* 下拉按值选中；没有这个值时选第一项。 */
void selectData(QComboBox *box, const QString &value) {
    for (int i = 0; i < box->count(); ++i) {
        if (box->itemData(i).toString() == value ||
            (!value.isEmpty() && sameKey(box->itemData(i).toString(), value))) {
            box->setCurrentIndex(i);
            return;
        }
    }
    if (box->count() > 0) {
        box->setCurrentIndex(0);
    }
}

QComboBox *choiceCombo(const QVector<ParamChoice> &choices, bool withNone, QWidget *parent) {
    QComboBox *box = new QComboBox(parent);
    if (withNone) {
        box->addItem(StudioUi::tr("无"), QString());
    }
    for (int i = 0; i < choices.size(); ++i) {
        box->addItem(choices.at(i).text, choices.at(i).value);
    }
    return box;
}

QDialogButtonBox *okCancel(QDialog *dialog) {
    QDialogButtonBox *buttons = new QDialogButtonBox(dialog);
    buttons->addButton(StudioUi::tr("确定"), QDialogButtonBox::AcceptRole);
    buttons->addButton(StudioUi::tr("取消"), QDialogButtonBox::RejectRole);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    return buttons;
}

const char *nameColumnOf(const QString &table) {
    if (table == QLatin1String("RTANALOG")) {
        return "YCSIGNALNAME";
    }
    if (table == QLatin1String("RTDIGITAL")) {
        return "YXSIGNALNAME";
    }
    if (table == QLatin1String("RTCONTROL")) {
        return "CTRLSIGNALNAME";
    }
    if (table == QLatin1String("RTPOWER")) {
        return "YMSIGNALNAME";
    }
    return "YSSIGNALNAME";
}

enum ImportColumn { ColCheck, ColPoint, ColState, ColBase, ColName, ColMms, ColCount };

}  // namespace

QVector<RecordRow> modelPointsOf(const StudioStore *store, const QString &modelId) {
    QVector<RecordRow> points;
    const QString name = cellOf(store, QStringLiteral("CFGUNITMODEL"), modelId, "UNITMODELNAME");
    QString error;
    if (modelId.trimmed().isEmpty() || name.isEmpty() ||
        !store->loadModelPoints(name, &points, &error)) {
        return QVector<RecordRow>();
    }
    return points;
}

/* ---------------------------------------------------------------- 信号导入 */

SignalImportDialog::SignalImportDialog(
    StudioContext *context, const QHash<QString, QString> &unit,
    const std::function<bool(const QString &, const QString &)> &imported,
    const std::function<QStringList(const QString &)> &namesInBay,
    const QVector<ParamChoice> &equips, QWidget *parent)
    : QDialog(parent),
      m_context(context),
      m_unit(unit),
      m_imported(imported),
      m_namesInBay(namesInBay),
      m_equip(choiceCombo(equips, true, this)),
      m_filter(new QLineEdit(this)),
      m_tabs(new QTabWidget(this)),
      m_note(new QLabel(this)),
      m_error(errorLabel(QStringLiteral("signalImport.error"), this)) {
    setObjectName(QStringLiteral("signalImportDialog"));
    setWindowTitle(StudioUi::tr("信号导入"));
    m_equip->setObjectName(QStringLiteral("signalImport.equip"));
    m_filter->setObjectName(QStringLiteral("signalImport.filter"));
    m_filter->setPlaceholderText(StudioUi::tr("按测点名或导入名筛选"));
    m_filter->setClearButtonEnabled(true);
    m_note->setWordWrap(true);
    const char *tables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER", "ARPSET"};
    for (size_t i = 0; i < sizeof(tables) / sizeof(tables[0]); ++i) {
        Tab tab;
        tab.table = QLatin1String(tables[i]);
        tab.view = new QTableWidget(0, ColCount, m_tabs);
        tab.view->setObjectName(QStringLiteral("signalImport.") + tab.table);
        tab.view->setHorizontalHeaderLabels(
            QStringList() << StudioUi::tr("导入") << StudioUi::tr("点号") << StudioUi::tr("状态")
                          << StudioUi::tr("测点名") << StudioUi::tr("导入名")
                          << StudioUi::tr("MMS 变量名"));
        tab.view->verticalHeader()->setVisible(false);
        tab.view->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        m_tabs->addTab(tab.view, tableLabel(tab.table));
        m_tabList.append(tab);
    }
    QPushButton *all = new QPushButton(StudioUi::tr("全选"), this);
    QPushButton *none = new QPushButton(StudioUi::tr("取消全部"), this);
    connect(all, &QPushButton::clicked, this, [this]() { checkAll(true); });
    connect(none, &QPushButton::clicked, this, [this]() { checkAll(false); });
    connect(m_filter, &QLineEdit::textChanged, this, [this]() { applyFilter(); });

    const int gap = arp::ui::Metrics::gap();
    QFormLayout *form = new QFormLayout;
    QLabel *unitName = new QLabel(unit.value(QStringLiteral("UNITNAME")), this);
    unitName->setObjectName(QStringLiteral("signalImport.unit"));
    form->addRow(StudioUi::tr("装置"), unitName);
    form->addRow(StudioUi::tr("所属一次设备"), m_equip);
    QHBoxLayout *tools = new QHBoxLayout;
    tools->setSpacing(gap);
    tools->addWidget(m_filter, 1);
    tools->addWidget(all);
    tools->addWidget(none);
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setSpacing(gap * 2);
    root->addLayout(form);
    root->addLayout(tools);
    root->addWidget(m_tabs, 1);
    root->addWidget(m_note);
    root->addWidget(m_error);
    root->addWidget(okCancel(this));
    const QFontMetrics metrics(font());
    resize(metrics.averageCharWidth() * 110, metrics.height() * 32);
    loadPoints();
}

/* 按装置的模板生成全部点，逐行标出页里已经有的（同一点号）；点描述前缀按装置现在的间隔。 */
void SignalImportDialog::loadPoints() {
    const StudioStore *store = m_context->store();
    const QVector<RecordRow> points =
        modelPointsOf(store, m_unit.value(QStringLiteral("UNITMODELID")));
    const QList<GeneratedPoints> generated = generateUnitPoints(store, points, m_unit);
    for (int t = 0; t < m_tabList.size(); ++t) {
        Tab &tab = m_tabList[t];
        tab.generated = GeneratedPoints();
        tab.generated.table = tab.table;
        for (int g = 0; g < generated.size(); ++g) {
            if (generated.at(g).table == tab.table) {
                tab.generated = generated.at(g);
            }
        }
        const TableDef *def = findTable(tab.table);
        const int nameColumn =
            def == nullptr ? -1 : def->indexOf(QLatin1String(nameColumnOf(tab.table)));
        tab.view->setRowCount(tab.generated.rows.size());
        for (int r = 0; r < tab.generated.rows.size(); ++r) {
            const QString pointNo = tab.generated.pointNos.value(r);
            const bool done = m_imported && m_imported(tab.table, pointNo);
            QTableWidgetItem *check = new QTableWidgetItem;
            check->setFlags(done ? Qt::ItemIsSelectable
                                 : Qt::ItemIsEnabled | Qt::ItemIsUserCheckable |
                                       Qt::ItemIsSelectable);
            check->setCheckState(done ? Qt::Unchecked : Qt::Checked);
            tab.view->setItem(r, ColCheck, check);
            const auto readOnly = [](const QString &text) {
                QTableWidgetItem *item = new QTableWidgetItem(text);
                item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
                return item;
            };
            tab.view->setItem(r, ColPoint, readOnly(pointNo));
            tab.view->setItem(r, ColState,
                              readOnly(done ? StudioUi::tr("已导入") : StudioUi::tr("可以导入")));
            tab.view->setItem(r, ColBase, readOnly(tab.generated.baseNames.value(r)));
            QTableWidgetItem *name = new QTableWidgetItem(
                nameColumn >= 0 ? tab.generated.rows.at(r).value(nameColumn) : QString());
            name->setFlags(done ? Qt::ItemIsSelectable
                                : Qt::ItemIsEnabled | Qt::ItemIsEditable | Qt::ItemIsSelectable);
            tab.view->setItem(r, ColName, name);
            tab.view->setItem(r, ColMms, readOnly(tab.generated.mmsNames.value(r)));
        }
        m_tabs->setTabText(
            t, StudioUi::tr("%1（%2）").arg(tableLabel(tab.table)).arg(tab.generated.rows.size()));
    }
    if (points.isEmpty()) {
        m_note->setText(
            StudioUi::tr("这台装置没有选二次设备模板，或模板点表是空的，没有可导入的点。"));
    } else {
        m_note->setText(StudioUi::tr("点描述前缀：%1").arg(unitPointPrefix(store, m_unit)));
    }
    m_error->hide();
    applyFilter();
}

void SignalImportDialog::applyFilter() {
    const QString needle = m_filter->text().trimmed();
    for (int t = 0; t < m_tabList.size(); ++t) {
        QTableWidget *view = m_tabList.at(t).view;
        for (int r = 0; r < view->rowCount(); ++r) {
            const bool match =
                needle.isEmpty() ||
                view->item(r, ColBase)->text().contains(needle, Qt::CaseInsensitive) ||
                view->item(r, ColName)->text().contains(needle, Qt::CaseInsensitive);
            view->setRowHidden(r, !match);
        }
    }
}

void SignalImportDialog::checkAll(bool on) {
    const int current = m_tabs->currentIndex();
    if (current < 0 || current >= m_tabList.size()) {
        return;
    }
    QTableWidget *view = m_tabList.at(current).view;
    for (int r = 0; r < view->rowCount(); ++r) {
        QTableWidgetItem *check = view->item(r, ColCheck);
        if (!view->isRowHidden(r) && (check->flags() & Qt::ItemIsUserCheckable)) {
            check->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        }
    }
}

int SignalImportDialog::importableCount(const QString &table) const {
    for (int t = 0; t < m_tabList.size(); ++t) {
        if (m_tabList.at(t).table != table) {
            continue;
        }
        int count = 0;
        for (int r = 0; r < m_tabList.at(t).view->rowCount(); ++r) {
            count += (m_tabList.at(t).view->item(r, ColCheck)->flags() & Qt::ItemIsUserCheckable)
                         ? 1
                         : 0;
        }
        return count;
    }
    return 0;
}

bool SignalImportDialog::collect(QString *error) {
    m_points.clear();
    const QString equip = m_equip->currentData().toString();
    for (int t = 0; t < m_tabList.size(); ++t) {
        const Tab &tab = m_tabList.at(t);
        const TableDef *def = findTable(tab.table);
        if (def == nullptr) {
            continue;
        }
        const int nameColumn = def->indexOf(QLatin1String(nameColumnOf(tab.table)));
        const int equipColumn = def->indexOf(QStringLiteral("EQUIPID"));
        QStringList taken = m_namesInBay ? m_namesInBay(tab.table) : QStringList();
        for (int r = 0; r < tab.view->rowCount(); ++r) {
            const QTableWidgetItem *check = tab.view->item(r, ColCheck);
            if (!(check->flags() & Qt::ItemIsUserCheckable) || check->checkState() != Qt::Checked) {
                continue;
            }
            const QString name = tab.view->item(r, ColName)->text().trimmed();
            if (name.isEmpty()) {
                *error =
                    StudioUi::tr("%1第 %2 行的导入名是空的").arg(tableLabel(tab.table)).arg(r + 1);
                return false;
            }
            if (taken.contains(name)) {
                *error = StudioUi::tr("%1「%2」在同一间隔里已经有了，换一个导入名")
                             .arg(tableLabel(tab.table), name);
                return false;
            }
            taken.append(name);
            ImportedPoint point;
            point.table = tab.table;
            point.row = tab.generated.rows.at(r);
            if (nameColumn >= 0) {
                point.row[nameColumn] = name;
            }
            if (equipColumn >= 0 && !equip.isEmpty()) {
                point.row[equipColumn] = equip;
            }
            m_points.append(point);
        }
    }
    if (m_points.isEmpty()) {
        *error = StudioUi::tr("没有勾选要导入的点");
        return false;
    }
    return true;
}

void SignalImportDialog::accept() {
    QString error;
    if (!collect(&error)) {
        showError(m_error, error);
        return;
    }
    QDialog::accept();
}

/* ---------------------------------------------------------------- 一次设备 */

bool EquipDialog::isSwitchType(const QString &typeName) {
    return typeName.contains(QStringLiteral("断路器")) ||
           typeName.contains(QStringLiteral("开关")) || typeName.contains(QStringLiteral("刀闸"));
}

EquipDialog::EquipDialog(const StudioStore *store, const QVector<ParamChoice> &units,
                         const QVector<ParamChoice> &digitals, const QVector<ParamChoice> &controls,
                         const EquipEdit &initial, bool editing, QWidget *parent)
    : QDialog(parent),
      m_store(store),
      m_type(new QComboBox(this)),
      m_dispLabel(new QLineEdit(this)),
      m_name(new QLineEdit(this)),
      m_monLabel(new QLineEdit(this)),
      m_voltage(new QComboBox(this)),
      m_wfNo(new QLineEdit(this)),
      m_unit(choiceCombo(units, true, this)),
      m_switchBox(new QGroupBox(StudioUi::tr("位置与遥控"), this)),
      m_stateYx(choiceCombo(digitals, true, this)),
      m_control(choiceCombo(controls, false, this)),
      m_error(errorLabel(QStringLiteral("equipDialog.error"), this)) {
    setObjectName(QStringLiteral("equipDialog"));
    setWindowTitle(editing ? StudioUi::tr("编辑一次设备") : StudioUi::tr("添加一次设备"));
    m_type->setObjectName(QStringLiteral("equip.type"));
    m_name->setObjectName(QStringLiteral("equip.name"));
    m_stateYx->setObjectName(QStringLiteral("equip.stateYx"));
    m_control->setObjectName(QStringLiteral("equip.control"));
    m_control->insertItem(0, StudioUi::tr("无（手动操作）"), QString());
    m_type->addItem(StudioUi::tr("未选"), QString());
    for (int r = 0; r < store->rowCount(QStringLiteral("STDEQUIPTYPE")); ++r) {
        m_type->addItem(
            store->cell(QStringLiteral("STDEQUIPTYPE"), r, QStringLiteral("EQUIPTYPENAME")),
            store->cell(QStringLiteral("STDEQUIPTYPE"), r, QStringLiteral("EQUIPTYPEID")));
    }
    m_voltage->addItem(StudioUi::tr("未选"), QString());
    for (int r = 0; r < store->rowCount(QStringLiteral("STDVOLTAGETYPE")); ++r) {
        m_voltage->addItem(
            store->cell(QStringLiteral("STDVOLTAGETYPE"), r, QStringLiteral("VOLTAGENAME")),
            store->cell(QStringLiteral("STDVOLTAGETYPE"), r, QStringLiteral("VOLTAGEID")));
    }
    const QHash<QString, QString> &v = initial.values;
    selectData(m_type, v.value(QStringLiteral("EQUIPTYPE")));
    m_dispLabel->setText(v.value(QStringLiteral("EQUIPDISPLABEL")));
    m_name->setText(v.value(QStringLiteral("EQUIPNAME")));
    m_monLabel->setText(v.value(QStringLiteral("EQUIPMONLABEL")));
    selectData(m_voltage, v.value(QStringLiteral("VOLTID")));
    m_wfNo->setText(v.value(QStringLiteral("WFEQUIPSN")));
    selectData(m_unit, v.value(QStringLiteral("LINKUNITID")));
    selectData(m_stateYx, initial.stateYx);
    selectData(m_control, initial.control);

    const int gap = arp::ui::Metrics::gap();
    QFormLayout *form = new QFormLayout;
    form->setSpacing(gap);
    form->addRow(StudioUi::tr("设备类型"), m_type);
    form->addRow(StudioUi::tr("调度标识"), m_dispLabel);
    form->addRow(StudioUi::tr("设备名称"), m_name);
    form->addRow(StudioUi::tr("设备主编号"), m_monLabel);
    form->addRow(StudioUi::tr("电压等级"), m_voltage);
    form->addRow(StudioUi::tr("五防设备编号"), m_wfNo);
    form->addRow(StudioUi::tr("关联装置"), m_unit);
    QFormLayout *switchForm = new QFormLayout(m_switchBox);
    switchForm->setSpacing(gap);
    switchForm->addRow(StudioUi::tr("位置遥信"), m_stateYx);
    switchForm->addRow(StudioUi::tr("关联遥控"), m_control);
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setSpacing(gap * 2);
    root->addLayout(form);
    root->addWidget(m_switchBox);
    root->addWidget(m_error);
    root->addWidget(okCancel(this));
    m_lastSuggestion = m_name->text();
    connect(m_type, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this](int) {
                updateSwitchArea();
                suggestName();
            });
    connect(m_dispLabel, &QLineEdit::textChanged, this, [this]() { suggestName(); });
    updateSwitchArea();
}

void EquipDialog::updateSwitchArea() {
    m_switchBox->setVisible(isSwitchType(m_type->currentText()));
}

/* 名称按调度标识和类型建议（「101
 * 断路器」）：名称是空的，或者还是上一次的建议时才改；五防编号空时跟调度标识。 */
void EquipDialog::suggestName() {
    const QString label = m_dispLabel->text().trimmed();
    const QString type =
        m_type->currentData().toString().isEmpty() ? QString() : m_type->currentText();
    const QString suggestion = (label + QLatin1Char(' ') + type).trimmed();
    if (m_name->text().trimmed().isEmpty() || m_name->text() == m_lastSuggestion) {
        m_name->setText(suggestion);
        m_lastSuggestion = suggestion;
    }
}

EquipEdit EquipDialog::result() const {
    EquipEdit edit;
    edit.values.insert(QStringLiteral("EQUIPTYPE"), m_type->currentData().toString());
    edit.values.insert(QStringLiteral("EQUIPDISPLABEL"), m_dispLabel->text().trimmed());
    edit.values.insert(QStringLiteral("EQUIPNAME"), m_name->text().trimmed());
    edit.values.insert(QStringLiteral("EQUIPMONLABEL"), m_monLabel->text().trimmed());
    edit.values.insert(QStringLiteral("VOLTID"), m_voltage->currentData().toString());
    const QString wf = m_wfNo->text().trimmed();
    edit.values.insert(QStringLiteral("WFEQUIPSN"),
                       wf.isEmpty() ? m_dispLabel->text().trimmed() : wf);
    edit.values.insert(QStringLiteral("LINKUNITID"), m_unit->currentData().toString());
    if (isSwitchType(m_type->currentText())) {
        edit.stateYx = m_stateYx->currentData().toString();
        edit.control = m_control->currentData().toString();
    }
    return edit;
}

void EquipDialog::accept() {
    if (m_name->text().trimmed().isEmpty()) {
        showError(m_error, StudioUi::tr("设备名称不能为空"));
        m_name->setFocus();
        return;
    }
    QDialog::accept();
}

/* ---------------------------------------------------------------- 新建间隔 */

NewBayDialog::NewBayDialog(StudioContext *context, const QString &siteId, QWidget *parent)
    : QDialog(parent),
      m_context(context),
      m_siteId(siteId),
      m_name(new QLineEdit(this)),
      m_pt(new QLineEdit(this)),
      m_ct(new QLineEdit(this)),
      m_error(errorLabel(QStringLiteral("newBay.error"), this)) {
    setObjectName(QStringLiteral("newBayDialog"));
    setWindowTitle(StudioUi::tr("新建间隔"));
    m_name->setObjectName(QStringLiteral("newBay.name"));
    m_name->setPlaceholderText(StudioUi::tr("可以带调度编号，如 101 出线"));
    m_pt->setPlaceholderText(StudioUi::tr("可空"));
    m_ct->setPlaceholderText(StudioUi::tr("可空"));
    connect(m_name, &QLineEdit::textChanged, this, [this]() { m_error->hide(); });
    const int gap = arp::ui::Metrics::gap();
    QFormLayout *form = new QFormLayout;
    form->setSpacing(gap);
    form->addRow(StudioUi::tr("间隔名称"), m_name);
    form->addRow(StudioUi::tr("PT 变比"), m_pt);
    form->addRow(StudioUi::tr("CT 变比"), m_ct);
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setSpacing(gap * 2);
    root->addLayout(form);
    root->addWidget(m_error);
    root->addWidget(okCancel(this));
}

NewBayRequest NewBayDialog::request() const {
    NewBayRequest request;
    request.name = m_name->text().trimmed();
    request.pt = m_pt->text().trimmed();
    request.ct = m_ct->text().trimmed();
    return request;
}

void NewBayDialog::accept() {
    const QString problem = newBayProblem(m_context->store(), m_siteId, request());
    if (!problem.isEmpty()) {
        showError(m_error, problem);
        return;
    }
    QDialog::accept();
}

}  // namespace studio
}  // namespace arp
