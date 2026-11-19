#include "arp/canvas/line_attach.h"

#include "arp/canvas/canvas_scene_data.h"
#include "arp/canvas/element_geometry.h"
#include "arp/canvas/shape_item.h"

#include <QHash>
#include <QLineF>
#include <QRectF>

namespace arp {
namespace canvas {

namespace {

// 端点与端子相差不到这么多（场景单位）就算已经在端子上，不再改动。
const qreal kSamePoint = 0.01;

QRectF pointsBox(const QVector<QPointF> &points) {
    QRectF box;
    for (int i = 0; i < points.size(); ++i) {
        box = box.united(QRectF(points.at(i), QSizeF(0.001, 0.001)));
    }
    return box;
}

/* 一端的吸附：图元在、端子号对就把顶点挪到端子上；不然去掉吸附。返回是否改了。 */
bool followEnd(const QHash<QString, int> &index, const QList<CanvasElement> &elements,
               QString *elementId, int *port, QPointF *vertex) {
    if (elementId->isEmpty()) {
        return false;
    }
    const int at = index.value(*elementId, -1);
    const QVector<QPointF> terminals =
        at < 0 ? QVector<QPointF>() : elementTerminals(elements.at(at));
    if (*port < 0 || *port >= terminals.size()) {
        elementId->clear();
        *port = 0;
        return true;
    }
    const QPointF target = terminals.at(*port);
    if (QLineF(*vertex, target).length() <= kSamePoint) {
        return false;
    }
    *vertex = target;
    return true;
}

}  // namespace

bool isAttachableLine(const CanvasElement &element) {
    const QString shape = shapeKindOf(element);
    return shape == QLatin1String("line") || shape == QLatin1String("polyline");
}

QVector<QPointF> lineVertices(const CanvasElement &line) {
    const QVector<QPointF> points = shapePoints(line, shapeKindOf(line));
    const QTransform t =
        elementOrientation(pointsBox(points), line.rotation, line.flipX, line.flipY) *
        QTransform::fromTranslate(line.x, line.y);
    QVector<QPointF> vertices;
    vertices.reserve(points.size());
    for (int i = 0; i < points.size(); ++i) {
        vertices.append(t.map(points.at(i)));
    }
    return vertices;
}

void setLineVertices(CanvasElement *line, const QVector<QPointF> &vertices) {
    const QRectF box = pointsBox(vertices);
    QVector<QPointF> points;
    points.reserve(vertices.size());
    for (int i = 0; i < vertices.size(); ++i) {
        points.append(vertices.at(i) - box.topLeft());
    }
    line->x = box.left();
    line->y = box.top();
    line->points = points;
    line->rotation = 0;
    line->flipX = false;
    line->flipY = false;
}

bool nearestTerminal(const CanvasSceneData &data, const QPointF &pos, qreal radius,
                     const QString &exceptId, QString *elementId, int *port) {
    qreal best = radius;
    bool found = false;
    const QList<CanvasElement> &elements = data.elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).id == exceptId) {
            continue;
        }
        const QVector<QPointF> terminals = elementTerminals(elements.at(i));
        for (int k = 0; k < terminals.size(); ++k) {
            const qreal distance = QLineF(pos, terminals.at(k)).length();
            if (distance <= best) {
                best = distance;
                *elementId = elements.at(i).id;
                *port = k;
                found = true;
            }
        }
    }
    return found;
}

QStringList followLineAttachments(CanvasSceneData &data, const QSet<QString> &skip) {
    QList<CanvasElement> &elements = data.elements();
    QHash<QString, int> index;
    bool any = false;
    for (int i = 0; i < elements.size(); ++i) {
        index.insert(elements.at(i).id, i);
        any = any || !elements.at(i).startElementId.isEmpty() ||
              !elements.at(i).endElementId.isEmpty();
    }
    QStringList changed;
    if (!any) {
        return changed;
    }
    for (int i = 0; i < elements.size(); ++i) {
        CanvasElement &line = elements[i];
        if ((line.startElementId.isEmpty() && line.endElementId.isEmpty()) ||
            !isAttachableLine(line) || skip.contains(line.id)) {
            continue;
        }
        QVector<QPointF> vertices = lineVertices(line);
        if (vertices.size() < 2) {
            continue;
        }
        // 去掉吸附的一端顶点不动，挪到端子上的一端换成端子位置。
        const bool moveStart = followEnd(index, elements, &line.startElementId, &line.startPort,
                                         &vertices.first());
        const bool moveEnd =
            followEnd(index, elements, &line.endElementId, &line.endPort, &vertices.last());
        if (!moveStart && !moveEnd) {
            continue;
        }
        setLineVertices(&line, vertices);
        changed.append(line.id);
    }
    return changed;
}

}  // namespace canvas
}  // namespace arp
