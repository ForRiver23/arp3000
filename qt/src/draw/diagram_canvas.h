#ifndef DIAGRAM_CANVAS_H
#define DIAGRAM_CANVAS_H

#include "draw_repository.h"

#include <QWidget>
#include <vector>

class DiagramCanvas : public QWidget {
    Q_OBJECT
public:
    explicit DiagramCanvas(QWidget* parent = 0);

    void setItems(const std::vector<draw::ElementBind>& elements,
                  const std::vector<draw::SymbolRow>& symbols);
    void setSelectedElemId(int elemId);
    int selectedElemId() const;
    QSize sizeHint() const;

signals:
    void elementActivated(int elemId);
    void elementMoved(int elemId, int x, int y);

protected:
    void paintEvent(QPaintEvent* event);
    void mousePressEvent(QMouseEvent* event);
    void mouseMoveEvent(QMouseEvent* event);
    void mouseReleaseEvent(QMouseEvent* event);

private:
    struct Item {
        int elemId;
        int graType;
        int x;
        int y;
    };

    QRectF pictureRect() const;
    QRectF itemRect(const Item& item) const;
    int hit(const QPoint& pos) const;

    std::vector<Item> items_;
    int selectedElemId_;
    bool dragging_;
    int dragDx_;
    int dragDy_;
};

#endif
