#include "arp/report/report_source_panel.h"

#include "arp/hisstore/registration_list.h"
#include "arp/hisstore/store_units.h"
#include "arp/report/report_cell.h"
#include "arp/report/report_constants.h"
#include "arp/report/report_history_reader.h"
#include "arp/ui/metrics.h"
#include "arp/ui/text_role.h"

#include <QByteArray>
#include <QComboBox>
#include <QDataStream>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QSet>
#include <QSpinBox>
#include <QStringList>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace arp {
namespace report {

namespace {

// 树节点的种类和数据。
const int kKindRole = Qt::UserRole + 1;
const int kValueRole = Qt::UserRole + 2;
enum NodeKind { NodeGroup = 0, NodeTime = 1, NodeEquip = 2, NodePoint = 3 };
// 编码的版本：改了 payload 的字段时加一，读到别的版本不认。
const qint32 kPayloadVersion = 1;

QString pointText(const HTDAYSTORE &item)
{
    const QString mode = item.STOREMODE == hisstore::kStoreSecond ? ReportSourcePanel::tr("秒级")
                                                                  : ReportSourcePanel::tr("分钟");
    const QString kind = item.SIGTYPE == kSigTypePower ? ReportSourcePanel::tr("遥脉")
                                                       : ReportSourcePanel::tr("遥测");
    const QString name = item.SIGNAME.isEmpty() ? ReportSourcePanel::tr("登记 %1").arg(item.ID)
                                                : item.SIGNAME;
    return ReportSourcePanel::tr("%1（%2 %3）").arg(name, kind, mode);
}

QTreeWidgetItem *node(QTreeWidgetItem *parent, const QString &text, int kind, const QVariant &value,
                      bool draggable)
{
    QTreeWidgetItem *item = new QTreeWidgetItem(parent);
    item->setText(0, text);
    item->setToolTip(0, text);
    item->setData(0, kKindRole, kind);
    item->setData(0, kValueRole, value);
    Qt::ItemFlags flags = Qt::ItemIsEnabled;
    if (draggable) {
        flags |= Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
    }
    item->setFlags(flags);
    return item;
}

void writeRegistration(QDataStream &out, const HTDAYSTORE &item)
{
    out << item.ID << item.SIGTYPE << item.SIGID << item.SIGNAME << item.STOREMODE
        << item.STOREPERIOD << item.SITENAME << item.BAYNAME << item.EQUIPNAME;
}

void readRegistration(QDataStream &in, HTDAYSTORE *item)
{
    in >> item->ID >> item->SIGTYPE >> item->SIGID >> item->SIGNAME >> item->STOREMODE
        >> item->STOREPERIOD >> item->SITENAME >> item->BAYNAME >> item->EQUIPNAME;
}

/* 拖得动的树：拖出去的内容由面板按选中的节点拼（时间项或信号点，设备展开成点）。 */
class SourceTree : public QTreeWidget {
public:
    SourceTree(ReportSourcePanel *panel, QWidget *parent) : QTreeWidget(parent), m_panel(panel) {}

protected:
    QStringList mimeTypes() const override
    {
        return QStringList() << QLatin1String(kReportSourceMime);
    }

    QMimeData *mimeData(const QList<QTreeWidgetItem *> items) const override
    {
        const ReportDropPayload payload = m_panel->payloadFor(items);
        if (!payload.isTime && payload.signalList.isEmpty()) {
            return nullptr;
        }
        return encodeDropPayload(payload);
    }

    Qt::DropActions supportedDropActions() const override { return Qt::CopyAction; }

private:
    ReportSourcePanel *m_panel;
};

} // namespace

QMimeData *encodeDropPayload(const ReportDropPayload &payload)
{
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_6);
    out << kPayloadVersion << payload.isTime << qint32(payload.timeKind)
        << qint32(payload.valueChoice) << qint32(payload.decimals)
        << qint32(payload.signalList.size());
    for (int i = 0; i < payload.signalList.size(); ++i) {
        writeRegistration(out, payload.signalList.at(i));
    }
    QMimeData *mime = new QMimeData;
    mime->setData(QLatin1String(kReportSourceMime), bytes);
    // 拖到别的程序（记事本）里时给一行能看的字。
    QStringList names;
    if (payload.isTime) {
        names << sourceTimeTitle(payload.timeKind);
    }
    for (int i = 0; i < payload.signalList.size(); ++i) {
        names << payload.signalList.at(i).SIGNAME;
    }
    mime->setText(names.join(QLatin1Char('\t')));
    return mime;
}

bool decodeDropPayload(const QMimeData *mime, ReportDropPayload *payload)
{
    if (mime == nullptr || !mime->hasFormat(QLatin1String(kReportSourceMime))) {
        return false;
    }
    QDataStream in(mime->data(QLatin1String(kReportSourceMime)));
    in.setVersion(QDataStream::Qt_5_6);
    qint32 version = 0;
    qint32 timeKind = 0;
    qint32 valueChoice = -1;
    qint32 decimals = 2;
    qint32 count = 0;
    ReportDropPayload read;
    in >> version >> read.isTime >> timeKind >> valueChoice >> decimals >> count;
    if (version != kPayloadVersion || count < 0 || count > 4096) {
        return false;
    }
    read.timeKind = timeKind;
    read.valueChoice = valueChoice;
    read.decimals = decimals;
    for (int i = 0; i < count; ++i) {
        HTDAYSTORE item;
        readRegistration(in, &item);
        read.signalList.append(item);
    }
    if (in.status() != QDataStream::Ok || (!read.isTime && read.signalList.isEmpty())) {
        return false;
    }
    *payload = read;
    return true;
}

QString sourceTimeTitle(int timeKind)
{
    switch (timeKind) {
    case SourceTimeHour:
        return ReportSourcePanel::tr("日报整点 00:00～23:00");
    case SourceTimeQuarter:
        return ReportSourcePanel::tr("日报 15 分钟 96 点");
    case SourceTimeDay:
        return ReportSourcePanel::tr("月报 1～31 日");
    case SourceTimeMonth:
        return ReportSourcePanel::tr("年报 1～12 月");
    case SourceTimeQueryRange:
        return ReportSourcePanel::tr("查询时段");
    default:
        return QString();
    }
}

int sourceTimeSlots(int timeKind)
{
    switch (timeKind) {
    case SourceTimeHour:
        return 24;
    case SourceTimeQuarter:
        return 96;
    case SourceTimeDay:
        return 31;
    case SourceTimeMonth:
        return 12;
    default:
        return 1;
    }
}

int sourceTimeReportType(int timeKind)
{
    switch (timeKind) {
    case SourceTimeHour:
    case SourceTimeQuarter:
        return kReportTypeDaily;
    case SourceTimeDay:
        return kReportTypeMonthly;
    case SourceTimeMonth:
        return kReportTypeYearly;
    default:
        return 0;
    }
}

ReportSourcePanel::ReportSourcePanel(QWidget *parent)
    : QWidget(parent)
    , m_search(new QLineEdit(this))
    , m_kind(new QComboBox(this))
    , m_mode(new QComboBox(this))
    , m_tree(new SourceTree(this, this))
    , m_signalRoot(nullptr)
    , m_value(new QComboBox(this))
    , m_decimals(new QSpinBox(this))
{
    setObjectName(QStringLiteral("report.source"));
    const int gap = ui::Metrics::gap();
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(gap);

    m_search->setObjectName(QStringLiteral("report.source.search"));
    m_search->setPlaceholderText(tr("搜索信号、设备、间隔"));
    m_search->setClearButtonEnabled(true);
    layout->addWidget(m_search);
    QHBoxLayout *filters = new QHBoxLayout;
    filters->setSpacing(gap);
    m_kind->setObjectName(QStringLiteral("report.source.kind"));
    m_kind->addItem(tr("遥测、遥脉"), 0);
    m_kind->addItem(tr("遥测"), kSigTypeAnalog);
    m_kind->addItem(tr("遥脉"), kSigTypePower);
    m_mode->setObjectName(QStringLiteral("report.source.mode"));
    m_mode->addItem(tr("分钟、秒级"), 0);
    m_mode->addItem(tr("分钟"), int(hisstore::kStoreMinute));
    m_mode->addItem(tr("秒级"), int(hisstore::kStoreSecond));
    filters->addWidget(m_kind, 1);
    filters->addWidget(m_mode, 1);
    layout->addLayout(filters);

    m_tree->setObjectName(QStringLiteral("report.source.tree"));
    m_tree->setHeaderHidden(true);
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree->setDragEnabled(true);
    m_tree->setDragDropMode(QAbstractItemView::DragOnly);
    m_tree->setDefaultDropAction(Qt::CopyAction);
    m_tree->setUniformRowHeights(true);
    layout->addWidget(m_tree, 1);

    // 拖入时的统计类别与小数位：缺省自动（日报遥测整点值、遥脉整点时段电度量，月报、年报按周期取
    // 平均、累计）。
    QHBoxLayout *options = new QHBoxLayout;
    options->setSpacing(gap);
    m_value->setObjectName(QStringLiteral("report.source.value"));
    m_value->addItem(tr("统计：自动"), -1);
    const int values[] = {kValueTypeRealtime, kValueTypeMax, kValueTypeMin, kValueTypeAvg,
                          kValueTypeSum};
    for (int i = 0; i < 5; ++i) {
        m_value->addItem(tr("统计：%1").arg(valueTypeTitle(values[i])), values[i]);
    }
    m_value->setToolTip(tr("拖入信号时用的统计类别；自动时日报遥测取整点值、遥脉取整点时段电度量，"
                           "月报、年报遥测取平均、遥脉取累计"));
    m_decimals->setObjectName(QStringLiteral("report.source.decimals"));
    m_decimals->setRange(0, 6);
    m_decimals->setValue(2);
    m_decimals->setPrefix(tr("小数 "));
    m_decimals->setToolTip(tr("拖入信号时的小数位"));
    options->addWidget(m_value, 1);
    options->addWidget(m_decimals);
    layout->addLayout(options);

    connect(m_search, &QLineEdit::textChanged, this, [this]() { applyFilter(); });
    connect(m_kind, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this]() { applyFilter(); });
    connect(m_mode, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this]() { applyFilter(); });
    rebuild();
}

void ReportSourcePanel::setRegistrations(const QList<HTDAYSTORE> &registrations)
{
    m_registrations = registrations;
    rebuild();
}

bool ReportSourcePanel::loadRegistrations(arp::db::Database *db, QString *error)
{
    QList<HTDAYSTORE> list;
    if (db != nullptr) {
        ReportHistoryReader reader(db);
        if (!reader.registrations(&list, error)) {
            setRegistrations(QList<HTDAYSTORE>());
            return false;
        }
    }
    setRegistrations(list);
    return true;
}

void ReportSourcePanel::rebuild()
{
    m_tree->clear();
    QTreeWidgetItem *times =
        node(m_tree->invisibleRootItem(), tr("时间项"), NodeGroup, QVariant(), false);
    const int kinds[] = {SourceTimeHour, SourceTimeQuarter, SourceTimeDay, SourceTimeMonth,
                         SourceTimeQueryRange};
    for (int i = 0; i < 5; ++i) {
        node(times, sourceTimeTitle(kinds[i]), NodeTime, kinds[i], true);
    }
    m_signalRoot = node(m_tree->invisibleRootItem(),
                        m_registrations.isEmpty() ? tr("历史存储信号（没有登记）")
                                                  : tr("历史存储信号"),
                        NodeGroup, QVariant(), false);
    const QString none = tr("（未分组）");
    hisstore::RegistrationList list;
    list.setRegistrations(m_registrations);
    const QList<hisstore::SiteGroup> sites = list.tree();
    for (int s = 0; s < sites.size(); ++s) {
        const hisstore::SiteGroup &siteGroup = sites.at(s);
        QTreeWidgetItem *site = node(m_signalRoot,
                                     siteGroup.SITENAME.isEmpty() ? none : siteGroup.SITENAME,
                                     NodeGroup, QVariant(), false);
        for (int b = 0; b < siteGroup.bays.size(); ++b) {
            const hisstore::BayGroup &bayGroup = siteGroup.bays.at(b);
            QTreeWidgetItem *bay = node(site, bayGroup.BAYNAME.isEmpty() ? none : bayGroup.BAYNAME,
                                        NodeGroup, QVariant(), false);
            for (int e = 0; e < bayGroup.equipments.size(); ++e) {
                const hisstore::EquipGroup &equipGroup = bayGroup.equipments.at(e);
                QTreeWidgetItem *equip =
                    node(bay, equipGroup.EQUIPNAME.isEmpty() ? none : equipGroup.EQUIPNAME,
                         NodeEquip, equipGroup.EQUIPNAME, true);
                for (int p = 0; p < equipGroup.points.size(); ++p) {
                    const int index = equipGroup.points.at(p);
                    node(equip, pointText(m_registrations.at(index)), NodePoint, index, true);
                }
            }
        }
    }
    m_tree->expandAll();
    applyFilter();
}

void ReportSourcePanel::applyFilter()
{
    if (m_signalRoot == nullptr) {
        return;
    }
    const QString text = m_search->text().trimmed();
    const int kind = m_kind->currentData().toInt();
    const int mode = m_mode->currentData().toInt();
    for (int s = 0; s < m_signalRoot->childCount(); ++s) {
        QTreeWidgetItem *site = m_signalRoot->child(s);
        bool siteShown = false;
        for (int b = 0; b < site->childCount(); ++b) {
            QTreeWidgetItem *bay = site->child(b);
            bool bayShown = false;
            for (int e = 0; e < bay->childCount(); ++e) {
                QTreeWidgetItem *equip = bay->child(e);
                bool equipShown = false;
                for (int p = 0; p < equip->childCount(); ++p) {
                    QTreeWidgetItem *point = equip->child(p);
                    const HTDAYSTORE &item =
                        m_registrations.at(point->data(0, kValueRole).toInt());
                    const QString haystack =
                        item.SIGNAME + item.SITENAME + item.BAYNAME + item.EQUIPNAME;
                    const bool shown =
                        (kind == 0 || item.SIGTYPE == kind) && (mode == 0 || item.STOREMODE == mode)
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

void ReportSourcePanel::setFilterText(const QString &text)
{
    m_search->setText(text);
}

void ReportSourcePanel::setKindFilter(int sigType)
{
    m_kind->setCurrentIndex(qMax(0, m_kind->findData(sigType)));
}

void ReportSourcePanel::setModeFilter(int storeMode)
{
    m_mode->setCurrentIndex(qMax(0, m_mode->findData(storeMode)));
}

int ReportSourcePanel::visiblePoints() const
{
    int count = 0;
    for (QTreeWidgetItemIterator it(m_tree); *it != nullptr; ++it) {
        if ((*it)->data(0, kKindRole).toInt() == NodePoint && !(*it)->isHidden()
            && !(*it)->parent()->isHidden()) {
            ++count;
        }
    }
    return count;
}

bool ReportSourcePanel::selectTime(int timeKind)
{
    m_tree->clearSelection();
    for (QTreeWidgetItemIterator it(m_tree); *it != nullptr; ++it) {
        if ((*it)->data(0, kKindRole).toInt() == NodeTime
            && (*it)->data(0, kValueRole).toInt() == timeKind) {
            (*it)->setSelected(true);
            return true;
        }
    }
    return false;
}

bool ReportSourcePanel::selectSignals(const QList<qint64> &registrationIds)
{
    m_tree->clearSelection();
    int found = 0;
    for (int i = 0; i < registrationIds.size(); ++i) {
        for (QTreeWidgetItemIterator it(m_tree); *it != nullptr; ++it) {
            if ((*it)->data(0, kKindRole).toInt() == NodePoint
                && m_registrations.at((*it)->data(0, kValueRole).toInt()).ID
                       == registrationIds.at(i)) {
                (*it)->setSelected(true);
                ++found;
                break;
            }
        }
    }
    return found == registrationIds.size();
}

bool ReportSourcePanel::selectEquipment(const QString &equipName)
{
    m_tree->clearSelection();
    for (QTreeWidgetItemIterator it(m_tree); *it != nullptr; ++it) {
        if ((*it)->data(0, kKindRole).toInt() == NodeEquip
            && (*it)->data(0, kValueRole).toString() == equipName) {
            (*it)->setSelected(true);
            return true;
        }
    }
    return false;
}

ReportDropPayload ReportSourcePanel::selectionPayload() const
{
    // 按树里的次序：选的先后不影响铺开的次序，同一设备的信号按设备的信号表排。
    QList<QTreeWidgetItem *> items;
    for (QTreeWidgetItemIterator it(m_tree, QTreeWidgetItemIterator::Selected); *it != nullptr;
         ++it) {
        items << *it;
    }
    return payloadFor(items);
}

ReportDropPayload ReportSourcePanel::payloadFor(const QList<QTreeWidgetItem *> &items) const
{
    ReportDropPayload payload;
    payload.valueChoice = valueChoice();
    payload.decimals = decimals();
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i)->data(0, kKindRole).toInt() == NodeTime) {
            payload.isTime = true;
            payload.timeKind = items.at(i)->data(0, kValueRole).toInt();
            return payload;
        }
    }
    QSet<qint64> taken;
    const auto take = [this, &payload, &taken](const QTreeWidgetItem *point) {
        if (point->isHidden()) {
            return;
        }
        const HTDAYSTORE &item = m_registrations.at(point->data(0, kValueRole).toInt());
        if (!taken.contains(item.ID)) {
            taken.insert(item.ID);
            payload.signalList.append(item);
        }
    };
    for (int i = 0; i < items.size(); ++i) {
        const QTreeWidgetItem *item = items.at(i);
        const int kind = item->data(0, kKindRole).toInt();
        if (kind == NodePoint) {
            take(item);
        } else if (kind == NodeEquip) {
            for (int p = 0; p < item->childCount(); ++p) {
                take(item->child(p));
            }
        }
    }
    return payload;
}

int ReportSourcePanel::valueChoice() const
{
    return m_value->currentData().toInt();
}

void ReportSourcePanel::setValueChoice(int valueType)
{
    m_value->setCurrentIndex(qMax(0, m_value->findData(valueType)));
}

int ReportSourcePanel::decimals() const
{
    return m_decimals->value();
}

void ReportSourcePanel::setDecimals(int decimals)
{
    m_decimals->setValue(decimals);
}

} // namespace report
} // namespace arp
