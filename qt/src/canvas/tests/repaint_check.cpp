/*
 * arp_canvas_repaint_check：编辑画布的残影自检。
 *
 * 在组态工具的画面编辑场景（EditorScene +
 * EditorView，离屏平台）上模拟拖动图元、拖动基本图形、框选、
 * 控制点拉伸、母线拉长、连线、方向键移动、滚动和缩放后的拖动。每一步之后取后备缓冲里实际画出来的像素
 * （只重画了变动的几块），再让视口整幅重画一次取像素，两者逐像素比较：局部重画留下而整幅重画没有的
 * 就是残影。比较时容许抗锯齿舍入的几级差，超过 kTolerance 才算。
 *
 * 系统缩放由环境变量 QT_SCALE_FACTOR 给（ctest 注册 100%、125%、150%、175%
 * 四种），小数缩放下重画区的 边落在设备像素中间，是残影的高发处。
 */
#include "arp/canvas/canvas_document.h"
#include "arp/canvas/mock_canvas_data.h"
#include "arp/canvas/name_label_item.h"
#include "arp/canvas/scene_editor.h"
#include "arp/canvas/wiring_scene.h"
#include "arp/core/version.h"
#include "arp/symbols/symbol_kind.h"
#include "editor_scene.h"
#include "editor_view.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QGraphicsItem>
#include <QGuiApplication>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPixmap>
#include <QScreen>
#include <QScrollBar>
#include <QTextStream>
#include <QVBoxLayout>
#include <QWidget>

using namespace arp::canvas;

namespace {

const char kProgram[] = "arp_canvas_repaint_check";
// 同一像素两次重画的差（任一通道），不超过它算抗锯齿舍入。残影是整条线或半透的图形，差在几十以上。
const int kTolerance = 24;

QTextStream &out() {
    static QTextStream stream(stdout);
    stream.setCodec("UTF-8");
    return stream;
}

QTextStream &err() {
    static QTextStream stream(stderr);
    stream.setCodec("UTF-8");
    return stream;
}

int g_failures = 0;
int g_passes = 0;

void expect(bool condition, const QString &what) {
    if (condition) {
        ++g_passes;
        return;
    }
    ++g_failures;
    err() << kProgram << QStringLiteral(": 失败：") << what << QStringLiteral("\n");
    err().flush();
}

void settle() {
    for (int i = 0; i < 4; ++i) {
        QCoreApplication::processEvents();
    }
}

CanvasDocument *sampleDocument(CanvasDocument *document) {
    MockCanvasData::fillSampleDocument(document);
    return document;
}

/* 画面编辑的场景和视图，和 PicturePage 一样连起来：编辑命令改了数据就排队重建场景。 */
class Bench {
public:
    Bench()
        : m_editor(&sampleDocument(&m_document)->sceneData()),
          m_scene(&m_document, &m_editor),
          m_view(new EditorView(&m_scene, &m_top)),
          m_shots(0) {
        QObject::connect(&m_editor, &SceneEditor::changed, &m_scene, &EditorScene::rebuild,
                         Qt::QueuedConnection);
        QObject::connect(m_view, &EditorView::nudgeRequested, &m_editor,
                         [this](int dx, int dy) { m_editor.nudge(m_scene.selectedIds(), dx, dy); });
        QVBoxLayout *layout = new QVBoxLayout(&m_top);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(m_view);
        m_top.resize(1000, 700);
    }

    CanvasDocument *document() { return &m_document; }
    SceneEditor *editor() { return &m_editor; }
    EditorScene *scene() { return &m_scene; }
    EditorView *view() const { return m_view; }
    QWidget *top() { return &m_top; }
    QWidget *viewport() const { return m_view->viewport(); }
    void setSnapDir(const QString &dir) { m_snapDir = dir; }

    /* 后备缓冲里视口那一块的实际像素（离屏平台的 grabWindow 读后备缓冲，不重画）。 */
    QImage stored() const {
        const QPixmap all = QGuiApplication::primaryScreen()->grabWindow(m_top.winId());
        const qreal dpr = all.devicePixelRatio();
        const QPoint at = viewport()->mapTo(&m_top, QPoint(0, 0));
        return all.toImage().copy(QRect(qRound(at.x() * dpr), qRound(at.y() * dpr),
                                        qRound(viewport()->width() * dpr),
                                        qRound(viewport()->height() * dpr)));
    }

    /* 局部重画的结果与整幅重画比较；有残影时另存两张图和差异图。 */
    void compare(const QString &what) {
        settle();
        const QImage partial = stored();
        viewport()->repaint();
        settle();
        const QImage whole = stored();
        const bool grabbed = !partial.isNull() && partial.size() == whole.size();
        expect(grabbed, what + QStringLiteral("：取得到后备缓冲（需离屏平台）"));
        if (!grabbed) {
            return;
        }
        QImage mask(partial.size(), QImage::Format_RGB32);
        mask.fill(Qt::black);
        int ghosts = 0;
        for (int y = 0; y < partial.height(); ++y) {
            for (int x = 0; x < partial.width(); ++x) {
                const QRgb a = partial.pixel(x, y);
                const QRgb b = whole.pixel(x, y);
                const int d = qMax(qAbs(qRed(a) - qRed(b)),
                                   qMax(qAbs(qGreen(a) - qGreen(b)), qAbs(qBlue(a) - qBlue(b))));
                if (d > kTolerance) {
                    ++ghosts;
                    mask.setPixel(x, y, qRgb(255, 0, 255));
                }
            }
        }
        out() << what << QStringLiteral("：残影像素 ") << ghosts << QStringLiteral("\n");
        expect(ghosts == 0,
               what + QStringLiteral("：局部重画与整幅重画一致（残影像素 %1）").arg(ghosts));
        if (ghosts > 0 && !m_snapDir.isEmpty()) {
            const QString base =
                QDir(m_snapDir).filePath(QStringLiteral("repaint-%1").arg(++m_shots));
            partial.save(base + QStringLiteral("-partial.png"));
            whole.save(base + QStringLiteral("-whole.png"));
            mask.save(base + QStringLiteral("-ghost.png"));
            out() << QStringLiteral("  另存 ") << base << QStringLiteral("-*.png\n");
        }
    }

    void mouse(QEvent::Type type, const QPoint &pos, Qt::MouseButton button,
               Qt::MouseButtons held) {
        QMouseEvent event(type, pos, viewport()->mapToGlobal(pos), button, held, Qt::NoModifier);
        QApplication::sendEvent(viewport(), &event);
    }

    /* 按下、分几步拖到 to、再往回一点（缩小的框、往回走的图元最容易留下原来的边），
     * 拖动中比较一次，松开后再比较一次。 */
    void drag(const QString &what, const QPoint &from, const QPoint &to) {
        mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
        const int steps = 6;
        for (int s = 1; s <= steps; ++s) {
            mouse(QEvent::MouseMove, from + (to - from) * s / steps, Qt::NoButton, Qt::LeftButton);
            settle();
        }
        const QPoint back = from + (to - from) * 2 / 3;
        mouse(QEvent::MouseMove, back, Qt::NoButton, Qt::LeftButton);
        compare(what + QStringLiteral("（拖动中）"));
        mouse(QEvent::MouseButtonRelease, back, Qt::LeftButton, Qt::NoButton);
        compare(what + QStringLiteral("（松开后）"));
    }

    NodeGraphicsItem *node(const QString &id) const {
        const QList<QGraphicsItem *> all = m_scene.items();
        for (int i = 0; i < all.size(); ++i) {
            NodeGraphicsItem *item = dynamic_cast<NodeGraphicsItem *>(all.at(i));
            if (item != nullptr && item->elementId() == id) {
                return item;
            }
        }
        return nullptr;
    }

    /* 让场景点落在视口里（离边留出拖动的余量），返回它的视口坐标。 */
    QPoint bringIntoView(const QPointF &scenePos) {
        QPoint p = m_view->mapFromScene(scenePos);
        if (!viewport()->rect().adjusted(160, 160, -160, -160).contains(p)) {
            m_view->centerOn(scenePos);
            settle();
            viewport()->repaint();
            settle();
            p = m_view->mapFromScene(scenePos);
        }
        return p;
    }

    QString firstOfKind(qint64 graId) const {
        const QList<CanvasElement> &elements = m_document.sceneData().elements();
        for (int i = 0; i < elements.size(); ++i) {
            if (elements.at(i).graId == graId) {
                return elements.at(i).id;
            }
        }
        return QString();
    }

    /* 只选中这一个图元，返回它外框中心的视口坐标。 */
    QPoint select(const QString &id) {
        m_scene.selectIds(QStringList() << id);
        settle();
        return bringIntoView(m_scene.elementRect(id).center());
    }

private:
    CanvasDocument m_document;
    SceneEditor m_editor;
    EditorScene m_scene;
    QWidget m_top;
    EditorView *m_view;
    QString m_snapDir;
    int m_shots;
};

void checkElementDrags(Bench *bench) {
    const qint64 kinds[] = {
        arp::symbols::SymbolKindBreaker,      arp::symbols::SymbolKindBusbar,
        arp::symbols::SymbolKindDisconnector, arp::symbols::SymbolKindVoltageTransformer,
        arp::symbols::SymbolKindArrester,     arp::symbols::SymbolKindFeeder};
    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k) {
        const QString id = bench->firstOfKind(kinds[k]);
        if (id.isEmpty()) {
            continue;
        }
        const QPoint p = bench->select(id);
        bench->drag(QStringLiteral("拖动图元 %1（GRAID %2）").arg(id).arg(kinds[k]), p,
                    p + QPoint(53, 37));
    }
}

/* 名称标注是单独的项（sld-style 第 6 节）：单独拖动名称，名称的字不能留在原处。 */
void checkLabelDrags(Bench *bench) {
    const qint64 kinds[] = {arp::symbols::SymbolKindBreaker, arp::symbols::SymbolKindBusbar,
                            arp::symbols::SymbolKindFeeder};
    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k) {
        const QString id = bench->firstOfKind(kinds[k]);
        NameLabelItem *label = id.isEmpty() ? nullptr : bench->scene()->nameLabelOf(id);
        if (label == nullptr) {
            continue;
        }
        bench->scene()->clearSelection();
        settle();
        const QPoint p = bench->bringIntoView(label->mapToScene(label->nameRect().center()));
        bench->drag(QStringLiteral("拖动名称 %1（GRAID %2）").arg(id).arg(kinds[k]), p,
                    p + QPoint(47, -31));
    }
}

void checkShapeDrags(Bench *bench) {
    const QPointF anchor = bench->view()->mapToScene(bench->viewport()->rect().center());
    CanvasElement rect;
    rect.kind = QStringLiteral("@shape:rect");
    rect.x = anchor.x() - 160.0;
    rect.y = anchor.y() - 60.0;
    rect.width = 90.0;
    rect.height = 50.0;
    CanvasElement text;
    text.kind = QStringLiteral("@shape:text");
    text.label = QStringLiteral("合成文字标注");
    text.x = anchor.x() + 40.0;
    text.y = anchor.y() - 60.0;
    const QString rectId = bench->editor()->addElement(rect);
    const QString textId = bench->editor()->addElement(text);
    settle();
    expect(!rectId.isEmpty() && !textId.isEmpty(), QStringLiteral("加入矩形和文字两个基本图形"));
    const QString ids[] = {rectId, textId};
    for (int i = 0; i < 2; ++i) {
        if (!ids[i].isEmpty()) {
            const QPoint p = bench->select(ids[i]);
            bench->drag(QStringLiteral("拖动基本图形 %1").arg(ids[i]), p, p + QPoint(-41, 29));
        }
    }
}

void checkRubberBand(Bench *bench) {
    bench->scene()->clearSelection();
    settle();
    // 从空白处起框。
    const QRect area = bench->viewport()->rect();
    QPoint start(13, 11);
    bool found = false;
    for (int y = 11; y < area.height() / 2 && !found; y += 17) {
        for (int x = 13; x < area.width() / 2 && !found; x += 17) {
            if (bench->view()->items(QPoint(x, y)).isEmpty()) {
                start = QPoint(x, y);
                found = true;
            }
        }
    }
    bench->drag(QStringLiteral("框选"), start, start + QPoint(331, 247));
}

void checkResize(Bench *bench, qint64 graId, int handle, const QPoint &delta, const QString &what) {
    const QString id = bench->firstOfKind(graId);
    if (id.isEmpty()) {
        return;
    }
    bench->select(id);
    const QRectF r = bench->scene()->elementRect(id);
    const QPointF handles[] = {r.topLeft(),     QPointF(r.center().x(), r.top()),
                               r.topRight(),    QPointF(r.right(), r.center().y()),
                               r.bottomRight(), QPointF(r.center().x(), r.bottom()),
                               r.bottomLeft(),  QPointF(r.left(), r.center().y())};
    const QPoint p = bench->view()->mapFromScene(handles[handle]);
    bench->drag(what + QStringLiteral(" %1").arg(id), p, p + delta);
}

void checkWire(Bench *bench) {
    NodeGraphicsItem *from = bench->node(bench->firstOfKind(arp::symbols::SymbolKindBreaker));
    expect(from != nullptr && from->portCount() > 0, QStringLiteral("断路器有端子可以连线"));
    if (from == nullptr || from->portCount() == 0) {
        return;
    }
    // 右键点端子开始连线，橡皮筋线跟着鼠标走；右键点另一个图元的端子完成连线。
    const QPoint port = bench->bringIntoView(from->portScenePos(0));
    bench->mouse(QEvent::MouseButtonPress, port, Qt::RightButton, Qt::RightButton);
    bench->mouse(QEvent::MouseButtonRelease, port, Qt::RightButton, Qt::NoButton);
    const QPoint path[] = {QPoint(90, 40), QPoint(170, 120), QPoint(60, 160), QPoint(-40, 70)};
    for (size_t i = 0; i < sizeof(path) / sizeof(path[0]); ++i) {
        bench->mouse(QEvent::MouseMove, port + path[i], Qt::NoButton, Qt::NoButton);
        settle();
    }
    bench->compare(QStringLiteral("连线的橡皮筋线"));
    NodeGraphicsItem *to = bench->node(bench->firstOfKind(arp::symbols::SymbolKindDisconnector));
    if (to != nullptr && to->portCount() > 0) {
        const QPoint end = bench->view()->mapFromScene(to->portScenePos(0));
        bench->mouse(QEvent::MouseMove, end, Qt::NoButton, Qt::NoButton);
        bench->mouse(QEvent::MouseButtonPress, end, Qt::RightButton, Qt::RightButton);
        bench->mouse(QEvent::MouseButtonRelease, end, Qt::RightButton, Qt::NoButton);
        bench->compare(QStringLiteral("连线完成"));
    }
}

void checkNudgeAndScroll(Bench *bench) {
    const QString id = bench->firstOfKind(arp::symbols::SymbolKindBreaker);
    if (!id.isEmpty()) {
        bench->select(id);
        for (int i = 0; i < 3; ++i) {
            QKeyEvent press(QEvent::KeyPress, Qt::Key_Right, Qt::ShiftModifier);
            QApplication::sendEvent(bench->view(), &press);
            settle();
        }
        bench->compare(QStringLiteral("方向键移动"));
    }
    QScrollBar *bars[] = {bench->view()->horizontalScrollBar(), bench->view()->verticalScrollBar()};
    for (int i = 0; i < 2; ++i) {
        for (int step = 0; step < 5; ++step) {
            bars[i]->setValue(bars[i]->value() + 7 + step);
            settle();
        }
    }
    bench->compare(QStringLiteral("滚动"));
}

/* 大画面上拖动一步的耗时：编辑画布用的局部重画，和同样拖动时整幅重画的耗时对照（只打出来，不判）。
 */
void reportTiming(Bench *bench) {
    QList<CanvasElement> &elements = bench->document()->sceneData().elements();
    const QString layer = elements.isEmpty() ? QString() : elements.first().layerId;
    for (int i = 0; i < 2000; ++i) {
        CanvasElement e;
        e.id = QStringLiteral("timing-%1").arg(i);
        e.layerId = layer;
        e.graId =
            (i % 2 == 0) ? arp::symbols::SymbolKindBreaker : arp::symbols::SymbolKindDisconnector;
        e.label = QString::number(i);
        e.x = (i % 50) * 60.0 - 1200.0;
        e.y = (i / 50) * 90.0 + 1200.0;
        elements.append(e);
    }
    bench->scene()->rebuild();
    bench->view()->zoomTo(0.35);
    const QString id = QStringLiteral("timing-1025");
    bench->select(id);
    const QPoint p = bench->view()->mapFromScene(bench->scene()->elementRect(id).center());
    const QGraphicsView::ViewportUpdateMode shipped = bench->view()->viewportUpdateMode();
    const QGraphicsView::ViewportUpdateMode modes[] = {shipped, QGraphicsView::FullViewportUpdate};
    const QString names[] = {QStringLiteral("局部重画（编辑画布用的）"),
                             QStringLiteral("整幅重画（对照）")};
    for (int m = 0; m < 2; ++m) {
        bench->view()->setViewportUpdateMode(modes[m]);
        bench->mouse(QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
        QElapsedTimer timer;
        timer.start();
        const int steps = 20;
        for (int s = 1; s <= steps; ++s) {
            bench->mouse(QEvent::MouseMove, p + QPoint(s * 3, s * 2), Qt::NoButton, Qt::LeftButton);
            settle();
        }
        const qint64 elapsed = timer.elapsed();
        bench->mouse(QEvent::MouseButtonRelease, p + QPoint(steps * 3, steps * 2), Qt::LeftButton,
                     Qt::NoButton);
        settle();
        out() << QStringLiteral("耗时：%1 个图元、缩放 0.35，%2拖动一步 %3 ms\n")
                     .arg(elements.size())
                     .arg(names[m])
                     .arg(double(elapsed) / steps, 0, 'f', 1);
    }
    bench->view()->setViewportUpdateMode(shipped);
}

void printHelp() {
    out() << QStringLiteral(
        "用法：arp_canvas_repaint_check [--snap <目录>]\n"
        "编辑画布残影自检：拖动图元和名称、框选、拉伸、母线拉长、连线、方向键、滚动之后，\n"
        "比较局部重画与整幅重画的像素。系统缩放用环境变量 QT_SCALE_FACTOR 给；\n"
        "需要离屏平台（QT_QPA_PLATFORM=offscreen）。\n"
        "\n"
        "  --snap <目录>  有残影时把局部重画、整幅重画和差异图存到该目录\n"
        "  --help         显示本帮助并退出\n"
        "  --version      显示版本并退出\n");
}

}  // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    QString snapDir;
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--help")) {
            printHelp();
            return 0;
        }
        if (args.at(i) == QLatin1String("--version")) {
            out() << kProgram << QStringLiteral(" ") << QString::fromLatin1(ARP_CORE_VERSION_STRING)
                  << QStringLiteral("\n");
            return 0;
        }
        if (args.at(i) == QLatin1String("--snap") && i + 1 < args.size()) {
            snapDir = args.at(++i);
            QDir().mkpath(snapDir);
            continue;
        }
        err() << kProgram << QStringLiteral(": 未知选项：") << args.at(i)
              << QStringLiteral("（用 --help 查看用法）\n");
        return 2;
    }

    Bench bench;
    bench.setSnapDir(snapDir);
    bench.top()->show();
    bench.scene()->setEditable(true);
    settle();
    out() << QStringLiteral("系统缩放 ") << bench.top()->devicePixelRatioF()
          << QStringLiteral("\n");
    expect(bench.view()->viewportUpdateMode() != QGraphicsView::FullViewportUpdate,
           QStringLiteral("编辑画布用局部重画，不靠整幅重画盖住残影"));

    // 视图缩放 1:1 和一个非整数缩放各做一遍（适合窗口时多半是非整数）。
    const qreal zooms[] = {1.0, 0.73};
    for (int z = 0; z < 2; ++z) {
        bench.view()->zoomTo(zooms[z]);
        settle();
        bench.viewport()->repaint();
        out() << QStringLiteral("—— 视图缩放 ") << zooms[z] << QStringLiteral("\n");
        checkElementDrags(&bench);
        checkLabelDrags(&bench);
        checkRubberBand(&bench);
        checkResize(&bench, arp::symbols::SymbolKindBreaker, 4, QPoint(23, 31),
                    QStringLiteral("控制点拉伸"));
        checkResize(&bench, arp::symbols::SymbolKindBusbar, 3, QPoint(97, 0),
                    QStringLiteral("母线拉长"));
    }
    checkShapeDrags(&bench);
    checkWire(&bench);
    checkNudgeAndScroll(&bench);
    reportTiming(&bench);

    out() << kProgram << QStringLiteral(": %1 项通过，%2 项失败\n").arg(g_passes).arg(g_failures);
    return g_failures == 0 ? 0 : 1;
}
