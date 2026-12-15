#include "equip_picker.h"

#include "arp/studio/studio_store.h"
#include "arp/ui/metrics.h"
#include "arp/ui/widgets.h"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QHash>
#include <QLineEdit>
#include <QMap>
#include <QPushButton>
#include <QScreen>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QWindow>

namespace arp {
namespace canvas {

namespace {

QString trPicker(const char *text) {
    return QCoreApplication::translate("arp::canvas::EquipPickerDialog", text);
}

const int kEquipRole = Qt::UserRole + 1;

QString nameOf(const arp::studio::StudioStore *store, const QString &table, const QString &key,
               const QString &nameColumn, qint64 id, const QString &fallback) {
    const int row = store->findRow(table, key, QString::number(id));
    const QString name = row < 0 ? QString() : store->cell(table, row, nameColumn).trimmed();
    return name.isEmpty() ? fallback.arg(id) : name;
}

}  // namespace

EquipPickerDialog::EquipPickerDialog(const arp::studio::StudioStore *store, QWidget *parent)
    : QDialog(parent), m_search(new QLineEdit(this)), m_tree(new QTreeWidget(this)), m_ok(nullptr) {
    setObjectName(QStringLiteral("equipPicker"));
    setWindowTitle(trPicker("选择设备"));
    setModal(true);
    m_search->setObjectName(QStringLiteral("equipPicker.search"));
    m_search->setPlaceholderText(trPicker("搜索设备名或设备号"));
    m_search->setClearButtonEnabled(true);
    m_tree->setObjectName(QStringLiteral("equipPicker.tree"));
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
    connect(m_search, &QLineEdit::textChanged, this,
            [this](const QString &text) { arp::ui::TreeFilter::apply(m_tree, text.trimmed()); });
    connect(m_tree, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *item, QTreeWidgetItem *) {
                m_ok->setEnabled(item != nullptr && item->data(0, kEquipRole).toLongLong() > 0);
            });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int) {
        if (item->data(0, kEquipRole).toLongLong() > 0) {
            accept();
        }
    });
    if (store != nullptr) {
        fill(store);
    }
    const QFontMetrics metrics(font());
    QSize size(metrics.averageCharWidth() * 48, metrics.height() * 28);
    const QWidget *host = parent != nullptr ? parent->window() : nullptr;
    const QScreen *screen = (host != nullptr && host->windowHandle() != nullptr &&
                             host->windowHandle()->screen() != nullptr)
                                ? host->windowHandle()->screen()
                                : QGuiApplication::primaryScreen();
    if (screen != nullptr) {
        size = size.boundedTo(screen->availableGeometry().size() * 9 / 10);
    }
    resize(size);
}

QTreeWidget *EquipPickerDialog::tree() const { return m_tree; }

void EquipPickerDialog::fill(const arp::studio::StudioStore *store) {
    const QString equipTable = QStringLiteral("CFGEQUIP");
    const QString bayTable = QStringLiteral("CFGBAY");
    QHash<qint64, QString> typeNames;
    for (int r = 0; r < store->rowCount(QStringLiteral("STDEQUIPTYPE")); ++r) {
        typeNames.insert(
            store->cell(QStringLiteral("STDEQUIPTYPE"), r, QStringLiteral("EQUIPTYPEID")).toLongLong(),
            store->cell(QStringLiteral("STDEQUIPTYPE"), r, QStringLiteral("EQUIPTYPENAME")).trimmed());
    }
    // 厂站 → 间隔 → 设备的行号；间隔按 CFGBAY.SITEID 挂，间隔不在库里的挂到厂站 0。
    typedef QMap<qint64, QMap<qint64, QList<int> > > Places;
    Places places;
    for (int r = 0; r < store->rowCount(equipTable); ++r) {
        const qint64 bay = store->cell(equipTable, r, QStringLiteral("BAYID")).toLongLong();
        const int bayRow = store->findRow(bayTable, QStringLiteral("BAYID"), QString::number(bay));
        const qint64 site =
            bayRow < 0 ? 0 : store->cell(bayTable, bayRow, QStringLiteral("SITEID")).toLongLong();
        places[site][bay].append(r);
    }
    for (Places::const_iterator s = places.constBegin(); s != places.constEnd(); ++s) {
        QTreeWidgetItem *site = new QTreeWidgetItem(m_tree);
        site->setText(0, nameOf(store, QStringLiteral("CFGSITE"), QStringLiteral("SITEID"),
                                QStringLiteral("SITENAME"), s.key(), trPicker("厂站 %1")));
        for (QMap<qint64, QList<int> >::const_iterator b = s.value().constBegin();
             b != s.value().constEnd(); ++b) {
            QTreeWidgetItem *bay = new QTreeWidgetItem(site);
            bay->setText(0, nameOf(store, bayTable, QStringLiteral("BAYID"),
                                   QStringLiteral("BAYNAME"), b.key(), trPicker("间隔 %1")));
            for (int i = 0; i < b.value().size(); ++i) {
                const int row = b.value().at(i);
                const qint64 id = store->cell(equipTable, row, QStringLiteral("EQUIPID")).toLongLong();
                const QString name = store->cell(equipTable, row, QStringLiteral("EQUIPNAME")).trimmed();
                const QString type = typeNames.value(
                    store->cell(equipTable, row, QStringLiteral("EQUIPTYPE")).toLongLong());
                // 列调度标识（有的话）、设备名称和设备类型，画接线图时按调度编号找设备。
                const QString label =
                    store->cell(equipTable, row, QStringLiteral("EQUIPDISPLABEL")).trimmed();
                QStringList parts;
                if (!label.isEmpty() && !name.startsWith(label)) {
                    parts << label;
                }
                parts << (name.isEmpty() ? QString::number(id) : name);
                if (!type.isEmpty()) {
                    parts << trPicker("（%1）").arg(type);
                }
                QTreeWidgetItem *equip = new QTreeWidgetItem(bay);
                equip->setText(0, parts.join(QLatin1Char(' ')));
                equip->setData(0, kEquipRole, id);
                equip->setToolTip(0, type.isEmpty() ? trPicker("设备号 %1").arg(id)
                                                    : trPicker("%1，设备号 %2").arg(type).arg(id));
            }
        }
    }
    m_tree->expandToDepth(1);
}

qint64 EquipPickerDialog::selectedEquip() const {
    const QTreeWidgetItem *item = m_tree->currentItem();
    return item == nullptr ? 0 : item->data(0, kEquipRole).toLongLong();
}

bool EquipPickerDialog::selectEquip(qint64 equipId) {
    QTreeWidgetItemIterator it(m_tree);
    for (; *it != nullptr; ++it) {
        if ((*it)->data(0, kEquipRole).toLongLong() == equipId) {
            m_tree->setCurrentItem(*it);
            m_tree->scrollToItem(*it);
            return true;
        }
    }
    return false;
}

}  // namespace canvas
}  // namespace arp
