#include "arp/canvas/voltage_inference.h"

#include "arp/canvas/canvas_i18n.h"
#include "arp/canvas/element_geometry.h"
#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/ui/symbol_colors.h"

#include <QHash>
#include <QLineF>
#include <QPair>
#include <QPointF>
#include <QRectF>
#include <QRegularExpression>
#include <QSet>
#include <QTransform>
#include <QVector>

#include <algorithm>
#include <cmath>

namespace arp {
namespace canvas {

namespace {

// 端子相距不到这么多场景单位算接在一起；端子落在母线外框外扩这么多以内算接在母线上。
const qreal kTouch = 2.0;

/* 并查集：节点是「图元的一段」，非变压器一个图元一段，变压器每个端子一段。 */
class Segments {
public:
    int add() {
        m_parent.append(m_parent.size());
        return m_parent.size() - 1;
    }
    int find(int node) {
        while (m_parent.at(node) != node) {
            m_parent[node] = m_parent.at(m_parent.at(node));
            node = m_parent.at(node);
        }
        return node;
    }
    // 根取编号小的，结果与图元顺序有关、与连接的先后无关。
    void join(int a, int b) {
        a = find(a);
        b = find(b);
        if (a < b) {
            m_parent[b] = a;
        } else if (b < a) {
            m_parent[a] = b;
        }
    }

private:
    QVector<int> m_parent;
};

/* 一个一次设备图元：在 elements 里的下标、每个端子的场景坐标和所在的段、场景外框。 */
struct Primary {
    int index = -1;
    bool transformer = false;
    bool busbar = false;
    QVector<QPointF> terminals;
    QVector<int> nodes;
    QRectF rect;
};

/* 一段里的一个电压来源。 */
struct Seed {
    int element = -1;  // primaries 下标
    double kv = 0.0;
    bool manual = false;
    bool lowSide = false;
};

/* 一段的识别结果。 */
struct SegmentValue {
    bool known = false;
    double kv = 0.0;
    int fromElement = -1;  // primaries 下标
    bool fromLowSide = false;
    bool tie = false;  // 另有一个值与它一样多：说不清谁错，段里每个来源都记冲突
};

bool sameKv(double a, double b) { return std::fabs(a - b) < 1e-6; }

QList<Primary> collectPrimaries(const CanvasSceneData &data, Segments *segments) {
    QList<Primary> primaries;
    const QList<CanvasElement> &elements = data.elements();
    for (int i = 0; i < elements.size(); ++i) {
        const CanvasElement &element = elements.at(i);
        const symbols::SymbolKind kind = static_cast<symbols::SymbolKind>(element.graId);
        if (!shapeKindOf(element).isEmpty() || !symbols::SymbolKindTable::contains(kind)) {
            continue;
        }
        const symbols::SymbolKindInfo info = symbols::SymbolKindTable::info(kind);
        if (info.terminals.isEmpty()) {
            continue;
        }
        Primary primary;
        primary.index = i;
        primary.transformer = isTransformerKind(element.graId);
        primary.busbar = element.graId == symbols::SymbolKindBusbar;
        // 摆法同编辑、运行画面（element_geometry.h）：图元库尺寸的外框（母线按长度）绕中心旋转、
        // 翻转，按宽高缩放，左上角放在 (x, y)。
        const QRectF body = symbolBodyRect(element);
        primary.rect =
            (elementTransform(element, body) * QTransform::fromTranslate(element.x, element.y))
                .mapRect(body);
        primary.terminals = elementTerminals(element);
        const int shared = segments->add();
        for (int k = 0; k < primary.terminals.size(); ++k) {
            primary.nodes.append(primary.transformer && k > 0 ? segments->add() : shared);
        }
        primaries.append(primary);
    }
    return primaries;
}

/* 连线、端子重合、端子落在母线上，三种连接都并进同一段。 */
void joinConnections(const CanvasSceneData &data, const QList<Primary> &primaries,
                     Segments *segments) {
    QHash<QString, int> byId;
    for (int p = 0; p < primaries.size(); ++p) {
        byId.insert(data.elements().at(primaries.at(p).index).id, p);
    }
    for (int w = 0; w < data.wires().size(); ++w) {
        const CanvasWire &wire = data.wires().at(w);
        const int from = byId.value(wire.fromElementId, -1);
        const int to = byId.value(wire.toElementId, -1);
        if (from < 0 || to < 0) {
            continue;
        }
        const Primary &a = primaries.at(from);
        const Primary &b = primaries.at(to);
        if (wire.fromPort < 0 || wire.fromPort >= a.nodes.size() || wire.toPort < 0 ||
            wire.toPort >= b.nodes.size()) {
            continue;
        }
        segments->join(a.nodes.at(wire.fromPort), b.nodes.at(wire.toPort));
    }

    // 端子按 kTouch 见方的格子分桶，只和本格及四周八格里别的图元的端子比。
    QHash<QPair<int, int>, QList<QPair<int, int> > > cells;
    for (int p = 0; p < primaries.size(); ++p) {
        for (int k = 0; k < primaries.at(p).terminals.size(); ++k) {
            const QPointF pos = primaries.at(p).terminals.at(k);
            const QPair<int, int> cell(int(std::floor(pos.x() / kTouch)),
                                       int(std::floor(pos.y() / kTouch)));
            const QPair<int, int> self(p, k);
            for (int dx = -1; dx <= 1; ++dx) {
                for (int dy = -1; dy <= 1; ++dy) {
                    const QList<QPair<int, int> > near =
                        cells.value(QPair<int, int>(cell.first + dx, cell.second + dy));
                    for (int n = 0; n < near.size(); ++n) {
                        const Primary &other = primaries.at(near.at(n).first);
                        if (near.at(n).first != p &&
                            QLineF(pos, other.terminals.at(near.at(n).second)).length() <= kTouch) {
                            segments->join(primaries.at(p).nodes.at(k),
                                           other.nodes.at(near.at(n).second));
                        }
                    }
                }
            }
            cells[cell].append(self);
        }
    }

    QVector<int> busbars;
    for (int b = 0; b < primaries.size(); ++b) {
        if (primaries.at(b).busbar) {
            busbars.append(b);
        }
    }
    if (busbars.size() <= 8) {
        for (int bi = 0; bi < busbars.size(); ++bi) {
            const int b = busbars.at(bi);
            const QRectF reach = primaries.at(b).rect.adjusted(-kTouch, -kTouch, kTouch, kTouch);
            for (int p = 0; p < primaries.size(); ++p) {
                for (int k = 0; p != b && k < primaries.at(p).terminals.size(); ++k) {
                    if (reach.contains(primaries.at(p).terminals.at(k))) {
                        segments->join(primaries.at(b).nodes.first(), primaries.at(p).nodes.at(k));
                    }
                }
            }
        }
    } else {
        // 母线数量较多时按粗网格分桶，避免母线数 × 一次设备数的平方级遍历。
        const qreal kBusCell = 128.0;
        QHash<QPair<int, int>, QVector<QPair<int, int> > > grid;
        for (int p = 0; p < primaries.size(); ++p) {
            for (int k = 0; k < primaries.at(p).terminals.size(); ++k) {
                const QPointF pos = primaries.at(p).terminals.at(k);
                const QPair<int, int> key(int(std::floor(pos.x() / kBusCell)),
                                          int(std::floor(pos.y() / kBusCell)));
                grid[key].append(qMakePair(p, k));
            }
        }
        for (int bi = 0; bi < busbars.size(); ++bi) {
            const int b = busbars.at(bi);
            const QRectF reach = primaries.at(b).rect.adjusted(-kTouch, -kTouch, kTouch, kTouch);
            const int x0 = int(std::floor(reach.left() / kBusCell));
            const int x1 = int(std::floor(reach.right() / kBusCell));
            const int y0 = int(std::floor(reach.top() / kBusCell));
            const int y1 = int(std::floor(reach.bottom() / kBusCell));
            for (int cx = x0; cx <= x1; ++cx) {
                for (int cy = y0; cy <= y1; ++cy) {
                    const QHash<QPair<int, int>, QVector<QPair<int, int> > >::const_iterator it =
                        grid.constFind(qMakePair(cx, cy));
                    if (it == grid.constEnd()) {
                        continue;
                    }
                    const QVector<QPair<int, int> > &bucket = it.value();
                    for (int idx = 0; idx < bucket.size(); ++idx) {
                        const int p = bucket.at(idx).first;
                        const int k = bucket.at(idx).second;
                        if (p != b && reach.contains(primaries.at(p).terminals.at(k))) {
                            segments->join(primaries.at(b).nodes.first(),
                                           primaries.at(p).nodes.at(k));
                        }
                    }
                }
            }
        }
    }
}

double equipmentKv(const CanvasElement &element, const EquipVoltageMap &equipKv) {
    return element.equipId > 0 ? equipKv.value(element.equipId, 0.0) : 0.0;
}

/* 一段的电压：各来源（手工指定的、库里有的）里出现最多的值；一样多时有手工指定的值优先，再一样
 * 取图元顺序在前的。手工指定只压过同样多的库里的值：一个手工改错的开关不会把整段带偏，记为冲突。 */
SegmentValue chooseValue(const QList<Seed> &seeds) {
    struct KvBucket {
        double kv;
        int count;
        int first;
        int firstManual;
    };
    QVector<KvBucket> buckets;
    for (int i = 0; i < seeds.size(); ++i) {
        const Seed &seed = seeds.at(i);
        int found = -1;
        for (int b = 0; b < buckets.size(); ++b) {
            if (sameKv(buckets.at(b).kv, seed.kv)) {
                found = b;
                break;
            }
        }
        if (found < 0) {
            KvBucket bucket;
            bucket.kv = seed.kv;
            bucket.count = 1;
            bucket.first = i;
            bucket.firstManual = seed.manual ? i : -1;
            buckets.append(bucket);
        } else {
            buckets[found].count += 1;
            if (buckets[found].firstManual < 0 && seed.manual) {
                buckets[found].firstManual = i;
            }
        }
    }
    SegmentValue value;
    int bestCount = 0;
    bool bestManual = false;
    for (int b = 0; b < buckets.size(); ++b) {
        const KvBucket &bucket = buckets.at(b);
        const int count = bucket.count;
        const int manual = bucket.firstManual;
        if (count > bestCount || (count == bestCount && manual >= 0 && !bestManual)) {
            const Seed &from = seeds.at(manual >= 0 ? manual : bucket.first);
            value.tie = count == bestCount && !sameKv(from.kv, value.kv);
            bestCount = count;
            bestManual = manual >= 0;
            value.known = true;
            value.kv = from.kv;
            value.fromElement = from.element;
            value.fromLowSide = from.lowSide;
        } else if (count == bestCount && !sameKv(bucket.kv, value.kv)) {
            value.tie = true;
        }
    }
    return value;
}

QString elementName(const CanvasElement &element, bool lowSide) {
    const QString name = element.label.isEmpty() ? element.id : element.label;
    return lowSide ? canvasTr("%1低压侧").arg(name) : name;
}

QString kvText(double kv) { return arp::ui::SymbolColors::voltageName(kv); }

AssociationIssue conflict(const CanvasElement &element, const QString &detail) {
    AssociationIssue issue;
    issue.problem = AssociationProblem::VoltageConflict;
    issue.elementId = element.id;
    issue.detail = detail;
    return issue;
}

/* 手工指定的、库里有的，各自成为所在段的来源。 */
QHash<int, QList<Seed> > collectSeeds(const CanvasSceneData &data, const QList<Primary> &primaries,
                                      const EquipVoltageMap &equipKv, Segments *segments) {
    QHash<int, QList<Seed> > seeds;
    for (int p = 0; p < primaries.size(); ++p) {
        const Primary &primary = primaries.at(p);
        const CanvasElement &element = data.elements().at(primary.index);
        Seed seed;
        seed.element = p;
        if (!element.voltageAuto && element.voltageKv > 0.0) {
            seed.kv = element.voltageKv;
            seed.manual = true;
        } else {
            seed.kv = equipmentKv(element, equipKv);
        }
        if (seed.kv > 0.0) {
            seeds[segments->find(primary.nodes.first())].append(seed);
        }
        // 变压器低压侧手工指定了电压，低压侧各段（三绕组是两个下端子）都以它为来源。
        if (primary.transformer && !element.lowVoltageAuto && element.lowVoltageKv > 0.0) {
            Seed low;
            low.element = p;
            low.kv = element.lowVoltageKv;
            low.manual = true;
            low.lowSide = true;
            for (int k = 1; k < primary.nodes.size(); ++k) {
                seeds[segments->find(primary.nodes.at(k))].append(low);
            }
        }
    }
    return seeds;
}

/* 段里与段的电压不同的来源记为冲突；手工指定与库里不同也记为冲突。 */
QList<AssociationIssue> findConflicts(const CanvasSceneData &data, const QList<Primary> &primaries,
                                      const QHash<int, QList<Seed> > &seeds,
                                      const QHash<int, SegmentValue> &values,
                                      const EquipVoltageMap &equipKv) {
    QList<AssociationIssue> issues;
    for (int p = 0; p < primaries.size(); ++p) {
        const CanvasElement &element = data.elements().at(primaries.at(p).index);
        const double stored = equipmentKv(element, equipKv);
        if (!element.voltageAuto && element.voltageKv > 0.0 && stored > 0.0 &&
            !sameKv(stored, element.voltageKv)) {
            issues.append(conflict(element, canvasTr("手工指定 %1，所关联设备在库里是 %2")
                                                .arg(kvText(element.voltageKv), kvText(stored))));
        }
    }
    QList<int> roots = seeds.keys();
    std::sort(roots.begin(), roots.end());
    for (int r = 0; r < roots.size(); ++r) {
        const SegmentValue value = values.value(roots.at(r));
        const QList<Seed> &list = seeds[roots.at(r)];
        // 与段的电压不同的来源记冲突，说明里写相连的那个来源；一样多（tie）时与段的电压相同的也记，
        // 说明里写第一个不同的来源。
        int firstOther = -1;
        for (int i = 0; i < list.size() && firstOther < 0; ++i) {
            firstOther = sameKv(list.at(i).kv, value.kv) ? -1 : i;
        }
        QSet<QPair<int, bool> > reported;
        for (int i = 0; i < list.size() && firstOther >= 0; ++i) {
            const Seed &seed = list.at(i);
            const QPair<int, bool> key(seed.element, seed.lowSide);
            const bool agrees = sameKv(seed.kv, value.kv);
            if ((agrees && !value.tie) || reported.contains(key)) {
                continue;
            }
            reported.insert(key);
            const Seed &other = list.at(firstOther);
            const int fromIndex = agrees ? other.element : value.fromElement;
            const bool fromLow = agrees ? other.lowSide : value.fromLowSide;
            const CanvasElement &element = data.elements().at(primaries.at(seed.element).index);
            const CanvasElement &from = data.elements().at(primaries.at(fromIndex).index);
            const QString own = seed.manual ? (seed.lowSide ? canvasTr("低压侧手工指定 %1")
                                                            : canvasTr("手工指定 %1"))
                                            : canvasTr("所关联设备在库里是 %1");
            issues.append(conflict(element, own.arg(kvText(seed.kv)) +
                                                canvasTr("，相连的「%1」是 %2")
                                                    .arg(elementName(from, fromLow),
                                                         kvText(agrees ? other.kv : value.kv))));
        }
    }
    return issues;
}

/* 一次设备的识别结果：手工 > 库里 > 所在段 > 按位置（后者在 placeByPosition 里补）。 */
VoltageSide sideResult(const CanvasSceneData &data, const QList<Primary> &primaries, int p,
                       bool manual, double manualKv, double stored, const SegmentValue &segment) {
    VoltageSide side;
    if (manual) {
        side.kv = manualKv;
        side.source = VoltageSource::Manual;
    } else if (stored > 0.0) {
        side.kv = stored;
        side.source = VoltageSource::Equipment;
    } else if (segment.known && segment.fromElement != p) {
        side.kv = segment.kv;
        side.source = VoltageSource::Wiring;
        side.fromElementId = data.elements().at(primaries.at(segment.fromElement).index).id;
        side.fromLowSide = segment.fromLowSide;
    }
    return side;
}

/* 没有来源、也不接变压器的段：按位于最近一台电压已知的变压器上方还是下方。 */
void placeByPosition(const CanvasSceneData &data, const QList<Primary> &primaries,
                     Segments *segments, const QHash<int, SegmentValue> &values,
                     VoltageReport *report) {
    QList<int> transformers;
    QHash<int, QList<int> > members;
    QSet<int> touchesTransformer;
    for (int p = 0; p < primaries.size(); ++p) {
        const Primary &primary = primaries.at(p);
        const VoltageResult result = report->results.value(data.elements().at(primary.index).id);
        if (primary.transformer) {
            if (result.high.kv > 0.0 || result.low.kv > 0.0) {
                transformers.append(p);
            }
            for (int k = 0; k < primary.nodes.size(); ++k) {
                touchesTransformer.insert(segments->find(primary.nodes.at(k)));
            }
            continue;
        }
        members[segments->find(primary.nodes.first())].append(p);
    }
    if (transformers.isEmpty()) {
        return;
    }
    for (QHash<int, QList<int> >::const_iterator it = members.constBegin();
         it != members.constEnd(); ++it) {
        if (values.value(it.key()).known || touchesTransformer.contains(it.key())) {
            continue;
        }
        QPointF center;
        for (int m = 0; m < it.value().size(); ++m) {
            center += primaries.at(it.value().at(m)).rect.center();
        }
        center /= it.value().size();
        int nearest = -1;
        qreal distance = 0.0;
        for (int t = 0; t < transformers.size(); ++t) {
            const qreal d = QLineF(center, primaries.at(transformers.at(t)).rect.center()).length();
            if (nearest < 0 || d < distance) {
                nearest = transformers.at(t);
                distance = d;
            }
        }
        const CanvasElement &transformer = data.elements().at(primaries.at(nearest).index);
        const VoltageResult known = report->results.value(transformer.id);
        const bool above = center.y() < primaries.at(nearest).rect.center().y();
        const double kv = above ? known.high.kv : known.low.kv;
        if (kv <= 0.0) {
            continue;
        }
        for (int m = 0; m < it.value().size(); ++m) {
            const QString id = data.elements().at(primaries.at(it.value().at(m)).index).id;
            VoltageResult &result = report->results[id];
            if (result.high.source == VoltageSource::None) {
                result.high.kv = kv;
                result.high.source = VoltageSource::Position;
                result.high.fromElementId = transformer.id;
                result.high.fromLowSide = !above;
            }
        }
    }
}

}  // namespace

double parseVoltageName(const QString &name) {
    static const QRegularExpression pattern(QStringLiteral("(\\d+(?:\\.\\d+)?)\\s*(kv|千伏|v|伏)?"),
                                            QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = pattern.match(name);
    if (!match.hasMatch()) {
        return 0.0;
    }
    const double value = match.captured(1).toDouble();
    const QString unit = match.captured(2).toLower();
    return unit == QLatin1String("v") || unit == QStringLiteral("伏") ? value / 1000.0 : value;
}

bool isTransformerKind(qint64 graId) {
    return graId == symbols::SymbolKindTransformer2 || graId == symbols::SymbolKindTransformer3 ||
           graId == symbols::SymbolKindBoxTransformer ||
           graId == symbols::SymbolKindStationTransformer ||
           graId == symbols::SymbolKindOltcTransformer ||
           graId == symbols::SymbolKindSplitTransformer ||
           graId == symbols::SymbolKindAutoTransformer;
}

VoltageReport inferVoltages(const CanvasSceneData &data, const EquipVoltageMap &equipKv) {
    VoltageReport report;
    Segments segments;
    const QList<Primary> primaries = collectPrimaries(data, &segments);
    joinConnections(data, primaries, &segments);
    const QHash<int, QList<Seed> > seeds = collectSeeds(data, primaries, equipKv, &segments);
    QHash<int, SegmentValue> values;
    for (QHash<int, QList<Seed> >::const_iterator it = seeds.constBegin(); it != seeds.constEnd();
         ++it) {
        values.insert(it.key(), chooseValue(it.value()));
    }
    report.issues = findConflicts(data, primaries, seeds, values, equipKv);

    for (int p = 0; p < primaries.size(); ++p) {
        const Primary &primary = primaries.at(p);
        const CanvasElement &element = data.elements().at(primary.index);
        VoltageResult result;
        result.high = sideResult(data, primaries, p, !element.voltageAuto, element.voltageKv,
                                 equipmentKv(element, equipKv),
                                 values.value(segments.find(primary.nodes.first())));
        if (primary.transformer) {
            // 低压侧：手工 > 端子 1 所在段 > 端子 2 所在段（三绕组）。库里只有高压侧的电压。
            for (int k = 1; k < primary.nodes.size() && result.low.source == VoltageSource::None;
                 ++k) {
                result.low =
                    sideResult(data, primaries, p, !element.lowVoltageAuto, element.lowVoltageKv,
                               0.0, values.value(segments.find(primary.nodes.at(k))));
            }
        }
        report.results.insert(element.id, result);
    }
    placeByPosition(data, primaries, &segments, values, &report);
    return report;
}

int applyInferredVoltages(CanvasSceneData &data, const EquipVoltageMap &equipKv) {
    const VoltageReport report = inferVoltages(data, equipKv);
    int changed = 0;
    QList<CanvasElement> &elements = data.elements();
    // 锁定的图元也跟着改：电压等级是按接线算出来的，不是对图元的编辑。
    for (int i = 0; i < elements.size(); ++i) {
        CanvasElement &element = elements[i];
        if (!report.results.contains(element.id)) {
            continue;
        }
        const VoltageResult &result = report.results[element.id];
        bool touched = false;
        if (element.voltageAuto && result.high.source != VoltageSource::None &&
            !sameKv(element.voltageKv, result.high.kv)) {
            element.voltageKv = result.high.kv;
            touched = true;
        }
        if (element.lowVoltageAuto && result.low.source != VoltageSource::None &&
            !sameKv(element.lowVoltageKv, result.low.kv)) {
            element.lowVoltageKv = result.low.kv;
            touched = true;
        }
        changed += touched ? 1 : 0;
    }
    return changed;
}

}  // namespace canvas
}  // namespace arp
