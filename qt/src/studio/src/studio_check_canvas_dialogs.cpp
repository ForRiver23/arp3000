#include "studio_check_harness.h"

#include "arp/canvas/analog_text.h"
#include "arp/canvas/chart_style.h"
#include "arp/canvas/control_action.h"
#include "arp/canvas/document.h"
#include "arp/canvas/element_geometry.h"
#include "arp/canvas/measure_color.h"
#include "arp/canvas/picture_page.h"
#include "arp/canvas/scene_data.h"
#include "arp/canvas/scene_editor.h"
#include "arp/canvas/table_style.h"
#include "arp/canvas/template_repository.h"
#include "arp/canvas/unit_text.h"
#include "arp/canvas/wiring_scene.h"
#include "arp/studio/drag_mime.h"
#include "arp/studio/studio_app.h"
#include "arp/studio/studio_store.h"
#include "arp/studio/studio_window.h"
#include "arp/symbols/symbol_kind.h"
#include "arp/ui/symbol_colors.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFontComboBox>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsSceneContextMenuEvent>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QGroupBox>
#include <QHeaderView>
#include <QImage>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QStyleOptionGraphicsItem>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUndoStack>

// QtWidgets 导出的快捷键分派（QTest 按键就是先调它）：自检用它模拟真按键。
Q_WIDGETS_EXPORT bool qt_sendShortcutOverrideEvent(QObject *o, ulong timestamp, int k,
                                                   Qt::KeyboardModifiers mods, const QString &text,
                                                   bool autorep, ushort count);


namespace arp {
namespace studio {
namespace check_detail {

QDialog *openElementDialog(arp::canvas::PicturePage *page, const QString &id) {
    page->showElementProperties(id);
    settle();
    QDialog *dialog = page->findChild<QDialog *>(QStringLiteral("element.dialog"));
    return dialog != nullptr && dialog->isVisible() ? dialog : nullptr;
}

void closeDialog(QDialog *dialog) {
    if (dialog != nullptr) {
        dialog->reject();
        settle();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
}

const arp::canvas::Element *elementById(arp::canvas::PicturePage *page, const QString &id) {
    const arp::canvas::SceneData &data = page->document()->sceneData();
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            return &data.elements().at(i);
        }
    }
    return nullptr;
}

namespace {

void click(QDialog *dialog, const char *name) {
    QAbstractButton *button = dialog->findChild<QAbstractButton *>(QLatin1String(name));
    expect(button != nullptr && button->isEnabled(),
           QStringLiteral("属性窗里有可按的「%1」").arg(QLatin1String(name)));
    if (button != nullptr) {
        button->click();
        settle();
    }
}

}  // namespace

/* 「数据库链接」：选点窗是模态的，在里面按 厂站 → 间隔 → 装置 → 遥信/遥测 → 点 选中点号
 * signalId，按确定。 */
bool pickInDialog(QDialog *dialog, const char *connectButton, const QString &kindTitle,
                  qint64 signalId) {
    click(dialog, connectButton);
    QDialog *picker = dialog->findChild<QDialog *>(QStringLiteral("signalPicker"));
    expect(picker != nullptr && picker->isVisible() && picker->windowModality() != Qt::NonModal,
           QStringLiteral("「数据库链接」弹出模态的选点窗"));
    if (picker == nullptr) {
        return false;
    }
    QTreeWidget *tree = picker->findChild<QTreeWidget *>(QStringLiteral("signalPicker.tree"));
    bool chosen = false;
    for (QTreeWidgetItemIterator it(tree); *it != nullptr && !chosen; ++it) {
        QTreeWidgetItem *item = *it;
        if (item->parent() != nullptr && item->parent()->text(0) == kindTitle &&
            item->childCount() == 0 &&
            item->text(0).startsWith(QString::number(signalId) + QStringLiteral("  "))) {
            tree->setCurrentItem(item);
            chosen = true;
        }
    }
    expect(chosen, QStringLiteral("选点窗里有%1 %2").arg(kindTitle).arg(signalId));
    picker->accept();
    settle();
    return chosen;
}

namespace {

QStringList tabTitles(QDialog *dialog) {
    QStringList titles;
    QTabWidget *tabs = dialog == nullptr
                           ? nullptr
                           : dialog->findChild<QTabWidget *>(QStringLiteral("element.tabs"));
    for (int i = 0; tabs != nullptr && i < tabs->count(); ++i) {
        titles << tabs->tabText(i);
    }
    return titles;
}

QString groupTitle(QDialog *dialog, const char *name) {
    QGroupBox *group = dialog->findChild<QGroupBox *>(QLatin1String(name));
    return group == nullptr ? QString() : group->title();
}

QString pathOf(QDialog *dialog, const char *name) {
    QPlainTextEdit *edit = dialog->findChild<QPlainTextEdit *>(QLatin1String(name));
    return edit == nullptr ? QString() : edit->toPlainText();
}

/* NS3000 的关联路径：表.厂站.间隔.信号.字段（设备），表.厂站.装置.间隔.信号.字段（数值量）。 */
QString expectedPath(StudioApp *app, const QString &table, const char *key, const char *name,
                     qint64 id, bool unit, const QString &tag) {
    StudioStore *store = app->store();
    const int row = store->findRow(table, QLatin1String(key), QString::number(id));
    const QString site =
        store->cell(QStringLiteral("CFGSITE"),
                    store->findRow(QStringLiteral("CFGSITE"), QStringLiteral("SITEID"),
                                   store->cell(table, row, QStringLiteral("SITEID"))),
                    QStringLiteral("SITENAME"));
    const QString bay =
        store->cell(QStringLiteral("CFGBAY"),
                    store->findRow(QStringLiteral("CFGBAY"), QStringLiteral("BAYID"),
                                   store->cell(table, row, QStringLiteral("BAYID"))),
                    QStringLiteral("BAYNAME"));
    const QString unitName =
        store->cell(QStringLiteral("RTUNITINFO"),
                    store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"),
                                   store->cell(table, row, QStringLiteral("UNITID"))),
                    QStringLiteral("UNITNAME"));
    QStringList parts;
    parts << tag << site;
    if (unit) {
        parts << unitName;
    }
    parts << bay << store->cell(table, row, QLatin1String(name)) << QStringLiteral("实测值");
    return parts.join(QLatin1Char('.'));
}

/* 把图元单独画一张图，数色调与 color 相近的像素（细线抗锯齿后很少有像素正好等于电压色，按色调比）。
 */
int pixelsOfHue(QGraphicsItem *item, const QColor &color) {
    const QRectF bounds = item->boundingRect();
    QImage image(bounds.size().toSize() * 2 + QSize(4, 4), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::black);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.scale(2.0, 2.0);
    painter.translate(-bounds.topLeft());
    QStyleOptionGraphicsItem option;
    option.exposedRect = bounds;
    item->paint(&painter, &option, nullptr);
    painter.end();
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = QColor::fromRgb(image.pixel(x, y));
            if (c.saturation() > 120 && c.value() > 120 && qAbs(c.hue() - color.hue()) <= 12) {
                ++count;
            }
        }
    }
    return count;
}

/* 「设备」属性窗（一次设备，照 NS3000
 * 原界面）：单击只选中不弹窗，双击弹出模态窗；四个页签、四个分组； 数据库链接写出 NS3000
 * 的关联路径；应用是一条可撤销的命令；取消链接；电压等级改了图元跟着变色。 */
void checkDeviceDialog(StudioApp *app, StudioWindow *window, arp::canvas::PicturePage *page) {
    const QString breaker = firstOfKind(page, arp::symbols::SymbolKindBreaker);
    QGraphicsView *view = page->findChild<QGraphicsView *>();
    const QPointF center = page->elementRect(breaker).center();
    QGraphicsSceneMouseEvent press(QEvent::GraphicsSceneMousePress);
    press.setScenePos(center);
    press.setButton(Qt::LeftButton);
    press.setButtons(Qt::LeftButton);
    QApplication::sendEvent(view->scene(), &press);
    QGraphicsSceneMouseEvent release(QEvent::GraphicsSceneMouseRelease);
    release.setScenePos(center);
    release.setButton(Qt::LeftButton);
    QApplication::sendEvent(view->scene(), &release);
    settle();
    QDialog *open = page->findChild<QDialog *>(QStringLiteral("element.dialog"));
    expect((open == nullptr || !open->isVisible()) && page->selectedElements() == QStringList()
                                                                                      << breaker,
           QStringLiteral("单击图元只选中，不弹属性窗"));

    QGraphicsSceneMouseEvent twice(QEvent::GraphicsSceneMouseDoubleClick);
    twice.setScenePos(center);
    twice.setButton(Qt::LeftButton);
    twice.setButtons(Qt::LeftButton);
    QApplication::sendEvent(view->scene(), &twice);
    settle();
    QDialog *dialog = page->findChild<QDialog *>(QStringLiteral("element.dialog"));
    expect(dialog != nullptr && dialog->isVisible(), QStringLiteral("双击断路器弹出属性窗"));
    if (dialog == nullptr) {
        return;
    }
    expect(dialog->windowTitle() == QStringLiteral("设备"),
           QStringLiteral("一次设备的属性窗标题是「设备」：") + dialog->windowTitle());
    expect(dialog->windowModality() != Qt::NonModal && dialog->parentWidget() != nullptr &&
               dialog->parentWidget()->window() == window,
           QStringLiteral("属性窗是组态工具主窗口上的模态窗"));
    expect(tabTitles(dialog) == QStringList()
                                    << QStringLiteral("基本属性") << QStringLiteral("图符决策")
                                    << QStringLiteral("颜色决策") << QStringLiteral("背景决策"),
           QStringLiteral("「设备」四个页签：") + tabTitles(dialog).join(QLatin1Char(' ')));
    expect(groupTitle(dialog, "group.device") == QStringLiteral("设备") &&
               groupTitle(dialog, "group.graphic") == QStringLiteral("图形") &&
               groupTitle(dialog, "group.link") == QStringLiteral("设备关联") &&
               groupTitle(dialog, "group.hide") == QStringLiteral("隐藏关联"),
           QStringLiteral("基本属性页四组：设备、图形、设备关联、隐藏关联"));
    QDoubleSpinBox *x = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("graphic.x"));
    QSpinBox *opacity = dialog->findChild<QSpinBox *>(QStringLiteral("graphic.opacity"));
    expect(x != nullptr && x->decimals() == 2 && opacity != nullptr && opacity->maximum() == 100,
           QStringLiteral("图形组：坐标两位小数，透明度 0～100"));
    QComboBox *voltage = dialog->findChild<QComboBox *>(QStringLiteral("device.voltage"));
    expect(voltage != nullptr && voltage->findText(QStringLiteral("35kV")) > 1 &&
               voltage->findText(QStringLiteral("110kV")) > 1 &&
               voltage->itemText(0).startsWith(QStringLiteral("自动（按接线）")) &&
               voltage->itemText(1) == QStringLiteral("不着色"),
           QStringLiteral("电压等级下拉框：自动（按接线）、不着色，再按配色表列出"));

    const arp::canvas::PointBinding *found =
        page->document()->sceneData().bindingForElement(breaker);
    const qint64 before = found == nullptr ? 0 : found->signalId;
    const qint64 target = before == 2 ? 3 : 2;
    pickInDialog(dialog, "link.connect", QStringLiteral("遥信"), target);
    const QString path = pathOf(dialog, "link.path");
    const QString wanted = expectedPath(app, QStringLiteral("RTDIGITAL"), "YXSIGNALID",
                                        "YXSIGNALNAME", target, false, QStringLiteral("RTDigital"));
    expect(path == wanted && path.split(QLatin1Char('.')).size() == 5,
           QStringLiteral("设备关联路径是「表.厂站.间隔.信号.实测值」：") + path +
               QStringLiteral(" / ") + wanted);
    QLineEdit *site = dialog->findChild<QLineEdit *>(QStringLiteral("device.site"));
    expect(site != nullptr && site->isReadOnly() && !site->text().isEmpty() &&
               path.section(QLatin1Char('.'), 1, 1) == site->text(),
           QStringLiteral("厂站按关联点从库里取，只读"));
    click(dialog, "element.apply");
    found = page->document()->sceneData().bindingForElement(breaker);
    expect(dialog->isVisible() && found != nullptr && found->signalId == target,
           QStringLiteral("「应用」写进画面，窗不关"));
    window->undoAction()->trigger();
    settle();
    found = page->document()->sceneData().bindingForElement(breaker);
    expect((found == nullptr ? 0 : found->signalId) == before,
           QStringLiteral("撤销「应用」回到原来的关联"));
    window->redoAction()->trigger();
    settle();
    click(dialog, "link.disconnect");
    expect(pathOf(dialog, "link.path").isEmpty(), QStringLiteral("「取消链接」清掉关联路径"));
    click(dialog, "element.apply");
    expect(page->document()->sceneData().bindingForElement(breaker) == nullptr,
           QStringLiteral("取消链接应用后没有关联"));
    window->undoAction()->trigger();
    settle();
    found = page->document()->sceneData().bindingForElement(breaker);
    expect(found != nullptr && found->signalId == target, QStringLiteral("撤销取消链接，关联回来"));

    // 电压等级换一档（原来是 110kV 就换成 35kV，否则换成 110kV）：图元按新电压的颜色画
    // （编辑画布是黑底，一次设备取电压色）。
    arp::canvas::NodeGraphicsItem *node = nullptr;
    const QList<QGraphicsItem *> items = view->scene()->items();
    for (int i = 0; i < items.size(); ++i) {
        arp::canvas::NodeGraphicsItem *candidate =
            dynamic_cast<arp::canvas::NodeGraphicsItem *>(items.at(i));
        if (candidate != nullptr && candidate->elementId() == breaker) {
            node = candidate;
        }
    }
    const double oldKv = node == nullptr ? 0.0 : node->look().voltageKv;
    const double newKv = qAbs(oldKv - 110.0) < 0.1 ? 35.0 : 110.0;
    const QColor color = arp::ui::SymbolColors::voltage(newKv);
    const int beforeHue = node == nullptr ? -1 : pixelsOfHue(node, color);
    if (voltage != nullptr) {
        voltage->setCurrentIndex(voltage->findText(arp::ui::SymbolColors::voltageName(newKv)));
    }
    click(dialog, "element.ok");
    expect(!dialog->isVisible(), QStringLiteral("「确定」应用后关窗"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    node = nullptr;
    const QList<QGraphicsItem *> rebuilt = view->scene()->items();
    for (int i = 0; i < rebuilt.size(); ++i) {
        arp::canvas::NodeGraphicsItem *candidate =
            dynamic_cast<arp::canvas::NodeGraphicsItem *>(rebuilt.at(i));
        if (candidate != nullptr && candidate->elementId() == breaker) {
            node = candidate;
        }
    }
    const int afterHue = node == nullptr ? 0 : pixelsOfHue(node, color);
    expect(
        node != nullptr && qAbs(node->look().voltageKv - newKv) < 0.1 && afterHue > 20 &&
            beforeHue == 0,
        QStringLiteral("电压等级从 %1kV 改成 %2kV 后断路器按新电压的颜色画（同色调像素 %3 → %4）")
            .arg(oldKv)
            .arg(newKv)
            .arg(beforeHue)
            .arg(afterHue));
    window->undoAction()->trigger();
    settle();

    // 背景决策：合位闪烁，应用后策略写进画面（第 2 版编码），撤销后去掉。
    dialog = openElementDialog(page, breaker);
    QTabWidget *tabs = dialog == nullptr
                           ? nullptr
                           : dialog->findChild<QTabWidget *>(QStringLiteral("element.tabs"));
    QTableWidget *background =
        dialog == nullptr
            ? nullptr
            : dialog->findChild<QTableWidget *>(QStringLiteral("decision.background"));
    expect(tabs != nullptr && background != nullptr && background->rowCount() == 4,
           QStringLiteral("背景决策页按四个状态列出底色和闪烁"));
    if (tabs != nullptr && background != nullptr) {
        tabs->setCurrentIndex(3);
        QWidget *cell = background->cellWidget(1, 1);
        QCheckBox *blink = cell == nullptr ? nullptr : cell->findChild<QCheckBox *>();
        if (blink != nullptr) {
            blink->setChecked(!blink->isChecked());
        }
        click(dialog, "element.apply");
        const arp::canvas::Element *element = nullptr;
        for (int i = 0; i < page->document()->sceneData().elements().size(); ++i) {
            if (page->document()->sceneData().elements().at(i).id == breaker) {
                element = &page->document()->sceneData().elements().at(i);
            }
        }
        expect(element != nullptr && element->decision.remark.startsWith(QStringLiteral("v2;")) &&
                   element->decision.policyRowId > 0,
               QStringLiteral("背景决策应用后策略写进画面（第 2 版编码）"));
        window->undoAction()->trigger();
        settle();
        for (int i = 0; i < page->document()->sceneData().elements().size(); ++i) {
            if (page->document()->sceneData().elements().at(i).id == breaker) {
                element = &page->document()->sceneData().elements().at(i);
            }
        }
        expect(element != nullptr && element->decision.remark.isEmpty(),
               QStringLiteral("撤销后策略回到原样"));
    }
    closeDialog(dialog);
}

/* 「数值量」属性窗（遥测显示，照 NS3000 原界面）：三个页签、四组；显示格式
 * d+.dd；勾掉显示数值不显示值； 数据关联路径是「表.厂站.装置.间隔.信号.实测值」。 */
void checkAnalogDialog(StudioApp *app, StudioWindow *window, arp::canvas::PicturePage *page) {
    const QString id = page->insertShape(QStringLiteral("analog"), QPointF(260.0, 120.0));
    settle();
    QDialog *dialog = openElementDialog(page, id);
    expect(dialog != nullptr && dialog->windowTitle() == QStringLiteral("数值量"),
           QStringLiteral("遥测文本框的属性窗标题是「数值量」"));
    if (dialog == nullptr) {
        return;
    }
    expect(tabTitles(dialog) == QStringList()
                                    << QStringLiteral("基本属性") << QStringLiteral("显示决策")
                                    << QStringLiteral("背景决策"),
           QStringLiteral("「数值量」三个页签：") + tabTitles(dialog).join(QLatin1Char(' ')));
    expect(
        groupTitle(dialog, "group.value") == QStringLiteral("属性") &&
            groupTitle(dialog, "group.graphic") == QStringLiteral("图形") &&
            groupTitle(dialog, "group.link") == QStringLiteral("数据关联") &&
            groupTitle(dialog, "group.hide") == QStringLiteral("隐藏关联") &&
            dialog->findChild<QPushButton *>(QStringLiteral("graphic.stroke")) != nullptr &&
            dialog->findChild<QPushButton *>(QStringLiteral("graphic.text")) != nullptr,
        QStringLiteral("基本属性页四组：属性、图形（带设置图形、设置文字）、数据关联、隐藏关联"));
    QLineEdit *format = dialog->findChild<QLineEdit *>(QStringLiteral("value.format"));
    QCheckBox *showValue = dialog->findChild<QCheckBox *>(QStringLiteral("value.showValue"));
    QLabel *sample = dialog->findChild<QLabel *>(QStringLiteral("value.sample"));
    expect(format != nullptr && showValue != nullptr && sample != nullptr && showValue->isChecked(),
           QStringLiteral("属性组有显示格式、显示数值（缺省勾选）和示例"));
    if (format == nullptr || showValue == nullptr || sample == nullptr) {
        closeDialog(dialog);
        return;
    }
    format->setText(QStringLiteral("d+.dd"));
    expect(sample->text().contains(QStringLiteral("「12.35」")),
           QStringLiteral("d+.dd 把 12.345 显示成 12.35：") + sample->text());
    showValue->setChecked(false);
    expect(sample->text().contains(QStringLiteral("12.345 显示为「」")),
           QStringLiteral("勾掉显示数值后不显示值：") + sample->text());
    arp::canvas::AnalogTextFormat text;
    text.format = QStringLiteral("d+.dd");
    expect(arp::canvas::formatAnalogText(12.345, text) == QStringLiteral("12.35"),
           QStringLiteral("运行时按 d+.dd 显示 12.35"));
    text.showValue = false;
    expect(arp::canvas::formatAnalogText(12.345, text).isEmpty(),
           QStringLiteral("运行时不显示数值"));

    pickInDialog(dialog, "link.connect", QStringLiteral("遥测"), 1);
    const QString path = pathOf(dialog, "link.path");
    const QString wanted = expectedPath(app, QStringLiteral("RTANALOG"), "YCSIGNALID",
                                        "YCSIGNALNAME", 1, true, QStringLiteral("RTAnalog"));
    expect(path == wanted && path.split(QLatin1Char('.')).size() == 6,
           QStringLiteral("数据关联路径是「表.厂站.装置.间隔.信号.实测值」：") + path +
               QStringLiteral(" / ") + wanted);
    click(dialog, "element.ok");
    const arp::canvas::PointBinding *binding = page->document()->sceneData().bindingForElement(id);
    const arp::canvas::Element *element = nullptr;
    for (int i = 0; i < page->document()->sceneData().elements().size(); ++i) {
        if (page->document()->sceneData().elements().at(i).id == id) {
            element = &page->document()->sceneData().elements().at(i);
        }
    }
    expect(binding != nullptr && binding->signalId == 1 && element != nullptr &&
               !element->style.showValue && element->style.valueFormat == QStringLiteral("d+.dd"),
           QStringLiteral("数值量的格式、显示数值和关联写进画面"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window->undoAction()->trigger();
    window->undoAction()->trigger();
    settle();
}

/* 每种图元双击打开自己的属性窗：标题、页签按种类。 */
/* 编辑画布的右键菜单（用户 2026-11-17「右键批量修改文字式样与决策式样及间隔关联」）：点在图元上
 * 有属性、文字样式、复制 / 粘贴决策样式、替换装置关联、按间隔复制；右键点在端子上是连线，不弹菜单。 */
void checkCanvasMenu(arp::canvas::PicturePage *page) {
    QGraphicsView *view = page->findChild<QGraphicsView *>();
    const arp::canvas::SceneData &data = page->document()->sceneData();
    QString device;
    for (int i = 0; i < data.elements().size() && device.isEmpty(); ++i) {
        if (arp::canvas::shapeKindOf(data.elements().at(i)).isEmpty()) {
            device = data.elements().at(i).id;
        }
    }
    const QRectF rect = page->elementRect(device);
    QStringList shown;
    QTimer::singleShot(0, [&shown]() {
        QMenu *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (menu != nullptr) {
            const QList<QAction *> actions = menu->actions();
            for (int i = 0; i < actions.size(); ++i) {
                shown << actions.at(i)->objectName();
            }
            menu->close();
        }
    });
    // 点在图元正中（不在端子上）。
    QGraphicsSceneContextMenuEvent event(QEvent::GraphicsSceneContextMenu);
    event.setScenePos(rect.center());
    event.setScreenPos(view->mapToGlobal(view->mapFromScene(rect.center())));
    QApplication::sendEvent(view->scene(), &event);
    settle();
    const char *wanted[] = {"context.properties", "context.textStyle", "context.copyDecision",
                            "context.pasteDecision", "context.rebind", "context.sameModelCopy"};
    bool all = !shown.isEmpty();
    for (size_t i = 0; i < sizeof(wanted) / sizeof(wanted[0]); ++i) {
        all = all && shown.contains(QLatin1String(wanted[i]));
    }
    expect(all, QStringLiteral("右键图元弹出菜单：属性、文字样式、决策样式、替换装置关联、按间隔复制"));
    expect(page->selectedElements() == QStringList() << device, QStringLiteral("右键没选中的图元时先选中它"));
}

/* 批量删除（用户 2026-11-19「图形组态批量删除卡顿」）：12000 个图元的画面（一半是文字、数值框
 * 这类基本图形，前后连线、各带一个绑点），选中一半删掉，删除连同重建剩下的图元要在 1 秒内。
 * 原先重建时基本图形一拿一放地换进场景，耗时随图元数平方增长，这个画面要好几秒。 */
// 批量删除自检的画面图元数（放在文件一级：MSVC 不让 lambda 不捕获就用局部常量）。
const int kBulkElements = 12000;

void checkBulkDelete(arp::canvas::PicturePage *page) {
    const int count = kBulkElements;
    QStringList ids;
    page->editor()->edit(QStringLiteral("批量图元"), [&ids](arp::canvas::SceneData &d) -> int {
        const QString layer = d.layers().first().id;
        for (int i = 0; i < kBulkElements; ++i) {
            arp::canvas::Element e;
            e.id = QStringLiteral("bulk-%1").arg(i);
            e.layerId = layer;
            e.x = 3000.0 + (i % 120) * 60.0;
            e.y = 3000.0 + (i / 120) * 80.0;
            if (i % 2 == 0) {
                e.graId = arp::symbols::SymbolKindBreaker;
                e.width = 20.0;
                e.height = 40.0;
            } else {
                e.kind = QString::fromLatin1(arp::canvas::kShapeKindPrefix) +
                         (i % 4 == 1 ? QStringLiteral("analog") : QStringLiteral("text"));
                e.width = 50.0;
                e.height = 20.0;
            }
            d.elements().append(e);
            ids << e.id;
            arp::canvas::PointBinding binding;
            binding.elementId = e.id;
            binding.signalId = i + 1;
            d.bindings().append(binding);
            if (i % 2 == 1) {
                arp::canvas::Wire wire;
                wire.id = QStringLiteral("bulk-wire-%1").arg(i);
                wire.layerId = layer;
                wire.fromElementId = ids.at(i - 1);
                wire.toElementId = e.id;
                d.wires().append(wire);
            }
        }
        return kBulkElements;
    });
    settle();
    QStringList half;
    for (int i = 0; i < ids.size(); i += 2) {
        half << ids.at(i);
    }
    page->selectElements(half);
    settle();
    const int before = page->document()->sceneData().elements().size();
    QElapsedTimer timer;
    timer.start();
    page->triggerEdit(arp::studio::EditAction::Delete);
    settle();
    const qint64 elapsed = timer.elapsed();
    const arp::canvas::SceneData &data = page->document()->sceneData();
    int bulkWires = 0;
    for (int i = 0; i < data.wires().size(); ++i) {
        bulkWires += data.wires().at(i).id.startsWith(QLatin1String("bulk-wire-")) ? 1 : 0;
    }
    int bulkBindings = 0;
    for (int i = 0; i < data.bindings().size(); ++i) {
        bulkBindings += data.bindings().at(i).elementId.startsWith(QLatin1String("bulk-")) ? 1 : 0;
    }
    expect(data.elements().size() == before - half.size() && bulkWires == 0 &&
               bulkBindings == count - half.size() && elapsed < 1000,
           QStringLiteral("12000 个图元的画面删掉一半（连同连线、绑点）并重建：%1 ms").arg(elapsed));
    page->undoStack()->undo();
    page->undoStack()->undo();
    settle();
}

/* 格式工具栏（用户 2026-11-17 的 NS3000 工具栏截图、「线宽线形需要能够配置」）：选中设备图元和连线
 * 一起改线宽、线型，一条撤销记录；文字改粗体和字号；字体、颜色、图层这几项都在。 */
void checkFormatBar(StudioWindow *window, arp::canvas::PicturePage *page) {
    QToolBar *bar = window->findChild<QToolBar *>(QStringLiteral("toolbar.pictureFormat"));
    expect(bar != nullptr, QStringLiteral("画面页有格式工具栏"));
    if (bar == nullptr) {
        return;
    }
    const char *names[] = {"format.layer", "format.font", "format.size", "format.textColor",
                           "format.lineColor", "format.fillColor", "format.lineStyle", "format.lineWidth"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        expect(bar->findChild<QWidget *>(QLatin1String(names[i])) != nullptr,
               QStringLiteral("格式工具栏有 ") + QLatin1String(names[i]));
    }
    const arp::canvas::SceneData &data = page->document()->sceneData();
    QString device;
    for (int i = 0; i < data.elements().size() && device.isEmpty(); ++i) {
        if (arp::canvas::shapeKindOf(data.elements().at(i)).isEmpty() && !data.elements().at(i).locked) {
            device = data.elements().at(i).id;
        }
    }
    expect(!device.isEmpty() && !data.wires().isEmpty(), QStringLiteral("样例画面有设备图元和连线"));
    if (device.isEmpty() || data.wires().isEmpty()) {
        return;
    }
    const QString wireId = data.wires().first().id;
    // 选中一个设备图元和一根连线（连线在编辑画面上可以点选）。
    page->selectElements(QStringList() << device);
    QGraphicsView *view = page->findChild<QGraphicsView *>();
    const QList<QGraphicsItem *> items = view->scene()->items();
    for (int i = 0; i < items.size(); ++i) {
        if (arp::canvas::WiringScene::wireIdOf(items.at(i)) == wireId) {
            expect(items.at(i)->flags() & QGraphicsItem::ItemIsSelectable, QStringLiteral("连线可以点选"));
            items.at(i)->setSelected(true);
        }
    }
    settle();
    QComboBox *width = bar->findChild<QComboBox *>(QStringLiteral("format.lineWidth"));
    QComboBox *style = bar->findChild<QComboBox *>(QStringLiteral("format.lineStyle"));
    // 画面上这一块画成图（改前改后比较，看改动真画出来了）。
    const auto shot = [view](const QRectF &rect) {
        QImage image(rect.size().toSize() + QSize(20, 20), QImage::Format_ARGB32);
        image.fill(Qt::black);
        QPainter painter(&image);
        view->scene()->render(&painter, QRectF(QPointF(0, 0), QSizeF(image.size())),
                              rect.adjusted(-10, -10, 10, 10));
        return image;
    };
    const QRectF deviceRect = page->elementRect(device);
    const QImage deviceBefore = shot(deviceRect);
    const int undoBefore = page->undoStack()->index();
    const int widthIndex = width->findData(3.0);
    width->setCurrentIndex(widthIndex);
    emit width->activated(widthIndex);
    // 改完线宽画面重建一次，连线要仍是选中的，接着改线型才落到它上面（「线条没有实际应用」）。
    settle();
    const int styleIndex = style->findData(static_cast<int>(Qt::DashLine));
    style->setCurrentIndex(styleIndex);
    emit style->activated(styleIndex);
    settle();
    const arp::canvas::Element *element = nullptr;
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == device) {
            element = &data.elements().at(i);
        }
    }
    const arp::canvas::Wire *wire = nullptr;
    for (int i = 0; i < data.wires().size(); ++i) {
        if (data.wires().at(i).id == wireId) {
            wire = &data.wires().at(i);
        }
    }
    expect(element != nullptr && wire != nullptr && element->style.lineWidth == 3.0 &&
               element->style.lineStyle == Qt::DashLine && wire->lineWidth == 3.0 &&
               wire->lineStyle == Qt::DashLine,
           QStringLiteral("格式工具栏给选中的图元和连线一起设线宽、线型，改完一项连线仍选中"));
    expect(page->undoStack()->index() == undoBefore + 2, QStringLiteral("线宽、线型各一条撤销记录"));
    expect(shot(deviceRect) != deviceBefore, QStringLiteral("线宽、线型画到画面上"));
    page->undoStack()->undo();
    page->undoStack()->undo();
    settle();
    for (int i = 0; i < data.wires().size(); ++i) {
        if (data.wires().at(i).id == wireId) {
            expect(data.wires().at(i).lineWidth == 0.0 && data.wires().at(i).lineStyle == Qt::SolidLine,
                   QStringLiteral("撤销后连线回到缺省线宽、实线"));
        }
    }
    // 文字：粗体和字号。
    const QString text = page->insertShape(QStringLiteral("text"), QPointF(40.0, 40.0));
    page->selectElements(QStringList() << text);
    settle();
    QAction *bold = bar->findChild<QAction *>(QStringLiteral("format.bold"));
    QComboBox *size = bar->findChild<QComboBox *>(QStringLiteral("format.size"));
    if (bold != nullptr && size != nullptr) {
        bold->trigger();
        const int sizeIndex = size->findData(18);
        size->setCurrentIndex(sizeIndex);
        emit size->activated(sizeIndex);
        settle();
        bool ok = false;
        for (int i = 0; i < data.elements().size(); ++i) {
            if (data.elements().at(i).id == text) {
                ok = data.elements().at(i).style.bold && data.elements().at(i).style.fontPointSize == 18;
            }
        }
        expect(ok, QStringLiteral("格式工具栏给文字设粗体和字号"));
    }
    expect(bold != nullptr && size != nullptr, QStringLiteral("格式工具栏有粗体、字号"));
    page->undoStack()->undo();
    page->undoStack()->undo();
    page->undoStack()->undo();
    settle();

    // 字体（「修改字体没有实际应用」）：给设备设一个字体后选一个没设字体的动态元件，下拉框显示界面
    // 字体而不是留着上一个的；再选回那个字体也写进图元。图元里写的读数跟着粗体变。
    QFontComboBox *fonts = bar->findChild<QFontComboBox *>(QStringLiteral("format.font"));
    const QString gauge =
        page->insertSymbol(arp::symbols::SymbolKindStorageSoc, QString(), QPointF(300.0, 300.0));
    settle();
    expect(fonts != nullptr && bold != nullptr && !gauge.isEmpty(),
           QStringLiteral("格式工具栏有字体，画面上放得下储能元件"));
    if (fonts == nullptr || bold == nullptr || gauge.isEmpty()) {
        return;
    }
    page->selectElements(QStringList() << device);
    settle();
    const int other = fonts->currentIndex() == 0 ? 1 : 0;
    fonts->setCurrentIndex(other);
    emit fonts->activated(other);
    settle();
    const QString chosen = fonts->currentFont().family();
    page->selectElements(QStringList() << gauge);
    settle();
    expect(fonts->currentFont().family() != chosen,
           QStringLiteral("选中没设字体的图元，字体框显示界面字体，不留着上一个图元的"));
    fonts->setCurrentIndex(other);
    emit fonts->activated(other);
    settle();
    const QRectF gaugeRect = page->elementRect(gauge);
    const QImage plain = shot(gaugeRect);
    bold->trigger();
    settle();
    const arp::canvas::Element *styled = nullptr;
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == gauge) {
            styled = &data.elements().at(i);
        }
    }
    expect(styled != nullptr && styled->style.fontFamily == chosen && styled->style.bold &&
               styled->nameLabel.fontFamily == chosen,
           QStringLiteral("再选同一个字体也写进图元；字体、粗体写进图元样式和名称标注"));
    expect(shot(gaugeRect) != plain, QStringLiteral("动态元件里写的读数按粗体画"));
    for (int i = 0; i < 4; ++i) {
        page->undoStack()->undo();
    }
    settle();
}

/* 曲线元件（用户 2026-11-17「曲线统计图要能配置曲线数量与 xy 轴分辨率与各线路颜色」「曲线与柱形图
 * 拖动显示效果还是半成品」）：放到画面上是 440×240 的整张图（2026-11-30 按 8 的网格收小）；属性窗第一页「曲线配置」改曲线数量、
 * 各条线的颜色和关联的遥测、坐标轴，确定后写进画面，画面上按新颜色画出曲线。 */
void checkChartConfig(arp::canvas::PicturePage *page) {
    const QString id =
        page->insertSymbol(arp::symbols::SymbolKindRealtimeCurve, QString(), QPointF(900.0, 600.0));
    settle();
    const QRectF placed = page->elementRect(id);
    expect(qAbs(placed.width() - 440.0) < 0.5 && qAbs(placed.height() - 240.0) < 0.5,
           QStringLiteral("实时曲线放到画面上是 440×240 的整张图：%1×%2")
               .arg(placed.width())
               .arg(placed.height()));
    QDialog *dialog = openElementDialog(page, id);
    QSpinBox *count =
        dialog == nullptr ? nullptr : dialog->findChild<QSpinBox *>(QStringLiteral("chart.count"));
    QTableWidget *table = dialog == nullptr
                              ? nullptr
                              : dialog->findChild<QTableWidget *>(QStringLiteral("chart.curves"));
    QDoubleSpinBox *xMax = dialog == nullptr
                               ? nullptr
                               : dialog->findChild<QDoubleSpinBox *>(QStringLiteral("chart.xMax"));
    QDoubleSpinBox *yMax = dialog == nullptr
                               ? nullptr
                               : dialog->findChild<QDoubleSpinBox *>(QStringLiteral("chart.yMax"));
    expect(
        dialog != nullptr && tabTitles(dialog).value(0) == QStringLiteral("曲线配置") &&
            count != nullptr && table != nullptr && xMax != nullptr && yMax != nullptr &&
            table->rowCount() == 1,
        QStringLiteral("实时曲线的属性窗第一页是曲线配置：曲线数量、曲线表、坐标轴，缺省一条曲线"));
    if (dialog == nullptr || count == nullptr || table == nullptr || xMax == nullptr ||
        yMax == nullptr) {
        closeDialog(dialog);
        page->editor()->undoStack()->undo();
        settle();
        return;
    }
    // 曲线表不被压扁（用户 2026-11-19「显示不完整」）：六条曲线全露出来，列不出横向滚动条。
    count->setValue(6);
    settle();
    const int lastRow = table->rowCount() - 1;
    expect(table->rowCount() == 6 &&
               table->rowViewportPosition(lastRow) + table->rowHeight(lastRow) <=
                   table->viewport()->height() &&
               table->horizontalHeader()->length() <= table->viewport()->width() &&
               !table->horizontalScrollBar()->isVisible() &&
               !table->verticalScrollBar()->isVisible(),
           QStringLiteral("曲线表六行和所有列都露出来，表里不滚动：视口 %1×%2，列宽合计 %3，"
                          "第六行底 %4")
               .arg(table->viewport()->width())
               .arg(table->viewport()->height())
               .arg(table->horizontalHeader()->length())
               .arg(table->rowViewportPosition(lastRow) + table->rowHeight(lastRow)));
    bool cellsFit = true;
    for (int row = 0; row < table->rowCount(); ++row) {
        for (int column = 0; column < table->columnCount(); ++column) {
            const QWidget *cell = table->cellWidget(row, column);
            cellsFit = cellsFit && (cell == nullptr ||
                                    (cell->height() >= cell->minimumSizeHint().height() &&
                                     cell->width() >= cell->minimumSizeHint().width()));
        }
    }
    expect(cellsFit, QStringLiteral("曲线表格子里的控件不被压得比最小尺寸还小"));
    count->setValue(3);
    expect(table->rowCount() == 3, QStringLiteral("曲线数量改成 3，曲线表三行"));
    const QColor magenta(200, 30, 160);
    QTimer::singleShot(0, [magenta]() {
        QColorDialog *colors = qobject_cast<QColorDialog *>(QApplication::activeModalWidget());
        if (colors != nullptr) {
            colors->setCurrentColor(magenta);
            colors->accept();
        }
    });
    click(dialog, "chart.curveColor1");
    pickInDialog(dialog, "chart.pick2", QStringLiteral("遥测"), 1);
    xMax->setValue(30.0);
    yMax->setValue(200.0);
    click(dialog, "element.ok");
    const arp::canvas::Element *element = nullptr;
    const arp::canvas::SceneData &data = page->document()->sceneData();
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            element = &data.elements().at(i);
        }
    }
    const arp::canvas::ChartStyle style =
        element != nullptr ? element->chart.style : arp::canvas::ChartStyle();
    expect(element != nullptr &&
               element->chart.kind == arp::canvas::ChartElementKind::RealtimeCurve &&
               style.curves.size() == 3 && style.curves.at(1).color == magenta &&
               style.curves.at(2).signalId == 1 && style.xMax == 30.0 && style.yMax == 200.0,
           QStringLiteral("曲线数量、第二条线的颜色、第三条线的遥测、横轴和纵轴的最大值写进画面"));

    QGraphicsView *view = page->findChild<QGraphicsView *>();
    QImage image(placed.size().toSize(), QImage::Format_ARGB32);
    image.fill(Qt::black);
    QPainter painter(&image);
    view->scene()->render(&painter, QRectF(QPointF(0.0, 0.0), QSizeF(image.size())),
                          page->elementRect(id));
    painter.end();
    int hits = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = QColor::fromRgb(image.pixel(x, y));
            const int diff = qAbs(c.hue() - magenta.hue());
            if (c.saturation() > 120 && c.value() > 120 && qMin(diff, 360 - diff) <= 12) {
                ++hits;
            }
        }
    }
    expect(hits > 40, QStringLiteral("画面上第二条曲线按配置的颜色画：%1 个像素").arg(hits));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    page->editor()->undoStack()->undo();
    page->editor()->undoStack()->undo();
    settle();
}

/* 控件的动态数据连接（用户 2026-11-17，NS3000「动态数据连接」）：类型有不连接、画面跳转、系统量；
 * 系统量的参数是八项；选全站清闪确定后写进画面；换回画面跳转时参数列画面。 */
void checkControlLink(arp::canvas::PicturePage *page) {
    const QString id = page->insertShape(QStringLiteral("button"), QPointF(700.0, 500.0));
    settle();
    QDialog *dialog = openElementDialog(page, id);
    QComboBox *type = dialog == nullptr
                          ? nullptr
                          : dialog->findChild<QComboBox *>(QStringLiteral("control.type"));
    QComboBox *parameter =
        dialog == nullptr ? nullptr
                          : dialog->findChild<QComboBox *>(QStringLiteral("control.parameter"));
    expect(dialog != nullptr && dialog->windowTitle() == QStringLiteral("控件") &&
               type != nullptr && parameter != nullptr && type->count() == 3 &&
               !parameter->isEnabled(),
           QStringLiteral("控件的属性窗有连接类型（三种）和参数，缺省不连接、参数不能选"));
    if (dialog == nullptr || type == nullptr || parameter == nullptr) {
        closeDialog(dialog);
        page->editor()->undoStack()->undo();
        settle();
        return;
    }
    type->setCurrentIndex(type->findText(QStringLiteral("系统量")));
    emit type->activated(type->currentIndex());
    QStringList functions;
    for (int i = 0; i < parameter->count(); ++i) {
        functions << parameter->itemText(i);
    }
    expect(functions == QStringList() << QStringLiteral("系统时间") << QStringLiteral("遥控性质")
                                      << QStringLiteral("全站总复归") << QStringLiteral("事故试音")
                                      << QStringLiteral("报警试音") << QStringLiteral("清音")
                                      << QStringLiteral("画面清闪") << QStringLiteral("全站清闪"),
           QStringLiteral("系统量的参数是八项：") + functions.join(QLatin1Char(' ')));
    parameter->setCurrentIndex(parameter->findText(QStringLiteral("全站清闪")));
    click(dialog, "element.ok");
    const arp::canvas::SceneData &data = page->document()->sceneData();
    const arp::canvas::Element *element = nullptr;
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            element = &data.elements().at(i);
        }
    }
    expect(element != nullptr &&
               arp::canvas::controlLinkOf(*element) == arp::canvas::ControlLink::System &&
               arp::canvas::systemFunctionOf(*element) ==
                   arp::canvas::SystemFunction::StationClearFlash,
           QStringLiteral("选了系统量「全站清闪」写进画面"));
    dialog = openElementDialog(page, id);
    type = dialog == nullptr ? nullptr
                             : dialog->findChild<QComboBox *>(QStringLiteral("control.type"));
    parameter = dialog == nullptr
                    ? nullptr
                    : dialog->findChild<QComboBox *>(QStringLiteral("control.parameter"));
    if (type != nullptr && parameter != nullptr) {
        expect(type->currentText() == QStringLiteral("系统量") &&
                   parameter->currentText() == QStringLiteral("全站清闪"),
               QStringLiteral("再打开属性窗显示系统量「全站清闪」"));
        type->setCurrentIndex(type->findText(QStringLiteral("画面跳转")));
        emit type->activated(type->currentIndex());
        expect(parameter->isEnabled() && parameter->findText(QStringLiteral("全站清闪")) < 0,
               QStringLiteral("换成画面跳转时参数列画面"));
    }
    closeDialog(dialog);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    page->editor()->undoStack()->undo();
    page->editor()->undoStack()->undo();
    settle();
}

/* 变压器接线方式（用户 2026-11-17）：新放的双绕组变压器缺省高压侧 YN、低压侧 Δ；属性窗「设备」组
 * 有高压侧、低压侧接线（三绕组另有中压侧），没有数据关联；改了确定后写进画面。 */
void checkWindings(arp::canvas::PicturePage *page) {
    const QString id =
        page->insertSymbol(arp::symbols::SymbolKindTransformer2, QString(), QPointF(500.0, 700.0));
    const QString three =
        page->insertSymbol(arp::symbols::SymbolKindTransformer3, QString(), QPointF(600.0, 700.0));
    settle();
    const arp::canvas::SceneData &data = page->document()->sceneData();
    const arp::canvas::Element *element = nullptr;
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            element = &data.elements().at(i);
        }
    }
    expect(element != nullptr && element->windingHigh == arp::symbols::WindingYn &&
               element->windingLow == arp::symbols::WindingDelta,
           QStringLiteral("新放的双绕组变压器缺省高压侧 YN、低压侧 Δ"));
    QDialog *dialog = openElementDialog(page, id);
    QComboBox *high = dialog == nullptr
                          ? nullptr
                          : dialog->findChild<QComboBox *>(QStringLiteral("device.windingHigh"));
    QComboBox *low = dialog == nullptr
                         ? nullptr
                         : dialog->findChild<QComboBox *>(QStringLiteral("device.windingLow"));
    expect(dialog != nullptr && high != nullptr && low != nullptr &&
               dialog->findChild<QComboBox *>(QStringLiteral("device.windingMiddle")) == nullptr &&
               dialog->findChild<QGroupBox *>(QStringLiteral("group.link")) == nullptr &&
               high->currentText() == QStringLiteral("星形带中性点 YN") && high->count() == 4,
           QStringLiteral("双绕组变压器的属性窗有高压侧、低压侧接线，没有数据关联"));
    if (dialog != nullptr && high != nullptr && low != nullptr) {
        high->setCurrentIndex(high->findText(QStringLiteral("三角形 Δ")));
        low->setCurrentIndex(low->findText(QStringLiteral("星形 Y")));
        click(dialog, "element.ok");
    }
    element = nullptr;
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            element = &data.elements().at(i);
        }
    }
    expect(element != nullptr && element->windingHigh == arp::symbols::WindingDelta &&
               element->windingLow == arp::symbols::WindingY,
           QStringLiteral("改成 Δ/Y 写进画面"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    dialog = openElementDialog(page, three);
    expect(dialog != nullptr &&
               dialog->findChild<QComboBox *>(QStringLiteral("device.windingMiddle")) != nullptr,
           QStringLiteral("三绕组变压器另有中压侧接线"));
    closeDialog(dialog);
    page->editor()->undoStack()->undo();
    page->editor()->undoStack()->undo();
    page->editor()->undoStack()->undo();
    settle();
}

void checkDialogKinds(arp::canvas::PicturePage *page) {
    struct Kind {
        qint64 graId;
        const char *shape;
        const char *title;
        int tabs;
        // 第一个页签：曲线元件是「曲线配置」，其余是「基本属性」。
        bool chart;
    };
    const Kind kinds[] = {
        {arp::symbols::SymbolKindBusbar, "", "设备", 1, false},
        {arp::symbols::SymbolKindTransformer2, "", "设备", 1, false},
        {arp::symbols::SymbolKindGenerator, "", "设备", 4, false},
        {arp::symbols::SymbolKindSignalLamp, "", "信号灯", 3, false},
        {arp::symbols::SymbolKindAnnunciatorPanel, "", "光字牌", 3, false},
        {arp::symbols::SymbolKindSoftStrap, "", "软压板", 3, false},
        {arp::symbols::SymbolKindHardStrap, "", "硬压板", 3, false},
        {arp::symbols::SymbolKindRemoteLocal, "", "远方就地", 2, false},
        {arp::symbols::SymbolKindNetStatus, "", "网络状态", 2, false},
        {arp::symbols::SymbolKindAnalogDisplay, "", "数值量", 3, false},
        {arp::symbols::SymbolKindRemoteControl, "", "遥控", 1, false},
        {arp::symbols::SymbolKindSetpoint, "", "遥调", 1, false},
        {arp::symbols::SymbolKindRealtimeCurve, "", "实时曲线", 2, true},
        {arp::symbols::SymbolKindHistCurve, "", "历史曲线", 2, true},
        {arp::symbols::SymbolKindStatChart, "", "统计图", 2, true},
        {0, "text", "文字", 1, false},
        {0, "button", "控件", 1, false},
        {0, "image", "图片", 1, false},
        {0, "rect", "矩形", 2, false},
        {0, "line", "直线", 2, false},
        {0, "ellipse", "椭圆", 2, false},
    };
    QStringList wrong;
    int inserted = 0;
    // 图片元件要先选图片文件（插入菜单弹文件框），自检直接给一个临时图片。
    QTemporaryDir pictureDir;
    const QString picturePath = pictureDir.filePath(QStringLiteral("element.png"));
    QImage pictureImage(6, 4, QImage::Format_RGB32);
    pictureImage.fill(QColor(200, 120, 40));
    pictureImage.save(picturePath, "PNG");
    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k) {
        const QPointF at(80.0 + 30.0 * k, 80.0);
        const QString shape = QLatin1String(kinds[k].shape);
        const QString id = kinds[k].graId != 0 ? page->insertSymbol(kinds[k].graId, QString(), at)
                           : shape == QLatin1String("image") ? page->insertImage(picturePath, at)
                                                             : page->insertShape(shape, at);
        settle();
        inserted += id.isEmpty() ? 0 : 1;
        QDialog *dialog = openElementDialog(page, id);
        const QStringList tabs = tabTitles(dialog);
        if (dialog == nullptr || dialog->windowTitle() != QString::fromUtf8(kinds[k].title) ||
            tabs.size() != kinds[k].tabs ||
            tabs.value(0) !=
                (kinds[k].chart ? QStringLiteral("曲线配置") : QStringLiteral("基本属性")) ||
            dialog->windowModality() == Qt::NonModal) {
            wrong << QStringLiteral("%1→%2[%3]")
                         .arg(QString::fromUtf8(kinds[k].title))
                         .arg(dialog == nullptr ? QString() : dialog->windowTitle())
                         .arg(tabs.join(QLatin1Char('/')));
        }
        closeDialog(dialog);
    }
    expect(wrong.isEmpty(), QStringLiteral("每种图元打开自己的属性窗（标题、页签），不对的：") +
                                wrong.join(QStringLiteral("、")));
    for (int i = 0; i < inserted; ++i) {
        page->editor()->undoStack()->undo();
    }
    settle();
}

/* A/B 双网元件（用户 2026-11-17）：属性窗有「双网」组，按装置带出两路遥信和型号（RTUNITINFO 的
 * AYXID、BYXID，型号取装置模板名），也能各自选、清除；遥信拖到元件上先填 A网再填 B网，遥测拒绝。 */
void checkDualNet(StudioApp *app, arp::canvas::PicturePage *page) {
    StudioStore *store = app->store();
    const int unitRow =
        store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), QStringLiteral("1"));
    const RecordRow original =
        unitRow >= 0 ? store->row(QStringLiteral("RTUNITINFO"), unitRow) : RecordRow();
    QString error;
    if (unitRow >= 0) {
        RecordRow wired = original;
        wired[store->columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("AYXID"))] =
            QStringLiteral("2");
        wired[store->columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("BYXID"))] =
            QStringLiteral("3");
        expect(store->updateRow(QStringLiteral("RTUNITINFO"), unitRow, wired, &error),
               QStringLiteral("给 1 号装置填 A、B 网遥信：") + error);
    }
    const QString id =
        page->insertSymbol(arp::symbols::SymbolKindDualNetDevice, QString(), QPointF(800.0, 900.0));
    settle();
    QDialog *dialog = openElementDialog(page, id);
    QComboBox *source = dialog == nullptr
                            ? nullptr
                            : dialog->findChild<QComboBox *>(QStringLiteral("dualNet.source"));
    QLineEdit *model = dialog == nullptr
                           ? nullptr
                           : dialog->findChild<QLineEdit *>(QStringLiteral("dualNet.model"));
    QLineEdit *a =
        dialog == nullptr ? nullptr : dialog->findChild<QLineEdit *>(QStringLiteral("dualNet.a"));
    expect(dialog != nullptr && dialog->windowTitle() == QStringLiteral("双网装置") &&
               source != nullptr && model != nullptr && a != nullptr &&
               source->count() == store->rowCount(QStringLiteral("RTUNITINFO")) + 1 &&
               dialog->findChild<QGroupBox *>(QStringLiteral("group.link")) == nullptr,
           QStringLiteral("双网装置的属性窗有「双网」组，装置清单列全部装置"));
    if (dialog != nullptr && source != nullptr && model != nullptr && a != nullptr) {
        source->setCurrentIndex(1);
        emit source->activated(1);
        expect(a->text() == store->cell(
                                QStringLiteral("RTDIGITAL"),
                                store->findRow(QStringLiteral("RTDIGITAL"),
                                               QStringLiteral("YXSIGNALID"), QStringLiteral("2")),
                                QStringLiteral("YXSIGNALNAME")) &&
                   !model->text().isEmpty(),
               QStringLiteral("按装置带出 A网遥信和型号：") + a->text() + QStringLiteral(" / ") +
                   model->text());
        pickInDialog(dialog, "dualNet.b.pick", QStringLiteral("遥信"), 4);
        click(dialog, "element.ok");
    }
    const arp::canvas::Element *element = elementById(page, id);
    expect(element != nullptr && element->netAYxId == 2 && element->netBYxId == 4 &&
               !element->netModel.isEmpty() && !element->label.isEmpty(),
           QStringLiteral("A网、B网遥信、型号和名称写进画面"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    const QString fresh = page->insertSymbol(arp::symbols::SymbolKindDualNetSwitch, QString(),
                                             QPointF(1100.0, 900.0));
    settle();
    page->dropData(QLatin1String(kSignalMimeType),
                   signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("5")), QPointF(),
                   fresh);
    page->dropData(QLatin1String(kSignalMimeType),
                   signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("6")), QPointF(),
                   fresh);
    const bool refused = !page->dropData(
        QLatin1String(kSignalMimeType),
        signalMimeData(QStringLiteral("RTANALOG"), QStringLiteral("1")), QPointF(), fresh);
    settle();
    element = elementById(page, fresh);
    expect(element != nullptr && element->netAYxId == 5 && element->netBYxId == 6 && refused,
           QStringLiteral("遥信拖到双网元件上先填 A网再填 B网，遥测拒绝"));
    for (int i = 0; i < 5; ++i) {
        page->editor()->undoStack()->undo();
    }
    settle();
    if (unitRow >= 0) {
        store->updateRow(QStringLiteral("RTUNITINFO"), unitRow, original, &error);
    }
}

/* 信号表格（用户 2026-11-23「设置一个表格元件用于遥测 遥信显示 … 按拖动到表格上顺序显示」）：
 * 遥测拖到遥测表格上按拖的次序排进各行；遥信、重复的遥测拒绝；属性窗第一页是表格配置，改行数、
 * 调次序后写进画面，高度按原来的行高跟着变；行排满后再拖拒绝。 */
bool dropSignal(arp::canvas::PicturePage *page, const char *table, const char *key,
                const QString &target) {
    return page->dropData(QLatin1String(kSignalMimeType),
                          signalMimeData(QLatin1String(table), QLatin1String(key)), QPointF(),
                          target);
}

/* 遥测拖到遥测文本框上按测点名给相别色（sld-style 第 7 节，2026-11-30 实机「相序的颜色丢失」）：
 * A 相黄、B 相绿、C 相红，其他量测白；换关联的测点时跟着换；属性窗、格式栏里另设过的颜色保留。 */
void checkAnalogPhaseColor(StudioApp *app, arp::canvas::PicturePage *page) {
    StudioStore *store = app->store();
    QString phased;
    QString plain;
    QString phasedName;
    QString plainName;
    for (int row = 0; row < store->rowCount(QStringLiteral("RTANALOG")); ++row) {
        const QString table = QStringLiteral("RTANALOG");
        const QString name = store->cell(table, row, QStringLiteral("YCSIGNALNAME"));
        const QString id = store->cell(table, row, QStringLiteral("YCSIGNALID"));
        const arp::canvas::MeasurePhase phase = arp::canvas::measurePhaseOf(name);
        if (phased.isEmpty() && phase != arp::canvas::MeasurePhase::None) {
            phased = id;
            phasedName = name;
        } else if (plain.isEmpty() && phase == arp::canvas::MeasurePhase::None) {
            plain = id;
            plainName = name;
        }
    }
    expect(!phased.isEmpty() && !plain.isEmpty(),
           QStringLiteral("示例点表里有带相别的遥测和不带相别的遥测"));
    if (phased.isEmpty() || plain.isEmpty()) {
        return;
    }
    const QString id = page->insertShape(QStringLiteral("analog"), QPointF(300.0, 160.0));
    settle();
    const QByteArray phasedKey = phased.toLatin1();
    const QByteArray plainKey = plain.toLatin1();
    expect(dropSignal(page, "RTANALOG", phasedKey.constData(), id),
           QStringLiteral("遥测拖到遥测文本框上关联"));
    settle();
    const arp::canvas::Element *element = elementById(page, id);
    const QColor phaseColor = arp::canvas::measureTextColor(phasedName);
    expect(element != nullptr && element->style.textColor == phaseColor,
           QStringLiteral("%1 关联后字色是相别色 %2").arg(phasedName, phaseColor.name()));
    dropSignal(page, "RTANALOG", plainKey.constData(), id);
    settle();
    element = elementById(page, id);
    expect(element != nullptr &&
               element->style.textColor == arp::ui::SymbolColors::measureText(),
           QStringLiteral("换成 %1 后字色换成量测白").arg(plainName));
    const QColor custom(0, 160, 255);
    const std::function<int(arp::canvas::SceneData &)> recolor =
        [id, custom](arp::canvas::SceneData &d) -> int {
        arp::canvas::Element *target = d.findElement(id);
        if (target == nullptr) {
            return 0;
        }
        target->style.textColor = custom;
        return 1;
    };
    page->editor()->edit(QStringLiteral("字色"), recolor);
    dropSignal(page, "RTANALOG", phasedKey.constData(), id);
    settle();
    element = elementById(page, id);
    expect(element != nullptr && element->style.textColor == custom,
           QStringLiteral("用户另设的字色换关联时保留"));
    page->editor()->undoStack()->undo();
    settle();
    element = elementById(page, id);
    expect(element != nullptr && element->style.textColor == custom,
           QStringLiteral("撤销一步回到换关联之前"));
    for (int i = 0; i < 4; ++i) {
        page->editor()->undoStack()->undo();
    }
    settle();
}

/* 点表里遥测的描述和单位（RTANALOG.YCSIGNALNAME，SIGUNITNAMEID → STDVALUNIT.VALUNITNAME）。 */
QString analogNameOf(StudioStore *store, qint64 id) {
    const int row = store->findRow(QStringLiteral("RTANALOG"), QStringLiteral("YCSIGNALID"),
                                   QString::number(id));
    return row < 0 ? QString()
                   : store->cell(QStringLiteral("RTANALOG"), row, QStringLiteral("YCSIGNALNAME"));
}

QString analogUnitOf(StudioStore *store, qint64 id) {
    const int row = store->findRow(QStringLiteral("RTANALOG"), QStringLiteral("YCSIGNALID"),
                                   QString::number(id));
    const QString unitId =
        row < 0 ? QString()
                : store->cell(QStringLiteral("RTANALOG"), row, QStringLiteral("SIGUNITNAMEID"));
    const int unitRow = unitId.isEmpty() ? -1
                                         : store->findRow(QStringLiteral("STDVALUNIT"),
                                                          QStringLiteral("VALUNITID"), unitId);
    return unitRow < 0
               ? QString()
               : store->cell(QStringLiteral("STDVALUNIT"), unitRow, QStringLiteral("VALUNITNAME"));
}

/* 拖进表格的遥测带出描述和单位（用户 2026-11-23「信号描述与单位都应该从拖动数据关联时自动填入」）：
 * 量纲表在组态工具的缓存里，拖入时单位按 SIGUNITNAMEID 取出来；描述、单位留空的行属性窗里按点表
 * 填上，画面上也按点表显示。 */
void checkTableAutoFill(StudioApp *app, arp::canvas::PicturePage *page, const QString &id) {
    StudioStore *store = app->store();
    expect(store->rowCount(QStringLiteral("STDVALUNIT")) > 0 && !analogUnitOf(store, 2).isEmpty(),
           QStringLiteral("量纲表在缓存里，示例遥测带量纲"));
    const arp::canvas::Element *element = elementById(page, id);
    bool filled = element != nullptr && element->table.rows.size() == 3;
    QString seen;
    for (int r = 0; filled && r < 3; ++r) {
        const arp::canvas::TableRow &row = element->table.rows.at(r);
        filled = !row.name.isEmpty() && row.name == analogNameOf(store, row.signalId) &&
                 !row.unit.isEmpty() && row.unit == analogUnitOf(store, row.signalId);
        seen += row.name + QLatin1Char('/') + row.unit + QLatin1Char(' ');
    }
    expect(filled, QStringLiteral("拖进表格的遥测带出点表的描述和单位：") + seen);

    // 描述、单位清空的行（老画面）：画面上按点表显示，属性窗里按点表填上。
    page->editor()->edit(QStringLiteral("清空第一行"), [id](arp::canvas::SceneData &d) -> int {
        arp::canvas::Element *target = d.findElement(id);
        if (target == nullptr || target->table.rows.isEmpty()) {
            return 0;
        }
        target->table.rows[0].name.clear();
        target->table.rows[0].unit.clear();
        return 1;
    });
    settle();
    element = elementById(page, id);
    const qint64 blankId = element != nullptr ? element->table.rows.at(0).signalId : 0;
    arp::canvas::WiringScene *scene = page->findChild<arp::canvas::WiringScene *>();
    const arp::canvas::NodeGraphicsItem *node = nullptr;
    const QList<QGraphicsItem *> items =
        scene != nullptr ? scene->items() : QList<QGraphicsItem *>();
    for (int i = 0; i < items.size() && node == nullptr; ++i) {
        const arp::canvas::NodeGraphicsItem *candidate =
            dynamic_cast<const arp::canvas::NodeGraphicsItem *>(items.at(i));
        if (candidate != nullptr && candidate->elementId() == id) {
            node = candidate;
        }
    }
    expect(element != nullptr && element->table.rows.at(0).name.isEmpty() && node != nullptr &&
               node->tableStyle().rows.at(0).name == analogNameOf(store, blankId) &&
               node->tableStyle().rows.at(0).unit ==
                   arp::canvas::displayUnitText(analogUnitOf(store, blankId)),
           QStringLiteral("描述、单位留空的行画面上按点表显示"));
    QDialog *dialog = openElementDialog(page, id);
    QTableWidget *bound =
        dialog != nullptr ? dialog->findChild<QTableWidget *>(QStringLiteral("table.rows")) : nullptr;
    expect(bound != nullptr && bound->rowCount() == 3 && bound->item(0, 0) != nullptr &&
               bound->item(0, 0)->text() == analogNameOf(store, blankId) &&
               bound->item(0, 1)->text() == analogUnitOf(store, blankId),
           QStringLiteral("属性窗里留空的描述、单位按点表填上"));
    closeDialog(dialog);
    page->editor()->undoStack()->undo();
    settle();
}

void checkSignalTable(StudioApp *app, arp::canvas::PicturePage *page) {
    const QString id = page->insertSymbol(arp::symbols::SymbolKindTelemetryTable, QString(),
                                          QPointF(1200.0, 1300.0));
    settle();
    const QRectF placed = page->elementRect(id);
    const char *order[] = {"2", "1", "3"};
    int added = 0;
    for (int i = 0; i < 3; ++i) {
        added += dropSignal(page, "RTANALOG", order[i], id) ? 1 : 0;
    }
    const bool digitalRefused = !dropSignal(page, "RTDIGITAL", "1", id);
    const bool duplicateRefused = !dropSignal(page, "RTANALOG", "2", id);
    settle();
    const arp::canvas::Element *element = elementById(page, id);
    expect(element != nullptr && added == 3 && digitalRefused && duplicateRefused &&
               element->table.rows.size() == 3 && element->table.rows.at(0).signalId == 2 &&
               element->table.rows.at(1).signalId == 1 && element->table.rows.at(2).signalId == 3,
           QStringLiteral("遥测按拖的次序排进遥测表格（2、1、3），遥信和重复的拒绝"));
    checkTableAutoFill(app, page, id);

    QDialog *dialog = openElementDialog(page, id);
    QSpinBox *rows = nullptr;
    QTableWidget *bound = nullptr;
    QTableWidget *columns = nullptr;
    if (dialog != nullptr) {
        rows = dialog->findChild<QSpinBox *>(QStringLiteral("table.rowCount"));
        bound = dialog->findChild<QTableWidget *>(QStringLiteral("table.rows"));
        columns = dialog->findChild<QTableWidget *>(QStringLiteral("table.columns"));
    }
    expect(dialog != nullptr && dialog->windowTitle() == QStringLiteral("遥测表格") &&
               tabTitles(dialog) == (QStringList() << QStringLiteral("表格配置")
                                                   << QStringLiteral("基本属性")) &&
               rows != nullptr && rows->value() == 8 && bound != nullptr &&
               bound->rowCount() == 3 && columns != nullptr && columns->rowCount() == 3,
           QStringLiteral("遥测表格的属性窗第一页是表格配置：行数 8、三列、三个已关联的信号"));
    if (dialog != nullptr && rows != nullptr && bound != nullptr) {
        rows->setValue(3);
        bound->selectRow(2);
        click(dialog, "table.rowUp");
        click(dialog, "table.rowUp");
        click(dialog, "element.ok");
        settle();
    } else {
        closeDialog(dialog);
    }
    element = elementById(page, id);
    const QRectF resized = page->elementRect(id);
    expect(element != nullptr && element->table.rowCount == 3 && element->table.rows.size() == 3 &&
               element->table.rows.at(0).signalId == 3 && element->table.rows.at(1).signalId == 2 &&
               qAbs(resized.height() - qRound(placed.height() / 9.0 * 4.0)) < 1.0 &&
               qAbs(resized.width() - placed.width()) < 0.5,
           QStringLiteral("行数改成 3、第三行移到最前写进画面，高度按行高跟着变：%1→%2")
               .arg(placed.height())
               .arg(resized.height()));
    expect(!dropSignal(page, "RTANALOG", "4", id), QStringLiteral("行排满后再拖进来拒绝"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    for (int i = 0; i < 5; ++i) {
        page->editor()->undoStack()->undo();
    }
    settle();
    expect(elementById(page, id) == nullptr, QStringLiteral("撤销后表格从画面上去掉"));
}

/* 新能源动态元件（用户 2026-11-17）：储能 SOC 新放时显示格式一位小数，属性窗有 SOC 关联（遥测）、
 * 充放电功率和额定功率（用户 2026-12-04，定充放电箭头的快慢），选好后写进画面；风向新放时一位
 * 小数（风速同格式，5.6 m/s 不写成 6）；日照新放时量程 1200，属性窗只有量程；遥信拖上去拒绝。 */
void checkGauges(arp::canvas::PicturePage *page) {
    const QString soc =
        page->insertSymbol(arp::symbols::SymbolKindStorageSoc, QString(), QPointF(800.0, 1100.0));
    const QString sun =
        page->insertSymbol(arp::symbols::SymbolKindIrradiance, QString(), QPointF(1000.0, 1100.0));
    const QString wind = page->insertSymbol(arp::symbols::SymbolKindWindDirection, QString(),
                                            QPointF(1200.0, 1100.0));
    settle();
    const arp::canvas::Element *direction = elementById(page, wind);
    expect(direction != nullptr && direction->style.valueFormat == QStringLiteral("###.#"),
           QStringLiteral("新放的风向一位小数（风速同格式）"));
    const arp::canvas::Element *element = elementById(page, soc);
    const arp::canvas::Element *irradiance = elementById(page, sun);
    expect(element != nullptr && element->style.valueFormat == QStringLiteral("##.#") &&
               irradiance != nullptr && irradiance->fullScale == 1200.0,
           QStringLiteral("新放的储能 SOC 一位小数，日照量程 1200"));
    QDialog *dialog = openElementDialog(page, soc);
    expect(dialog != nullptr && dialog->windowTitle() == QStringLiteral("储能SOC") &&
               groupTitle(dialog, "group.link") == QStringLiteral("SOC关联") &&
               dialog->findChild<QLineEdit *>(QStringLiteral("gauge.aux")) != nullptr &&
               dialog->findChild<QDoubleSpinBox *>(QStringLiteral("gauge.fullScale")) != nullptr,
           QStringLiteral("储能 SOC 的属性窗有 SOC 关联、充放电功率和额定功率"));
    if (dialog != nullptr) {
        pickInDialog(dialog, "link.connect", QStringLiteral("遥测"), 1);
        // 上一个选点窗关掉后要等事件循环删掉，才找得到新开的那个。
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        pickInDialog(dialog, "gauge.aux.pick", QStringLiteral("遥测"), 2);
        click(dialog, "element.ok");
    }
    element = elementById(page, soc);
    const arp::canvas::PointBinding *binding = page->document()->sceneData().bindingForElement(soc);
    expect(element != nullptr && element->auxYcId == 2 && binding != nullptr &&
               binding->signalId == 1 &&
               binding->tableKind == arp::canvas::PointTableKind::RtAnalog,
           QStringLiteral("SOC 关联遥测 1、充放电功率遥测 2 写进画面"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    dialog = openElementDialog(page, sun);
    QDoubleSpinBox *scale =
        dialog == nullptr ? nullptr
                          : dialog->findChild<QDoubleSpinBox *>(QStringLiteral("gauge.fullScale"));
    expect(dialog != nullptr && scale != nullptr && scale->value() == 1200.0 &&
               dialog->findChild<QLineEdit *>(QStringLiteral("gauge.aux")) == nullptr,
           QStringLiteral("日照的属性窗只有量程，是 1200"));
    closeDialog(dialog);
    expect(!page->dropData(QLatin1String(kSignalMimeType),
                           signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("1")),
                           QPointF(), sun),
           QStringLiteral("遥信拖到日照元件上被拒绝"));
    for (int i = 0; i < 4; ++i) {
        page->editor()->undoStack()->undo();
    }
    settle();
}

/* 组合图元（用户 2026-11-17「需要允许自行使用基础图元组合图元」）：画面上选中矩形、文字、直线，
 * 存成模板后出现在「模板」页签（有预览图）；模板内容左上角在原点；拖到画面上三个图形整组放下、
 * 左上角落在放下的位置、一条撤销记录；改名、删除后页签跟着变。 */
void checkComposedTemplates(StudioApp *app, StudioWindow *window, arp::canvas::PicturePage *page) {
    QTabWidget *tabs = window->findChild<QTabWidget *>(QStringLiteral("nav.graphics"));
    QListWidget *list = window->findChild<QListWidget *>(QStringLiteral("templates.list"));
    int templateTab = -1;
    for (int t = 0; tabs != nullptr && t < tabs->count(); ++t) {
        if (tabs->tabText(t) == QStringLiteral("模板")) {
            templateTab = t;
        }
    }
    expect(templateTab >= 0 && list != nullptr && tabs->widget(templateTab)->isAncestorOf(list),
           QStringLiteral("图形组态有「模板」页签"));
    if (list == nullptr) {
        return;
    }
    const int before = list->count();
    const QStringList ids = QStringList()
                            << page->insertShape(QStringLiteral("rect"), QPointF(200.0, 220.0))
                            << page->insertShape(QStringLiteral("text"), QPointF(240.0, 230.0))
                            << page->insertShape(QStringLiteral("line"), QPointF(200.0, 280.0));
    settle();
    page->selectElements(ids);
    const qint64 graId = page->saveSelectionAsTemplate(QStringLiteral("合成模板"));
    settle();
    arp::canvas::TemplateRepository *repository =
        arp::canvas::TemplateRepository::of(app->context());
    const arp::canvas::TemplateEntry entry = repository->entry(graId);
    arp::canvas::SceneClip clip;
    QString error;
    const bool loaded = arp::canvas::TemplateRepository::clipOf(entry, &clip, &error);
    qreal left = 1e9;
    qreal top = 1e9;
    for (int i = 0; i < clip.elements.size(); ++i) {
        left = qMin(left, clip.elements.at(i).x);
        top = qMin(top, clip.elements.at(i).y);
    }
    expect(graId >= arp::canvas::TemplateRepository::kFirstGraId && loaded &&
               clip.elements.size() == 3 && left == 0.0 && top == 0.0,
           QStringLiteral("选中的三个图形存成模板，左上角在原点：") + error);
    expect(list->count() == before + 1 &&
               list->item(list->count() - 1)->text() == QStringLiteral("合成模板"),
           QStringLiteral("模板出现在「模板」页签"));
    if (list->count() == before + 1) {
        const QImage icon =
            list->item(list->count() - 1)->icon().pixmap(list->iconSize()).toImage();
        int lit = 0;
        for (int y = 0; y < icon.height(); ++y) {
            for (int x = 0; x < icon.width(); ++x) {
                lit += QColor::fromRgb(icon.pixel(x, y)).value() > 80 ? 1 : 0;
            }
        }
        expect(lit > 20, QStringLiteral("模板页签里有预览图：%1 个亮像素").arg(lit));
    }

    const int elements = elementCount(page);
    const int undoAt = page->editor()->undoStack()->index();
    expect(page->dropData(QLatin1String(arp::studio::kTemplateMimeType), QByteArray::number(graId),
                          QPointF(600.0, 620.0), QString()),
           QStringLiteral("模板拖到画面上放得下"));
    settle();
    const arp::canvas::SceneData &data = page->document()->sceneData();
    QSet<QString> groups;
    qreal placedLeft = 1e9;
    qreal placedTop = 1e9;
    for (int i = elements; i < data.elements().size(); ++i) {
        groups.insert(data.elements().at(i).groupId);
        placedLeft = qMin(placedLeft, data.elements().at(i).x);
        placedTop = qMin(placedTop, data.elements().at(i).y);
    }
    expect(elementCount(page) == elements + 3 && groups.size() == 1 &&
               !groups.values().first().isEmpty() && qAbs(placedLeft - 600.0) <= 20.0 &&
               qAbs(placedTop - 620.0) <= 20.0 &&
               page->editor()->undoStack()->index() == undoAt + 1,
           QStringLiteral("模板放下三个图形，编成一组，左上角在放下的位置，一条撤销记录"));
    page->editor()->undoStack()->undo();
    settle();
    expect(elementCount(page) == elements, QStringLiteral("撤销一次整组拿掉"));

    expect(repository->rename(graId, QStringLiteral("合成模板二"), &error) &&
               list->item(list->count() - 1)->text() == QStringLiteral("合成模板二"),
           QStringLiteral("模板改名后页签跟着变"));
    expect(repository->remove(graId, &error) && list->count() == before,
           QStringLiteral("删除模板后页签里没了"));
    for (int i = 0; i < 3; ++i) {
        page->editor()->undoStack()->undo();
    }
    settle();
}

/* 编辑器快捷键（用户 2026-11-17）：画面页挂的快捷键互不重复，也不和主窗口的（保存、撤销、剪切、
 * 复制、粘贴、删除、全选）重；提示里带上按键，「快捷键一览」列得到。真按 Ctrl+D 复制一份、Ctrl+G
 * 组合；Ctrl+方向键挪 1 像素；Esc 取消选择；按住空格拖得动画布。 */
void checkShortcuts(StudioWindow *window, arp::canvas::PicturePage *page) {
    const QList<QAction *> actions = page->shortcutActions();
    QSet<QString> seen;
    QStringList clashes;
    const QKeySequence::StandardKey reserved[] = {
        QKeySequence::Save, QKeySequence::Undo,  QKeySequence::Redo,   QKeySequence::Cut,
        QKeySequence::Copy, QKeySequence::Paste, QKeySequence::Delete, QKeySequence::SelectAll};
    for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); ++i) {
        seen.insert(QKeySequence(reserved[i]).toString(QKeySequence::PortableText));
    }
    bool tips = true;
    for (int i = 0; i < actions.size(); ++i) {
        const QString key = actions.at(i)->shortcut().toString(QKeySequence::PortableText);
        if (key.isEmpty() || seen.contains(key)) {
            clashes << actions.at(i)->text() + QLatin1Char('=') + key;
        }
        seen.insert(key);
        tips = tips &&
               actions.at(i)->toolTip().contains(
                   actions.at(i)->shortcut().toString(QKeySequence::NativeText)) &&
               actions.at(i)->shortcutContext() == Qt::WidgetWithChildrenShortcut;
    }
    expect(
        actions.size() >= 18 && clashes.isEmpty(),
        QStringLiteral("画面页挂了 %1 个快捷键，互不重复、不和主窗口的重：").arg(actions.size()) +
            clashes.join(QStringLiteral("、")));
    expect(tips, QStringLiteral("挂了快捷键的动作提示里带按键，只在画面页起作用"));
    const QStringList rows = page->shortcutRows();
    expect(rows.contains(QStringLiteral("复制一份\t") +
                         QKeySequence(Qt::CTRL + Qt::Key_D).toString(QKeySequence::NativeText)) &&
               rows.contains(QStringLiteral("拖动画布\t按住空格拖动，或中键拖动")),
           QStringLiteral("快捷键一览列出画面页的快捷键和画布上的键盘鼠标操作"));

    QGraphicsView *view = page->findChild<QGraphicsView *>(QStringLiteral("picture.view"));
    const QString rect = page->insertShape(QStringLiteral("rect"), QPointF(300.0, 340.0));
    settle();
    if (view == nullptr || rect.isEmpty()) {
        expect(false, QStringLiteral("快捷键自检：画布或矩形没有"));
        return;
    }
    window->activateWindow();
    QApplication::setActiveWindow(window);
    view->setFocus(Qt::OtherFocusReason);
    page->selectElements(QStringList() << rect);
    settle();
    const int before = elementCount(page);
    const auto press = [view](int key, Qt::KeyboardModifiers modifiers) {
        // 和真按键一样先走快捷键分派（QTest 的做法），没被快捷键吃掉才交给画布。
        if (::qt_sendShortcutOverrideEvent(view, 0, key, modifiers, QString(), false, 1)) {
            return;
        }
        QKeyEvent down(QEvent::KeyPress, key, modifiers);
        QApplication::sendEvent(view, &down);
        QKeyEvent up(QEvent::KeyRelease, key, modifiers);
        QApplication::sendEvent(view, &up);
    };
    press(Qt::Key_D, Qt::ControlModifier);
    settle();
    expect(elementCount(page) == before + 1, QStringLiteral("Ctrl+D 复制一份"));
    page->selectElements(QStringList()
                         << rect << page->document()->sceneData().elements().last().id);
    press(Qt::Key_G, Qt::ControlModifier);
    settle();
    const arp::canvas::Element *first = elementById(page, rect);
    expect(first != nullptr && !first->groupId.isEmpty(), QStringLiteral("Ctrl+G 组合"));
    page->selectElements(QStringList() << rect);
    const qreal x = first != nullptr ? first->x : 0.0;
    press(Qt::Key_Right, Qt::ControlModifier);
    settle();
    first = elementById(page, rect);
    expect(first != nullptr && qAbs(first->x - x - 1.0) < 0.01,
           QStringLiteral("Ctrl+右方向键挪 1 像素"));
    press(Qt::Key_Escape, Qt::NoModifier);
    settle();
    expect(view->scene()->selectedItems().isEmpty(), QStringLiteral("Esc 取消选择"));

    const QTransform zoom = view->transform();
    // 按用户的方式放大（「放大」7 次，约 4.8 倍）：直接设变换的话，用户还没缩放过的视图在尺寸
    // 一变时会重新适合窗口（Windows 上自检途中会来尺寸变化），放大就没了。
    QAction *zoomIn = nullptr;
    const QList<QAction *> pageActions = page->findChildren<QAction *>();
    for (int i = 0; i < pageActions.size(); ++i) {
        if (pageActions.at(i)->text() == QStringLiteral("放大")) {
            zoomIn = pageActions.at(i);
        }
    }
    expect(zoomIn != nullptr, QStringLiteral("画面菜单有放大"));
    for (int i = 0; zoomIn != nullptr && i < 7; ++i) {
        zoomIn->trigger();
    }
    settle();
    // 放大后视图停在哪里随平台不同（Windows 上停在最左边，再往右拖就滚不动），先滚到中间。
    QScrollBar *bar = view->horizontalScrollBar();
    bar->setValue((bar->minimum() + bar->maximum()) / 2);
    const int scroll = bar->value();
    expect(bar->maximum() - bar->minimum() > 120, QStringLiteral("放大后画布能横向滚动"));
    QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
    QApplication::sendEvent(view, &space);
    const QPoint from = view->viewport()->rect().center();
    QMouseEvent down(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton,
                     Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &down);
    QMouseEvent move(QEvent::MouseMove, from + QPoint(60, 0), Qt::NoButton, Qt::LeftButton,
                     Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &move);
    QMouseEvent up(QEvent::MouseButtonRelease, from + QPoint(60, 0), Qt::LeftButton, Qt::NoButton,
                   Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &up);
    QKeyEvent spaceUp(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier);
    QApplication::sendEvent(view, &spaceUp);
    expect(view->horizontalScrollBar()->value() == scroll - 60,
           QStringLiteral("按住空格拖动画布：滚动 %1 → %2")
               .arg(scroll)
               .arg(view->horizontalScrollBar()->value()));
    view->setTransform(zoom);
    for (int i = 0; i < 4; ++i) {
        page->editor()->undoStack()->undo();
    }
    settle();
}


}  // namespace

void checkElementDialog(StudioApp *app, StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    expect(page != nullptr, QStringLiteral("打开画面检查图元属性窗"));
    if (page == nullptr) {
        return;
    }
    settle();
    expect(noRightDock(window), QStringLiteral("右侧栏不显示图元属性，画布占满"));
    checkDeviceDialog(app, window, page);
    checkAnalogDialog(app, window, page);
    checkAnalogPhaseColor(app, page);
    checkDialogKinds(page);
    checkChartConfig(page);
    checkControlLink(page);
    checkWindings(page);
    checkDualNet(app, page);
    checkGauges(page);
    checkSignalTable(app, page);
    checkComposedTemplates(app, window, page);
    checkShortcuts(window, page);
    checkBulkDelete(page);
    checkLineAttach(page);
    checkFormatBar(window, page);
    checkCanvasMenu(page);
    window->editAction(EditAction::SelectAll)->trigger();
    settle();
}


}  // namespace check_detail
}  // namespace studio
}  // namespace arp
