#include "diagram_canvas.h"

#include "arp/symbols/symbol_kind.h"
#include "sig_type.h"
#include "symbol_painter.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QString>

namespace {

void lookup_symbol(int graId, const std::vector<draw::SymbolRow>& symbols, int* graType, std::string* name) {
    *graType = 0;
    name->clear();
    for (size_t i = 0; i < symbols.size(); ++i) {
        if (symbols[i].graId == graId) {
            *graType = symbols[i].graType;
            *name = symbols[i].graName;
            return;
        }
    }
}

int image_length(qreal value) {
    if (value < 1.0) {
        return 1;
    }
    int whole = static_cast<int>(value);
    if (static_cast<qreal>(whole) < value) {
        ++whole;
    }
    return whole;
}

int clamp_unit(int value) {
    if (value < 0) {
        return 0;
    }
    if (value > 1000) {
        return 1000;
    }
    return value;
}

}

DiagramCanvas::DiagramCanvas(QWidget* parent)
    : QWidget(parent), selectedElemId_(-1), dragging_(false), dragDx_(0), dragDy_(0) {
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void DiagramCanvas::setItems(const std::vector<draw::ElementBind>& elements,
                             const std::vector<draw::SymbolRow>& symbols) {
    items_.clear();
    for (size_t i = 0; i < elements.size(); ++i) {
        Item item;
        item.elemId = elements[i].elemId;
        item.graId = elements[i].graId;
        lookup_symbol(elements[i].graId, symbols, &item.graType, &item.name);
        item.x = elements[i].x;
        item.y = elements[i].y;
        items_.push_back(item);
    }
    bool found = false;
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].elemId == selectedElemId_) {
            found = true;
            break;
        }
    }
    if (!found) {
        selectedElemId_ = items_.empty() ? -1 : items_[0].elemId;
    }
    update();
}

void DiagramCanvas::setSelectedElemId(int elemId) {
    selectedElemId_ = elemId;
    update();
}

int DiagramCanvas::selectedElemId() const { return selectedElemId_; }

QSize DiagramCanvas::sizeHint() const { return QSize(520, 420); }

QRectF DiagramCanvas::pictureRect() const {
    return QRectF(rect()).adjusted(12, 12, -12, -12);
}

QRectF DiagramCanvas::itemRect(const Item& item) const {
    QRectF picture = pictureRect();
    if (picture.width() < 1.0 || picture.height() < 1.0) {
        return QRectF();
    }
    QPointF center(picture.left() + picture.width() * item.x / 1000.0,
                   picture.top() + picture.height() * item.y / 1000.0);
    qreal width = 0;
    qreal height = 0;
    if (item.graType == arp::symbols::SymbolKindBusbar) {
        width = picture.width() * 0.78;
        height = picture.height() * 0.05;
        if (height < 8.0) {
            height = 8.0;
        }
    } else {
        width = picture.width() * 0.13;
        height = picture.height() * 0.16;
        if (width < 28.0) {
            width = 28.0;
        }
        if (height < 36.0) {
            height = 36.0;
        }
    }
    return QRectF(center.x() - width / 2.0, center.y() - height / 2.0, width, height);
}

void DiagramCanvas::paintSymbol(QPainter* painter, const Item& item, const QRectF& box) const {
    const QString name = QString::fromUtf8(item.name.data(), static_cast<int>(item.name.size()));
    QString hint;
    if (item.graId == arp::symbols::SymbolKindRemoteControl) {
        hint = tr("仅形状与绑定，不执行");
    }
    if (draw::SymbolPainter::paintCatalog(painter, box, item.graId, name, hint)) {
        return;
    }
    draw::SymbolPainter::paint(painter, box, item.graType);
}

QImage DiagramCanvas::renderItem(int elemId) const {
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].elemId != elemId) {
            continue;
        }
        QRectF box = itemRect(items_[i]);
        if (box.width() < 2.0 || box.height() < 2.0) {
            box = QRectF(0, 0, 96, 72);
        }
        QImage image(image_length(box.width()), image_length(box.height()), QImage::Format_ARGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        painter.translate(-box.left(), -box.top());
        paintSymbol(&painter, items_[i], box);
        return image;
    }
    return QImage();
}

int DiagramCanvas::hit(const QPoint& pos) const {
    for (int i = static_cast<int>(items_.size()) - 1; i >= 0; --i) {
        if (itemRect(items_[i]).contains(pos)) {
            return i;
        }
    }
    return -1;
}

void DiagramCanvas::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), QColor("#fbfcfd"));
    painter.setPen(QColor("#d5dde6"));
    painter.drawRect(pictureRect());
    for (size_t i = 0; i < items_.size(); ++i) {
        QRectF box = itemRect(items_[i]);
        if (items_[i].elemId == selectedElemId_) {
            painter.setPen(QPen(QColor("#1f4e79"), 1.5));
            painter.setBrush(QColor(31, 78, 121, 28));
            painter.drawRoundedRect(box.adjusted(-4, -4, 4, 4), 4, 4);
            painter.setBrush(Qt::NoBrush);
        }
        paintSymbol(&painter, items_[i], box);
    }
}

void DiagramCanvas::mousePressEvent(QMouseEvent* event) {
    int index = hit(event->pos());
    if (index < 0) {
        return;
    }
    selectedElemId_ = items_[index].elemId;
    dragging_ = true;
    QRectF picture = pictureRect();
    int px = 0;
    int py = 0;
    if (picture.width() > 1.0 && picture.height() > 1.0) {
        px = static_cast<int>((event->pos().x() - picture.left()) * 1000.0 / picture.width());
        py = static_cast<int>((event->pos().y() - picture.top()) * 1000.0 / picture.height());
    }
    dragDx_ = items_[index].x - px;
    dragDy_ = items_[index].y - py;
    emit elementActivated(selectedElemId_);
    update();
}

void DiagramCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging_) {
        return;
    }
    QRectF picture = pictureRect();
    if (picture.width() < 1.0 || picture.height() < 1.0) {
        return;
    }
    int px = static_cast<int>((event->pos().x() - picture.left()) * 1000.0 / picture.width());
    int py = static_cast<int>((event->pos().y() - picture.top()) * 1000.0 / picture.height());
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].elemId != selectedElemId_) {
            continue;
        }
        items_[i].x = clamp_unit(px + dragDx_);
        items_[i].y = clamp_unit(py + dragDy_);
        emit elementMoved(items_[i].elemId, items_[i].x, items_[i].y);
        break;
    }
    update();
}

void DiagramCanvas::mouseReleaseEvent(QMouseEvent*) {
    dragging_ = false;
}
