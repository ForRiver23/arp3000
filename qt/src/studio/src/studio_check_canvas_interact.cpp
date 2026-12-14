#include "studio_check_harness.h"

#include "arp/canvas/document.h"
#include "arp/canvas/element_geometry.h"
#include "arp/canvas/line_attach.h"
#include "arp/canvas/name_label_item.h"
#include "arp/canvas/picture_page.h"
#include "arp/canvas/picture_repository.h"
#include "arp/canvas/scene_data.h"
#include "arp/canvas/scene_editor.h"
#include "arp/canvas/wiring_scene.h"
#include "arp/studio/config_page.h"
#include "arp/studio/drag_mime.h"
#include "arp/studio/studio_app.h"
#include "arp/studio/studio_store.h"
#include "arp/studio/studio_window.h"
#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_renderer.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFile>
#include <QFontComboBox>
#include <QGraphicsEllipseItem>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QLineF>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QStyleOptionGraphicsItem>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QToolBar>
#include <QToolBox>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUndoStack>

#include <typeinfo>

namespace arp {
namespace studio {
namespace check_detail {

int elementCount(arp::canvas::PicturePage *page) {
    return page->document()->sceneData().elements().size();
}

QString firstOfKind(arp::canvas::PicturePage *page, qint64 graId) {
    const QList<arp::canvas::Element> &elements = page->document()->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).graId == graId) {
            return elements.at(i).id;
        }
    }
    return QString();
}


/* 外框右边没有属性停靠窗（用户 2026-11-30「组态内的属性窗口貌似冗余无必要」）：停靠窗只有配置导航
 * 和信息输出，都不在右边。 */
bool noRightDock(StudioWindow *window) {
    const QList<QDockWidget *> docks = window->findChildren<QDockWidget *>();
    bool ok = window->findChild<QDockWidget *>(QStringLiteral("dock.properties")) == nullptr;
    for (int i = 0; i < docks.size(); ++i) {
        ok = ok && window->dockWidgetArea(docks.at(i)) != Qt::RightDockWidgetArea;
    }
    return ok;
}


namespace {

void sendMouse(QGraphicsView *view, QEvent::Type type, const QPointF &scenePos, Qt::MouseButtons buttons) {
    const QPoint at = view->mapFromScene(scenePos);
    QMouseEvent event(type, at, view->viewport()->mapToGlobal(at),
                      type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons, Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &event);
}

void dragTo(QGraphicsView *view, const QPointF &from, const QPointF &to) {
    sendMouse(view, QEvent::MouseButtonPress, from, Qt::LeftButton);
    for (int step = 1; step <= 4; ++step) {
        sendMouse(view, QEvent::MouseMove, from + (to - from) * step / 4.0, Qt::LeftButton);
    }
    sendMouse(view, QEvent::MouseButtonRelease, to, Qt::NoButton);
    settle();
}

void checkAnnunciatorRelink(StudioApp *app, arp::canvas::PicturePage *page,
                            const QString &tileId, const QString &firstLabel) {
    // 光字牌的字和牌子一体（用户 2026-11-25「光字牌元件拖动信号关联应该将文字与元件合并避免后期移动
    // 导致的错位」）：字不能单独选中、拖开；以前单独挪开过的字，拖遥信关联时收回牌面。
    page->editor()->edit(QStringLiteral("自检挪开光字牌的字"),
                         [tileId](arp::canvas::SceneData &d) -> int {
                             for (int i = 0; i < d.elements().size(); ++i) {
                                 if (d.elements().at(i).id == tileId) {
                                     d.elements()[i].nameLabel.placed = true;
                                     d.elements()[i].nameLabel.dx = 200.0;
                                     return 1;
                                 }
                             }
                             return 0;
                         });
    settle();
    page->dropData(QLatin1String(kSignalMimeType),
                   signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("2")), QPointF(),
                   tileId);
    settle();
    {
        const arp::canvas::Element *merged = elementById(page, tileId);
        arp::canvas::WiringScene *scene = page->findChild<arp::canvas::WiringScene *>();
        arp::canvas::NameLabelItem *name = scene != nullptr ? scene->nameLabelOf(tileId) : nullptr;
        expect(merged != nullptr && !merged->nameLabel.placed && name != nullptr &&
                   name->mergedWithSymbol() && !(name->flags() & QGraphicsItem::ItemIsMovable) &&
                   !(name->flags() & QGraphicsItem::ItemIsSelectable) &&
                   name->acceptedMouseButtons() == Qt::NoButton &&
                   page->elementRect(tileId).contains(name->mapRectToScene(name->nameRect())),
               QStringLiteral("光字牌拖遥信关联：字合回牌面，不能单独选中、拖开"));
    }
    page->editor()->undoStack()->undo();
    page->editor()->undoStack()->undo();
    settle();
    expect(page->dropData(QLatin1String(kSignalMimeType),
                          signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("2")),
                          QPointF(), tileId),
           QStringLiteral("已关联的光字牌再拖一个遥信上去"));
    settle();
    const arp::canvas::Element *tile = elementById(page, tileId);
    const arp::canvas::PointBinding *bound = page->document()->sceneData().bindingForElement(tileId);
    expect(tile != nullptr && bound != nullptr && bound->signalId == 2 &&
               tile->label == bound->signalName && tile->label != firstLabel,
           QStringLiteral("光字牌名称换成新遥信的描述：") +
               (tile != nullptr ? tile->label : QString()));
    arp::canvas::WiringScene *scene = page->findChild<arp::canvas::WiringScene *>();
    arp::canvas::NameLabelItem *name = scene != nullptr ? scene->nameLabelOf(tileId) : nullptr;
    const QRectF board = page->elementRect(tileId);
    const QRectF text =
        name != nullptr ? name->mapRectToScene(name->nameRect()) : QRectF();
    expect(name != nullptr && name->nameShown() && tile != nullptr && name->text() == tile->label &&
               board.contains(text) && !text.isEmpty(),
           QStringLiteral("光字牌的描述写在牌面里：牌子 %1×%2，字框 %3×%4")
               .arg(board.width())
               .arg(board.height())
               .arg(text.width())
               .arg(text.height()));
    page->editor()->undoStack()->undo();
    settle();
    tile = elementById(page, tileId);
    bound = page->document()->sceneData().bindingForElement(tileId);
    expect(tile != nullptr && bound != nullptr && bound->signalId == 1 && tile->label == firstLabel,
           QStringLiteral("一次撤销回到原来的关联和名称"));

    QDialog *dialog = openElementDialog(page, tileId);
    QLineEdit *field =
        dialog != nullptr ? dialog->findChild<QLineEdit *>(QStringLiteral("device.name")) : nullptr;
    if (dialog != nullptr && field != nullptr) {
        pickInDialog(dialog, "link.connect", QStringLiteral("遥信"), 3);
    }
    StudioStore *store = app->store();
    const int row = store->findRow(QStringLiteral("RTDIGITAL"), QStringLiteral("YXSIGNALID"),
                                   QStringLiteral("3"));
    const QString third =
        row < 0 ? QString()
                : store->cell(QStringLiteral("RTDIGITAL"), row, QStringLiteral("YXSIGNALNAME"));
    expect(field != nullptr && !third.isEmpty() && field->text() == third,
           QStringLiteral("属性窗里给光字牌选遥信，名称跟着换成信号描述：") +
               (field != nullptr ? field->text() : QString()));
    closeDialog(dialog);
}

}  // namespace

void checkGraphics(StudioApp *app, StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    expect(page != nullptr && page->isLoaded(), QStringLiteral("打开合成主接线图"));
    if (page == nullptr) {
        return;
    }
    settle();
    expect(page->isEditable(), QStringLiteral("登录后画面可编辑"));
    expect(window->pageMenuSlot(PageMenu::Insert)->menuAction()->isVisible() &&
               window->pageMenuSlot(PageMenu::Arrange)->menuAction()->isVisible(),
           QStringLiteral("画面页激活时显示「插入」「排列」"));
    expect(window->activePageToolBars().size() == 4 &&
               window->activePageToolBars().value(0)->objectName() == QStringLiteral("toolbar.pictureFormat") &&
               window->activePageToolBars().value(2)->objectName() == QStringLiteral("toolbar.pictureDraw"),
           QStringLiteral("画面页有格式、排列、绘图、视图四条工具条"));
    checkIconBar(window->activePageToolBars().value(1), QStringLiteral("排列工具条"));
    checkIconBar(window->activePageToolBars().value(2), QStringLiteral("绘图工具条"));
    checkIconBar(window->activePageToolBars().value(3), QStringLiteral("画面视图工具条"));

    const int before = elementCount(page);
    const QString rect = page->insertShape(QStringLiteral("rect"), QPointF(100.0, 100.0));
    settle();
    expect(!rect.isEmpty() && elementCount(page) == before + 1 && page->isModified(), QStringLiteral("插入矩形"));
    window->undoAction()->trigger();
    settle();
    expect(elementCount(page) == before && !page->isModified(), QStringLiteral("撤销插入后回到原样"));

    expect(page->dropData(QLatin1String(kSignalMimeType), signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("1")),
                          QPointF(300.0, 300.0), QString()),
           QStringLiteral("遥信拖到空白处生成状态灯并关联"));
    settle();
    const arp::canvas::Element lamp = page->document()->sceneData().elements().last();
    const arp::canvas::PointBinding *binding = page->document()->sceneData().bindingForElement(lamp.id);
    expect(lamp.graId == arp::symbols::SymbolKindSignalLamp && binding != nullptr && binding->signalId == 1 &&
               binding->tableKind == arp::canvas::PointTableKind::RtDigital,
           QStringLiteral("新图元是状态灯，关联到遥信 1"));

    const QString breaker = firstOfKind(page, arp::symbols::SymbolKindBreaker);
    expect(!breaker.isEmpty(), QStringLiteral("样例画面里有断路器"));
    const int messages = app->messages()->rowCount();
    // 遥测拖到断路器上：在落点放一个遥测显示元件叠在设备上，断路器的关联不动（用户 2026-11-25
    // 「图形组态的遥测显示元件可以放置在设备内」）。
    const int elementsBefore = page->document()->sceneData().elements().size();
    const int steps = page->editor()->undoStack()->index();
    const arp::canvas::PointBinding *breakerBinding =
        page->document()->sceneData().bindingForElement(breaker);
    const qint64 breakerSignal = breakerBinding != nullptr ? breakerBinding->signalId : -1;
    expect(page->dropData(QLatin1String(kSignalMimeType),
                          signalMimeData(QStringLiteral("RTANALOG"), QStringLiteral("1")),
                          QPointF(300.0, 300.0), breaker),
           QStringLiteral("遥测拖到断路器上"));
    settle();
    const arp::canvas::Element &shown = page->document()->sceneData().elements().last();
    const arp::canvas::PointBinding *shownBinding =
        page->document()->sceneData().bindingForElement(shown.id);
    breakerBinding = page->document()->sceneData().bindingForElement(breaker);
    expect(page->document()->sceneData().elements().size() == elementsBefore + 1 &&
               shown.graId == arp::symbols::SymbolKindAnalogDisplay && shownBinding != nullptr &&
               shownBinding->tableKind == arp::canvas::PointTableKind::RtAnalog &&
               (breakerBinding != nullptr ? breakerBinding->signalId : -1) == breakerSignal,
           QStringLiteral("遥测拖到断路器上：落点放一个遥测显示元件，断路器的关联不动"));
    while (page->editor()->undoStack()->index() > steps) {
        page->editor()->undoStack()->undo();
    }
    settle();
    expect(app->messages()->rowCount() > messages, QStringLiteral("关联的结果写到信息输出"));
    const QString transformer = firstOfKind(page, arp::symbols::SymbolKindTransformer2);
    if (!transformer.isEmpty()) {
        expect(!page->dropData(QLatin1String(kSignalMimeType),
                               signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("1")),
                               QPointF(), transformer),
               QStringLiteral("遥信拖到变压器（无源一次设备）上被拒绝"));
    }

    page->dropData(QLatin1String(kSignalMimeType), signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("999")),
                   QPointF(400.0, 300.0), QString());
    settle();
    const QString orphan = page->document()->sceneData().elements().last().id;
    expect(page->checkAssociations(false) > 0, QStringLiteral("关联检查发现问题"));
    window->checkCurrent();
    int located = -1;
    for (int r = app->messages()->rowCount() - 1; r >= 0 && located < 0; --r) {
        if (app->messages()->entry(r).objectKey == orphan) {
            located = r;
        }
    }
    expect(located >= 0, QStringLiteral("点不存在的图元写进信息输出"));
    page->selectElements(QStringList());
    expect(located >= 0 && window->activateMessage(located) && page->selectedElements() == QStringList() << orphan,
           QStringLiteral("双击信息输出选中出问题的图元"));

    page->selectElements(QStringList() << lamp.id);
    const int count = elementCount(page);
    window->editAction(EditAction::Copy)->trigger();
    window->editAction(EditAction::Paste)->trigger();
    settle();
    expect(elementCount(page) == count + 1, QStringLiteral("复制粘贴图元"));
    page->selectElements(QStringList() << lamp.id);
    expect(page->editor()->rotate90(page->selectedElements()), QStringLiteral("旋转 90°"));
    settle();

    page->setPreview(true);
    expect(page->isPreviewing() && !page->supportsEdit(EditAction::Delete), QStringLiteral("运行预览时不能编辑"));
    page->setPreviewValue(true, 1, 1.0);
    page->setPreview(false);
    expect(!page->isPreviewing(), QStringLiteral("关掉运行预览"));

    const QByteArray content = page->document()->sceneData().toQtContent();
    arp::canvas::SceneData reread;
    QString error;
    expect(reread.loadFromQtContent(content, &error) && reread.elements().size() == elementCount(page),
           QStringLiteral("画面内容（格式 10）读回：") + error);
    expect(window->saveCurrent() && !page->isModified(), QStringLiteral("保存画面"));
    const int saved = elementCount(page);
    window->closePage(page);
    settle();
    arp::canvas::PicturePage *again =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    expect(again != nullptr && elementCount(again) == saved, QStringLiteral("关掉再打开，保存的图元都在"));
}


/* 画面页不占右侧属性栏，属性都在弹出窗里：双击空白处是画面属性，「图层…」是图层，
 * 运行预览打开时弹出预览点表，关掉它就退出预览。 */
void checkPicturePopups(StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    expect(page != nullptr, QStringLiteral("打开画面检查弹出窗"));
    if (page == nullptr) {
        return;
    }
    settle();
    expect(noRightDock(window), QStringLiteral("画面页不显示右侧属性栏"));
    QDialog *props = page->findChild<QDialog *>(QStringLiteral("picture.propsDialog"));
    QDialog *layers = page->findChild<QDialog *>(QStringLiteral("picture.layerDialog"));
    QDialog *preview = page->findChild<QDialog *>(QStringLiteral("picture.previewDialog"));
    expect(props != nullptr && layers != nullptr && preview != nullptr && !props->isVisible() &&
               !layers->isVisible() && !preview->isVisible(),
           QStringLiteral("画面属性、图层、预览窗平时不显示"));
    if (props == nullptr || layers == nullptr || preview == nullptr) {
        return;
    }
    layers->setAttribute(Qt::WA_DontShowOnScreen, true);
    preview->setAttribute(Qt::WA_DontShowOnScreen, true);
    QGraphicsView *view = page->findChild<QGraphicsView *>();
    QGraphicsSceneMouseEvent click(QEvent::GraphicsSceneMouseDoubleClick);
    click.setScenePos(view->sceneRect().topLeft() + QPointF(5.0, 5.0));
    click.setButton(Qt::LeftButton);
    click.setButtons(Qt::LeftButton);
    QApplication::sendEvent(view->scene(), &click);
    settle();
    expect(props->isVisible() && props->windowModality() != Qt::NonModal &&
               props->parentWidget()->window() == window,
           QStringLiteral("双击画面空白处弹出画面属性窗（模态）"));
    QDoubleSpinBox *grid = props->findChild<QDoubleSpinBox *>(QStringLiteral("picture.grid"));
    QPushButton *apply = props->findChild<QPushButton *>(QStringLiteral("picture.propsApply"));
    const qreal step = page->document()->sceneData().props().gridStep;
    if (grid != nullptr && apply != nullptr) {
        grid->setValue(step + 5.0);
        expect(page->document()->sceneData().props().gridStep == step,
               QStringLiteral("画面属性改了不点应用不生效"));
        apply->click();
        settle();
        expect(props->isVisible() && page->document()->sceneData().props().gridStep == step + 5.0,
               QStringLiteral("画面属性「应用」写进画面，窗不关"));
        window->undoAction()->trigger();
        settle();
        expect(page->document()->sceneData().props().gridStep == step,
               QStringLiteral("撤销画面属性"));
    }
    expect(grid != nullptr && apply != nullptr, QStringLiteral("画面属性窗有网格间距和「应用」"));
    // 画面属性（用户 2026-11-17 的 NS3000 截图）：背景图片导入、刷新间隔、遥控允许、图层的监控和五防。
    QSpinBox *refresh = props->findChild<QSpinBox *>(QStringLiteral("picture.refresh"));
    QCheckBox *allowControl = props->findChild<QCheckBox *>(QStringLiteral("picture.allowControl"));
    QTableWidget *layerTable = props->findChild<QTableWidget *>(QStringLiteral("picture.layerTable"));
    QTemporaryDir imageDir;
    const QString imagePath = imageDir.filePath(QStringLiteral("bg.png"));
    QImage image(8, 6, QImage::Format_RGB32);
    image.fill(QColor(30, 60, 90));
    image.save(imagePath, "PNG");
    expect(refresh != nullptr && allowControl != nullptr && layerTable != nullptr &&
               layerTable->columnCount() == 3 && layerTable->rowCount() == page->document()->sceneData().layers().size(),
           QStringLiteral("画面属性窗有背景图片、刷新间隔、选项和图层表"));
    if (refresh != nullptr && allowControl != nullptr && layerTable != nullptr && apply != nullptr &&
        layerTable->rowCount() > 0) {
        expect(page->importPictureBackground(imagePath), QStringLiteral("导入背景图片"));
        refresh->setValue(1500);
        allowControl->setChecked(false);
        layerTable->item(0, 2)->setCheckState(Qt::Checked);
        apply->click();
        settle();
        const arp::canvas::SceneData &d = page->document()->sceneData();
        expect(!d.props().backgroundImage.isEmpty() && d.props().backgroundImageName == QStringLiteral("bg.png") &&
                   d.props().refreshMs == 1500 && !d.props().allowControl && d.layers().first().interlock,
               QStringLiteral("画面属性的背景图片、刷新间隔、遥控允许、五防图层写进画面"));
        // 背景图片真的画在画面底下（用户 2026-11-25「无法将图片作为界面背景」）。
        arp::canvas::WiringScene *canvas = page->findChild<arp::canvas::WiringScene *>();
        QImage shot(4, 4, QImage::Format_RGB32);
        shot.fill(Qt::white);
        if (canvas != nullptr) {
            QPainter painter(&shot);
            canvas->render(&painter, QRectF(0, 0, 4, 4), QRectF(1, 1, 2, 2));
        }
        expect(canvas != nullptr && shot.pixelColor(1, 1) == QColor(30, 60, 90),
               QStringLiteral("背景图片画在画面底下：") + shot.pixelColor(1, 1).name());
        window->undoAction()->trigger();
        settle();
        expect(page->document()->sceneData().props().backgroundImage.isEmpty() &&
                   page->document()->sceneData().props().allowControl,
               QStringLiteral("撤销画面属性"));
    }
    props->reject();
    settle();
    // 图片元件把本机的图片原样存进画面（用户 2026-11-25「图片现有为虚假元件并非从本机导入图片到界面」）。
    const QString picture = page->insertImage(imagePath, QPointF(520.0, 520.0));
    const arp::canvas::Element *inserted =
        page->document()->sceneData().findElement(picture);
    arp::canvas::SceneData reloaded;
    QString loadError;
    const bool roundTrip =
        reloaded.loadFromQtContent(page->document()->sceneData().toQtContent(), &loadError);
    const arp::canvas::Element *kept = reloaded.findElement(picture);
    expect(inserted != nullptr && !inserted->style.imageData.isEmpty() &&
               inserted->style.imagePath == QStringLiteral("bg.png") && inserted->width == 8.0 &&
               inserted->height == 6.0 && roundTrip && kept != nullptr &&
               kept->style.imageData == inserted->style.imageData,
           QStringLiteral("插入图片：图片存进画面、按原大放，存盘读回还在：") + loadError);
    window->undoAction()->trigger();
    settle();
    QAction *layerAction = page->findChild<QAction *>(QStringLiteral("picture.layers"));
    if (layerAction != nullptr) {
        layerAction->trigger();
    }
    settle();
    expect(layers->isVisible(), QStringLiteral("「图层…」弹出图层窗"));
    layers->hide();
    page->setPreview(true);
    settle();
    expect(preview->isVisible(), QStringLiteral("打开运行预览时弹出预览点表"));
    // 预览点表写图元名称和点的完整描述（厂站 / 间隔 / 装置 / 信号名），不写图元号和点号。
    QTableWidget *points = preview->findChild<QTableWidget *>();
    QString badRow;
    bool described = points != nullptr && points->columnCount() == 4 && points->rowCount() > 0;
    for (int r = 0; described && r < points->rowCount(); ++r) {
        // 点表里没有的点（示例里故意绑了个不存在的 999）写「遥信 999」。
        const QString signal = points->item(r, 2)->text();
        described = (signal.contains(QStringLiteral(" / ")) ||
                     QRegularExpression(QStringLiteral("^\\S+ \\d+$")).match(signal).hasMatch()) &&
                    !points->item(r, 0)->text().startsWith(QStringLiteral("el-"));
        if (!described) {
            badRow = points->item(r, 0)->text() + QStringLiteral(" | ") + points->item(r, 2)->text();
        }
    }
    expect(described, QStringLiteral("预览点表写图元名称和点的完整描述：") + badRow);
    expect(!(preview->windowFlags() & Qt::WindowContextHelpButtonHint),
           QStringLiteral("预览窗标题栏没有「?」"));
    preview->reject();
    settle();
    expect(!page->isPreviewing() && !preview->isVisible(), QStringLiteral("关掉预览点表窗退出运行预览"));

    const QList<QToolBar *> bars = window->activePageToolBars();
    // 逐条接在后面，一行放不下的那条另起一行。
    bool placed = !bars.isEmpty();
    int used = window->commonToolBar()->sizeHint().width();
    for (int i = 0; i < bars.size(); ++i) {
        const int need = bars.at(i)->sizeHint().width();
        const bool wrap = used > 0 && used + need > window->width();
        placed = placed && window->toolBarBreak(bars.at(i)) == wrap;
        used = wrap ? need : used + need;
    }
    expect(placed, QStringLiteral("页工具条放得下时接在常用工具条后面，放不下的那条另起一行"));

    window->openPage(QStringLiteral("db.unit:1"));
    settle();
    expect(noRightDock(window) &&
               window->findChild<QTableWidget *>(QStringLiteral("inspector.db.unit:1")) == nullptr,
           QStringLiteral("装置页不再有右侧字段详情栏，字段就在表格里看、改"));
    window->openPage(QStringLiteral("picture:1"));
    settle();
    expect(noRightDock(window), QStringLiteral("切回画面页，右边也没有停靠窗"));
}


/* 拖动和缩放时 QGraphicsView 只重画图元 boundingRect 盖住的地方；画出界的部分会留下拖影。
 * 每个图元（含选中框、端子、名称）在几种缩放比下单独画一遍，画出的像素都要落在 boundingRect 里。 */
void checkPaintBounds(StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    expect(page != nullptr, QStringLiteral("打开画面检查图元的绘制范围"));
    if (page == nullptr) {
        return;
    }
    QGraphicsScene *scene = page->findChild<QGraphicsView *>()->scene();
    window->editAction(EditAction::SelectAll)->trigger();
    settle();
    const qreal zooms[] = {0.3, 1.0, 3.6};
    QStringList outside;
    const QList<QGraphicsItem *> items = scene->items();
    for (int i = 0; i < items.size(); ++i) {
        QGraphicsItem *item = items.at(i);
        if (!item->isVisible() || (item->flags() & QGraphicsItem::ItemIgnoresTransformations)) {
            continue;
        }
        for (size_t z = 0; z < sizeof(zooms) / sizeof(zooms[0]); ++z) {
            const QTransform toDevice =
                item->sceneTransform() * QTransform::fromScale(zooms[z], zooms[z]);
            const QRect bounds = toDevice.mapRect(item->boundingRect()).toAlignedRect();
            const int margin = 40;
            QImage image(bounds.size() + QSize(margin * 2, margin * 2),
                         QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setTransform(toDevice *
                                 QTransform::fromTranslate(margin - bounds.left(), margin - bounds.top()));
            QStyleOptionGraphicsItem option;
            option.exposedRect = item->boundingRect();
            item->paint(&painter, &option, nullptr);
            painter.end();
            // QGraphicsView 重画时四周多留 2 像素给抗锯齿。
            const QRect allowed(margin - 2, margin - 2, bounds.width() + 4, bounds.height() + 4);
            int stray = 0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    if (qAlpha(image.pixel(x, y)) > 0 && !allowed.contains(x, y)) {
                        ++stray;
                    }
                }
            }
            if (stray > 0) {
                outside << QStringLiteral("%1@%2:%3").arg(QLatin1String(typeid(*item).name()))
                               .arg(zooms[z]).arg(stray);
            }
        }
    }
    expect(outside.isEmpty(), QStringLiteral("图元画出了 boundingRect（会留拖影）：") +
                                  outside.join(QStringLiteral("，")));
    page->selectElements(QStringList());

}


void checkLineAttach(arp::canvas::PicturePage *page) {
    QGraphicsView *view = page->findChild<QGraphicsView *>();
    const QString breaker =
        page->insertSymbol(arp::symbols::SymbolKindBreaker, QString(), QPointF(1400.0, 1400.0));
    const QString line = page->insertShape(QStringLiteral("line"), QPointF(1300.0, 1300.0));
    settle();
    page->selectElements(QStringList() << line);
    settle();
    view->centerOn(QPointF(1380.0, 1380.0));
    settle();
    const auto element = [page](const QString &id) -> const arp::canvas::Element * {
        const QList<arp::canvas::Element> &all = page->document()->sceneData().elements();
        for (int i = 0; i < all.size(); ++i) {
            if (all.at(i).id == id) {
                return &all.at(i);
            }
        }
        return nullptr;
    };
    QList<QGraphicsItem *> ends;
    const QList<QGraphicsItem *> items = view->scene()->items();
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i)->type() == QGraphicsEllipseItem::Type &&
            (items.at(i)->flags() & QGraphicsItem::ItemIgnoresTransformations)) {
            ends << items.at(i);
        }
    }
    const arp::canvas::Element *cb = element(breaker);
    const arp::canvas::Element *ln = element(line);
    expect(cb != nullptr && ln != nullptr && ends.size() == 2,
           QStringLiteral("选中直线有两个端点圆点：%1 个").arg(ends.size()));
    if (cb == nullptr || ln == nullptr || ends.size() != 2) {
        return;
    }
    // 编辑数据算的端子位置与画面上图元的端子一致。
    QPointF portOnScene;
    for (int i = 0; i < items.size(); ++i) {
        const arp::canvas::NodeGraphicsItem *node =
            dynamic_cast<arp::canvas::NodeGraphicsItem *>(items.at(i));
        if (node != nullptr && node->elementId() == breaker) {
            portOnScene = node->portScenePos(0);
        }
    }
    const QPointF port = arp::canvas::elementTerminals(*cb).value(0);
    expect(QLineF(port, portOnScene).length() < 0.01,
           QStringLiteral("按数据算的端子位置和画面上的端子一致"));
    const QPointF tail = arp::canvas::lineVertices(*ln).last();
    QGraphicsItem *tailHandle =
        QLineF(ends.at(0)->pos(), tail).length() < QLineF(ends.at(1)->pos(), tail).length()
            ? ends.at(0)
            : ends.at(1);
    const int undoBefore = page->undoStack()->index();
    sendMouse(view, QEvent::MouseButtonPress, tailHandle->pos(), Qt::LeftButton);
    sendMouse(view, QEvent::MouseMove, port + QPointF(4.0, 3.0), Qt::LeftButton);
    sendMouse(view, QEvent::MouseButtonRelease, port + QPointF(4.0, 3.0), Qt::NoButton);
    settle();
    ln = element(line);
    const QPointF head = arp::canvas::lineVertices(*ln).first();
    expect(ln->endElementId == breaker && ln->endPort == 0 &&
               QLineF(arp::canvas::lineVertices(*ln).last(), port).length() < 0.01 &&
               page->undoStack()->index() == undoBefore + 1,
           QStringLiteral("末端拖到端子附近吸到断路器上端子，一条撤销记录"));

    // 拖断路器：线的末端跟着端子走，首端不动。
    page->selectElements(QStringList() << breaker);
    settle();
    const QPointF grab = page->elementRect(breaker).center();
    sendMouse(view, QEvent::MouseButtonPress, grab, Qt::LeftButton);
    sendMouse(view, QEvent::MouseMove, grab + QPointF(30.0, 20.0), Qt::LeftButton);
    settle();
    sendMouse(view, QEvent::MouseMove, grab + QPointF(60.0, 40.0), Qt::LeftButton);
    sendMouse(view, QEvent::MouseButtonRelease, grab + QPointF(60.0, 40.0), Qt::NoButton);
    settle();
    cb = element(breaker);
    ln = element(line);
    const QPointF moved = arp::canvas::elementTerminals(*cb).value(0);
    expect(QLineF(moved, port).length() > 20.0 && ln->endElementId == breaker &&
               QLineF(arp::canvas::lineVertices(*ln).last(), moved).length() < 0.01 &&
               QLineF(arp::canvas::lineVertices(*ln).first(), head).length() < 0.01,
           QStringLiteral("拖着断路器走，线的末端跟着端子走、首端不动"));

    // 整根线拖开：不再吸附。
    page->selectElements(QStringList() << line);
    settle();
    const QVector<QPointF> vertices = arp::canvas::lineVertices(*ln);
    const QPointF middle = (vertices.first() + vertices.last()) / 2.0;
    sendMouse(view, QEvent::MouseButtonPress, middle, Qt::LeftButton);
    sendMouse(view, QEvent::MouseMove, middle + QPointF(-40.0, -40.0), Qt::LeftButton);
    sendMouse(view, QEvent::MouseButtonRelease, middle + QPointF(-40.0, -40.0), Qt::NoButton);
    settle();
    ln = element(line);
    expect(ln->endElementId.isEmpty() &&
               QLineF(arp::canvas::lineVertices(*ln).last(), moved).length() > 20.0,
           QStringLiteral("整根线拖开后不再吸附"));
    while (page->undoStack()->index() > undoBefore - 2) {
        page->undoStack()->undo();
    }
    settle();
}

/* 控制点外框：八个不随缩放变化的控制点所在位置的外接矩形。 */
QRectF handleBox(QGraphicsScene *scene) {
    QPointF low;
    QPointF high;
    int count = 0;
    const QList<QGraphicsItem *> items = scene->items();
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i)->flags() & QGraphicsItem::ItemIgnoresTransformations) {
            const QPointF p = items.at(i)->pos();
            low = count == 0 ? p : QPointF(qMin(low.x(), p.x()), qMin(low.y(), p.y()));
            high = count == 0 ? p : QPointF(qMax(high.x(), p.x()), qMax(high.y(), p.y()));
            ++count;
        }
    }
    return count == 8 ? QRectF(low, high) : QRectF();
}

/* 鼠标点文字图元选中它；拖动选中的图元时八个控制点跟着走，不留在原处。 */
void checkPointerEditing(StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    QGraphicsView *view = page == nullptr ? nullptr : page->findChild<QGraphicsView *>();
    expect(view != nullptr, QStringLiteral("打开画面检查鼠标编辑"));
    if (view == nullptr) {
        return;
    }
    const QString text = page->insertShape(QStringLiteral("text"), QPointF(600.0, 600.0));
    settle();
    const QPointF textCenter = page->elementRect(text).center();
    page->selectElements(QStringList());
    sendMouse(view, QEvent::MouseButtonPress, textCenter, Qt::LeftButton);
    sendMouse(view, QEvent::MouseButtonRelease, textCenter, Qt::NoButton);
    settle();
    expect(page->selectedElements() == QStringList() << text, QStringLiteral("点文字图元选中它"));

    // 字比框大：缺省框 100x24，换成长文字、大字号后，出框的字也点得中，外框跟着变大。
    page->editor()->edit(QStringLiteral("改文字"), [text](arp::canvas::SceneData &d) -> int {
        for (int i = 0; i < d.elements().size(); ++i) {
            if (d.elements().at(i).id == text) {
                d.elements()[i].label = QStringLiteral("一段比文字框长得多的说明文字");
                d.elements()[i].style.fontPointSize = 20;
                return 1;
            }
        }
        return 0;
    });
    settle();
    const QRectF grown = page->elementRect(text);
    expect(grown.width() > 200.0 && grown.height() > 24.0,
           QStringLiteral("文字框包住整段字：%1x%2").arg(grown.width()).arg(grown.height()));
    const QPointF tail(grown.right() - 6.0, grown.center().y());
    page->selectElements(QStringList());
    sendMouse(view, QEvent::MouseButtonPress, tail, Qt::LeftButton);
    sendMouse(view, QEvent::MouseButtonRelease, tail, Qt::NoButton);
    settle();
    expect(page->selectedElements() == QStringList() << text, QStringLiteral("点出框的字也选中文字图元"));

    // 名称框里没有字的空白不算图元：「844」很短，名称框（图形右边 4 起、宽 96）右端是空的。
    const QString breaker = firstOfKind(page, arp::symbols::SymbolKindBreaker);
    const QList<QGraphicsItem *> all = view->scene()->items();
    arp::canvas::NodeGraphicsItem *node = nullptr;
    for (int i = 0; i < all.size() && node == nullptr; ++i) {
        arp::canvas::NodeGraphicsItem *candidate = dynamic_cast<arp::canvas::NodeGraphicsItem *>(all.at(i));
        if (candidate != nullptr && candidate->elementId() == breaker) {
            node = candidate;
        }
    }
    expect(node != nullptr, QStringLiteral("找到断路器图元"));
    if (node != nullptr) {
        const QRectF symbol = node->symbolRect();
        expect(node->shape().contains(symbol.center()) &&
                   !node->shape().contains(QPointF(symbol.right() + 4.0 + 94.0, symbol.center().y())),
               QStringLiteral("断路器的命中范围是图形和名称的字，不含名称框右端的空白"));
    }

    page->selectElements(QStringList() << breaker);
    settle();
    const QRectF start = page->elementRect(breaker);
    const QPointF grip = start.center();
    sendMouse(view, QEvent::MouseButtonPress, grip, Qt::LeftButton);
    for (int step = 1; step <= 4; ++step) {
        sendMouse(view, QEvent::MouseMove, grip + QPointF(step * 10.0, step * 5.0), Qt::LeftButton);
    }
    const QRectF moved = page->elementRect(breaker);
    const QRectF handles = handleBox(view->scene());
    expect(moved.topLeft() != start.topLeft() && !handles.isNull() &&
               QLineF(handles.topLeft(), moved.topLeft()).length() < 0.5 &&
               QLineF(handles.bottomRight(), moved.bottomRight()).length() < 0.5,
           QStringLiteral("拖动中控制点跟着图元走"));
    sendMouse(view, QEvent::MouseButtonRelease, grip + QPointF(40.0, 20.0), Qt::NoButton);
    settle();
    expect(page->isModified(), QStringLiteral("拖动后画面有修改"));
    window->undoAction()->trigger();
    settle();
}

const arp::canvas::Element *elementOf(arp::canvas::PicturePage *page, const QString &id) {
    const QList<arp::canvas::Element> &elements = page->document()->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).id == id) {
            return &elements.at(i);
        }
    }
    return nullptr;
}


void checkNameLabels(StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    QGraphicsView *view = page == nullptr ? nullptr : page->findChild<QGraphicsView *>();
    arp::canvas::WiringScene *scene =
        view == nullptr ? nullptr : qobject_cast<arp::canvas::WiringScene *>(view->scene());
    expect(scene != nullptr, QStringLiteral("打开画面检查名称标注"));
    if (scene == nullptr) {
        return;
    }
    QUndoStack *undo = page->editor()->undoStack();
    const int undoAt = undo->index();
    const QString breaker = firstOfKind(page, arp::symbols::SymbolKindBreaker);
    page->selectElements(QStringList());
    settle();
    arp::canvas::NameLabelItem *label = scene->nameLabelOf(breaker);
    expect(label != nullptr && label->nameShown(), QStringLiteral("断路器带名称标注"));
    if (label == nullptr) {
        return;
    }
    const QPointF nodeAt = label->node()->pos();
    const QPointF grip = label->mapToScene(label->nameRect().center());
    dragTo(view, grip, grip + QPointF(37.0, -23.0));
    const arp::canvas::Element *element = elementOf(page, breaker);
    const QPointF offset =
        element == nullptr ? QPointF() : QPointF(element->nameLabel.dx, element->nameLabel.dy);
    label = scene->nameLabelOf(breaker);
    expect(element != nullptr && element->nameLabel.placed && label != nullptr &&
               QLineF(label->pos(), label->node()->pos() + offset).length() < 0.01 &&
               QLineF(label->node()->pos(), nodeAt).length() < 0.01 && page->isModified(),
           QStringLiteral("单独拖动名称：记下偏移，图元不动"));

    page->selectElements(QStringList() << breaker);
    settle();
    const QPointF center = page->elementRect(breaker).center();
    dragTo(view, center, center + QPointF(60.0, 40.0));
    label = scene->nameLabelOf(breaker);
    expect(label != nullptr && label->node()->pos() != nodeAt &&
               QLineF(label->pos(), label->node()->pos() + offset).length() < 0.01,
           QStringLiteral("拖动图元名称跟着走"));

    page->selectElements(QStringList());
    settle();
    const QPointF nameAt = label->mapToScene(label->nameRect().center());
    const auto openByDoubleClick = [scene, page, nameAt]() -> QDialog * {
        QGraphicsSceneMouseEvent twice(QEvent::GraphicsSceneMouseDoubleClick);
        twice.setScenePos(nameAt);
        twice.setButton(Qt::LeftButton);
        twice.setButtons(Qt::LeftButton);
        QApplication::sendEvent(scene, &twice);
        settle();
        QDialog *opened = page->findChild<QDialog *>(QStringLiteral("label.dialog"));
        return opened != nullptr && opened->isVisible() ? opened : nullptr;
    };
    QDialog *dialog = openByDoubleClick();
    expect(dialog != nullptr && dialog->isModal(),
           QStringLiteral("双击名称弹出文字属性窗（模态）"));
    QDialogButtonBox *untouched =
        dialog == nullptr ? nullptr : dialog->findChild<QDialogButtonBox *>();
    const int unchangedAt = undo->index();
    if (untouched != nullptr) {
        untouched->button(QDialogButtonBox::Ok)->click();
        settle();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    expect(undo->index() == unchangedAt, QStringLiteral("文字属性窗没改什么就确定，不入撤销栈"));
    dialog = openByDoubleClick();
    QSpinBox *size =
        dialog == nullptr ? nullptr : dialog->findChild<QSpinBox *>(QStringLiteral("label.size"));
    QCheckBox *hidden = dialog == nullptr
                            ? nullptr
                            : dialog->findChild<QCheckBox *>(QStringLiteral("label.hidden"));
    QDialogButtonBox *buttons =
        dialog == nullptr ? nullptr : dialog->findChild<QDialogButtonBox *>();
    if (size == nullptr || hidden == nullptr || buttons == nullptr) {
        expect(false, QStringLiteral("文字属性窗有字号、隐藏和确定"));
        return;
    }
    expect(size->value() == 14 && !hidden->isChecked(),
           QStringLiteral("文字属性窗按缺省 14 磅、显示"));
    size->setValue(20);
    hidden->setChecked(true);
    const int before = undo->index();
    buttons->button(QDialogButtonBox::Ok)->click();
    settle();
    element = elementOf(page, breaker);
    expect(element != nullptr && element->nameLabel.styled &&
               element->nameLabel.fontPointSize == 20 && element->nameLabel.hidden &&
               undo->index() == before + 1,
           QStringLiteral("文字属性改字号、隐藏是一条命令"));
    label = scene->nameLabelOf(breaker);
    expect(label != nullptr && label->nameFaded(),
           QStringLiteral("隐藏的名称在编辑画面上淡淡地画"));

    // 运行画面按保存的位置画，隐藏的不画。
    arp::canvas::Document runtimeDoc;
    runtimeDoc.sceneData() = page->document()->sceneData();
    arp::canvas::WiringScene runtime;
    runtime.setRuntimeLook(true);
    runtime.setDocument(&runtimeDoc);
    arp::canvas::NameLabelItem *shown = runtime.nameLabelOf(breaker);
    expect(shown != nullptr &&
               QLineF(shown->pos(), shown->node()->pos() + offset).length() < 0.01 &&
               !shown->nameShown(),
           QStringLiteral("运行画面按保存的位置画名称，隐藏的不画"));

    undo->undo();
    settle();
    element = elementOf(page, breaker);
    expect(element != nullptr && !element->nameLabel.styled && !element->nameLabel.hidden,
           QStringLiteral("撤销文字属性"));
    undo->setIndex(undoAt);
    settle();
}

void checkSymbolPalette(StudioApp *app, StudioWindow *window) {
    for (int i = 0; i < window->sectionCount(); ++i) {
        if (window->sectionTitle(i) == QStringLiteral("图形组态")) {
            window->navigator()->setCurrentIndex(i);
        }
    }
    QTabWidget *tabs = window->findChild<QTabWidget *>(QStringLiteral("nav.graphics"));
    QListWidget *list = window->findChild<QListWidget *>(QStringLiteral("nav.symbols.list"));
    int equipTab = -1;
    for (int t = 0; tabs != nullptr && t < tabs->count(); ++t) {
        if (tabs->tabText(t) == QStringLiteral("设备")) {
            equipTab = t;
        }
    }
    expect(tabs != nullptr && list != nullptr && equipTab >= 0 &&
               tabs->widget(equipTab)->isAncestorOf(list) &&
               tabs->widget(equipTab)->objectName() == QStringLiteral("nav.symbols") &&
               tabs->widget(equipTab)->findChild<QTreeWidget *>() == nullptr,
           QStringLiteral("设备页签只放图元库，没有设备树"));
    if (tabs == nullptr || list == nullptr || equipTab < 0) {
        return;
    }
    tabs->setCurrentIndex(equipTab);
    settle();
    int headers = 0;
    int tiles = 0;
    QStringList blank;
    QListWidgetItem *firstHeader = nullptr;
    QListWidgetItem *breaker = nullptr;
    QList<QImage> previews;
    for (int i = 0; i < list->count(); ++i) {
        QListWidgetItem *item = list->item(i);
        if (!(item->flags() & Qt::ItemIsDragEnabled)) {
            ++headers;
            firstHeader = firstHeader == nullptr ? item : firstHeader;
            continue;
        }
        ++tiles;
        if (item->text() == QStringLiteral("断路器")) {
            breaker = item;
        }
        const QImage image = item->icon().pixmap(QSize(48, 48)).toImage();
        int inked = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                inked += qAlpha(image.pixel(x, y)) > 64 ? 1 : 0;
            }
        }
        if (inked < 20) {
            blank << item->text();
        }
        if (!previews.contains(image)) {
            previews.append(image);
        }
    }
    expect(headers >= 4 && tiles >= 20, QStringLiteral("图元库有 %1 段、%2 个图元").arg(headers).arg(tiles));
    expect(blank.isEmpty(), QStringLiteral("每个图元格都有预览图，空的：") + blank.join(QStringLiteral("、")));
    expect(previews.size() * 10 >= tiles * 9, QStringLiteral("预览图各不相同"));
    expect(firstHeader != nullptr && firstHeader->text() == QStringLiteral("一次设备"),
           QStringLiteral("第一段是「一次设备」"));
    if (firstHeader != nullptr && list->count() > 3) {
        const QRect head = list->visualItemRect(firstHeader);
        const QRect a = list->visualItemRect(list->item(1));
        const QRect b = list->visualItemRect(list->item(2));
        expect(head.width() * 2 > list->viewport()->width() && a.top() > head.top() && a.top() == b.top() &&
                   b.left() > a.left(),
               QStringLiteral("段标题占一行，图元格横着排"));
    }
    expect(breaker != nullptr, QStringLiteral("图元库里有断路器"));
    if (breaker == nullptr) {
        return;
    }
    QMimeData *mime = list->model()->mimeData(QModelIndexList() << list->model()->index(list->row(breaker), 0));
    const QByteArray data = mime == nullptr ? QByteArray() : mime->data(QLatin1String(kSymbolMimeType));
    delete mime;
    expect(data == QByteArray::number(arp::symbols::SymbolKindBreaker) + "|" +
                       QStringLiteral("断路器").toUtf8() + "|35",
           QStringLiteral("拖出断路器的数据是「GRAID|名称|电压等级」（缺省 35kV）：") +
               QString::fromUtf8(data));

    QLineEdit *search = window->findChild<QLineEdit *>(QStringLiteral("nav.symbols.search"));
    if (search != nullptr) {
        search->setText(QStringLiteral("断路器"));
        int shown = 0;
        for (int i = 0; i < list->count(); ++i) {
            shown += list->item(i)->isHidden() ? 0 : 1;
        }
        expect(shown == 3 && !breaker->isHidden(),
               QStringLiteral("搜索「断路器」只剩竖向、横向两种和它们的段标题"));
        search->clear();
    }

    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    if (page != nullptr) {
        const int before = page->document()->sceneData().elements().size();
        expect(page->dropData(QLatin1String(kSymbolMimeType), data, QPointF(700.0, 700.0),
                              QString()) &&
                   page->document()->sceneData().elements().size() == before + 1 &&
                   page->document()->sceneData().elements().last().graId ==
                       arp::symbols::SymbolKindBreaker &&
                   page->document()->sceneData().elements().last().voltageKv == 35.0,
               QStringLiteral("从图元库拖断路器到画面上，带上 35kV"));
        expect(page->document()->sceneData().elements().last().label == QStringLiteral("断路器"),
               QStringLiteral("断路器从图元库拖出来带名称"));
        window->undoAction()->trigger();
        settle();
        // 光字牌（以及信号灯、压板）从图元库拖出来不带名称；把遥信拖上去，关联并写成信号描述，
        // 一次撤销把关联和描述一起撤掉（用户 2026-11-17）。
        const QByteArray tile = QByteArray::number(arp::symbols::SymbolKindAnnunciatorPanel) + "|" +
                                QStringLiteral("光字牌").toUtf8() + "|0";
        expect(page->dropData(QLatin1String(kSymbolMimeType), tile, QPointF(760.0, 700.0), QString()) &&
                   page->document()->sceneData().elements().last().label.isEmpty(),
               QStringLiteral("光字牌从图元库拖出来不带名称"));
        const QString tileId = page->document()->sceneData().elements().last().id;
        expect(page->dropData(QLatin1String(kSignalMimeType),
                              signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("1")), QPointF(), tileId),
               QStringLiteral("遥信拖到光字牌上关联"));
        const arp::canvas::SceneData &scene = page->document()->sceneData();
        QString label;
        for (int i = 0; i < scene.elements().size(); ++i) {
            if (scene.elements().at(i).id == tileId) {
                label = scene.elements().at(i).label;
            }
        }
        const arp::canvas::PointBinding *bound = scene.bindingForElement(tileId);
        expect(bound != nullptr && !label.isEmpty() && label == bound->signalName,
               QStringLiteral("光字牌写成关联遥信的描述：") + label);
        checkAnnunciatorRelink(app, page, tileId, label);
        window->undoAction()->trigger();
        settle();
        label.clear();
        for (int i = 0; i < scene.elements().size(); ++i) {
            if (scene.elements().at(i).id == tileId) {
                label = scene.elements().at(i).label;
            }
        }
        expect(scene.bindingForElement(tileId) == nullptr && label.isEmpty(),
               QStringLiteral("一次撤销把关联和描述一起撤掉"));
        window->undoAction()->trigger();
        settle();
    }
}

void checkPictureFiles(StudioApp *app) {
    arp::canvas::PictureRepository *repository = arp::canvas::PictureRepository::of(app->context());
    QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("主接线图.arppic"));
    QString error;
    expect(repository->exportToFile(1, file, &error), QStringLiteral("导出接线图：") + error);
    const int before = repository->pictures().size();
    qint64 imported = 0;
    expect(repository->importFromFile(file, 1, &imported, &error) && imported > 1,
           QStringLiteral("导入接线图：") + error);
    expect(repository->pictures().size() == before + 1 &&
               repository->entry(imported).name == repository->entry(1).name,
           QStringLiteral("导入后多一幅同名画面"));
    arp::canvas::Document original;
    arp::canvas::Document copy;
    expect(repository->load(1, &original, &error) && repository->load(imported, &copy, &error) &&
               copy.sceneData().elements().size() == original.sceneData().elements().size() &&
               copy.sceneData().wires().size() == original.sceneData().wires().size(),
           QStringLiteral("导入的画面图元、连线与原画面一致：") + error);

    const QString junk = dir.filePath(QStringLiteral("junk.arppic"));
    QFile out(junk);
    expect(out.open(QIODevice::WriteOnly) && out.write("not a picture") > 0,
           QStringLiteral("写坏文件"));
    out.close();
    expect(!repository->importFromFile(junk, 1, &imported, &error) && !error.isEmpty() &&
               repository->pictures().size() == before + 1,
           QStringLiteral("不是接线图文件的拒绝导入"));
}


void checkBulkDelete(StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    expect(page != nullptr && page->isEditable(), QStringLiteral("批量删除自检：打开可编辑画面"));
    if (page == nullptr || !page->isEditable()) {
        return;
    }
    const int originalCount = elementCount(page);
    const int kAdd = 2000;
    const int kDelete = 1500;
    QStringList addedIds;
    addedIds.reserve(kAdd);
    QStringList deleteIds;
    deleteIds.reserve(kDelete);
    page->editor()->edit(QStringLiteral("批量生成图元"),
                         [kAdd, kDelete, &addedIds, &deleteIds](arp::canvas::SceneData &d) -> int {
        d.ensureDefaultLayers();
        const QString layer = d.layers().first().id;
        for (int i = 1; i <= kAdd; ++i) {
            arp::canvas::Element e;
            e.id = QStringLiteral("bulk-del-%1").arg(i);
            e.layerId = layer;
            if (i % 2 == 0) {
                e.kind = QLatin1String(arp::canvas::kShapeKindPrefix) + QStringLiteral("rect");
                e.width = 40.0;
                e.height = 24.0;
            } else {
                e.graId = arp::symbols::SymbolKindBreaker;
                e.kind = QStringLiteral("断路器");
                e.label = QStringLiteral("B%1").arg(i);
            }
            e.x = (i % 50) * 60.0;
            e.y = (i / 50) * 60.0;
            d.elements().append(e);
            addedIds.append(e.id);
            if (i <= kDelete) {
                deleteIds.append(e.id);
            }
            arp::canvas::PointBinding b;
            b.elementId = e.id;
            b.tableKind = arp::canvas::PointTableKind::RtDigital;
            b.signalId = 1;
            d.bindings().append(b);
        }
        return kAdd;
    });
    settle();
    expect(elementCount(page) == originalCount + kAdd, QStringLiteral("批量生成 2000 个混合图元"));

    page->selectElements(deleteIds);
    QElapsedTimer timer;
    timer.start();
    window->editAction(EditAction::Delete)->trigger();
    settle();
    const qint64 deleteMs = timer.elapsed();
    expect(elementCount(page) == originalCount + (kAdd - kDelete) && deleteMs < 2000,
           QStringLiteral("画布批量删除 1500/2000 个图元流畅完成 (%1 ms)").arg(deleteMs));

    window->undoAction()->trigger();
    settle();
    expect(elementCount(page) == originalCount + kAdd, QStringLiteral("画布批量删除撤销恢复全部图元"));

    // 撤回批量生成，保持画面整洁。
    window->undoAction()->trigger();
    settle();
    expect(elementCount(page) == originalCount, QStringLiteral("撤回批量生成图元"));
}


}  // namespace check_detail
}  // namespace studio
}  // namespace arp
