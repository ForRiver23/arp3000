#include "diagram_canvas.h"

#include "symbol_kind.h"
#include "symbol_painter.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>

namespace {

int gra_type_of(int graId, const std::vector<draw::SymbolRow>& symbols) {
    for (size_t i = 0; i < symbols.size(); ++i) {
        if (symbols[i].graId == graId) {
            return symbols[i].graType;
        }
    }
    return 0;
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
        item.graType = gra_type_of(elements[i].graId, symbols);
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
    if (item.graType == draw::GraBusbar) {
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
        draw::SymbolPainter::paint(&painter, box, items_[i].graType);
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
