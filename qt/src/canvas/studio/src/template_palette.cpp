#include "template_palette.h"

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/template_repository.h"
#include "arp/canvas/wiring_scene.h"
#include "arp/studio/drag_mime.h"
#include "arp/studio/studio_context.h"
#include "arp/ui/metrics.h"
#include "arp/ui/widgets.h"

#include <QCoreApplication>
#include <QFontMetrics>
#include <QIcon>
#include <QInputDialog>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QVBoxLayout>

namespace arp {
namespace canvas {

namespace {

const int kGraIdRole = Qt::UserRole + 1;

QString trTemplates(const char *text) {
    return QCoreApplication::translate("arp::canvas::TemplatePalette", text);
}

/* 拖出去的数据是模板的 GRAID。 */
class TemplateList : public QListWidget {
public:
    explicit TemplateList(QWidget *parent) : QListWidget(parent) {}

protected:
    QStringList mimeTypes() const override {
        return QStringList() << QLatin1String(arp::studio::kTemplateMimeType);
    }

    QMimeData *mimeData(const QList<QListWidgetItem *> items) const override {
        if (items.isEmpty()) {
            return nullptr;
        }
        QMimeData *mime = new QMimeData;
        mime->setData(QLatin1String(arp::studio::kTemplateMimeType),
                      QString::number(items.first()->data(kGraIdRole).toLongLong()).toUtf8());
        return mime;
    }
};

}  // namespace

TemplatePalette::TemplatePalette(arp::studio::StudioContext *context, QWidget *parent)
    : QWidget(parent),
      m_context(context),
      m_repository(TemplateRepository::of(context)),
      m_list(new TemplateList(this)) {
    setObjectName(QStringLiteral("nav.templates"));
    const QFontMetrics metrics(font());
    const int gap = arp::ui::Metrics::gap();
    const int side = metrics.height() * 4;
    // 格子大小一样（同「设备」页签的图元格：预览图下面一行名称，长名称截断），排得整齐。
    m_tile = QSize(side + gap * 6, side + metrics.height() + gap * 3);
    m_list->setObjectName(QStringLiteral("templates.list"));
    m_list->setViewMode(QListView::IconMode);
    m_list->setMovement(QListView::Static);
    m_list->setResizeMode(QListView::Adjust);
    m_list->setFlow(QListView::LeftToRight);
    m_list->setWrapping(true);
    m_list->setWordWrap(false);
    m_list->setTextElideMode(Qt::ElideRight);
    m_list->setSpacing(gap);
    m_list->setIconSize(QSize(side, side));
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setDragEnabled(true);
    m_list->setDragDropMode(QAbstractItemView::DragOnly);
    m_list->setDefaultDropAction(Qt::CopyAction);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    // 贴边，同「设备」页签：切页签时内容的边不跳。
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(gap);
    root->addWidget(m_list, 1);
    connect(m_repository, &TemplateRepository::changed, this, [this]() { refill(); });
    connect(m_list, &QListWidget::customContextMenuRequested, this, &TemplatePalette::showMenu);
    refill();
}

QListWidget *TemplatePalette::list() const { return m_list; }

QPixmap TemplatePalette::preview(const TemplateEntry &entry, const QSize &size,
                                 qreal devicePixelRatio) {
    const qreal ratio = qMax<qreal>(1.0, devicePixelRatio);
    QPixmap pixmap(size * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::black);
    CanvasDocument document;
    QString error;
    if (entry.content.isEmpty() || !document.sceneData().loadFromQtContent(entry.content, &error)) {
        return pixmap;
    }
    // 按运行画面的样子画（黑底、不画端子和选中框），基本图形和图元都有。
    WiringScene scene;
    scene.setRuntimeLook(true);
    scene.setDocument(&document);
    const QRectF content = scene.itemsBoundingRect();
    if (content.isEmpty()) {
        return pixmap;
    }
    const QRectF room = QRectF(QPointF(0.0, 0.0), QSizeF(size))
                            .adjusted(size.width() * 0.08, size.height() * 0.08,
                                      -size.width() * 0.08, -size.height() * 0.08);
    const qreal scale = qMin(room.width() / content.width(), room.height() / content.height());
    QRectF target(QPointF(0.0, 0.0), content.size() * scale);
    target.moveCenter(room.center());
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    scene.render(&painter, target, content);
    return pixmap;
}

void TemplatePalette::refill() {
    m_list->clear();
    const QList<TemplateEntry> entries = m_repository->templates();
    const qreal ratio = m_list->devicePixelRatioF();
    for (int i = 0; i < entries.size(); ++i) {
        QListWidgetItem *item = new QListWidgetItem(
            QIcon(preview(entries.at(i), m_list->iconSize(), ratio)), entries.at(i).name, m_list);
        item->setSizeHint(m_tile);
        item->setData(kGraIdRole, entries.at(i).graId);
        item->setToolTip(entries.at(i).name);
    }
}

void TemplatePalette::showMenu(const QPoint &pos) {
    QListWidgetItem *item = m_list->itemAt(pos);
    if (item == nullptr) {
        return;
    }
    const int row = m_list->row(item);
    const bool editable = m_context->session().isLoggedIn();
    QMenu menu(this);
    QAction *rename = menu.addAction(trTemplates("重命名…"));
    QAction *remove = menu.addAction(trTemplates("删除"));
    rename->setEnabled(editable);
    remove->setEnabled(editable);
    connect(rename, &QAction::triggered, this, [this, row]() { renameAt(row); });
    connect(remove, &QAction::triggered, this, [this, row]() { removeAt(row); });
    menu.exec(m_list->viewport()->mapToGlobal(pos));
}

void TemplatePalette::renameAt(int row) {
    QListWidgetItem *item = m_list->item(row);
    if (item == nullptr) {
        return;
    }
    bool ok = false;
    const QString name =
        QInputDialog::getText(this, trTemplates("模板重命名"), trTemplates("模板名称："),
                              QLineEdit::Normal, item->text(), &ok);
    QString error;
    if (ok && !name.trimmed().isEmpty() &&
        !m_repository->rename(item->data(kGraIdRole).toLongLong(), name, &error)) {
        m_context->report(arp::studio::MessageLevel::Warning, trTemplates("图形组态"), error);
    }
}

void TemplatePalette::removeAt(int row) {
    QListWidgetItem *item = m_list->item(row);
    if (item == nullptr) {
        return;
    }
    // 改了就收不回：警告框写模板名和后果，动作按钮写「删除」，缺省是取消（studio-frame 2.1）。
    if (!arp::ui::Notice::confirmAction(
            this, trTemplates("删除模板"),
            trTemplates("删除模板「%1」？已经放到画面上的图形不受影响。").arg(item->text()),
            trTemplates("删除"))) {
        return;
    }
    QString error;
    if (!m_repository->remove(item->data(kGraIdRole).toLongLong(), &error)) {
        m_context->report(arp::studio::MessageLevel::Warning, trTemplates("图形组态"), error);
    }
}

}  // namespace canvas
}  // namespace arp
