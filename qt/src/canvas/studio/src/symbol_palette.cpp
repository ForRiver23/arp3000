#include "symbol_palette.h"

#include "arp/studio/drag_mime.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/symbols/symbol_catalog.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/symbols/symbol_renderer.h"
#include "arp/ui/metrics.h"
#include "arp/ui/symbol_colors.h"
#include "color_swatch.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QFont>
#include <QFontMetrics>
#include <QHash>
#include <QIcon>
#include <QIconEngine>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QPair>
#include <QPixmap>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace arp {
namespace canvas {

namespace {

QString trPalette(const char *text) {
    return QCoreApplication::translate("arp::canvas::SymbolPalette", text);
}

/* 列表项上存的数据：段标题还是图元格，图元格的 GRAID 和名称。 */
const int kHeaderRole = Qt::UserRole + 1;
const int kGraIdRole = Qt::UserRole + 2;
const int kNameRole = Qt::UserRole + 3;

/* 一次设备（有端子、接进电气接线的图元）按电压等级着色；曲线、信号灯、压板、目录型标注没有端子。 */
bool takesVoltage(symbols::SymbolKind kind) {
    return !symbols::SymbolKindTable::info(kind).terminals.isEmpty();
}

const qreal kNoVoltage = 0.0;

/* 按要的尺寸现画图元，任意缩放比都清楚。底色同编辑画布（黑底，studio-frame 第 2 节），图形按设计
 * 尺寸的宽高比放在正中，四周留一成空；一次设备按电压等级着色。 */
class SymbolIconEngine : public QIconEngine {
public:
    SymbolIconEngine(symbols::SymbolKind kind, double voltageKv)
        : m_kind(kind), m_voltageKv(voltageKv) {}

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override {
        Q_UNUSED(state);
        QSizeF design = symbols::SymbolKindTable::info(m_kind).size;
        if (rect.isEmpty() || design.isEmpty()) {
            return;
        }
        // 母线这类细长图元按原比例缩进格子就只剩一根细线；预览里长宽比最多 4:1。
        const qreal kMaxAspect = 4.0;
        design.setWidth(qMin(design.width(), design.height() * kMaxAspect));
        design.setHeight(qMin(design.height(), design.width() * kMaxAspect));
        const QRectF room = QRectF(rect).adjusted(rect.width() * 0.1, rect.height() * 0.1,
                                                 -rect.width() * 0.1, -rect.height() * 0.1);
        const qreal scale = qMin(room.width() / design.width(), room.height() / design.height());
        QRectF target(QPointF(0.0, 0.0), design * scale);
        target.moveCenter(room.center());
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->fillRect(rect, QColor(0, 0, 0));
        if (mode == QIcon::Disabled) {
            painter->setOpacity(0.4);
        }
        symbols::SymbolLook look;
        look.onDark = true;
        look.voltageKv = takesVoltage(m_kind) ? m_voltageKv : kNoVoltage;
        if (symbols::SymbolRenderer::isGauge(m_kind)) {
            look = symbols::SymbolRenderer::gaugeSample(m_kind, look);
        }
        symbols::SymbolRenderer::paint(painter, m_kind, symbols::SymbolKindTable::editState(m_kind), target,
                                       look);
        painter->restore();
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        if (size.isEmpty()) {
            return QPixmap();
        }
        QPixmap result(size);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        paint(&painter, QRect(QPoint(0, 0), size), mode, state);
        return result;
    }

    QIconEngine *clone() const override { return new SymbolIconEngine(m_kind, m_voltageKv); }

private:
    symbols::SymbolKind m_kind;
    double m_voltageKv;
};

/* 段标题占满一整行，图元格大小一样。 */
class TileDelegate : public QStyledItemDelegate {
public:
    TileDelegate(QListWidget *list, const QSize &tile) : QStyledItemDelegate(list), m_list(list), m_tile(tile) {}

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        if (index.data(kHeaderRole).toBool()) {
            const int width = m_list->viewport()->width() - 2 * m_list->spacing() - 1;
            return QSize(qMax(width, m_tile.width()),
                         QStyledItemDelegate::sizeHint(option, index).height() + arp::ui::Metrics::gap());
        }
        return m_tile;
    }

private:
    QListWidget *m_list;
    QSize m_tile;
};

/* 拖出去的数据：「GRAID|名称|电压等级（千伏，0 不着色）」；前两段和原来模板树一致。 */
class TileList : public QListWidget {
public:
    TileList(QWidget *parent, const SymbolPalette *palette)
        : QListWidget(parent), m_palette(palette) {}

protected:
    QStringList mimeTypes() const override {
        return QStringList() << QLatin1String(arp::studio::kSymbolMimeType);
    }

    QMimeData *mimeData(const QList<QListWidgetItem *> items) const override {
        if (items.isEmpty() || items.first()->data(kHeaderRole).toBool()) {
            return nullptr;
        }
        QMimeData *mime = new QMimeData;
        const QListWidgetItem *item = items.first();
        mime->setData(QLatin1String(arp::studio::kSymbolMimeType),
                      (QString::number(item->data(kGraIdRole).toLongLong()) + QLatin1Char('|') +
                       item->data(kNameRole).toString() + QLatin1Char('|') +
                       QString::number(m_palette->voltageKv()))
                          .toUtf8());
        return mime;
    }

    void resizeEvent(QResizeEvent *event) override {
        QListWidget::resizeEvent(event);
        // 段标题的宽度跟着视口走，宽度变了要重新排。
        doItemsLayout();
    }

private:
    const SymbolPalette *m_palette;
};

}  // namespace

SymbolPalette::SymbolPalette(arp::studio::StudioContext *context, QWidget *parent)
    : QWidget(parent),
      m_search(new QLineEdit(this)),
      m_voltage(new QComboBox(this)),
      m_list(new TileList(this, this)) {
    setObjectName(QStringLiteral("nav.symbols"));
    m_search->setObjectName(QStringLiteral("nav.symbols.search"));
    m_search->setPlaceholderText(trPalette("搜索图元名称或编号"));
    m_search->setClearButtonEnabled(true);
    m_list->setObjectName(QStringLiteral("nav.symbols.list"));
    // 电压等级：「不着色」加各级，每项前面一块色样；缺省 35kV。
    m_voltage->setObjectName(QStringLiteral("nav.symbols.voltage"));
    m_voltage->setToolTip(trPalette("一次设备的预览和拖到画布上的图元按这个电压等级着色"));
    m_voltage->addItem(trPalette("不着色"), kNoVoltage);
    const QList<double> levels = arp::ui::SymbolColors::voltageLevels();
    for (int i = 0; i < levels.size(); ++i) {
        m_voltage->addItem(QIcon(colorSwatch(m_voltage->fontMetrics(),
                                             arp::ui::SymbolColors::voltage(levels.at(i)))),
                           arp::ui::SymbolColors::voltageName(levels.at(i)), levels.at(i));
    }
    m_voltage->setCurrentIndex(qMax(0, m_voltage->findData(35.0)));
    connect(m_voltage, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this]() { repaintPreviews(); });

    // 格子大小按字体量：预览图三行字高，格宽再留出名称的余量。
    const QFontMetrics metrics(font());
    const int gap = arp::ui::Metrics::gap();
    const int side = metrics.height() * 3;
    const QSize tile(side + gap * 6, side + metrics.height() + gap * 3);
    m_list->setViewMode(QListView::IconMode);
    m_list->setMovement(QListView::Static);
    m_list->setResizeMode(QListView::Adjust);
    m_list->setFlow(QListView::LeftToRight);
    m_list->setWrapping(true);
    m_list->setWordWrap(false);
    m_list->setTextElideMode(Qt::ElideRight);
    m_list->setUniformItemSizes(false);
    m_list->setSpacing(gap);
    m_list->setIconSize(QSize(side, side));
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setDragEnabled(true);
    m_list->setDragDropMode(QAbstractItemView::DragOnly);
    m_list->setDefaultDropAction(Qt::CopyAction);
    m_list->setItemDelegate(new TileDelegate(m_list, tile));

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(gap);
    root->addWidget(m_search);
    root->addWidget(m_voltage);
    root->addWidget(m_list, 1);

    connect(m_search, &QLineEdit::textChanged, this, [this]() { applyFilter(); });
    fill(context);
}

QListWidget *SymbolPalette::list() const {
    return m_list;
}

QLineEdit *SymbolPalette::searchBox() const {
    return m_search;
}

QComboBox *SymbolPalette::voltageBox() const {
    return m_voltage;
}

double SymbolPalette::voltageKv() const {
    return m_voltage->currentData().toDouble();
}

void SymbolPalette::setVoltageKv(double kv) {
    const int index = m_voltage->findData(kv);
    if (index >= 0) {
        m_voltage->setCurrentIndex(index);
    }
}

QPixmap SymbolPalette::preview(qint64 graId, int side) const {
    SymbolIconEngine engine(static_cast<symbols::SymbolKind>(graId), voltageKv());
    return engine.pixmap(QSize(side, side), QIcon::Normal, QIcon::Off);
}

/* 换了电压等级，全部格子按新的颜色重画。 */
void SymbolPalette::repaintPreviews() {
    const double kv = voltageKv();
    for (int i = 0; i < m_list->count(); ++i) {
        QListWidgetItem *item = m_list->item(i);
        if (!item->data(kHeaderRole).toBool()) {
            item->setIcon(QIcon(new SymbolIconEngine(
                static_cast<symbols::SymbolKind>(item->data(kGraIdRole).toLongLong()), kv)));
        }
    }
}

void SymbolPalette::fill(arp::studio::StudioContext *context) {
    const arp::studio::StudioStore *store = context->store();
    QList<QPair<qint64, QString> > groups;
    QHash<qint64, QList<QPair<qint64, QString> > > symbolsOf;
    if (store->rowCount(QStringLiteral("SYMBOLFILEINFO")) > 0) {
        for (int r = 0; r < store->rowCount(QStringLiteral("SYMBOLGRPINFO")); ++r) {
            groups.append(qMakePair(
                store->cell(QStringLiteral("SYMBOLGRPINFO"), r, QStringLiteral("GRPID")).toLongLong(),
                store->cell(QStringLiteral("SYMBOLGRPINFO"), r, QStringLiteral("GRPNAME"))));
        }
        for (int r = 0; r < store->rowCount(QStringLiteral("SYMBOLFILEINFO")); ++r) {
            symbolsOf[store->cell(QStringLiteral("SYMBOLFILEINFO"), r, QStringLiteral("GRPID")).toLongLong()]
                .append(qMakePair(
                    store->cell(QStringLiteral("SYMBOLFILEINFO"), r, QStringLiteral("GRAID")).toLongLong(),
                    store->cell(QStringLiteral("SYMBOLFILEINFO"), r, QStringLiteral("GRANAME"))));
        }
    } else {
        const QList<arp::SYMBOLGRPINFO> builtin = symbols::SymbolCatalog::builtinGroups();
        for (int i = 0; i < builtin.size(); ++i) {
            groups.append(qMakePair(builtin.at(i).GRPID, builtin.at(i).GRPNAME));
            const QVector<arp::SYMBOLFILEINFO> files =
                symbols::SymbolCatalog::symbolsInGroup(builtin.at(i).GRPID);
            for (int f = 0; f < files.size(); ++f) {
                symbolsOf[builtin.at(i).GRPID].append(qMakePair(files.at(f).GRAID, files.at(f).GRANAME));
            }
        }
    }
    QFont bold = font();
    bold.setBold(true);
    for (int g = 0; g < groups.size(); ++g) {
        const QList<QPair<qint64, QString> > list = symbolsOf.value(groups.at(g).first);
        QList<QListWidgetItem *> tiles;
        for (int i = 0; i < list.size(); ++i) {
            const symbols::SymbolKind kind = static_cast<symbols::SymbolKind>(list.at(i).first);
            if (!symbols::SymbolKindTable::contains(kind)) {
                continue;
            }
            QListWidgetItem *item = new QListWidgetItem(
                QIcon(new SymbolIconEngine(kind, voltageKv())), list.at(i).second);
            item->setData(kGraIdRole, list.at(i).first);
            item->setData(kNameRole, list.at(i).second);
            item->setToolTip(trPalette("%1（GRAID %2）\n拖到画布上放置").arg(list.at(i).second).arg(list.at(i).first));
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
            tiles.append(item);
        }
        if (tiles.isEmpty()) {
            continue;
        }
        QListWidgetItem *header = new QListWidgetItem(groups.at(g).second.trimmed().isEmpty()
                                                          ? QString::number(groups.at(g).first)
                                                          : groups.at(g).second.trimmed());
        header->setData(kHeaderRole, true);
        header->setData(Qt::TextAlignmentRole, int(Qt::AlignLeft | Qt::AlignBottom));
        header->setFont(bold);
        header->setFlags(Qt::ItemIsEnabled);
        m_list->addItem(header);
        for (int i = 0; i < tiles.size(); ++i) {
            m_list->addItem(tiles.at(i));
        }
    }
}

/* 名称或 GRAID 含搜索词的图元留下；段里一个都不剩时段标题也收起。 */
void SymbolPalette::applyFilter() {
    const QString needle = m_search->text().trimmed();
    QListWidgetItem *header = nullptr;
    bool any = false;
    for (int i = 0; i <= m_list->count(); ++i) {
        QListWidgetItem *item = i < m_list->count() ? m_list->item(i) : nullptr;
        if (item == nullptr || item->data(kHeaderRole).toBool()) {
            if (header != nullptr) {
                header->setHidden(!any);
            }
            header = item;
            any = false;
            continue;
        }
        const bool match = needle.isEmpty() || item->data(kNameRole).toString().contains(needle, Qt::CaseInsensitive) ||
                           QString::number(item->data(kGraIdRole).toLongLong()) == needle;
        item->setHidden(!match);
        any = any || match;
    }
}

}  // namespace canvas
}  // namespace arp
