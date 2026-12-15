#include "arp/canvas/scene_data.h"
#include "arp/canvas/chart_style.h"
#include "arp/canvas/element_geometry.h"
#include "arp/canvas/line_attach.h"
#include "arp/canvas/model_copy_service.h"
#include "arp/canvas/document.h"
#include "arp/canvas/db_session.h"
#include "arp/canvas/save_service.h"
#include "arp/canvas/scene_association.h"
#include "arp/canvas/scene_edit.h"
#include "arp/canvas/scene_editor.h"
#include "arp/canvas/table_style.h"
#include "arp/canvas/voltage_inference.h"
#include "arp/symbols/symbol_kind.h"

#include <QColor>
#include <QCoreApplication>
#include <QDataStream>
#include <QElapsedTimer>
#include <QLineF>
#include <QSet>
#include <QTextStream>
#include <QUndoStack>

#include <functional>

using namespace arp::canvas;

namespace {

QTextStream &errorStream()
{
    static QTextStream stream(stderr);
    stream.setCodec("UTF-8");
    return stream;
}

int failures = 0;

void expect(bool condition, const QString &what)
{
    if (!condition) {
        errorStream() << QStringLiteral("arp_canvas_editor_check: 失败 ") << what << QStringLiteral("\n");
        errorStream().flush();
        ++failures;
    }
}

QStringList idList(const QString &a, const QString &b = QString(), const QString &c = QString())
{
    QStringList out;
    out << a;
    if (!b.isEmpty()) {
        out << b;
    }
    if (!c.isEmpty()) {
        out << c;
    }
    return out;
}

bool sameElement(const Element &a, const Element &b)
{
    return a.id == b.id && a.layerId == b.layerId && a.kind == b.kind && a.label == b.label &&
           a.x == b.x && a.y == b.y && a.equipId == b.equipId && a.graId == b.graId &&
           a.voltageKv == b.voltageKv && a.lowVoltageKv == b.lowVoltageKv &&
           a.handcart == b.handcart && a.length == b.length && a.width == b.width &&
           a.height == b.height && a.rotation == b.rotation && a.flipX == b.flipX &&
           a.flipY == b.flipY && a.groupId == b.groupId && a.locked == b.locked &&
           a.decision.signalKind == b.decision.signalKind &&
           a.decision.signalId == b.decision.signalId && a.decision.GRPID == b.decision.GRPID &&
           a.decision.POLID == b.decision.POLID &&
           a.decision.symbolFileId == b.decision.symbolFileId &&
           a.decision.policyRowId == b.decision.policyRowId &&
           a.nameLabel.placed == b.nameLabel.placed && a.nameLabel.dx == b.nameLabel.dx &&
           a.nameLabel.dy == b.nameLabel.dy && a.nameLabel.hidden == b.nameLabel.hidden &&
           a.nameLabel.styled == b.nameLabel.styled &&
           a.nameLabel.fontFamily == b.nameLabel.fontFamily &&
           a.nameLabel.fontPointSize == b.nameLabel.fontPointSize &&
           a.nameLabel.bold == b.nameLabel.bold && a.nameLabel.italic == b.nameLabel.italic &&
           a.nameLabel.color == b.nameLabel.color;
}

/* 逐项比较：图层、图元、连线、绑点。不一致时 diff 写出第一处差异。 */
bool sameScene(const SceneData &a, const SceneData &b, QString *diff)
{
    if (a.layers().size() != b.layers().size()) {
        *diff = QStringLiteral("图层数量");
        return false;
    }
    for (int i = 0; i < a.layers().size(); ++i) {
        const Layer &x = a.layers().at(i);
        const Layer &y = b.layers().at(i);
        if (x.id != y.id || x.name != y.name || x.visible != y.visible || x.locked != y.locked
            || x.zOrder != y.zOrder) {
            *diff = QStringLiteral("图层 ") + x.id;
            return false;
        }
    }
    if (a.elements().size() != b.elements().size()) {
        *diff = QStringLiteral("图元数量");
        return false;
    }
    for (int i = 0; i < a.elements().size(); ++i) {
        if (!sameElement(a.elements().at(i), b.elements().at(i))) {
            *diff = QStringLiteral("图元 ") + a.elements().at(i).id;
            return false;
        }
    }
    if (a.wires().size() != b.wires().size()) {
        *diff = QStringLiteral("连线数量");
        return false;
    }
    for (int i = 0; i < a.wires().size(); ++i) {
        const Wire &x = a.wires().at(i);
        const Wire &y = b.wires().at(i);
        if (x.id != y.id || x.layerId != y.layerId || x.fromElementId != y.fromElementId
            || x.fromPort != y.fromPort || x.toElementId != y.toElementId || x.toPort != y.toPort) {
            *diff = QStringLiteral("连线 ") + x.id;
            return false;
        }
    }
    if (a.bindings().size() != b.bindings().size()) {
        *diff = QStringLiteral("绑点数量");
        return false;
    }
    for (int i = 0; i < a.bindings().size(); ++i) {
        const PointBinding &x = a.bindings().at(i);
        const PointBinding &y = b.bindings().at(i);
        if (x.elementId != y.elementId || x.tableKind != y.tableKind || x.signalId != y.signalId
            || x.signalName != y.signalName || x.pointId != y.pointId || x.equipId != y.equipId
            || x.unitId != y.unitId || x.unitModelId != y.unitModelId) {
            *diff = QStringLiteral("绑点 ") + x.elementId;
            return false;
        }
    }
    return true;
}

Element makeElement(const QString &id,
                          const QString &layerId,
                          qint64 graId,
                          const QString &label,
                          qreal x,
                          qreal y,
                          qint64 equipId)
{
    Element element;
    element.id = id;
    element.layerId = layerId;
    element.kind = QStringLiteral("sym");
    element.label = label;
    element.x = x;
    element.y = y;
    element.graId = graId;
    element.equipId = equipId;
    return element;
}

PointBinding makeBinding(const QString &elementId,
                         PointTableKind kind,
                         qint64 signalId,
                         const QString &name,
                         qint64 equipId)
{
    PointBinding binding;
    binding.elementId = elementId;
    binding.tableKind = kind;
    binding.signalId = signalId;
    binding.signalName = name;
    binding.pointId = signalId;
    binding.equipId = equipId;
    return binding;
}

/* 测试画面：两个图层，六个图元（开关、遥控、遥测、母线），五条绑点，一条连线。
 * 部分图元带有宽高、旋转、翻转、组号，使往返检查覆盖新增字段。 */
SceneData buildScene()
{
    SceneData doc;
    doc.ensureDefaultLayers();
    Layer upper;
    upper.id = QStringLiteral("layer-b");
    upper.name = QStringLiteral("设备层");
    upper.zOrder = 1;
    doc.layers().append(upper);

    const QString base = QStringLiteral("layer-default");
    doc.elements().append(makeElement("el-1", base, 1, QStringLiteral("断路器 A"), 0, 0, 5));
    doc.elements().append(makeElement("el-2", base, 2, QStringLiteral("隔离 B"), 0, 100, 5));
    doc.elements().append(makeElement("el-3", base, 1, QStringLiteral("断路器 C"), 200, 0, 7));
    doc.elements().append(makeElement("el-4", base, 6002, QStringLiteral("遥控 D"), 200, 100, 5));
    doc.elements().append(makeElement("el-5", base, 6001, QStringLiteral("遥测 E"), 40, 200, 0));
    doc.elements().append(makeElement("el-6", upper.id, 6, QStringLiteral("母线 F"), 0, 300, 0));
    doc.elements()[5].length = 200.0;
    doc.elements()[4].width = 80.0;
    doc.elements()[4].height = 40.0;
    doc.elements()[1].flipX = true;
    doc.elements()[2].rotation = 270;
    doc.elements()[3].groupId = QStringLiteral("grp-1");

    Wire wire;
    wire.id = QStringLiteral("wire-1");
    wire.layerId = base;
    wire.fromElementId = QStringLiteral("el-1");
    wire.toElementId = QStringLiteral("el-2");
    doc.wires().append(wire);

    doc.bindings().append(makeBinding("el-1", PointTableKind::RtDigital, 101, QStringLiteral("断路器A 位置"), 5));
    doc.bindings().append(makeBinding("el-2", PointTableKind::RtDigital, 102, QStringLiteral("隔离B 位置"), 5));
    doc.bindings().append(makeBinding("el-3", PointTableKind::RtDigital, 103, QStringLiteral("断路器C 位置"), 7));
    doc.bindings().append(makeBinding("el-4", PointTableKind::RtControl, 201, QStringLiteral("遥控D"), 5));
    doc.bindings().append(makeBinding("el-5", PointTableKind::RtAnalog, 301, QStringLiteral("遥测E 电压"), 0));
    return doc;
}

/* 点表索引：遥信 101、102、104 在间隔 1，103 在间隔 2；遥控 201 在间隔 1；遥测 301 在间隔 1。 */
PointIndex buildIndex()
{
    PointIndex index;
    index.addPoint(PointTableKind::RtDigital, 101, 1);
    index.addPoint(PointTableKind::RtDigital, 102, 1);
    index.addPoint(PointTableKind::RtDigital, 103, 2);
    index.addPoint(PointTableKind::RtDigital, 104, 1);
    index.addPoint(PointTableKind::RtControl, 201, 1);
    index.addPoint(PointTableKind::RtAnalog, 301, 1);
    return index;
}

/* 执行一条命令：应当改动画面、入栈一次；撤销、重做、再撤销后都逐项回到期望状态。 */
void checkCommand(SceneEditor &editor, const QString &name, const std::function<bool()> &operation)
{
    QUndoStack *stack = editor.undoStack();
    const SceneData before = *editor.data();
    const int position = stack->index();
    const bool ok = operation();
    expect(ok, name + QStringLiteral("：执行应当改动画面"));
    if (!ok) {
        return;
    }
    const SceneData after = *editor.data();
    QString diff;
    expect(stack->index() == position + 1, name + QStringLiteral("：入栈一次"));
    expect(!sameScene(before, after, &diff), name + QStringLiteral("：确有改动"));

    stack->undo();
    expect(sameScene(*editor.data(), before, &diff), name + QStringLiteral("：撤销后逐项回到修改前 ") + diff);
    stack->redo();
    expect(sameScene(*editor.data(), after, &diff), name + QStringLiteral("：重做后逐项回到修改后 ") + diff);
    stack->undo();
    expect(sameScene(*editor.data(), before, &diff), name + QStringLiteral("：再次撤销 ") + diff);
}

/* 不应改动的操作：返回假、不入栈、画面不变。 */
void checkRejected(SceneEditor &editor, const QString &name, const std::function<bool()> &operation)
{
    QUndoStack *stack = editor.undoStack();
    const SceneData before = *editor.data();
    const int position = stack->index();
    expect(!operation(), name + QStringLiteral("：应当拒绝或无改动"));
    expect(stack->index() == position, name + QStringLiteral("：不入栈"));
    QString diff;
    expect(sameScene(*editor.data(), before, &diff), name + QStringLiteral("：画面不变 ") + diff);
}

void testGrid()
{
    const QPointF snapped = snapToGrid(QPointF(13, 17), 10);
    expect(snapped == QPointF(10, 20), QStringLiteral("吸附：13,17 到 10 格对齐为 10,20"));
    expect(snapToGrid(QPointF(-6, 4), 10) == QPointF(-10, 0), QStringLiteral("吸附：负坐标四舍五入"));
    expect(snapToGrid(QPointF(13, 17), 0) == QPointF(13, 17), QStringLiteral("吸附：步长为零不吸附"));
}

void testCommands()
{
    SceneData doc = buildScene();
    SceneEditor editor(&doc);

    checkCommand(editor, QStringLiteral("移动"),
                 [&]() { return editor.move(idList("el-1", "el-2"), 25, 5); });
    checkCommand(editor, QStringLiteral("微调一格"), [&]() { return editor.nudge(idList("el-1"), 1, 0); });
    checkCommand(editor, QStringLiteral("微调十格"), [&]() { return editor.nudge(idList("el-1"), 0, 10); });
    checkCommand(editor, QStringLiteral("旋转 90 度"), [&]() { return editor.rotate90(idList("el-1", "el-6")); });
    checkCommand(editor, QStringLiteral("水平翻转"), [&]() { return editor.flip(idList("el-1"), true); });
    checkCommand(editor, QStringLiteral("垂直翻转"), [&]() { return editor.flip(idList("el-3"), false); });
    checkCommand(editor, QStringLiteral("缩放"), [&]() { return editor.scale("el-1", QSizeF(60, 30)); });
    checkCommand(editor, QStringLiteral("母线拉长"), [&]() { return editor.stretchBus("el-6", 320); });
    checkRejected(editor, QStringLiteral("非母线拉长被拒绝"), [&]() { return editor.stretchBus("el-1", 320); });

    checkCommand(editor, QStringLiteral("修改样式"), [&]() -> bool {
        ElementStyle style;
        style.label = QStringLiteral("断路器 A1");
        style.voltageKv = 110.0;
        style.lowVoltageKv = 10.0;
        style.handcart = true;
        return editor.setStyle("el-1", style);
    });

    for (int mode = 0; mode < 6; ++mode) {
        const AlignMode alignMode = static_cast<AlignMode>(mode);
        checkCommand(editor, QStringLiteral("对齐 %1").arg(mode),
                     [&editor, alignMode]() { return editor.align(idList("el-1", "el-2", "el-3"), alignMode); });
    }
    checkCommand(editor, QStringLiteral("水平等距"),
                 [&]() { return editor.distribute(idList("el-1", "el-5", "el-3"), true); });
    checkCommand(editor, QStringLiteral("垂直等距"),
                 [&]() { return editor.distribute(idList("el-1", "el-2", "el-4"), false); });
    checkCommand(editor, QStringLiteral("等宽"),
                 [&]() { return editor.equalSize(idList("el-1", "el-3", "el-5"), true); });
    checkRejected(editor, QStringLiteral("等高无变化不入栈"),
                  [&]() { return editor.equalSize(idList("el-1", "el-3", "el-5"), false); });

    checkCommand(editor, QStringLiteral("置于顶层"),
                 [&]() { return editor.restack(idList("el-1"), RestackMode::ToFront); });
    checkCommand(editor, QStringLiteral("置于底层"),
                 [&]() { return editor.restack(idList("el-6"), RestackMode::ToBack); });
    checkCommand(editor, QStringLiteral("上移一层"), [&]() { return editor.restack(idList("el-1"), RestackMode::Up); });
    checkCommand(editor, QStringLiteral("下移一层"),
                 [&]() { return editor.restack(idList("el-6"), RestackMode::Down); });
    checkRejected(editor, QStringLiteral("已在底层下移无变化"),
                  [&]() { return editor.restack(idList("el-1"), RestackMode::Down); });

    checkCommand(editor, QStringLiteral("组合"), [&]() { return editor.group(idList("el-1", "el-2")); });
    checkCommand(editor, QStringLiteral("取消组合"), [&]() { return editor.ungroup(idList("el-4")); });
    checkRejected(editor, QStringLiteral("无组时取消组合"), [&]() { return editor.ungroup(idList("el-1")); });

    checkCommand(editor, QStringLiteral("添加图元"), [&]() -> bool {
        Element element = makeElement(QString(), QStringLiteral("layer-default"), 1,
                                            QStringLiteral("新断路器"), 400, 0, 0);
        return editor.addElement(element) == QStringLiteral("el-7");
    });
    checkCommand(editor, QStringLiteral("删除"), [&]() { return editor.deleteElements(idList("el-1")); });

    SceneClip clip = editor.copy(idList("el-1", "el-2"));
    expect(clip.elements.size() == 2 && clip.wires.size() == 1 && clip.bindings.size() == 2,
           QStringLiteral("复制带出图元、连线与绑点"));
    checkCommand(editor, QStringLiteral("粘贴"), [&]() { return editor.paste(clip); });

    checkCommand(editor, QStringLiteral("设置绑点"), [&]() -> bool {
        QString reason;
        return editor.bindPoint("el-1", makeBinding("el-1", PointTableKind::RtDigital, 104,
                                                    QStringLiteral("断路器A 合位"), 5),
                                &reason);
    });
    checkCommand(editor, QStringLiteral("清除绑点"), [&]() { return editor.clearBinding("el-2"); });
    checkCommand(editor, QStringLiteral("决策信号"), [&]() -> bool {
        ElementDecisionConfig decision;
        decision.signalKind = PointTableKind::RtAnalog;
        decision.signalId = 301;
        decision.GRPID = 6;
        decision.POLID = 1;
        return editor.setDecisionSignal("el-5", decision,
                                        makeBinding(QString(), PointTableKind::RtAnalog, 301,
                                                    QStringLiteral("遥测E 电压"), 0));
    });

    checkCommand(editor, QStringLiteral("新建图层"),
                 [&]() { return !editor.addLayer(QStringLiteral("图层 2")).isEmpty(); });
    checkCommand(editor, QStringLiteral("重命名图层"),
                 [&]() { return editor.renameLayer(QStringLiteral("layer-b"), QStringLiteral("辅助层")); });
    checkCommand(editor, QStringLiteral("移到图层"),
                 [&]() { return editor.moveToLayer(idList("el-1"), QStringLiteral("layer-b")); });
    checkCommand(editor, QStringLiteral("隐藏图层"),
                 [&]() { return editor.setLayerVisible(QStringLiteral("layer-b"), false); });
    checkCommand(editor, QStringLiteral("删除图层"),
                 [&]() { return editor.removeLayer(QStringLiteral("layer-b")); });

    checkCommand(editor, QStringLiteral("锁定"), [&]() { return editor.setLocked(idList("el-1"), true); });
    checkCommand(editor, QStringLiteral("锁定图层"),
                 [&]() { return editor.setLayerLocked(QStringLiteral("layer-default"), true); });

    /* 锁定后的图元和图层不能改。 */
    expect(editor.setLocked(idList("el-1"), true), QStringLiteral("锁定 el-1 入栈"));
    checkRejected(editor, QStringLiteral("锁定图元不能移动"), [&]() { return editor.move(idList("el-1"), 5, 5); });
    editor.undoStack()->undo();
    expect(editor.setLayerLocked(QStringLiteral("layer-default"), true), QStringLiteral("锁定图层入栈"));
    checkRejected(editor, QStringLiteral("锁定图层上的图元不能移动"),
                  [&]() { return editor.move(idList("el-2"), 5, 5); });
    editor.undoStack()->undo();
}

void testClipboard()
{
    SceneData source = buildScene();
    SceneEditor sourceEditor(&source);
    const SceneClip clip = sourceEditor.copy(idList("el-1", "el-2"));

    /* 粘贴到另一个画面：绑点随图元带过去，连线端点改为新 id。 */
    SceneData target;
    target.ensureDefaultLayers();
    SceneEditor targetEditor(&target);
    expect(targetEditor.paste(clip), QStringLiteral("跨画面粘贴"));
    expect(target.elements().size() == 2, QStringLiteral("跨画面粘贴两个图元"));
    expect(target.bindings().size() == 2, QStringLiteral("跨画面粘贴带过绑点"));
    expect(target.wires().size() == 1, QStringLiteral("跨画面粘贴带过连线"));
    if (target.elements().size() == 2 && target.wires().size() == 1) {
        const QString newFrom = target.elements().at(0).id;
        const QString newTo = target.elements().at(1).id;
        expect(target.wires().at(0).fromElementId == newFrom && target.wires().at(0).toElementId == newTo,
               QStringLiteral("连线端点改为粘贴后的图元 id"));
        const PointBinding *binding = target.bindingForElement(newFrom);
        expect(binding != 0 && binding->signalId == 101 && binding->tableKind == PointTableKind::RtDigital,
               QStringLiteral("绑点的点号保持不变"));
    }

    /* 同一画面粘贴：新 id，偏移一格，原图元不动。 */
    const QString originalFirst = source.elements().at(0).id;
    const qreal originalX = source.elements().at(0).x;
    expect(sourceEditor.paste(clip), QStringLiteral("同画面粘贴"));
    expect(source.elements().size() == 8, QStringLiteral("同画面粘贴后共 8 个图元"));
    expect(source.elements().at(0).id == originalFirst && source.elements().at(0).x == originalX,
           QStringLiteral("粘贴不改动原图元"));
    const Element &pasted = source.elements().at(6);
    expect(pasted.id != originalFirst && pasted.x == originalX + sourceEditor.gridStep(),
           QStringLiteral("粘贴偏移一格且换新 id"));

    /* 剪切：复制到剪贴板后删除，撤销恢复。 */
    SceneClip cutClip;
    expect(sourceEditor.cut(idList("el-3"), &cutClip) && cutClip.elements.size() == 1,
           QStringLiteral("剪切带出图元"));
    expect(source.bindingForElement("el-3") == 0, QStringLiteral("剪切删去绑点"));
    sourceEditor.undoStack()->undo();
    expect(source.bindingForElement("el-3") != 0, QStringLiteral("撤销剪切恢复绑点"));
}

void testFindAndBind()
{
    SceneData doc = buildScene();
    SceneEditor editor(&doc);

    const QStringList byLabel = findElementsByName(doc, QStringLiteral("断路器"));
    expect(byLabel == QStringList() << "el-1" << "el-3", QStringLiteral("按名称查找图元标签"));
    expect(findElementsByName(doc, QStringLiteral("断路器A 位置")) == QStringList("el-1"),
           QStringLiteral("按名称查找绑定点的名称"));
    expect(findElementsByName(doc, QStringLiteral("  ")).isEmpty(), QStringLiteral("空查找无结果"));
    expect(findElementsByPoint(doc, PointTableKind::RtDigital, 102) == QStringList("el-2"),
           QStringLiteral("按点号查找图元"));

    QString reason;
    expect(!editor.bindPoint("el-5", makeBinding("el-5", PointTableKind::RtDigital, 104,
                                                 QStringLiteral("某遥信"), 0), &reason),
           QStringLiteral("遥测图元不接受遥信"));
    expect(!reason.isEmpty(), QStringLiteral("类型不符时给出原因"));
    expect(!editor.bindPoint("el-4", makeBinding("el-4", PointTableKind::RtAnalog, 301,
                                                 QStringLiteral("遥测"), 0), &reason),
           QStringLiteral("遥控图元不接受遥测"));
    expect(editor.bindPoint("el-1", makeBinding("el-1", PointTableKind::RtDigital, 104,
                                                QStringLiteral("断路器A 合位"), 5), &reason),
           QStringLiteral("开关图元接受遥信"));
    editor.undoStack()->undo();
    expect(editor.bindPoint("el-5", makeBinding("el-5", PointTableKind::RtAnalog, 301,
                                                QStringLiteral("遥测E 电压"), 0), &reason) == false,
           QStringLiteral("绑定相同点不入栈"));
}

void testAssociation()
{
    SceneData doc = buildScene();
    SceneEditor editor(&doc);
    const PointIndex index = buildIndex();

    QList<AssociationIssue> issues = checkAssociations(doc, index);
    expect(issues.isEmpty(), QStringLiteral("干净画面没有关联问题"));

    /* 未关联：开关图元 el-2 解除绑定。 */
    expect(editor.clearBinding("el-2"), QStringLiteral("清除 el-2 绑定"));
    issues = checkAssociations(doc, index);
    expect(issues.size() == 1 && issues.at(0).problem == AssociationProblem::Unbound
               && issues.at(0).elementId == QStringLiteral("el-2"),
           QStringLiteral("检出未关联图元 el-2"));
    editor.undoStack()->undo();

    /* 点不存在：遥测 el-5 绑到点表里没有的遥测 999。 */
    QString reason;
    expect(editor.bindPoint("el-5", makeBinding("el-5", PointTableKind::RtAnalog, 999,
                                                QStringLiteral("遥测 999"), 0), &reason),
           QStringLiteral("绑定到点表外的遥测"));
    issues = checkAssociations(doc, index);
    expect(issues.size() == 1 && issues.at(0).problem == AssociationProblem::PointMissing
               && issues.at(0).elementId == QStringLiteral("el-5"),
           QStringLiteral("检出点号不存在 el-5"));
    editor.undoStack()->undo();

    /* 同一点被多个开关图元关联：el-3 也绑遥信 101。 */
    expect(editor.bindPoint("el-3", makeBinding("el-3", PointTableKind::RtDigital, 101,
                                                QStringLiteral("断路器A 位置"), 5), &reason),
           QStringLiteral("el-3 绑到遥信 101"));
    issues = checkAssociations(doc, index);
    int shared = 0;
    bool sharedHasFirst = false;
    bool sharedHasThird = false;
    for (int i = 0; i < issues.size(); ++i) {
        if (issues.at(i).problem == AssociationProblem::PointSharedBySwitches) {
            ++shared;
            sharedHasFirst = sharedHasFirst || issues.at(i).elementId == QStringLiteral("el-1");
            sharedHasThird = sharedHasThird || issues.at(i).elementId == QStringLiteral("el-3");
        }
    }
    expect(shared == 2 && sharedHasFirst && sharedHasThird, QStringLiteral("检出同一点被多个开关关联"));
    editor.undoStack()->undo();

    /* 遥控与同装置遥信不在同一间隔：遥控 201 改到间隔 2。 */
    PointIndex moved = buildIndex();
    moved.addPoint(PointTableKind::RtControl, 201, 2);
    issues = checkAssociations(doc, moved);
    expect(issues.size() == 1 && issues.at(0).problem == AssociationProblem::ControlSignalBayMismatch
               && issues.at(0).elementId == QStringLiteral("el-4"),
           QStringLiteral("检出遥控与遥信不在同一间隔 el-4"));
}

void testRoundTrip()
{
    SceneData doc = buildScene();
    const QByteArray bytes = doc.toQtContent();
    SceneData loaded;
    QString error;
    expect(loaded.loadFromQtContent(bytes, &error), QStringLiteral("格式版本 9 读回：") + error);
    QString diff;
    expect(sameScene(doc, loaded, &diff), QStringLiteral("读回后逐项一致 ") + diff);

    // 第 11 版：数值量的前后缀与符号、文字颜色、透明度、隐藏关联、画面里改过的策略。
    SceneData v11;
    Element analog;
    analog.id = QStringLiteral("a1");
    analog.kind = QStringLiteral("@shape:analog");
    analog.style.valueFormat = QStringLiteral("d+.dd");
    analog.style.prefix = QStringLiteral("P=");
    analog.style.suffix = QStringLiteral("MW");
    analog.style.showPlus = true;
    analog.style.showMinus = false;
    analog.style.showValue = false;
    analog.style.textColor = QColor(1, 2, 3);
    analog.opacity = 40;
    analog.hideLink.tableKind = PointTableKind::RtDigital;
    analog.hideLink.signalId = 9;
    analog.hideLink.signalName = QStringLiteral("合成遥信");
    analog.decision.remark = QStringLiteral("v2;0|v=1,c=none,b=0,l=0,f=0");
    v11.elements().append(analog);
    SceneData back;
    expect(back.loadFromQtContent(v11.toQtContent(), &error) && back.elements().size() == 1,
           QStringLiteral("格式版本 11 读回：") + error);
    const Element &a = back.elements().first();
    expect(a.style.prefix == QStringLiteral("P=") && a.style.suffix == QStringLiteral("MW") &&
               a.style.showPlus && !a.style.showMinus && !a.style.showValue &&
               a.style.textColor == QColor(1, 2, 3) && a.opacity == 40 &&
               a.hideLink.signalId == 9 && a.hideLink.signalName == QStringLiteral("合成遥信") &&
               a.decision.remark == analog.decision.remark,
           QStringLiteral("第 11 版的字段逐项读回"));

    // 第 12 版：名称标注的偏移、显隐和字体。
    SceneData v12;
    Element breaker;
    breaker.id = QStringLiteral("cb");
    breaker.graId = 1;
    breaker.label = QStringLiteral("844");
    breaker.nameLabel.placed = true;
    breaker.nameLabel.dx = 31.5;
    breaker.nameLabel.dy = -12.25;
    breaker.nameLabel.hidden = true;
    breaker.nameLabel.styled = true;
    breaker.nameLabel.fontFamily = QStringLiteral("合成字体");
    breaker.nameLabel.fontPointSize = 18;
    breaker.nameLabel.bold = true;
    breaker.nameLabel.italic = true;
    breaker.nameLabel.color = QColor(10, 20, 30);
    v12.elements().append(breaker);
    SceneData back12;
    expect(back12.loadFromQtContent(v12.toQtContent(), &error) && back12.elements().size() == 1,
           QStringLiteral("格式版本 12 读回：") + error);
    expect(back12.elements().size() == 1 && sameElement(breaker, back12.elements().first()),
           QStringLiteral("第 12 版的名称标注逐项读回"));

    // 第 12 版之前的画面没有名称标注的位置：读进来是自动摆放、显示、缺省字体。
    QByteArray v1;
    QDataStream legacy(&v1, QIODevice::WriteOnly);
    legacy.setVersion(QDataStream::Qt_5_0);
    legacy << quint32(0x41525043) << quint32(1) << qint32(0) << qint32(1);
    legacy << QStringLiteral("old") << QStringLiteral("layer-default") << QStringLiteral("断路器")
           << QStringLiteral("501") << qreal(10.0) << qreal(20.0);
    legacy << qint32(0) << qint32(0);
    SceneData old;
    expect(old.loadFromQtContent(v1, &error) && old.elements().size() == 1,
           QStringLiteral("格式版本 1 读回：") + error);
    expect(old.elements().size() == 1 && !old.elements().first().nameLabel.placed &&
               !old.elements().first().nameLabel.hidden &&
               !old.elements().first().nameLabel.styled &&
               !old.elements().first().nameLabel.color.isValid(),
           QStringLiteral("旧版画面的名称按自动摆放读进来"));
}

} // namespace

/* 原位替换装置关联（用户 2026-11-17）：画好一台设备的图元，换成同型号的另一台，图元不复制、不挪，
 * 绑点换成目标设备同一点号的点，设备号和设备名跟着换。 */
void testRebind()
{
    MockDbSession catalog;
    QString error;
    catalog.open(&error);
    catalog.seedDefaults();
    // 目标：设备 101 的一个遥信；源：另一个同点号的遥信，绑点记在设备 100 上（绑点上的设备号就算归属）。
    const PointTableKind kind = PointTableKind::RtDigital;
    qint64 sourceSignal = 0;
    qint64 targetSignal = 0;
    const QList<RtDigitalRow> digitals = catalog.digitalRows();
    for (int k = 0; k < digitals.size() && sourceSignal == 0; ++k) {
        for (int i = 0; digitals.at(k).EQUIPID == 101 && i < digitals.size(); ++i) {
            if (digitals.at(i).EQUIPID != 101 && digitals.at(i).POINTID == digitals.at(k).POINTID) {
                sourceSignal = digitals.at(i).YXSIGNALID;
                targetSignal = digitals.at(k).YXSIGNALID;
                break;
            }
        }
    }
    expect(sourceSignal > 0 && targetSignal > 0, QStringLiteral("示例点表有两台同型号设备的同号点"));
    if (sourceSignal == 0) {
        return;
    }
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    Element lamp;
    lamp.id = QStringLiteral("lamp");
    lamp.layerId = data.layers().first().id;
    lamp.kind = QStringLiteral("symbol");
    lamp.graId = 4002;
    lamp.label = QStringLiteral("EQ-100");
    lamp.equipId = 100;
    lamp.x = 40.0;
    lamp.y = 60.0;
    data.elements().append(lamp);
    PointBinding binding;
    binding.elementId = lamp.id;
    binding.tableKind = kind;
    binding.signalId = sourceSignal;
    binding.equipId = 100;
    for (int i = 0; i < digitals.size(); ++i) {
        if (digitals.at(i).YXSIGNALID == sourceSignal) {
            binding.pointId = digitals.at(i).POINTID;
        }
    }
    data.bindings().append(binding);

    const ModelCopyService service(&catalog);
    ModelTemplate tpl;
    expect(service.buildTemplate(document, 100, QStringList() << lamp.id, &tpl, &error),
           QStringLiteral("按选中的图元建模板：") + error);
    QList<ModelRemapRow> rows;
    expect(service.previewRemap(document, tpl, 101, &rows, &error) && countMissingRemapRows(rows) == 0,
           QStringLiteral("预览到同型号的设备没有缺点：") + error);
    expect(service.applyRebind(&document, tpl, 101, rows, &error), QStringLiteral("原位替换：") + error);
    const Element &after = data.elements().first();
    const PointBinding *rebound = data.bindingForElement(lamp.id);
    expect(data.elements().size() == 1 && after.x == 40.0 && after.y == 60.0,
           QStringLiteral("原位替换不复制、不挪图元"));
    expect(rebound != nullptr && rebound->signalId == targetSignal && rebound->equipId == 101 &&
               after.equipId == 101 && after.label == QStringLiteral("EQ-101"),
           QStringLiteral("绑点、设备号、设备名换成目标设备的"));
}

/* 画面内容第 14、15 版读回：连线的线宽、线型、颜色；画面属性的背景图片、比例、刷新间隔、四个选项；
 * 图层的监控、五防。 */
void testPictureFormat15()
{
    SceneData doc;
    doc.ensureDefaultLayers();
    doc.layers()[0].monitor = false;
    doc.layers()[0].interlock = true;
    Wire wire;
    wire.id = QStringLiteral("w1");
    wire.lineWidth = 3.0;
    wire.lineStyle = 2;
    wire.color = QColor(10, 20, 30);
    doc.wires().append(wire);
    PictureProps &props = doc.props();
    props.backgroundImage = QByteArray("\x89PNG-bytes", 10);
    props.backgroundImageName = QStringLiteral("背景.png");
    props.customScale = true;
    props.fitMode = 2;
    props.scaleX = 80.0;
    props.scaleY = 120.0;
    props.refreshMs = 1500;
    props.realtimeCurve = true;
    props.allowControl = false;
    props.allowSetpoint = false;
    props.allowGroundTest = true;
    SceneData loaded;
    QString error;
    expect(loaded.loadFromQtContent(doc.toQtContent(), &error), QStringLiteral("第 15 版读回：") + error);
    const PictureProps &p2 = loaded.props();
    expect(p2.backgroundImage == props.backgroundImage && p2.backgroundImageName == props.backgroundImageName &&
               p2.customScale && p2.fitMode == 2 && p2.scaleX == 80.0 && p2.scaleY == 120.0 &&
               p2.refreshMs == 1500 && p2.realtimeCurve && !p2.allowControl && !p2.allowSetpoint &&
               p2.allowGroundTest,
           QStringLiteral("画面属性第 15 版逐项读回"));
    expect(!loaded.layers().isEmpty() && !loaded.layers().first().monitor && loaded.layers().first().interlock,
           QStringLiteral("图层的监控、五防读回"));
    expect(loaded.wires().size() == 1 && loaded.wires().first().lineWidth == 3.0 &&
               loaded.wires().first().lineStyle == 2 && loaded.wires().first().color == QColor(10, 20, 30),
           QStringLiteral("连线的线宽、线型、颜色读回"));
}

/* 画面内容第 16 版读回：曲线元件的图表配置（标题、类型、图例、颜色、显示开关、坐标轴、各条曲线）；
 * 没配过的曲线元件按种类取缺省，图元库拖出来的只有 GRAID 也认得是曲线元件。 */
void testChartFormat16() {
    SceneData doc;
    doc.ensureDefaultLayers();
    Element chart;
    chart.id = QStringLiteral("chart");
    chart.layerId = doc.layers().first().id;
    chart.graId = 3003;
    ChartStyle style = defaultChartStyle(3003);
    style.title = QStringLiteral("日负荷");
    style.legendPosition = 3;
    style.backgroundColor = QColor(250, 250, 240);
    style.showDate = true;
    style.xMin = 1.0;
    style.xMax = 31.0;
    style.yTick = 25.0;
    resizeCurves(&style, 3);
    style.curves[1].color = QColor(200, 30, 160);
    style.curves[1].style = 1;
    style.curves[2].signalId = 42;
    style.curves[2].signalName = QStringLiteral("1#主变有功");
    style.curves[2].yScale = 0.5;
    chart.chart.style = style;
    doc.elements().append(chart);
    Element plain;
    plain.id = QStringLiteral("plain");
    plain.layerId = doc.layers().first().id;
    plain.graId = 3001;
    doc.elements().append(plain);
    SceneData loaded;
    QString error;
    expect(loaded.loadFromQtContent(doc.toQtContent(), &error),
           QStringLiteral("第 16 版读回：") + error);
    expect(loaded.elements().size() == 2 && loaded.elements().at(0).chart.style == style,
           QStringLiteral("曲线元件的图表配置逐项读回"));
    expect(loaded.elements().size() == 2 && loaded.elements().at(1).chart.style.curves.isEmpty() &&
               chartKindOf(loaded.elements().at(1)) == ChartElementKind::RealtimeCurve &&
               chartStyleOf(loaded.elements().at(1)).curveType == 0 &&
               chartStyleOf(loaded.elements().at(1)).curves.size() == 1,
           QStringLiteral("没配过的实时曲线按 GRAID 认出来，取一条曲线的缺省配置"));
    ChartStyle grown = style;
    resizeCurves(&grown, 1);
    expect(grown.curves.size() == 1 && grown.curves.first() == style.curves.first(),
           QStringLiteral("曲线数量改少从后面去掉，前面的不变"));
    resizeCurves(&grown, 4);
    expect(grown.curves.size() == 4 && grown.curves.at(3).color == defaultCurveColor(3),
           QStringLiteral("曲线数量改多按缺省颜色补"));
}

/* 第 18 版：变压器绕组接线方式读回；无源一次设备（变压器、母线、互感器……）不接任何点，开关照常。 */
void testWindingsAndPassive() {
    SceneData doc;
    doc.ensureDefaultLayers();
    Element t;
    t.id = QStringLiteral("T3");
    t.layerId = doc.layers().first().id;
    t.graId = arp::symbols::SymbolKindTransformer3;
    t.windingHigh = 2;
    t.windingMiddle = 1;
    t.windingLow = 3;
    doc.elements().append(t);
    SceneData loaded;
    QString error;
    expect(loaded.loadFromQtContent(doc.toQtContent(), &error) && loaded.elements().size() == 1 &&
               loaded.elements().first().windingHigh == 2 &&
               loaded.elements().first().windingMiddle == 1 &&
               loaded.elements().first().windingLow == 3,
           QStringLiteral("第 18 版：三绕组变压器各侧接线方式读回"));
    SceneData net;
    net.ensureDefaultLayers();
    Element panel;
    panel.id = QStringLiteral("NET");
    panel.layerId = net.layers().first().id;
    panel.graId = arp::symbols::SymbolKindDualNetComputer;
    panel.netAYxId = 11;
    panel.netBYxId = 12;
    panel.netModel = QStringLiteral("型号乙");
    net.elements().append(panel);
    SceneData netLoaded;
    expect(netLoaded.loadFromQtContent(net.toQtContent(), &error) &&
               netLoaded.elements().size() == 1 && netLoaded.elements().first().netAYxId == 11 &&
               netLoaded.elements().first().netBYxId == 12 &&
               netLoaded.elements().first().netModel == QStringLiteral("型号乙"),
           QStringLiteral("第 19 版：双网元件的 A网、B网遥信和型号读回"));
    SceneData gauges;
    gauges.ensureDefaultLayers();
    Element soc;
    soc.id = QStringLiteral("SOC");
    soc.layerId = gauges.layers().first().id;
    soc.graId = arp::symbols::SymbolKindStorageSoc;
    soc.auxYcId = 21;
    soc.fullScale = 12.5;
    gauges.elements().append(soc);
    SceneData gaugesLoaded;
    expect(gaugesLoaded.loadFromQtContent(gauges.toQtContent(), &error) &&
               gaugesLoaded.elements().size() == 1 &&
               gaugesLoaded.elements().first().auxYcId == 21 &&
               gaugesLoaded.elements().first().fullScale == 12.5,
           QStringLiteral("第 20 版：新能源动态元件的辅助遥测和量程读回"));
    expect(bindingAllowed(soc, PointTableKind::RtAnalog, nullptr) &&
               !bindingAllowed(soc, PointTableKind::RtDigital, nullptr) &&
               gaugeMainTitle(soc.graId) == QStringLiteral("SOC") &&
               gaugeAuxTitle(soc.graId) == QStringLiteral("充放电功率") &&
               gaugeScaleTitle(soc.graId) == QStringLiteral("额定功率") &&
               gaugeScaleTitle(arp::symbols::SymbolKindWindDirection).isEmpty() &&
               gaugeScaleTitle(arp::symbols::SymbolKindPvOutput) == QStringLiteral("额定容量"),
           QStringLiteral("新能源动态元件只接遥测；测点和量程的叫法按种类"));
    QString reason;
    expect(!bindingAllowed(t, PointTableKind::RtDigital, &reason) && !reason.isEmpty() &&
               !bindingAllowed(t, PointTableKind::RtAnalog, nullptr),
           QStringLiteral("变压器不接遥信、遥测，并说明原因"));
    Element bus;
    bus.graId = arp::symbols::SymbolKindBusbar;
    Element breaker;
    breaker.graId = arp::symbols::SymbolKindBreaker;
    expect(isPassiveEquipment(arp::symbols::SymbolKindBusbar) &&
               isPassiveEquipment(arp::symbols::SymbolKindCurrentTransformer) &&
               !isPassiveEquipment(arp::symbols::SymbolKindBreaker) &&
               !isPassiveEquipment(arp::symbols::SymbolKindGenerator) &&
               !bindingAllowed(bus, PointTableKind::RtAnalog, nullptr) &&
               bindingAllowed(breaker, PointTableKind::RtDigital, nullptr),
           QStringLiteral("母线、互感器是无源设备不接点，断路器照常接遥信，发电机不算无源"));
}

/* 遥控、遥调分通道（用户 2026-11-17）：控制类型 0～3 是遥控、4～7 是遥调；遥控元件不接遥调点，
 * 遥调元件不接遥控点，其余图元不分。 */
void testControlChannels()
{
    expect(!controlTypeIsRegulating(0) && !controlTypeIsRegulating(3) && controlTypeIsRegulating(4) &&
               controlTypeIsRegulating(7) && !controlTypeIsRegulating(8),
           QStringLiteral("控制类型 0～3 遥控、4～7 遥调"));
    QString reason;
    expect(controlChannelAllowed(6002, 1, &reason) && !controlChannelAllowed(6002, 5, &reason) &&
               !reason.isEmpty(),
           QStringLiteral("遥控元件只接遥控点"));
    expect(controlChannelAllowed(6003, 6, nullptr) && !controlChannelAllowed(6003, 0, nullptr),
           QStringLiteral("遥调元件只接遥调点"));
    expect(controlChannelAllowed(4002, 5, nullptr) && controlChannelAllowed(4002, 0, nullptr),
           QStringLiteral("其余图元不分通道"));
}

/* 线条吸附端子（用户 2026-11-19「工具栏创建的线条…像连线一样跟元件走」）：第 21 版存读两端的图元和
 * 端子号；图元挪动、旋转后吸附的端点跟到端子上，另一端不动；图元删了去掉吸附、线留着；连同图元
 * 一起复制粘贴时吸附换成新图元，只贴线时去掉吸附。 */
void testLineAttach()
{
    SceneData d;
    d.ensureDefaultLayers();
    Element breaker;
    breaker.id = QStringLiteral("CB");
    breaker.layerId = d.layers().first().id;
    breaker.graId = arp::symbols::SymbolKindBreaker;
    breaker.x = 200.0;
    breaker.y = 100.0;
    d.elements().append(breaker);
    Element line;
    line.id = QStringLiteral("L");
    line.layerId = d.layers().first().id;
    line.kind = QString::fromLatin1(kShapeKindPrefix) + QStringLiteral("line");
    line.x = 0.0;
    line.y = 0.0;
    line.points << QPointF(0.0, 0.0) << QPointF(50.0, 0.0);
    line.endElementId = QStringLiteral("CB");
    line.endPort = 0;
    d.elements().append(line);

    QString error;
    SceneData loaded;
    expect(loaded.loadFromQtContent(d.toQtContent(), &error) &&
               loaded.elements().at(1).endElementId == QStringLiteral("CB") &&
               loaded.elements().at(1).endPort == 0 &&
               loaded.elements().at(1).startElementId.isEmpty(),
           QStringLiteral("第 21 版：线条两端吸附的图元和端子号读回"));

    const auto vertices = [&d]() { return lineVertices(d.elements().at(1)); };
    const auto terminal = [&d](int port) {
        return elementTerminals(d.elements().at(0)).value(port);
    };
    expect(followLineAttachments(d) == QStringList() << QStringLiteral("L") &&
               QLineF(vertices().last(), terminal(0)).length() < 0.01 &&
               QLineF(vertices().first(), QPointF(0.0, 0.0)).length() < 0.01,
           QStringLiteral("吸附的末端挪到断路器上端子，首端不动"));
    expect(followLineAttachments(d).isEmpty(), QStringLiteral("已经在端子上的不再改"));
    d.elements()[0].x += 40.0;
    d.elements()[0].rotation = 90;
    expect(followLineAttachments(d).size() == 1 &&
               QLineF(vertices().last(), terminal(0)).length() < 0.01 &&
               QLineF(vertices().first(), QPointF(0.0, 0.0)).length() < 0.01,
           QStringLiteral("断路器挪动、旋转后末端跟到端子上"));

    SceneClip both = copyElements(d, QStringList() << QStringLiteral("CB") << QStringLiteral("L"));
    const QStringList pasted = pasteClip(d, both, 20.0, 20.0);
    const Element *pastedLine = nullptr;
    for (int i = 0; i < d.elements().size(); ++i) {
        if (pasted.contains(d.elements().at(i).id) && !d.elements().at(i).kind.isEmpty() &&
            shapeKindOf(d.elements().at(i)) == QLatin1String("line")) {
            pastedLine = &d.elements().at(i);
        }
    }
    expect(pasted.size() == 2 && pastedLine != nullptr &&
               pasted.contains(pastedLine->endElementId) &&
               pastedLine->endElementId != QStringLiteral("CB"),
           QStringLiteral("连同断路器一起粘贴，线吸附到新的断路器上"));
    SceneClip lineOnly = copyElements(d, QStringList() << QStringLiteral("L"));
    const QStringList alone = pasteClip(d, lineOnly, 20.0, 20.0);
    expect(alone.size() == 1 && d.elements().last().endElementId.isEmpty(),
           QStringLiteral("只粘贴线时去掉吸附"));

    removeElements(d, QStringList() << QStringLiteral("CB"));
    // 原来那根线还在第 1 个（断路器删掉后排第 0 个）。
    const QVector<QPointF> before = lineVertices(d.elements().at(0));
    followLineAttachments(d);
    const Element &kept = d.elements().at(0);
    expect(kept.id == QStringLiteral("L") && kept.endElementId.isEmpty() &&
               lineVertices(kept) == before,
           QStringLiteral("断路器删掉后线留着、去掉吸附，位置不变"));
}

void testBulkPaste()
{
    SceneData data;
    data.ensureDefaultLayers();
    const int kCount = 2000;
    QStringList ids;
    ids.reserve(kCount);
    for (int i = 1; i <= kCount; ++i) {
        Element e;
        e.id = QStringLiteral("el-%1").arg(i);
        e.kind = QStringLiteral("breaker");
        e.groupId = QStringLiteral("grp-%1").arg((i + 1) / 2);
        e.x = i * 10.0;
        data.elements().append(e);
        ids << e.id;
        if (i % 2 == 0) {
            Wire w;
            w.id = QStringLiteral("wire-%1").arg(i / 2);
            w.fromElementId = QStringLiteral("el-%1").arg(i - 1);
            w.toElementId = QStringLiteral("el-%1").arg(i);
            data.wires().append(w);
        }
    }
    QElapsedTimer timer;
    timer.start();
    const SceneClip clip = copyElements(data, ids);
    const QStringList pasted = pasteClip(data, clip, 20.0, 20.0);
    const qint64 elapsedMs = timer.elapsed();
    QSet<QString> uniqueIds;
    for (int i = 0; i < data.elements().size(); ++i) {
        uniqueIds.insert(data.elements().at(i).id);
    }
    expect(pasted.size() == kCount && uniqueIds.size() == kCount * 2 &&
               data.wires().size() == kCount && elapsedMs < 1000,
           QStringLiteral("批量复制粘贴 2000 个带分组与连线的图元不重号且线性完成 (%1 ms)")
               .arg(elapsedMs));
}

void testBulkDelete()
{
    SceneData data;
    data.ensureDefaultLayers();
    const QString layer = data.layers().first().id;
    const int kTotal = 3000;
    const int kDelete = 2000;
    QStringList toDelete;
    toDelete.reserve(kDelete);
    for (int i = 1; i <= kTotal; ++i) {
        Element e;
        e.id = QStringLiteral("del-%1").arg(i);
        e.layerId = layer;
        if (i % 3 == 0) {
            e.kind = QString::fromLatin1(kShapeKindPrefix) + QStringLiteral("rect");
        } else {
            e.graId = (i % 100 == 1) ? arp::symbols::SymbolKindBusbar : arp::symbols::SymbolKindBreaker;
            e.kind = QStringLiteral("breaker");
            e.label = QStringLiteral("CB-%1").arg(i);
            e.voltageKv = 35.0;
            e.voltageAuto = false;
        }
        e.x = (i % 50) * 60.0;
        e.y = (i / 50) * 60.0;
        data.elements().append(e);
        if (i <= kDelete) {
            toDelete << e.id;
        }
        if (i % 2 == 0) {
            Wire w;
            w.id = QStringLiteral("wdel-%1").arg(i / 2);
            w.layerId = layer;
            w.fromElementId = QStringLiteral("del-%1").arg(i - 1);
            w.toElementId = QStringLiteral("del-%1").arg(i);
            data.wires().append(w);
        }
        PointBinding b;
        b.elementId = e.id;
        b.tableKind = PointTableKind::RtDigital;
        b.signalId = i;
        data.bindings().append(b);
    }
    SceneEditor editor(&data);
    editor.setAfterEdit([](SceneData &d) -> int {
        return followLineAttachments(d).size() + applyInferredVoltages(d, EquipVoltageMap());
    });
    QElapsedTimer timer;
    timer.start();
    const bool ok = editor.deleteElements(toDelete);
    const qint64 elapsedMs = timer.elapsed();
    expect(ok && data.elements().size() == kTotal - kDelete &&
               data.wires().size() == (kTotal - kDelete) / 2 &&
               data.bindings().size() == kTotal - kDelete && elapsedMs < 1000,
           QStringLiteral("批量删除前 2000/3000 个带连线与绑定的图元及电压识别线性完成 (%1 ms)")
               .arg(elapsedMs));
    editor.undoStack()->undo();
    expect(data.elements().size() == kTotal && data.wires().size() == kTotal / 2 &&
               data.bindings().size() == kTotal,
           QStringLiteral("批量删除撤销后全部图元、连线和绑定恢复"));
    editor.undoStack()->redo();
    expect(data.elements().size() == kTotal - kDelete &&
               data.bindings().size() == kTotal - kDelete,
           QStringLiteral("批量删除重做后再次删除"));
}

/* 第 22 版：信号表格（用户 2026-11-23）的列、行数、各行信号读回；第 21 版的画面照读，表格取缺省；
 * 信号按拖的次序排到下一个空行，种类不对、重复、行满了都不改并给出原因。 */
void testTableFormat22() {
    SceneData doc;
    doc.ensureDefaultLayers();
    Element table;
    table.id = QStringLiteral("table");
    table.layerId = doc.layers().first().id;
    table.graId = arp::symbols::SymbolKindTelemetryTable;
    TableStyle style = defaultTableStyle(table.graId);
    expect(style.type == SignalTableType::Telemetry && style.columns.size() == 3 &&
               tableColumnTitle(style.columns.at(0).role) == QStringLiteral("信号点描述") &&
               tableColumnTitle(style.columns.at(1).role) == QStringLiteral("实时值") &&
               tableColumnTitle(style.columns.at(2).role) == QStringLiteral("单位"),
           QStringLiteral("遥测表格缺省三列：信号点描述、实时值、单位"));
    const TableStyle digital = defaultTableStyle(arp::symbols::SymbolKindDigitalTable);
    expect(digital.type == SignalTableType::Digital && digital.columns.size() == 2 &&
               digital.columns.at(0).role == TableColumnRole::Description &&
               digital.columns.at(1).role == TableColumnRole::Lamp,
           QStringLiteral("遥信表格缺省两列：信号点描述、信号灯"));

    resizeTableRows(&style, 3);
    const qint64 ids[] = {31, 12, 47};
    const char *names[] = {"2#进线有功", "母线电压", "1#主变油温"};
    for (int i = 0; i < 3; ++i) {
        expect(appendTableSignal(&style, PointTableKind::RtAnalog, ids[i],
                                 QString::fromUtf8(names[i]), QStringLiteral("MW")) ==
                   TableDropResult::Added,
               QStringLiteral("第 %1 个遥测排进表格").arg(i + 1));
    }
    expect(style.rows.size() == 3 && style.rows.at(0).signalId == 31 &&
               style.rows.at(1).signalId == 12 && style.rows.at(2).signalId == 47,
           QStringLiteral("按拖的次序排：31、12、47"));
    expect(appendTableSignal(&style, PointTableKind::RtAnalog, 99, QString(), QString()) ==
                   TableDropResult::Full &&
               style.rows.size() == 3,
           QStringLiteral("行排满了拒绝，不自动加行"));
    expect(appendTableSignal(&style, PointTableKind::RtDigital, 5, QString(), QString()) ==
               TableDropResult::WrongKind,
           QStringLiteral("遥测表格拒绝遥信"));
    resizeTableRows(&style, 5);
    expect(appendTableSignal(&style, PointTableKind::RtAnalog, 12, QString(), QString()) ==
               TableDropResult::Duplicate,
           QStringLiteral("已在表里的信号不重复排"));
    TableStyle yx = digital;
    expect(appendTableSignal(&yx, PointTableKind::RtAnalog, 7, QString(), QString()) ==
                   TableDropResult::WrongKind &&
               appendTableSignal(&yx, PointTableKind::RtDigital, 7, QStringLiteral("101 断路器"),
                                 QStringLiteral("忽略")) == TableDropResult::Added &&
               yx.rows.first().unit.isEmpty(),
           QStringLiteral("遥信表格只接遥信，不记单位"));
    expect(!tableDropMessage(TableDropResult::Full, SignalTableType::Telemetry).isEmpty() &&
               tableDropMessage(TableDropResult::Added, SignalTableType::Telemetry).isEmpty(),
           QStringLiteral("拒绝时有状态栏的话"));

    style.columns.prepend(TableColumn());
    style.columns.first().role = TableColumnRole::Index;
    style.columns.first().widthRatio = 1;
    style.columns[1].title = QStringLiteral("测点");
    style.columns[2].widthRatio = 4;
    style.headerBackground = QColor(10, 40, 80);
    style.textColor = QColor(250, 250, 200);
    style.fontPixelSize = 14;
    table.table = style;
    doc.elements().append(table);
    Element plain;
    plain.id = QStringLiteral("plain");
    plain.layerId = table.layerId;
    plain.graId = arp::symbols::SymbolKindDigitalTable;
    doc.elements().append(plain);
    SceneData loaded;
    QString error;
    expect(loaded.loadFromQtContent(doc.toQtContent(), &error),
           QStringLiteral("第 22 版读回：") + error);
    expect(loaded.elements().size() == 2 && loaded.elements().at(0).table == style,
           QStringLiteral("信号表格的列、行数、各行信号、颜色和字号逐项读回"));
    expect(loaded.elements().size() == 2 && loaded.elements().at(1).table.columns.isEmpty() &&
               tableStyleOf(loaded.elements().at(1)) == digital,
           QStringLiteral("没配过的遥信表格按 GRAID 取缺省"));
    resizeTableRows(&style, 2);
    expect(style.rowCount == 2 && style.rows.size() == 2 && style.rows.at(1).signalId == 12,
           QStringLiteral("行数改小去掉后面的信号"));

    // 第 21 版的画面：元素末尾没有表格这一段。用一个没配表格的元素造出来：去掉它末尾的
    // 「有没有表格」标志和第 23 版的图片（空的，4 字节），版本号改成 21。
    SceneData empty;
    empty.ensureDefaultLayers();
    SceneData one = empty;
    Element breaker;
    breaker.id = QStringLiteral("cb");
    breaker.layerId = empty.layers().first().id;
    breaker.graId = 1;
    breaker.label = QStringLiteral("101");
    one.elements().append(breaker);
    const QByteArray none = empty.toQtContent();
    QByteArray bytes = one.toQtContent();
    int diff = 0;
    while (diff < none.size() && none.at(diff) == bytes.at(diff)) {
        ++diff;
    }
    const int tail = none.size() - diff - 1;
    bytes.remove(bytes.size() - tail - 5, 5);
    bytes[7] = 21;
    SceneData v21;
    expect(v21.loadFromQtContent(bytes, &error) && v21.elements().size() == 1 &&
               v21.elements().first().label == QStringLiteral("101") &&
               v21.elements().first().table.columns.isEmpty(),
           QStringLiteral("第 21 版的画面照读：") + error);
}

void testPhase4CanvasEditorFixes()
{
    // UI-18：损坏 QTCONTENT 巨量计数不触发 OOM 且清空半读状态；空曲线/空表格自定义样式往返保留。
    {
        QByteArray bad = SceneData().toQtContent();
        bad[12] = static_cast<char>(0x7f);
        bad[13] = static_cast<char>(0xff);
        bad[14] = static_cast<char>(0xff);
        bad[15] = static_cast<char>(0xff);
        SceneData target;
        target.ensureDefaultLayers();
        QString error;
        expect(!target.loadFromQtContent(bad, &error) && target.layers().isEmpty() &&
                   target.elements().isEmpty(),
               QStringLiteral("UI-18 损坏元素计数被拦截且状态清空"));

        SceneData customEmpty;
        customEmpty.ensureDefaultLayers();
        Element chartEl;
        chartEl.id = QStringLiteral("empty-chart");
        chartEl.layerId = customEmpty.layers().first().id;
        chartEl.graId = arp::symbols::SymbolKindRealtimeCurve;
        chartEl.chart.style = defaultChartStyle(chartEl.graId);
        chartEl.chart.style.title = QStringLiteral("自定义空曲线标题");
        chartEl.chart.style.curves.clear();
        customEmpty.elements().append(chartEl);

        Element tableEl;
        tableEl.id = QStringLiteral("empty-table");
        tableEl.layerId = customEmpty.layers().first().id;
        tableEl.graId = arp::symbols::SymbolKindTelemetryTable;
        tableEl.table = defaultTableStyle(tableEl.graId);
        tableEl.table.headerBackground = QColor(12, 34, 56);
        tableEl.table.columns.clear();
        customEmpty.elements().append(tableEl);

        SceneData reloaded;
        expect(reloaded.loadFromQtContent(customEmpty.toQtContent(), &error) &&
                   reloaded.elements().size() == 2,
               QStringLiteral("UI-18 空图表/空表格往返读回：") + error);
        if (reloaded.elements().size() == 2) {
            expect(chartStyleOf(reloaded.elements().at(0)).title ==
                       QStringLiteral("自定义空曲线标题"),
                   QStringLiteral("UI-18 空图表保留自定义标题"));
            expect(tableStyleOf(reloaded.elements().at(1)).headerBackground == QColor(12, 34, 56),
                   QStringLiteral("UI-18 空表格保留自定义表头底色"));
        }
    }

    // UI-20：buildTemplate 两遍计算 minX/minY；连续两次 applyCopy 递增不撞号；applyRebind 拒绝跨目标预览行。
    {
        MockDbSession catalog;
        QString error;
        catalog.open(&error);
        catalog.seedDefaults();
        const QList<RtDigitalRow> digitals = catalog.digitalRows();
        qint64 srcSig1 = 0;
        qint64 srcSig2 = 0;
        qint64 srcPt1 = 0;
        qint64 srcPt2 = 0;
        for (int i = 0; i < digitals.size(); ++i) {
            if (digitals.at(i).EQUIPID == 100 && srcSig1 == 0) {
                srcSig1 = digitals.at(i).YXSIGNALID;
                srcPt1 = digitals.at(i).POINTID;
            } else if (digitals.at(i).EQUIPID == 100 && srcSig2 == 0 &&
                       digitals.at(i).POINTID != srcPt1) {
                srcSig2 = digitals.at(i).YXSIGNALID;
                srcPt2 = digitals.at(i).POINTID;
            }
        }
        if (srcSig1 > 0 && srcSig2 > 0) {
            Document doc;
            SceneData &sd = doc.sceneData();
            sd.ensureDefaultLayers();
            Element e1;
            e1.id = QStringLiteral("el-1");
            e1.layerId = sd.layers().first().id;
            e1.kind = QStringLiteral("symbol");
            e1.graId = arp::symbols::SymbolKindBreaker;
            e1.equipId = 100;
            e1.x = 300.0;
            e1.y = 400.0;
            sd.elements().append(e1);
            PointBinding b1;
            b1.elementId = e1.id;
            b1.tableKind = PointTableKind::RtDigital;
            b1.signalId = srcSig1;
            b1.pointId = srcPt1;
            b1.equipId = 100;
            sd.setBinding(b1);

            Element e2 = e1;
            e2.id = QStringLiteral("el-2");
            e2.x = 100.0;
            e2.y = 150.0;
            sd.elements().append(e2);
            PointBinding b2 = b1;
            b2.elementId = e2.id;
            b2.signalId = srcSig2;
            b2.pointId = srcPt2;
            sd.setBinding(b2);

            const ModelCopyService service(&catalog);
            ModelTemplate tpl;
            expect(service.buildTemplate(doc, 100, QStringList(), &tpl, &error),
                   QStringLiteral("UI-20 buildTemplate：") + error);
            expect(tpl.anchor == QPointF(100.0, 150.0) && tpl.elements.size() == 2 &&
                       tpl.elements.at(0).relX == 200.0 && tpl.elements.at(0).relY == 250.0 &&
                       tpl.elements.at(1).relX == 0.0 && tpl.elements.at(1).relY == 0.0,
                   QStringLiteral("UI-20 两遍扫描 minX/minY 计算相对坐标"));

            QList<ModelRemapRow> rows101;
            if (service.previewRemap(doc, tpl, 101, &rows101, &error) &&
                countMissingRemapRows(rows101) == 0) {
                expect(!service.applyRebind(&doc, tpl, 999, rows101, &error),
                       QStringLiteral("UI-20 applyRebind 拒绝预览目标与实际目标不一致"));
                expect(service.applyCopy(&doc, tpl, 101, rows101, QPointF(50.0, 50.0), &error),
                       QStringLiteral("UI-20 首次 applyCopy：") + error);
                // 第二次粘贴到另一台同型号虚构目标行（验证 ID 单调递增不撞号）。
                QList<ModelRemapRow> rows102 = rows101;
                for (int r = 0; r < rows102.size(); ++r) {
                    rows102[r].targetEquipId = 102;
                }
                expect(service.applyCopy(&doc, tpl, 102, rows102, QPointF(100.0, 100.0), &error),
                       QStringLiteral("UI-20 二次 applyCopy：") + error);
                QSet<QString> seen;
                for (int i = 0; i < sd.elements().size(); ++i) {
                    seen.insert(sd.elements().at(i).id);
                }
                expect(seen.size() == sd.elements().size(),
                       QStringLiteral("UI-20 连续两次 applyCopy 生成的图元号全部唯一"));
            }
        }
    }

    // UI-22：手车断路器尺寸 64×64 与拉伸母线多抽头端子对齐。
    {
        Element hc;
        hc.graId = arp::symbols::SymbolKindBreaker;
        hc.handcart = true;
        expect(symbolBodyRect(hc).size() == QSizeF(64.0, 64.0) &&
                   elementTerminals(hc).size() == 2 &&
                   elementTerminals(hc).at(1) == QPointF(32.0, 64.0),
               QStringLiteral("UI-22 手车断路器按 64×64 计算端子坐标"));

        Element bus;
        bus.graId = arp::symbols::SymbolKindBusbar;
        bus.length = 1200.0;
        expect(elementTerminals(bus).size() == 2 + 2 * 6,
               QStringLiteral("UI-22 拉伸 1200 母线按 6 抽头生成 14 个端子"));
    }

    // UI-24：SaveService::sqlUpdatePicFileInfo 转义单引号。
    {
        PicFileInfo pic;
        pic.picId = 7;
        pic.picFileName = QStringLiteral("1#'主接线");
        pic.picVersionInfo = QStringLiteral("v1'2");
        pic.lastSaveTime = QDateTime::fromMSecsSinceEpoch(0, Qt::UTC);
        const QString sql = SaveService::sqlUpdatePicFileInfo(pic);
        expect(sql.contains(QStringLiteral("PICFILENAME='1#''主接线'")) &&
                   sql.contains(QStringLiteral("PICVERSIONINFO='v1''2'")),
               QStringLiteral("UI-24 SaveService::sqlUpdatePicFileInfo 单引号双写转义"));
    }
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    testGrid();
    testCommands();
    testClipboard();
    testFindAndBind();
    testAssociation();
    testRoundTrip();
    testRebind();
    testControlChannels();
    testPictureFormat15();
    testChartFormat16();
    testWindingsAndPassive();
    testLineAttach();
    testBulkPaste();
    testBulkDelete();
    testTableFormat22();
    testPhase4CanvasEditorFixes();

    if (failures != 0) {
        return 1;
    }
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_canvas_editor_check: 通过\n");
    out.flush();
    return 0;
}
