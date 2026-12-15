#include "signal_picker_dialog.h"

#include "arp/hisstore/registration_list.h"
#include "arp/hisstore/store_units.h"
#include "arp/report/cell.h"
#include "arp/report/constants.h"
#include "arp/ui/metrics.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QSpinBox>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QWindow>

namespace arp {
namespace report {

namespace {

const int kIndexRole = Qt::UserRole + 1;
// 缺省小数位同报表数据面板（SourcePanel）拖出的信号：2 位。
const int kDefaultDecimals = 2;

QTreeWidgetItem *groupItem(QTreeWidget *tree, QTreeWidgetItem *parent, const QString &name)
{
    QTreeWidgetItem *item = parent == nullptr ? new QTreeWidgetItem(tree) : new QTreeWidgetItem(parent);
    item->setText(0, name);
    item->setFlags(Qt::ItemIsEnabled);
    return item;
}

QString pointText(const HTDAYSTORE &item)
{
    const QString mode = item.STOREMODE == hisstore::kStoreSecond ? SignalPickerDialog::tr("秒级")
                                                                  : SignalPickerDialog::tr("分钟");
    const QString name = item.SIGNAME.isEmpty() ? SignalPickerDialog::tr("登记 %1").arg(item.ID)
                                                : item.SIGNAME;
    return SignalPickerDialog::tr("%1（%2）").arg(name, mode);
}

} // namespace

SignalPickerDialog::SignalPickerDialog(const QList<HTDAYSTORE> &registrations, QWidget *parent,
                                       int reportType)
    : QDialog(parent)
    , m_registrations(registrations)
    , m_reportType(normalizeReportType(reportType))
    , m_current(-1)
    , m_updating(false)
{
    setObjectName(QStringLiteral("report.signalPicker"));
    setWindowTitle(tr("选信号"));
    const int gap = ui::Metrics::gap();
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setSpacing(gap * 2);

    QHBoxLayout *filterRow = new QHBoxLayout;
    m_filter = new QLineEdit(this);
    m_filter->setObjectName(QStringLiteral("picker.filter"));
    m_filter->setPlaceholderText(tr("搜索名称、厂站、间隔或设备"));
    m_filter->setClearButtonEnabled(true);
    filterRow->addWidget(m_filter, 1);
    m_kind = new QButtonGroup(this);
    QRadioButton *analog = new QRadioButton(tr("遥测"), this);
    QRadioButton *power = new QRadioButton(tr("遥脉"), this);
    analog->setChecked(true);
    m_kind->addButton(analog, kSigTypeAnalog);
    m_kind->addButton(power, kSigTypePower);
    m_mode = new QButtonGroup(this);
    QRadioButton *minute = new QRadioButton(tr("分钟"), this);
    QRadioButton *second = new QRadioButton(tr("秒级"), this);
    minute->setChecked(true);
    m_mode->addButton(minute, hisstore::kStoreMinute);
    m_mode->addButton(second, hisstore::kStoreSecond);
    filterRow->addSpacing(gap * 2);
    filterRow->addWidget(analog);
    filterRow->addWidget(power);
    filterRow->addSpacing(gap * 2);
    filterRow->addWidget(minute);
    filterRow->addWidget(second);
    layout->addLayout(filterRow);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("picker.tree"));
    m_tree->setHeaderHidden(true);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(m_tree, 1);
    m_chosen = new QLabel(this);
    m_chosen->setObjectName(QStringLiteral("picker.chosen"));
    m_chosen->setWordWrap(true);
    layout->addWidget(m_chosen);

    QHBoxLayout *valueRow = new QHBoxLayout;
    m_valueType = new QComboBox(this);
    m_valueType->setObjectName(QStringLiteral("picker.valueType"));
    m_valueType->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_offsetLabel = new QLabel(tr("起始偏移"), this);
    m_startOffset = new QSpinBox(this);
    m_startOffset->setObjectName(QStringLiteral("picker.startOffset"));
    m_startOffset->setRange(0, 1440);
    m_startOffset->setValue(0);
    m_decimals = new QSpinBox(this);
    m_decimals->setObjectName(QStringLiteral("picker.decimals"));
    m_decimals->setRange(0, 10);
    m_decimals->setValue(kDefaultDecimals);
    valueRow->addWidget(new QLabel(tr("统计类型"), this));
    valueRow->addWidget(m_valueType);
    valueRow->addSpacing(gap * 2);
    valueRow->addWidget(m_offsetLabel);
    valueRow->addWidget(m_startOffset);
    valueRow->addSpacing(gap * 2);
    valueRow->addWidget(new QLabel(tr("小数位"), this));
    valueRow->addWidget(m_decimals);
    valueRow->addStretch(1);
    QDialogButtonBox *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    m_ok->setText(tr("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    valueRow->addWidget(buttons);
    layout->addLayout(valueRow);

    m_limitRow = new QWidget(this);
    QHBoxLayout *limitLayout = new QHBoxLayout(m_limitRow);
    limitLayout->setContentsMargins(0, 0, 0, 0);
    limitLayout->setSpacing(gap);
    m_lowLimit = new QDoubleSpinBox(m_limitRow);
    m_lowLimit->setRange(-1e9, 1e9);
    m_lowLimit->setDecimals(3);
    m_lowLimit->setValue(0.0);
    m_upLimit = new QDoubleSpinBox(m_limitRow);
    m_upLimit->setRange(-1e9, 1e9);
    m_upLimit->setDecimals(3);
    m_upLimit->setValue(100.0);
    limitLayout->addWidget(new QLabel(tr("合格下限 (LOW)"), m_limitRow));
    limitLayout->addWidget(m_lowLimit);
    limitLayout->addSpacing(gap * 2);
    limitLayout->addWidget(new QLabel(tr("合格上限 (UP)"), m_limitRow));
    limitLayout->addWidget(m_upLimit);
    limitLayout->addStretch(1);
    layout->addWidget(m_limitRow);

    buildTree();
    refreshStatTypes();
    applyFilter();
    onCurrentChanged(nullptr);
    connect(m_filter, &QLineEdit::textChanged, this, [this]() { applyFilter(); });
    const auto filterOnClick =
        static_cast<void (QButtonGroup::*)(QAbstractButton *)>(&QButtonGroup::buttonClicked);
    connect(m_kind, filterOnClick, this, [this]() {
        refreshStatTypes();
        applyFilter();
    });
    connect(m_mode, filterOnClick, this, [this]() { applyFilter(); });
    connect(m_valueType, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this](int) { refreshStatOptions(); });
    connect(m_tree, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *item) { onCurrentChanged(item); });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    const QFontMetrics metrics(font());
    QSize size(metrics.averageCharWidth() * 96, metrics.height() * 24);
    const QScreen *screen = nullptr;
    if (parentWidget() != nullptr) {
        const QWidget *top = parentWidget()->window();
        if (top != nullptr && top->windowHandle() != nullptr) {
            screen = top->windowHandle()->screen();
        }
        if (screen == nullptr) {
            screen = QGuiApplication::screenAt(parentWidget()->mapToGlobal(QPoint(0, 0)));
        }
    }
    if (screen == nullptr) {
        screen = QGuiApplication::primaryScreen();
    }
    if (screen != nullptr) {
        size = size.boundedTo(screen->availableGeometry().size() * 9 / 10);
    }
    const QWidget *host = parentWidget() != nullptr ? parentWidget()->window() : nullptr;
    if (host != nullptr && host->isVisible() && host->width() > 0 && host->height() > 0) {
        size = size.boundedTo(host->size() * 9 / 10);
    }
    resize(size);
}

void SignalPickerDialog::refreshStatTypes()
{
    m_valueType->clear();
    const QList<int> codes = statTypesFor(m_reportType, m_kind->checkedId());
    for (int i = 0; i < codes.size(); ++i) {
        m_valueType->addItem(statTypeTitle(codes.at(i)), codes.at(i));
    }
    refreshStatOptions();
}

void SignalPickerDialog::refreshStatOptions()
{
    const int code = statType();
    const bool needsOff = statTypeNeedsOffset(code);
    m_startOffset->setEnabled(needsOff);
    m_offsetLabel->setEnabled(needsOff);
    if (statTypeIs15Min(code)) {
        m_offsetLabel->setText(tr("起始15分格"));
        m_startOffset->setRange(0, 96);
    } else if (m_reportType == kReportTypeMonthly) {
        m_offsetLabel->setText(tr("起始日偏移"));
        m_startOffset->setRange(0, 30);
    } else if (m_reportType == kReportTypeYearly) {
        m_offsetLabel->setText(tr("起始月偏移"));
        m_startOffset->setRange(0, 11);
    } else {
        m_offsetLabel->setText(tr("起始小时"));
        m_startOffset->setRange(0, 24);
    }
    m_limitRow->setVisible(statTypeUsesUpLow(code));
}

void SignalPickerDialog::buildTree()
{
    m_updating = true;
    const QString none = tr("（未分组）");
    hisstore::RegistrationList list;
    list.setRegistrations(m_registrations);
    const QList<hisstore::SiteGroup> sites = list.tree();
    for (int s = 0; s < sites.size(); ++s) {
        const hisstore::SiteGroup &siteGroup = sites.at(s);
        QTreeWidgetItem *site =
            groupItem(m_tree, nullptr, siteGroup.SITENAME.isEmpty() ? none : siteGroup.SITENAME);
        for (int b = 0; b < siteGroup.bays.size(); ++b) {
            const hisstore::BayGroup &bayGroup = siteGroup.bays.at(b);
            QTreeWidgetItem *bay =
                groupItem(m_tree, site, bayGroup.BAYNAME.isEmpty() ? none : bayGroup.BAYNAME);
            for (int e = 0; e < bayGroup.equipments.size(); ++e) {
                const hisstore::EquipGroup &equipGroup = bayGroup.equipments.at(e);
                QTreeWidgetItem *equip = groupItem(
                    m_tree, bay, equipGroup.EQUIPNAME.isEmpty() ? none : equipGroup.EQUIPNAME);
                for (int p = 0; p < equipGroup.points.size(); ++p) {
                    const int index = equipGroup.points.at(p);
                    QTreeWidgetItem *point = new QTreeWidgetItem(equip);
                    point->setText(0, pointText(m_registrations.at(index)));
                    point->setData(0, kIndexRole, index);
                    point->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
                }
            }
        }
    }
    m_tree->expandAll();
    m_updating = false;
}

void SignalPickerDialog::applyFilter()
{
    const QString text = m_filter->text().trimmed();
    for (int s = 0; s < m_tree->topLevelItemCount(); ++s) {
        QTreeWidgetItem *site = m_tree->topLevelItem(s);
        bool siteShown = false;
        for (int b = 0; b < site->childCount(); ++b) {
            QTreeWidgetItem *bay = site->child(b);
            bool bayShown = false;
            for (int e = 0; e < bay->childCount(); ++e) {
                QTreeWidgetItem *equip = bay->child(e);
                bool equipShown = false;
                for (int p = 0; p < equip->childCount(); ++p) {
                    QTreeWidgetItem *point = equip->child(p);
                    const HTDAYSTORE &item = m_registrations.at(point->data(0, kIndexRole).toInt());
                    const QString haystack = item.SIGNAME + item.SITENAME + item.BAYNAME + item.EQUIPNAME;
                    const bool shown = item.SIGTYPE == m_kind->checkedId()
                                       && item.STOREMODE == m_mode->checkedId()
                                       && (text.isEmpty() || haystack.contains(text, Qt::CaseInsensitive));
                    point->setHidden(!shown);
                    equipShown = equipShown || shown;
                }
                equip->setHidden(!equipShown);
                bayShown = bayShown || equipShown;
            }
            bay->setHidden(!bayShown);
            siteShown = siteShown || bayShown;
        }
        site->setHidden(!siteShown);
    }
}

int SignalPickerDialog::visiblePoints() const
{
    int count = 0;
    for (QTreeWidgetItemIterator it(m_tree); *it != nullptr; ++it) {
        if (!(*it)->data(0, kIndexRole).isNull() && !(*it)->isHidden()) {
            ++count;
        }
    }
    return count;
}

/* 点了树里的一个点就是选了它；点在设备、间隔上不算选。 */
void SignalPickerDialog::onCurrentChanged(QTreeWidgetItem *item)
{
    if (m_updating) {
        return;
    }
    m_current = item != nullptr && !item->data(0, kIndexRole).isNull()
                    ? item->data(0, kIndexRole).toInt()
                    : -1;
    m_ok->setEnabled(m_current >= 0);
    if (m_current < 0) {
        m_chosen->setText(tr("在树里点一个信号。选区不止一列（行）时，从它起按所在设备的信号表往后"
                             "依次关联。"));
        return;
    }
    const HTDAYSTORE &chosen = m_registrations.at(m_current);
    m_chosen->setText(tr("已选：%1 / %2").arg(chosen.EQUIPNAME, pointText(chosen)));
}

QTreeWidgetItem *SignalPickerDialog::pointItem(int index) const
{
    for (QTreeWidgetItemIterator it(m_tree); *it != nullptr; ++it) {
        if (!(*it)->data(0, kIndexRole).isNull() && (*it)->data(0, kIndexRole).toInt() == index) {
            return *it;
        }
    }
    return nullptr;
}

void SignalPickerDialog::selectSignal(qint64 registrationId)
{
    for (int i = 0; i < m_registrations.size(); ++i) {
        if (m_registrations.at(i).ID == registrationId) {
            m_tree->setCurrentItem(pointItem(i));
            return;
        }
    }
}

bool SignalPickerDialog::hasSignal() const
{
    return m_current >= 0;
}

HTDAYSTORE SignalPickerDialog::signal() const
{
    return m_current >= 0 ? m_registrations.at(m_current) : HTDAYSTORE();
}

QList<HTDAYSTORE> SignalPickerDialog::signalsFrom(int count, int *available) const
{
    QList<HTDAYSTORE> out;
    *available = 0;
    const QTreeWidgetItem *item = pointItem(m_current);
    if (item == nullptr || item->parent() == nullptr) {
        return out;
    }
    const HTDAYSTORE &first = m_registrations.at(m_current);
    const QTreeWidgetItem *equip = item->parent();
    bool started = false;
    for (int i = 0; i < equip->childCount(); ++i) {
        const HTDAYSTORE &point = m_registrations.at(equip->child(i)->data(0, kIndexRole).toInt());
        started = started || equip->child(i) == item;
        if (!started || point.SIGTYPE != first.SIGTYPE || point.STOREMODE != first.STOREMODE) {
            continue;
        }
        ++*available;
        if (out.size() < count) {
            out.append(point);
        }
    }
    return out;
}

void SignalPickerDialog::setFilterText(const QString &text)
{
    m_filter->setText(text);
}


int SignalPickerDialog::statType() const
{
    return m_valueType->currentData().toInt();
}

int SignalPickerDialog::valueType() const
{
    return legacyValueTypeFromStat(statType());
}

qint64 SignalPickerDialog::startOffset() const
{
    return m_startOffset->value();
}

int SignalPickerDialog::decimals() const
{
    return m_decimals->value();
}

bool SignalPickerDialog::hasLimits() const
{
    return statTypeUsesUpLow(statType());
}

double SignalPickerDialog::upLimit() const
{
    return m_upLimit->value();
}

double SignalPickerDialog::lowLimit() const
{
    return m_lowLimit->value();
}

} // namespace report
} // namespace arp
