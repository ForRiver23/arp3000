#include "signal_picker.h"

#include "arp/studio/studio_store.h"
#include "arp/ui/metrics.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLineEdit>
#include <QMap>
#include <QPair>
#include <QPushButton>
#include <QScreen>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

namespace arp {
namespace canvas {

namespace {

QString trPicker(const char *text) {
    return QCoreApplication::translate("arp::canvas::SignalPickerDialog", text);
}

const int kKindRole = Qt::UserRole + 1;
const int kSignalRole = Qt::UserRole + 2;

/* 四遥点表的表名、主键列、名称列和标题。 */
struct PointTable {
    PointTableKind kind;
    const char *table;
    const char *key;
    const char *name;
    const char *title;
};

const PointTable kTables[] = {
    {PointTableKind::RtAnalog, "RTANALOG", "YCSIGNALID", "YCSIGNALNAME", "遥测"},
    {PointTableKind::RtDigital, "RTDIGITAL", "YXSIGNALID", "YXSIGNALNAME", "遥信"},
    {PointTableKind::RtControl, "RTCONTROL", "CTRLSIGNALID", "CTRLSIGNALNAME", "遥控"},
    {PointTableKind::RtPower, "RTPOWER", "YMSIGNALID", "YMSIGNALNAME", "遥脉"},
    {PointTableKind::ArpSet, "ARPSET", "YSSIGNALID", "YSSIGNALNAME", "遥设"},
};

QString nameOf(const arp::studio::StudioStore *store, const QString &table, const QString &key,
               const QString &nameColumn, qint64 id, const QString &fallback) {
    const int row = store->findRow(table, key, QString::number(id));
    const QString name = row < 0 ? QString() : store->cell(table, row, nameColumn).trimmed();
    return name.isEmpty() ? fallback.arg(id) : name;
}

}  // namespace

SignalPickerDialog::SignalPickerDialog(const arp::studio::StudioStore *store,
                                       const QList<PointTableKind> &kinds, QWidget *parent,
                                       ControlChannel channel)
    : QDialog(parent), m_search(new QLineEdit(this)), m_tree(new QTreeWidget(this)), m_ok(nullptr) {
    setObjectName(QStringLiteral("signalPicker"));
    setWindowTitle(trPicker("数据库链接"));
    setModal(true);
    m_search->setObjectName(QStringLiteral("signalPicker.search"));
    m_search->setPlaceholderText(trPicker("搜索点名或点号"));
    m_search->setClearButtonEnabled(true);
    m_tree->setObjectName(QStringLiteral("signalPicker.tree"));
    m_tree->setHeaderHidden(true);
    m_tree->setUniformRowHeights(true);
    QDialogButtonBox *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    m_ok->setText(trPicker("确定"));
    m_ok->setEnabled(false);
    buttons->button(QDialogButtonBox::Cancel)->setText(trPicker("取消"));
    const int gap = arp::ui::Metrics::gap();
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    root->setSpacing(gap * 2);
    root->addWidget(m_search);
    root->addWidget(m_tree, 1);
    root->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_search, &QLineEdit::textChanged, this, [this]() { applyFilter(); });
    connect(m_tree, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *item, QTreeWidgetItem *) {
                m_ok->setEnabled(item != nullptr && item->data(0, kSignalRole).toLongLong() > 0);
            });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int) {
        if (item->data(0, kSignalRole).toLongLong() > 0) {
            accept();
        }
    });
    fill(store, kinds, channel);
    const QFontMetrics metrics(font());
    QSize size(metrics.averageCharWidth() * 56, metrics.height() * 30);
    const QScreen *screen =
        parent != nullptr && parent->screen() != nullptr ? parent->screen() : nullptr;
    if (screen != nullptr) {
        size = size.boundedTo(screen->availableGeometry().size() * 9 / 10);
    }
    resize(size);
}

QTreeWidget *SignalPickerDialog::tree() const { return m_tree; }

void SignalPickerDialog::fill(const arp::studio::StudioStore *store,
                              const QList<PointTableKind> &kinds, ControlChannel channel) {
    // 点按自己的 SITEID、BAYID、UNITID 挂，库里没有的厂站、间隔、装置也照样列出（名称用编号）。
    typedef QMap<qint64, QMap<qint64, QMap<qint64, QList<QPair<int, int> > > > > Places;
    Places places;
    for (size_t t = 0; t < sizeof(kTables) / sizeof(kTables[0]); ++t) {
        if (!kinds.contains(kTables[t].kind)) {
            continue;
        }
        const QString table = QLatin1String(kTables[t].table);
        for (int r = 0; r < store->rowCount(table); ++r) {
            // 控制点按通道筛：遥控元件不列遥调点，遥调元件不列遥控点。
            if (kTables[t].kind == PointTableKind::RtControl && channel != ControlChannel::Any) {
                const bool regulating =
                    controlTypeIsRegulating(store->cell(table, r, QStringLiteral("CONTROLTYPE")).toLongLong());
                if (regulating != (channel == ControlChannel::Regulating)) {
                    continue;
                }
            }
            const qint64 site = store->cell(table, r, QStringLiteral("SITEID")).toLongLong();
            const qint64 bay = store->cell(table, r, QStringLiteral("BAYID")).toLongLong();
            const qint64 unit = store->cell(table, r, QStringLiteral("UNITID")).toLongLong();
            places[site][bay][unit].append(qMakePair(int(t), r));
        }
    }
    for (Places::const_iterator s = places.constBegin(); s != places.constEnd(); ++s) {
        QTreeWidgetItem *site = new QTreeWidgetItem(m_tree);
        site->setText(0, nameOf(store, QStringLiteral("CFGSITE"), QStringLiteral("SITEID"),
                                QStringLiteral("SITENAME"), s.key(), trPicker("厂站 %1")));
        for (QMap<qint64, QMap<qint64, QList<QPair<int, int> > > >::const_iterator b =
                 s.value().constBegin();
             b != s.value().constEnd(); ++b) {
            QTreeWidgetItem *bay = new QTreeWidgetItem(site);
            bay->setText(0, nameOf(store, QStringLiteral("CFGBAY"), QStringLiteral("BAYID"),
                                   QStringLiteral("BAYNAME"), b.key(), trPicker("间隔 %1")));
            for (QMap<qint64, QList<QPair<int, int> > >::const_iterator u = b.value().constBegin();
                 u != b.value().constEnd(); ++u) {
                QTreeWidgetItem *unit = new QTreeWidgetItem(bay);
                unit->setText(0,
                              nameOf(store, QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"),
                                     QStringLiteral("UNITNAME"), u.key(), trPicker("装置 %1")));
                QMap<int, QTreeWidgetItem *> groups;
                for (int i = 0; i < u.value().size(); ++i) {
                    const PointTable &def = kTables[u.value().at(i).first];
                    const int row = u.value().at(i).second;
                    QTreeWidgetItem *group = groups.value(u.value().at(i).first, nullptr);
                    if (group == nullptr) {
                        group = new QTreeWidgetItem(unit);
                        // 遥调元件列出的控制点是遥调通道。
                        group->setText(0, def.kind == PointTableKind::RtControl &&
                                                  channel == ControlChannel::Regulating
                                              ? trPicker("遥调")
                                              : trPicker(def.title));
                        groups.insert(u.value().at(i).first, group);
                    }
                    const QString table = QLatin1String(def.table);
                    const qint64 id = store->cell(table, row, QLatin1String(def.key)).toLongLong();
                    QTreeWidgetItem *point = new QTreeWidgetItem(group);
                    point->setText(0, QStringLiteral("%1  %2").arg(id).arg(
                                          store->cell(table, row, QLatin1String(def.name))));
                    point->setData(0, kKindRole, int(def.kind));
                    point->setData(0, kSignalRole, id);
                    point->setToolTip(0, trPicker("%1，点号 %2").arg(trPicker(def.title)).arg(id));
                }
            }
        }
    }
    m_tree->expandToDepth(2);
}

bool SignalPickerDialog::filterItem(QTreeWidgetItem *item, const QString &needle) {
    bool any = false;
    for (int i = 0; i < item->childCount(); ++i) {
        any = filterItem(item->child(i), needle) || any;
    }
    const bool match = item->childCount() == 0 &&
                       (needle.isEmpty() || item->text(0).contains(needle, Qt::CaseInsensitive));
    item->setHidden(!(match || any));
    return match || any;
}

void SignalPickerDialog::applyFilter() {
    const QString needle = m_search->text().trimmed();
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        filterItem(m_tree->topLevelItem(i), needle);
    }
    if (!needle.isEmpty()) {
        m_tree->expandAll();
    }
}

bool SignalPickerDialog::selected(PointTableKind *kind, qint64 *signalId) const {
    const QTreeWidgetItem *item = m_tree->currentItem();
    if (item == nullptr || item->data(0, kSignalRole).toLongLong() <= 0) {
        return false;
    }
    *kind = static_cast<PointTableKind>(item->data(0, kKindRole).toInt());
    *signalId = item->data(0, kSignalRole).toLongLong();
    return true;
}

bool SignalPickerDialog::selectPoint(PointTableKind kind, qint64 signalId) {
    QTreeWidgetItemIterator it(m_tree);
    for (; *it != nullptr; ++it) {
        if ((*it)->data(0, kSignalRole).toLongLong() == signalId &&
            (*it)->data(0, kKindRole).toInt() == int(kind)) {
            m_tree->setCurrentItem(*it);
            return true;
        }
    }
    return false;
}

}  // namespace canvas
}  // namespace arp
