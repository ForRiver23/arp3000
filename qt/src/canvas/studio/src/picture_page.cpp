#include "arp/canvas/picture_page.h"

#include "arp/canvas/chart_data_service.h"
#include "arp/canvas/chart_style.h"
#include "arp/canvas/template_repository.h"
#include "arp/canvas/line_attach.h"
#include "arp/canvas/measure_color.h"
#include "arp/canvas/name_label_item.h"
#include "arp/canvas/scene_association.h"
#include "arp/canvas/scene_editor.h"
#include "arp/canvas/table_style.h"
#include "arp/studio/drag_mime.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/symbols/symbol_renderer.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/tool_bar.h"
#include "arp/ui/widgets.h"
#include "color_button.h"
#include "style_fields.h"
#include "editor_scene.h"
#include "format_bar.h"
#include "editor_view.h"
#include "element_dialog.h"
#include "label_dialog.h"
#include "panel_dialog.h"
#include "picture_panels.h"
#include "arp/canvas/picture_repository.h"
#include "store_point_catalog.h"

#include <QAction>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeySequence>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScreen>
#include <QSet>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <QToolBar>
#include <QUndoStack>
#include <QVBoxLayout>
#include <QWindow>

namespace arp {
namespace canvas {

using arp::ui::IconKind;
using arp::ui::Icons;

namespace {

/* 插入的图片按原大放，长或宽超过这么多场景单位时按比例缩小。 */
const qreal kMaxImageSide = 600.0;

QString trPage(const char *text) {
    return QCoreApplication::translate("arp::canvas::PicturePage", text);
}

bool isTableElement(const SceneData &data, const QString &id) {
    const Element *element = data.findElement(id);
    return element != nullptr && isSignalTable(element->graId);
}

bool isDualNetElement(const SceneData &data, const QString &id) {
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            return symbols::SymbolRenderer::isDualNet(
                static_cast<symbols::SymbolKind>(data.elements().at(i).graId));
        }
    }
    return false;
}

/* 新放图元的缺省。变压器各侧的接线方式按 SymbolRenderer::defaultWindings（样例画面同一份），
 * 属性窗里可改。 */
void applyKindDefaults(Element *element) {
    int windings[3];
    symbols::SymbolRenderer::defaultWindings(static_cast<symbols::SymbolKind>(element->graId),
                                             windings);
    if (windings[0] != symbols::WindingNone) {
        element->windingHigh = windings[0];
        element->windingMiddle = windings[1];
        element->windingLow = windings[2];
    }
    switch (element->graId) {
        // 动态监视元件（2026-11-29）：潮流两位小数；表盘、棒图量程缺省 100；档位写整数。
        case symbols::SymbolKindPowerFlow:
            element->style.valueFormat = QStringLiteral("##.##");
            break;
        case symbols::SymbolKindDialGauge:
        case symbols::SymbolKindBarGauge:
            element->style.valueFormat = QStringLiteral("##.#");
            element->fullScale = 100.0;
            break;
        case symbols::SymbolKindTapChanger:
            element->style.valueFormat = QStringLiteral("##");
            break;
        // 新能源动态元件的显示格式和量程缺省（用户 2026-11-17）：SOC 一位小数，风向整数度，
        // 辐照度整数、量程 1200 W/m²。
        case symbols::SymbolKindStorageSoc:
            element->style.valueFormat = QStringLiteral("##.#");
            break;
        case symbols::SymbolKindWindDirection:
            // 风向和风速共用这一个显示格式：带一位小数，风速 5.6 m/s 不写成 6。
            element->style.valueFormat = QStringLiteral("###.#");
            break;
        case symbols::SymbolKindIrradiance:
            element->style.valueFormat = QStringLiteral("####");
            element->fullScale = 1200.0;
            break;
        // 遥测表格的实时值缺省两位小数（用户 2026-11-23），属性窗里可改。
        case symbols::SymbolKindTelemetryTable:
            element->style.valueFormat = QStringLiteral("##.##");
            break;
        default:
            break;
    }
}

/* 图元库的缺省尺寸按 1920×1000 的画面定（1080p 屏幕去掉任务栏，运行主接线图实际占的区域；
 * 1920×1080 的画面同样是 1 倍）。画面属性里配了长、宽时，新放的图元按画面相对这个基准的
 * 比例放大或缩小（取长、宽两个比例里小的那个，图元不变形）；只配了一边按那一边；都没配为 1。
 * 按 0.05 取整，限在 0.5～4 倍（用户 2026-11-23「元件要按背景配置尺寸自动优化显示尺寸」）。 */
qreal pictureSymbolScale(const PictureProps &props) {
    const qreal kBaseWidth = 1920.0;
    const qreal kBaseHeight = 1000.0;
    qreal factor = 1.0;
    if (props.width > 0.0 && props.height > 0.0) {
        factor = qMin(props.width / kBaseWidth, props.height / kBaseHeight);
    } else if (props.width > 0.0) {
        factor = props.width / kBaseWidth;
    } else if (props.height > 0.0) {
        factor = props.height / kBaseHeight;
    }
    factor = qBound<qreal>(0.5, factor, 4.0);
    return qRound(factor * 20.0) / 20.0;
}

/* 按画面比例给新放的图元定宽高（宽高为 0 时运行画面和编辑画面都取图元库尺寸，不缩放）。 */
void applyPictureScale(Element *element, const symbols::SymbolKindInfo &info, qreal factor) {
    if (qFuzzyCompare(factor, 1.0) || info.kind == symbols::SymbolKindNone) {
        return;
    }
    QSizeF body = info.size;
    if (element->length > 0.0 && body.width() >= 2.0 * body.height()) {
        body.setWidth(element->length);
    }
    element->width = qRound(body.width() * factor);
    element->height = qRound(body.height() * factor);
}

/* 从图元库放上来时带图元名的：母线、断路器、隔离开关（含手车、横向）和新能源；其余空着。 */
bool carriesDefaultName(qint64 graId) {
    const symbols::SymbolKind base = symbols::SymbolKindTable::baseKind(graId);
    if (base == symbols::SymbolKindBusbar || base == symbols::SymbolKindBreaker ||
        base == symbols::SymbolKindDisconnector || base == symbols::SymbolKindHandcart ||
        base == symbols::SymbolKindLoadSwitch) {
        return true;
    }
    return symbols::SymbolKindTable::info(static_cast<symbols::SymbolKind>(graId)).grpId == symbols::kGrpNewEnergy;
}

/* 拖信号上去时描述跟着写成信号名的图元（scene_association.h 的 takesSignalDescription）。 */
bool elementTakesDescription(const SceneData &data, const QString &elementId) {
    const Element *element = data.findElement(elementId);
    return element != nullptr && takesSignalDescription(element->graId);
}

/* 右键「文字样式…」：字体、字号、粗体、斜体、下划线、文字颜色，确定后返回 true。 */
bool pickTextStyle(QWidget *parent, QFont *font, QColor *color) {
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("picture.textStyleDialog"));
    dialog.setWindowTitle(trPage("文字样式"));
    // 行名、控件同「设置文字」「文字属性」（style_fields.h）；颜色不选就不改选中图元原来的颜色。
    QFormLayout *form = new QFormLayout;
    TextStyleOptions options;
    options.noColor = trPage("不改颜色");
    const TextStyleFields fields = addTextStyleRows(form, &dialog, options);
    fields.size->setValue(10);
    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(trPage("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(trPage("取消"));
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QVBoxLayout *root = new QVBoxLayout(&dialog);
    root->addLayout(form);
    root->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    *font = fields.family->currentFont();
    font->setPointSize(fields.size->value());
    font->setBold(fields.bold->isChecked());
    font->setItalic(fields.italic->isChecked());
    font->setUnderline(fields.underline->isChecked());
    *color = fields.color->color();
    return true;
}

QString moduleName() {
    return trPage("图形组态");
}

/* 剪贴板在各画面页之间共用：复制的图元可以粘到另一幅画面上，绑点随之带过去。 */
SceneClip &clipboard() {
    static SceneClip clip;
    return clip;
}

/* 在空白处放下信号时生成的图元：遥测是数值框，遥信是状态灯（docs/ui/studio-frame.md 第 4.2 节）。 */
qint64 defaultSymbolFor(PointTableKind kind) {
    switch (kind) {
    case PointTableKind::RtDigital:
        return symbols::SymbolKindSignalLamp;
    case PointTableKind::RtControl:
        return symbols::SymbolKindRemoteControl;
    case PointTableKind::ArpSet:
        return symbols::SymbolKindSetpoint;
    default:
        return symbols::SymbolKindAnalogDisplay;
    }
}

QString problemText(AssociationProblem problem) {
    switch (problem) {
    case AssociationProblem::Unbound:
        return trPage("图元没有关联");
    case AssociationProblem::PointMissing:
        return trPage("关联的点在点表里不存在");
    case AssociationProblem::PointSharedBySwitches:
        return trPage("同一个点被多个开关图元关联");
    case AssociationProblem::ControlSignalBayMismatch:
        return trPage("遥控关联与遥信关联不在同一个间隔");
    case AssociationProblem::VoltageConflict:
        return trPage("电压等级不一致");
    }
    return QString();
}

}  // namespace

PicturePage::PicturePage(qint64 picId, arp::studio::StudioContext *context, QWidget *parent)
    : ConfigPage(parent),
      m_picId(picId),
      m_context(context),
      m_repository(PictureRepository::of(context)),
      m_loaded(false),
      m_editor(nullptr),
      m_catalog(new StorePointCatalog(context->store())),
      m_scene(nullptr),
      m_view(nullptr),
      m_formatBar(nullptr),
      m_cursorKnown(false),
      m_voltagesChecked(false),
      m_hasDecisionClip(false),
      m_suppressSelectionRefresh(false) {
    setObjectName(QStringLiteral("page.picture"));
    QString error;
    m_loaded = m_repository->load(picId, &m_document, &error);
    if (!m_loaded) {
        context->report(arp::studio::MessageLevel::Error, moduleName(), error);
    }
    m_editor = new SceneEditor(&m_document.sceneData(), this);
    m_editor->setGridStep(m_document.sceneData().props().gridStep);
    // 每次修改后吸附在端子上的线跟到端子上，再按接线重新识别「自动」图元的电压等级，结果与修改
    // 同在一条撤销记录里。
    m_equipVoltages = m_catalog->equipVoltages();
    m_editor->setAfterEdit([this](SceneData &d) -> int {
        const int followed = followLineAttachments(d).size();
        return followed + applyInferredVoltages(d, m_equipVoltages);
    });
    m_scene = new EditorScene(&m_document, m_editor, this);
    m_view = new EditorView(m_scene, this);
    m_hRuler = new RulerBar(Qt::Horizontal, m_view, this);
    m_vRuler = new RulerBar(Qt::Vertical, m_view, this);

    QGridLayout *grid = new QGridLayout(this);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(0);
    grid->addWidget(m_hRuler, 0, 1);
    grid->addWidget(m_vRuler, 1, 0);
    grid->addWidget(m_view, 1, 1);
    grid->setRowStretch(1, 1);
    grid->setColumnStretch(1, 1);

    buildPanels();
    buildActions();
    // 格式工具栏：图层、字体、颜色、线型、线宽，对选中的对象批量生效（format_bar.h）。
    m_formatBar = new FormatBar(m_editor, m_scene, this);
    m_formatBar->hide();

    connect(m_editor, &SceneEditor::changed, this, &PicturePage::onEditorChanged, Qt::QueuedConnection);
    connect(m_editor->undoStack(), &QUndoStack::cleanChanged, this,
            [this](bool clean) { emit modifiedChanged(!clean); });
    // 库里设备的电压等级改了（或重新接库），按新的电压重新识别。
    connect(context->store(), &arp::studio::StudioStore::changed, this, [this]() {
        refreshVoltages();
        refreshPointNames();
    });
    refreshPointNames();
    connect(m_scene, &EditorScene::selectionIdsChanged, this, &PicturePage::onSelectionChanged);
    connect(m_scene, &EditorScene::contextMenuRequested, this, &PicturePage::onContextMenu);
    connect(m_scene, &EditorScene::elementDoubleClicked, this,
            [this](const QString &id) { showElementProperties(id); });
    connect(m_scene, &EditorScene::backgroundDoubleClicked, this, &PicturePage::showPictureProperties);
    connect(m_scene, &EditorScene::nameLabelDoubleClicked, this,
            [this](const QString &id) { showLabelProperties(id); });
    connect(m_scene, &EditorScene::cursorMoved, this, &PicturePage::onCursorMoved);
    connect(m_view, &EditorView::nudgeRequested, this, &PicturePage::onNudge);
    connect(m_view, &EditorView::moveRequested, this, [this](qreal dx, qreal dy) {
        if (isEditable() && !m_previewPanel->isActive()) {
            m_editor->move(m_scene->selectedIds(), dx, dy);
        }
    });
    connect(m_view, &EditorView::dropped, this,
            [this](const QString &type, const QByteArray &data, const QPointF &pos, const QString &target) {
                dropData(type, data, pos, target);
            });
    connect(m_view, &EditorView::zoomChanged, this, [this](qreal) {
        m_hRuler->update();
        m_vRuler->update();
        emit statusHintChanged();
    });
    connect(m_view, &EditorView::viewportMoved, this, [this]() {
        m_hRuler->update();
        m_vRuler->update();
    });
}

/* 场景作为子对象析构时逐个删图元，删到选中的图元会发选择变化；撤销栈析构时清空命令会发
 * cleanChanged。先断开，免得回调到已经拆掉的弹出窗和点表目录，或经本页转发 modifiedChanged。 */
PicturePage::~PicturePage() {
    disconnect(m_scene, nullptr, this, nullptr);
    disconnect(m_editor->undoStack(), nullptr, this, nullptr);
    disconnect(m_editor, nullptr, this, nullptr);
    delete m_elementDialog.data();
    delete m_labelDialog.data();
    delete m_layerDialog;
    delete m_propsDialog;
    delete m_previewDialog;
    delete m_catalog;
}

/* 画面页不占右侧属性栏：画面属性、图层、运行预览各是一个弹出窗，图元属性窗双击时现建。 */
void PicturePage::buildPanels() {
    m_propsDialog = new PicturePropsDialog(m_editor, m_scene, this);

    m_layerPanel = new LayerPanel(m_editor, m_scene, nullptr);
    m_layerDialog = new PanelDialog(m_layerPanel, 48, 24, this);
    m_layerDialog->setObjectName(QStringLiteral("picture.layerDialog"));
    m_layerDialog->setWindowTitle(trPage("图层"));

    m_previewPanel = new PreviewPanel(&m_document, m_scene, m_catalog, nullptr);
    m_previewDialog = new PanelDialog(m_previewPanel, 72, 28, this);
    m_previewDialog->setObjectName(QStringLiteral("picture.previewDialog"));
    m_previewDialog->setWindowTitle(trPage("运行预览"));
}

void PicturePage::showPictureProperties() {
    m_propsDialog->present(isEditable() && !m_previewPanel->isActive());
}

bool PicturePage::importPictureBackground(const QString &path) {
    return m_propsDialog->panel()->importBackground(path);
}

void PicturePage::showLayers() {
    m_layerPanel->refresh();
    m_layerDialog->present();
}

QRectF PicturePage::elementRect(const QString &elementId) const {
    return m_scene->elementRect(elementId);
}

/* 每次双击现建一个属性窗（种类不同，页签和分组不同），模态打开，关掉就删。 */
bool PicturePage::showElementProperties(const QString &elementId) {
    bool found = false;
    for (int i = 0; i < m_document.sceneData().elements().size() && !found; ++i) {
        found = m_document.sceneData().elements().at(i).id == elementId;
    }
    if (!found) {
        return false;
    }
    m_scene->selectIds(QStringList() << elementId);
    delete m_elementDialog.data();
    m_elementDialog = new ElementDialog(m_editor, m_scene, m_catalog, m_context, elementId,
                                        isEditable() && !m_previewPanel->isActive(), this);
    m_elementDialog->setAttribute(Qt::WA_DeleteOnClose, true);
    m_elementDialog->open();
    return true;
}

bool PicturePage::showLabelProperties(const QString &elementId) {
    bool found = false;
    for (int i = 0; i < m_document.sceneData().elements().size() && !found; ++i) {
        found = m_document.sceneData().elements().at(i).id == elementId;
    }
    if (!found) {
        return false;
    }
    QPointF offset;
    const NameLabelItem *label = m_scene->nameLabelOf(elementId);
    if (label != nullptr && label->node() != nullptr) {
        offset = label->pos() - label->node()->pos();
    }
    delete m_labelDialog.data();
    m_labelDialog = new LabelDialog(m_editor, elementId, offset,
                                    isEditable() && !m_previewPanel->isActive(), this);
    m_labelDialog->setAttribute(Qt::WA_DeleteOnClose, true);
    m_labelDialog->open();
    return true;
}

QAction *PicturePage::addArrange(QMenu *menu, QToolBar *bar, const QString &text, const std::function<void()> &run) {
    QAction *action = menu->addAction(text);
    connect(action, &QAction::triggered, this, [run]() { run(); });
    if (bar != nullptr) {
        bar->addAction(action);
    }
    m_editActions.append(action);
    return action;
}

void PicturePage::buildActions() {
    m_arrangeBar =
        new arp::ui::ToolBar(trPage("排列"), QStringLiteral("toolbar.pictureArrange"), this);
    m_viewBar =
        new arp::ui::ToolBar(trPage("画面视图"), QStringLiteral("toolbar.pictureView"), this);
    // 页工具条由外框挂上时再显示，没挂上时不露在页面里。
    m_drawBar =
        new arp::ui::ToolBar(trPage("绘图"), QStringLiteral("toolbar.pictureDraw"), this);
    m_arrangeBar->hide();
    m_viewBar->hide();
    m_drawBar->hide();
    m_insertMenu = new QMenu(trPage("插入"), this);
    m_arrangeMenu = new QMenu(trPage("排列"), this);
    m_viewMenu = new QMenu(trPage("画面"), this);

    // 插入菜单和绘图工具条用同一组动作（用户 2026-11-17 的 NS3000 工具栏截图；「文字」就是纯文本控件）。
    const struct {
        const char *shape;
        const char *text;
        IconKind icon;
    } shapes[] = {{"line", "直线", IconKind::ShapeLine},
                  {"polyline", "折线", IconKind::ShapePolyline},
                  {"rect", "矩形", IconKind::ShapeRect},
                  {"roundrect", "圆角矩形", IconKind::ShapeRoundRect},
                  {"ellipse", "椭圆", IconKind::ShapeEllipse},
                  {"arc", "圆弧", IconKind::ShapeArc},
                  {"polygon", "多边形", IconKind::ShapePolygon},
                  {"text", "文字", IconKind::ShapeText},
                  {"image", "图片", IconKind::ShapeImage},
                  {"button", "控件（画面跳转、系统功能）", IconKind::ShapeButton},
                  {"analog", "遥测文本框", IconKind::ShapeValue}};
    for (size_t i = 0; i < sizeof(shapes) / sizeof(shapes[0]); ++i) {
        const QString shape = QLatin1String(shapes[i].shape);
        QAction *action = m_insertMenu->addAction(trPage(shapes[i].text));
        action->setObjectName(QStringLiteral("insert.") + shape);
        Icons::attach(action, shapes[i].icon);
        m_drawBar->addAction(action);
        connect(action, &QAction::triggered, this, [this, shape]() { insertShape(shape, insertPoint()); });
        m_editActions.append(action);
    }

    QMenu *alignMenu = m_arrangeMenu->addMenu(trPage("对齐"));
    const struct {
        const char *text;
        AlignMode mode;
        IconKind icon;
    } aligns[] = {{"左对齐", AlignMode::Left, IconKind::AlignLeft},
                  {"右对齐", AlignMode::Right, IconKind::AlignRight},
                  {"上对齐", AlignMode::Top, IconKind::AlignTop},
                  {"下对齐", AlignMode::Bottom, IconKind::AlignBottom},
                  {"水平居中", AlignMode::HorizontalCenter, IconKind::AlignHorizontalCenter},
                  {"垂直居中", AlignMode::VerticalCenter, IconKind::AlignVerticalCenter}};
    for (size_t i = 0; i < sizeof(aligns) / sizeof(aligns[0]); ++i) {
        const AlignMode mode = aligns[i].mode;
        QAction *action =
            addArrange(alignMenu, m_arrangeBar, trPage(aligns[i].text),
                       [this, mode]() { m_editor->align(m_scene->selectedIds(), mode); });
        Icons::attach(action, aligns[i].icon);
    }
    m_arrangeBar->addSeparator();
    QMenu *spreadMenu = m_arrangeMenu->addMenu(trPage("分布与尺寸"));
    Icons::attach(addArrange(spreadMenu, m_arrangeBar, trPage("水平等距"),
                             [this]() { m_editor->distribute(m_scene->selectedIds(), true); }),
                  IconKind::DistributeHorizontal);
    Icons::attach(addArrange(spreadMenu, m_arrangeBar, trPage("垂直等距"),
                             [this]() { m_editor->distribute(m_scene->selectedIds(), false); }),
                  IconKind::DistributeVertical);
    addArrange(spreadMenu, nullptr, trPage("等宽"), [this]() { m_editor->equalSize(m_scene->selectedIds(), true); });
    addArrange(spreadMenu, nullptr, trPage("等高"), [this]() { m_editor->equalSize(m_scene->selectedIds(), false); });
    QMenu *orderMenu = m_arrangeMenu->addMenu(trPage("层次"));
    const struct {
        const char *text;
        RestackMode mode;
    } orders[] = {{"置于顶层", RestackMode::ToFront}, {"置于底层", RestackMode::ToBack},
                  {"上移一层", RestackMode::Up},      {"下移一层", RestackMode::Down}};
    // 层次的快捷键照常用画图软件：置顶、置底 Ctrl+Shift+F、B，上移、下移一层 Ctrl+]、Ctrl+[。
    const QKeySequence orderKeys[] = {QKeySequence(Qt::CTRL + Qt::SHIFT + Qt::Key_F),
                                      QKeySequence(Qt::CTRL + Qt::SHIFT + Qt::Key_B),
                                      QKeySequence(Qt::CTRL + Qt::Key_BracketRight),
                                      QKeySequence(Qt::CTRL + Qt::Key_BracketLeft)};
    for (size_t i = 0; i < sizeof(orders) / sizeof(orders[0]); ++i) {
        const RestackMode mode = orders[i].mode;
        bindShortcut(
            addArrange(orderMenu, nullptr, trPage(orders[i].text),
                       [this, mode]() { m_editor->restack(m_scene->selectedIds(), mode); }),
            orderKeys[i]);
    }
    m_arrangeMenu->addSeparator();
    m_arrangeBar->addSeparator();
    QAction *rotate = addArrange(m_arrangeMenu, m_arrangeBar, trPage("旋转 90°"),
                                 [this]() { m_editor->rotate90(m_scene->selectedIds()); });
    QAction *flipH = addArrange(m_arrangeMenu, m_arrangeBar, trPage("水平翻转"),
                                [this]() { m_editor->flip(m_scene->selectedIds(), true); });
    QAction *flipV = addArrange(m_arrangeMenu, m_arrangeBar, trPage("垂直翻转"),
                                [this]() { m_editor->flip(m_scene->selectedIds(), false); });
    Icons::attach(rotate, IconKind::Rotate);
    Icons::attach(flipH, IconKind::FlipHorizontal);
    Icons::attach(flipV, IconKind::FlipVertical);
    bindShortcut(rotate, QKeySequence(Qt::CTRL + Qt::Key_R));
    bindShortcut(flipH, QKeySequence(Qt::CTRL + Qt::Key_H));
    bindShortcut(flipV, QKeySequence(Qt::CTRL + Qt::SHIFT + Qt::Key_H));
    m_arrangeMenu->addSeparator();
    QAction *duplicate =
        addArrange(m_arrangeMenu, nullptr, trPage("复制一份"), [this]() { duplicateSelection(); });
    duplicate->setObjectName(QStringLiteral("arrange.duplicate"));
    bindShortcut(duplicate, QKeySequence(Qt::CTRL + Qt::Key_D));
    bindShortcut(addArrange(m_arrangeMenu, nullptr, trPage("组合"),
                            [this]() { m_editor->group(m_scene->selectedIds()); }),
                 QKeySequence(Qt::CTRL + Qt::Key_G));
    bindShortcut(addArrange(m_arrangeMenu, nullptr, trPage("取消组合"),
                            [this]() { m_editor->ungroup(m_scene->selectedIds()); }),
                 QKeySequence(Qt::CTRL + Qt::SHIFT + Qt::Key_G));
    bindShortcut(addArrange(m_arrangeMenu, nullptr, trPage("锁定"),
                            [this]() { m_editor->setLocked(m_scene->selectedIds(), true); }),
                 QKeySequence(Qt::CTRL + Qt::Key_L));
    bindShortcut(addArrange(m_arrangeMenu, nullptr, trPage("解锁"),
                            [this]() { m_editor->setLocked(m_scene->selectedIds(), false); }),
                 QKeySequence(Qt::CTRL + Qt::SHIFT + Qt::Key_L));
    m_arrangeMenu->addSeparator();
    addArrange(m_arrangeMenu, nullptr, trPage("按间隔复制…"), [this]() {
        SameModelCopyDialog dialog(m_editor, &m_document, m_catalog, this);
        dialog.exec();
    });

    QAction *zoomIn = m_viewMenu->addAction(trPage("放大"));
    zoomIn->setShortcut(QKeySequence::ZoomIn);
    QAction *zoomOut = m_viewMenu->addAction(trPage("缩小"));
    zoomOut->setShortcut(QKeySequence::ZoomOut);
    QAction *fit = m_viewMenu->addAction(trPage("适合窗口"));
    QAction *actual = m_viewMenu->addAction(trPage("100%"));
    m_gridAction = m_viewMenu->addAction(trPage("网格"));
    m_snapAction = m_viewMenu->addAction(trPage("吸附"));
    m_rulerAction = m_viewMenu->addAction(trPage("标尺"));
    m_previewAction = m_viewMenu->addAction(trPage("运行预览"));
    // 设成运行时隐藏的名称：缺省不画（只在选中、鼠标停留时画），要一次看全时打开。
    QAction *hiddenNames = m_viewMenu->addAction(trPage("显示隐藏文字"));
    hiddenNames->setObjectName(QStringLiteral("picture.hiddenNames"));
    hiddenNames->setCheckable(true);
    hiddenNames->setChecked(m_scene->hiddenNamesShown());
    connect(hiddenNames, &QAction::toggled, this,
            [this](bool on) { m_scene->setHiddenNamesShown(on); });
    QAction *layers = m_viewMenu->addAction(trPage("图层…"));
    layers->setObjectName(QStringLiteral("picture.layers"));
    QAction *props = m_viewMenu->addAction(trPage("画面属性…"));
    props->setObjectName(QStringLiteral("picture.props"));
    m_gridAction->setCheckable(true);
    m_snapAction->setCheckable(true);
    m_rulerAction->setCheckable(true);
    m_previewAction->setCheckable(true);
    m_gridAction->setChecked(m_scene->gridVisible());
    m_snapAction->setChecked(m_scene->snapEnabled());
    m_rulerAction->setChecked(true);
    m_previewAction->setObjectName(QStringLiteral("picture.preview"));
    Icons::attach(zoomIn, IconKind::ZoomIn);
    Icons::attach(zoomOut, IconKind::ZoomOut);
    Icons::attach(fit, IconKind::ZoomFit);
    Icons::attach(actual, IconKind::ZoomActual);
    Icons::attach(m_gridAction, IconKind::Grid);
    Icons::attach(m_snapAction, IconKind::Snap);
    Icons::attach(m_rulerAction, IconKind::Ruler);
    Icons::attach(m_previewAction, IconKind::Preview);
    const QList<QAction *> viewActions = QList<QAction *>() << zoomIn << zoomOut << fit << actual << m_gridAction
                                                            << m_snapAction << m_rulerAction << m_previewAction;
    m_viewBar->addActions(viewActions);
    for (int i = 0; i < viewActions.size(); ++i) {
        viewActions.at(i)->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        addAction(viewActions.at(i));
    }
    m_find = new QLineEdit(m_viewBar);
    m_find->setPlaceholderText(trPage("查找图元：名称或点号"));
    m_find->setClearButtonEnabled(true);
    m_find->setMinimumWidth(m_find->fontMetrics().averageCharWidth() * 22);
    m_viewBar->addSeparator();
    m_viewBar->addWidget(m_find);
    connect(m_find, &QLineEdit::returnPressed, this, [this]() { findElements(m_find->text()); });
    connect(zoomIn, &QAction::triggered, this, [this]() { m_view->zoomBy(1.25); });
    connect(zoomOut, &QAction::triggered, this, [this]() { m_view->zoomBy(0.8); });
    connect(fit, &QAction::triggered, this, [this]() { m_view->fitToItems(); });
    connect(actual, &QAction::triggered, this, [this]() { m_view->zoomTo(1.0); });
    connect(m_gridAction, &QAction::toggled, this, [this](bool on) { m_scene->setGridVisible(on); });
    connect(m_snapAction, &QAction::toggled, this, [this](bool on) { m_scene->setSnapEnabled(on); });
    connect(m_rulerAction, &QAction::toggled, this, [this](bool on) {
        m_hRuler->setVisible(on);
        m_vRuler->setVisible(on);
    });
    connect(m_previewAction, &QAction::toggled, this, [this](bool on) {
        m_previewPanel->setActive(on);
        if (on) {
            m_previewDialog->present();
        } else {
            m_previewDialog->hide();
        }
        setEditable(isEditable());
    });
    // 关掉预览点表窗就是退出运行预览。
    connect(m_previewDialog, &QDialog::rejected, this, [this]() { m_previewAction->setChecked(false); });
    connect(layers, &QAction::triggered, this, &PicturePage::showLayers);
    connect(props, &QAction::triggered, this, &PicturePage::showPictureProperties);

    // 画面编辑的快捷键（用户 2026-11-17）：只在画面页有焦点时起作用，提示和菜单里带上按键。
    bindShortcut(fit, QKeySequence(Qt::CTRL + Qt::Key_0));
    bindShortcut(actual, QKeySequence(Qt::CTRL + Qt::Key_1));
    bindShortcut(m_gridAction, QKeySequence(Qt::CTRL + Qt::Key_Apostrophe));
    bindShortcut(m_snapAction, QKeySequence(Qt::CTRL + Qt::Key_Semicolon));
    bindShortcut(m_rulerAction, QKeySequence(Qt::CTRL + Qt::SHIFT + Qt::Key_R));
    bindShortcut(m_previewAction, QKeySequence(Qt::Key_F5));
    m_viewMenu->addSeparator();
    QAction *find = m_viewMenu->addAction(trPage("查找图元"));
    find->setObjectName(QStringLiteral("picture.find"));
    bindShortcut(find, QKeySequence::Find);
    connect(find, &QAction::triggered, this, [this]() {
        m_find->setFocus(Qt::ShortcutFocusReason);
        m_find->selectAll();
    });
    QAction *elementProps = m_viewMenu->addAction(trPage("属性…"));
    elementProps->setObjectName(QStringLiteral("picture.elementProps"));
    bindShortcut(elementProps, QKeySequence(Qt::ALT + Qt::Key_Return));
    connect(elementProps, &QAction::triggered, this, [this]() {
        // 选中一个图元时开它的属性窗，没选或选了多个时开画面属性。
        const QStringList ids = m_scene->selectedIds();
        if (ids.size() == 1) {
            showElementProperties(ids.first());
        } else {
            showPictureProperties();
        }
    });
    QAction *keys = m_viewMenu->addAction(trPage("快捷键一览…"));
    keys->setObjectName(QStringLiteral("picture.shortcuts"));
    connect(keys, &QAction::triggered, this, &PicturePage::showShortcuts);
}

/* 给动作挂快捷键：只在本画面页（含画布）有焦点时起作用，不和别的页、别的窗口抢；提示里带上按键。 */
void PicturePage::bindShortcut(QAction *action, const QKeySequence &key) {
    action->setShortcut(key);
    action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(action);
    QString text = action->text();
    text.remove(QLatin1Char('&'));
    action->setToolTip(QStringLiteral("%1 (%2)").arg(text, key.toString(QKeySequence::NativeText)));
    m_shortcutActions.append(action);
}

/* 快捷键一览的每一行「操作\t按键」：文件和编辑（主窗口的）、画面页挂的、画布上的键盘和鼠标操作。 */
QStringList PicturePage::shortcutRows() const {
    QStringList rows;
    const struct {
        const char *text;
        QKeySequence::StandardKey key;
    } window[] = {{"保存", QKeySequence::Save},   {"撤销", QKeySequence::Undo},
                  {"重做", QKeySequence::Redo},   {"剪切", QKeySequence::Cut},
                  {"复制", QKeySequence::Copy},   {"粘贴", QKeySequence::Paste},
                  {"删除", QKeySequence::Delete}, {"全选", QKeySequence::SelectAll}};
    for (size_t i = 0; i < sizeof(window) / sizeof(window[0]); ++i) {
        rows << trPage(window[i].text) + QLatin1Char('\t') +
                    QKeySequence(window[i].key).toString(QKeySequence::NativeText);
    }
    for (int i = 0; i < m_shortcutActions.size(); ++i) {
        QString text = m_shortcutActions.at(i)->text();
        text.remove(QLatin1Char('&'));
        rows << text + QLatin1Char('\t') +
                    m_shortcutActions.at(i)->shortcut().toString(QKeySequence::NativeText);
    }
    rows << trPage("移动一格\t方向键") << trPage("移动十格\tShift+方向键")
         << trPage("移动一个像素\tCtrl+方向键") << trPage("选下一个 / 上一个图元\tTab / Shift+Tab")
         << trPage("取消连线或取消选择\tEsc") << trPage("拖动画布\t按住空格拖动，或中键拖动")
         << trPage("缩放\tCtrl+滚轮") << trPage("连线\t右键一个端子，再右键另一个端子")
         << trPage("图元属性\t双击图元") << trPage("画面属性\t双击空白处");
    return rows;
}

void PicturePage::showShortcuts() {
    QDialog dialog(this);
    dialog.setWindowTitle(trPage("快捷键一览"));
    const QStringList rows = shortcutRows();
    QTableWidget *table = new QTableWidget(rows.size(), 2, &dialog);
    table->setObjectName(QStringLiteral("shortcuts.table"));
    table->setHorizontalHeaderLabels(QStringList() << trPage("操作") << trPage("按键"));
    table->verticalHeader()->setVisible(false);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    for (int r = 0; r < rows.size(); ++r) {
        table->setItem(r, 0, new QTableWidgetItem(rows.at(r).section(QLatin1Char('\t'), 0, 0)));
        table->setItem(r, 1, new QTableWidgetItem(rows.at(r).section(QLatin1Char('\t'), 1)));
    }
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setStretchLastSection(false);
    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    buttons->button(QDialogButtonBox::Close)->setText(trPage("关闭"));
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    layout->addWidget(table, 1);
    layout->addWidget(buttons);
    const QFontMetrics metrics(font());
    QSize size = dialog.sizeHint().expandedTo(
        QSize(qMax(table->horizontalHeader()->length() + 60, metrics.averageCharWidth() * 52),
              qMin(metrics.height() * (rows.size() + 4), metrics.height() * 24)));
    const QWidget *host = window();
    const QScreen *screen = (host != nullptr && host->windowHandle() != nullptr &&
                             host->windowHandle()->screen() != nullptr)
                                ? host->windowHandle()->screen()
                                : QGuiApplication::primaryScreen();
    if (screen != nullptr) {
        size = size.boundedTo(screen->availableGeometry().size() * 9 / 10);
    }
    if (host != nullptr && host->isVisible() && host->width() > 0 && host->height() > 0) {
        size = size.boundedTo(host->size() * 9 / 10);
    }
    dialog.resize(size);
    dialog.exec();
}

/* Ctrl+D：选中的图元原地复制一份，往右下错开一格，新的那份被选中，一条撤销记录。 */
QStringList PicturePage::duplicateSelection() {
    const QStringList ids = m_scene->selectedIds();
    if (ids.isEmpty() || !isEditable()) {
        return QStringList();
    }
    const SceneClip clip = copyElements(m_document.sceneData(), ids);
    const qreal step = m_document.sceneData().props().gridStep > 0.0
                           ? m_document.sceneData().props().gridStep
                           : 10.0;
    QStringList created;
    m_editor->edit(trPage("复制一份"), [clip, step, &created](SceneData &d) -> int {
        created = pasteClip(d, clip, step, step);
        return created.size();
    });
    if (!created.isEmpty()) {
        m_scene->selectIds(created);
    }
    return created;
}

bool PicturePage::isLoaded() const {
    return m_loaded;
}

Document *PicturePage::document() {
    return &m_document;
}

SceneEditor *PicturePage::editor() const {
    return m_editor;
}

EditorScene *PicturePage::scene() const {
    return m_scene;
}

EditorView *PicturePage::view() const {
    return m_view;
}

void PicturePage::setPreview(bool on) {
    m_previewAction->setChecked(on);
}

bool PicturePage::isPreviewing() const {
    return m_previewPanel->isActive();
}

void PicturePage::setPreviewValue(bool digital, qint64 signalId, double value) {
    m_previewPanel->setPointValue(digital, signalId, value);
}

QStringList PicturePage::selectedElements() const {
    return m_scene->selectedIds();
}

void PicturePage::selectElements(const QStringList &ids) {
    m_scene->selectIds(ids);
}

QString PicturePage::pageKey() const {
    return QStringLiteral("picture:%1").arg(m_picId);
}

QString PicturePage::pageTitle() const {
    const QString name = m_repository->entry(m_picId).name;
    return trPage("画面 %1").arg(name.isEmpty() ? QString::number(m_picId) : name);
}

bool PicturePage::isModified() const {
    return !m_editor->undoStack()->isClean();
}

bool PicturePage::save(QString *error) {
    if (m_context == nullptr || !m_context->canEdit()) {
        if (error != nullptr) {
            *error = trPage("当前角色没有编辑权限，不能保存。");
        }
        return false;
    }
    if (!m_repository->save(&m_document, error)) {
        return false;
    }
    m_editor->undoStack()->setClean();
    checkAssociations(true);
    m_context->notifyPagesChanged(QStringLiteral("picture"));
    return true;
}

QUndoStack *PicturePage::undoStack() {
    return m_editor->undoStack();
}

QList<QToolBar *> PicturePage::pageToolBars() {
    return QList<QToolBar *>() << m_formatBar << m_arrangeBar << m_drawBar << m_viewBar;
}

QMenu *PicturePage::pageMenu(arp::studio::PageMenu which) {
    switch (which) {
    case arp::studio::PageMenu::Insert:
        return m_insertMenu;
    case arp::studio::PageMenu::Arrange:
        return m_arrangeMenu;
    case arp::studio::PageMenu::View:
        return m_viewMenu;
    }
    return nullptr;
}

bool PicturePage::supportsEdit(arp::studio::EditAction action) const {
    const bool editable = isEditable() && !m_previewPanel->isActive();
    switch (action) {
    case arp::studio::EditAction::New:
        return editable;
    case arp::studio::EditAction::Copy:
        return m_scene->hasSelectedElements();
    case arp::studio::EditAction::Cut:
    case arp::studio::EditAction::Delete:
        return editable && m_scene->hasSelectedElements();
    case arp::studio::EditAction::Paste:
        return editable && !clipboard().elements.isEmpty();
    case arp::studio::EditAction::SelectAll:
        return true;
    }
    return false;
}

void PicturePage::triggerEdit(arp::studio::EditAction action) {
    const QStringList ids = m_scene->selectedIds();
    switch (action) {
    case arp::studio::EditAction::New:
        insertShape(QStringLiteral("rect"), insertPoint());
        return;
    case arp::studio::EditAction::Copy:
        clipboard() = m_editor->copy(ids);
        emit editStateChanged();
        return;
    case arp::studio::EditAction::Cut:
        m_editor->cut(ids, &clipboard());
        return;
    case arp::studio::EditAction::Paste:
        m_editor->paste(clipboard());
        return;
    case arp::studio::EditAction::Delete:
        m_editor->deleteElements(ids);
        return;
    case arp::studio::EditAction::SelectAll: {
        QStringList all;
        for (int i = 0; i < m_document.sceneData().elements().size(); ++i) {
            all.append(m_document.sceneData().elements().at(i).id);
        }
        m_scene->selectIds(all);
        return;
    }
    }
}

QPointF PicturePage::insertPoint() const {
    const QPointF point = m_cursorKnown ? m_cursor : m_view->mapToScene(m_view->viewport()->rect().center());
    return m_scene->snap(point);
}

QString PicturePage::insertShape(const QString &shape, const QPointF &scenePos) {
    if (!isEditable()) {
        return QString();
    }
    // 插入图片先选本机的图片文件（用户 2026-11-25「图片现有为虚假元件并非从本机导入图片到界面」）。
    if (shape == QLatin1String("image")) {
        const QString path =
            QFileDialog::getOpenFileName(this, trPage("插入图片"), QString(), pictureFileFilter());
        return path.isEmpty() ? QString() : insertImage(path, scenePos);
    }
    Element element;
    element.kind = QLatin1String(kShapeKindPrefix) + shape;
    element.layerId = m_scene->currentLayer();
    const QPointF at = m_scene->snap(scenePos);
    element.x = at.x();
    element.y = at.y();
    if (shape == QLatin1String("text")) {
        element.label = trPage("文字");
    } else if (shape == QLatin1String("button")) {
        element.label = trPage("控件");
    } else if (shape == QLatin1String("analog")) {
        element.style.valueFormat = QStringLiteral("##.###");
        element.style.textAlign = Qt::AlignRight | Qt::AlignVCenter;
    }
    const QString id = m_editor->addElement(element);
    if (!id.isEmpty()) {
        QTimer::singleShot(0, this, [this, id]() { m_scene->selectIds(QStringList() << id); });
    }
    return id;
}

QString PicturePage::insertImage(const QString &path, const QPointF &scenePos) {
    QByteArray bytes;
    QSize size;
    if (!isEditable()) {
        return QString();
    }
    if (!readPictureFile(path, &bytes, &size)) {
        arp::ui::Notice::warning(this, trPage("插入图片"), trPage("读不出这个文件里的图片。"));
        return QString();
    }
    Element element;
    element.kind = QLatin1String(kShapeKindPrefix) + QStringLiteral("image");
    element.layerId = m_scene->currentLayer();
    const QPointF at = m_scene->snap(scenePos);
    element.x = at.x();
    element.y = at.y();
    element.style.imageData = bytes;
    element.style.imagePath = QFileInfo(path).fileName();
    // 图元按图片原大，太大时按比例缩到 kMaxImageSide 以内。
    QSizeF shown(size);
    if (shown.width() > kMaxImageSide || shown.height() > kMaxImageSide) {
        shown.scale(kMaxImageSide, kMaxImageSide, Qt::KeepAspectRatio);
    }
    element.width = shown.width();
    element.height = shown.height();
    const QString id = m_editor->addElement(element);
    if (!id.isEmpty()) {
        QTimer::singleShot(0, this, [this, id]() { m_scene->selectIds(QStringList() << id); });
    }
    return id;
}

QString PicturePage::insertSymbol(qint64 graId, const QString &label, const QPointF &scenePos,
                                  double voltageKv) {
    if (!isEditable()) {
        return QString();
    }
    const symbols::SymbolKindInfo info = symbols::SymbolKindTable::info(static_cast<symbols::SymbolKind>(graId));
    Element element;
    element.graId = graId;
    // 不给名称时只有母线、断路器、隔离开关（含手车、横向）和新能源带上图元名，其余空着，
    // 拖信号上去再写信号描述（用户 2026-11-17）。
    element.label = label.isEmpty() && carriesDefaultName(graId) ? info.name : label;
    element.kind = element.label.isEmpty() ? info.name : element.label;
    element.layerId = m_scene->currentLayer();
    element.decision.GRPID = info.grpId;
    // 一次设备（有端子的图元）带上图元库里选的电压等级，曲线、信号灯、压板这些不带。
    if (!info.terminals.isEmpty()) {
        element.voltageKv = voltageKv;
    }
    applyKindDefaults(&element);
    applyPictureScale(&element, info, pictureSymbolScale(m_document.sceneData().props()));
    const QPointF at = m_scene->snap(scenePos);
    element.x = at.x();
    element.y = at.y();
    const QString id = m_editor->addElement(element);
    if (!id.isEmpty()) {
        QTimer::singleShot(0, this, [this, id]() { m_scene->selectIds(QStringList() << id); });
    }
    return id;
}

/* 选中的图元存成模板（用户 2026-11-17「需要允许自行使用基础图元组合图元」），
 * 出现在「模板」页签。 */
qint64 PicturePage::saveSelectionAsTemplate(const QString &name) {
    const QStringList ids = m_scene->selectedIds();
    qint64 graId = 0;
    QString error;
    if (ids.isEmpty() || !TemplateRepository::of(m_context)->create(name, m_document.sceneData(),
                                                                    ids, &graId, &error)) {
        m_context->report(
            arp::studio::MessageLevel::Warning, moduleName(),
            trPage("存为模板没有成功：%1").arg(error.isEmpty() ? trPage("没有选中图元") : error),
            pageKey());
        return 0;
    }
    m_context->report(arp::studio::MessageLevel::Info, moduleName(),
                      trPage("已存为模板「%1」，在「模板」页签里").arg(name.trimmed()), pageKey());
    return graId;
}

/* 模板放到画面上：图元和连线换新号，左上角落在放下的位置，多个图元编成一组，一条撤销记录。 */
QString PicturePage::insertTemplate(qint64 graId, const QPointF &scenePos) {
    if (!isEditable()) {
        return QString();
    }
    SceneClip clip;
    QString error;
    const TemplateEntry entry = TemplateRepository::of(m_context)->entry(graId);
    if (entry.graId <= 0 || !TemplateRepository::clipOf(entry, &clip, &error)) {
        m_context->report(
            arp::studio::MessageLevel::Warning, moduleName(),
            trPage("模板放不下来：%1").arg(error.isEmpty() ? trPage("模板不存在") : error),
            pageKey());
        return QString();
    }
    const QString layer = m_scene->currentLayer();
    for (int i = 0; i < clip.elements.size(); ++i) {
        clip.elements[i].layerId = layer;
        clip.elements[i].groupId.clear();
    }
    for (int i = 0; i < clip.wires.size(); ++i) {
        clip.wires[i].layerId = layer;
    }
    const QPointF at = m_scene->snap(scenePos);
    QStringList created;
    m_editor->edit(trPage("放入模板「%1」").arg(entry.name),
                   [clip, at, &created](SceneData &d) -> int {
                       created = pasteClip(d, clip, at.x(), at.y());
                       if (created.size() > 1) {
                           groupElements(d, created, freshGroupId(d));
                       }
                       return created.size();
                   });
    if (!created.isEmpty()) {
        QTimer::singleShot(0, this, [this, created]() { m_scene->selectIds(created); });
    }
    return created.isEmpty() ? QString() : created.first();
}

bool PicturePage::dropData(const QString &mimeType, const QByteArray &data, const QPointF &scenePos,
                           const QString &targetId) {
    if (!isEditable()) {
        return false;
    }
    if (mimeType == QLatin1String(arp::studio::kTemplateMimeType)) {
        return !insertTemplate(QString::fromUtf8(data).trimmed().toLongLong(), scenePos).isEmpty();
    }
    if (mimeType == QLatin1String(arp::studio::kSymbolMimeType)) {
        const QString text = QString::fromUtf8(data);
        // 「GRAID|名称|电压等级」，电压等级那段是图元库里选的（老格式没有，按不着色）。
        // 图元库拖出的名称只给带名称的那几种（carriesDefaultName）。
        const qint64 graId = text.section(QLatin1Char('|'), 0, 0).toLongLong();
        return !insertSymbol(graId, carriesDefaultName(graId) ? text.section(QLatin1Char('|'), 1, 1) : QString(),
                             scenePos, text.section(QLatin1Char('|'), 2, 2).toDouble())
                    .isEmpty();
    }
    QString table;
    QString key;
    PointTableKind kind = PointTableKind::RtAnalog;
    if (!arp::studio::parseSignalMimeData(data, &table, &key) || !pointKindOfTable(table, &kind)) {
        return false;
    }
    PointBinding binding;
    binding.tableKind = kind;
    binding.signalId = key.toLongLong();
    binding.signalName = m_catalog->signalName(kind, binding.signalId);
    m_catalog->lookupBindingMeta(kind, binding.signalId, &binding.equipId, &binding.pointId, &binding.unitId,
                                 &binding.unitModelId);
    if (!targetId.isEmpty() && isTableElement(m_document.sceneData(), targetId)) {
        return dropOnTable(targetId, kind, binding.signalId, binding.signalName);
    }
    if (!targetId.isEmpty() && isDualNetElement(m_document.sceneData(), targetId)) {
        return dropOnDualNet(targetId, kind, binding.signalId, binding.signalName);
    }
    // 控制点分遥控、遥调两路：拖到空白处按通道生成遥控或遥调元件，拖到图元上要通道对得上。
    qint64 controlType = 0;
    const bool isControl = kind == PointTableKind::RtControl && m_catalog->controlType(binding.signalId, &controlType);
    QString element = targetId;
    // 遥测拖到不接遥测的设备上（开关、变压器、母线……）：在落点放一个遥测显示元件，叠在设备上显示，
    // 不改设备的关联（用户 2026-11-25「图形组态的遥测显示元件可以放置在设备内」）。
    if (!element.isEmpty() && kind == PointTableKind::RtAnalog) {
        const Element *target = m_document.sceneData().findElement(element);
        if (target != nullptr && !bindingAllowed(*target, kind, nullptr)) {
            element.clear();
        }
    }
    if (!element.isEmpty() && isControl) {
        qint64 targetGraId = 0;
        for (int i = 0; i < m_document.sceneData().elements().size(); ++i) {
            if (m_document.sceneData().elements().at(i).id == element) {
                targetGraId = m_document.sceneData().elements().at(i).graId;
            }
        }
        QString reason;
        if (!controlChannelAllowed(targetGraId, controlType, &reason)) {
            m_context->report(arp::studio::MessageLevel::Warning, moduleName(),
                              trPage("%1 不能关联到图元 %2：%3").arg(binding.signalName, element, reason), pageKey(),
                              element);
            return false;
        }
    }
    if (element.isEmpty()) {
        const qint64 graId = isControl && controlTypeIsRegulating(controlType)
                                 ? qint64(symbols::SymbolKindSetpoint)
                                 : defaultSymbolFor(kind);
        element = insertSymbol(graId, binding.signalName, scenePos);
        if (element.isEmpty()) {
            return false;
        }
    }
    binding.elementId = element;
    QString reason;
    // 拖到光字牌、信号灯、压板、投入退出上：关联的同时把描述写成信号名，合成一条撤销记录。
    const bool describe = !targetId.isEmpty() && elementTakesDescription(m_document.sceneData(), targetId);
    // 遥测拖到遥测文本框上：按测点名给相别色（sld-style 第 7 节），同关联合成一条撤销记录。
    const Element *bound = m_document.sceneData().findElement(element);
    const bool tint = kind == PointTableKind::RtAnalog && bound != nullptr &&
                      shapeKindOf(*bound) == QLatin1String("analog");
    if (describe || tint) {
        m_editor->undoStack()->beginMacro(trPage("关联信号"));
    }
    if (!m_editor->bindPoint(element, binding, &reason)) {
        if (describe || tint) {
            m_editor->undoStack()->endMacro();
        }
        m_context->report(arp::studio::MessageLevel::Warning, moduleName(),
                          trPage("%1 不能关联到图元 %2：%3").arg(binding.signalName, element, reason), pageKey(),
                          element);
        return false;
    }
    if (describe) {
        const QString name = binding.signalName;
        // 光字牌的字合进牌子（用户 2026-11-25「…将文字与元件合并避免后期移动导致的错位」）：以前单独挪开过
        // 的字，偏移清掉，回到牌面里。
        m_editor->edit(trPage("信号描述"), [element, name](SceneData &d) -> int {
            for (int i = 0; i < d.elements().size(); ++i) {
                Element &target = d.elements()[i];
                if (target.id != element) {
                    continue;
                }
                const bool annunciator = target.graId == symbols::SymbolKindAnnunciatorPanel;
                if (target.label == name && !(annunciator && target.nameLabel.placed)) {
                    return 0;
                }
                target.label = name;
                if (annunciator) {
                    target.nameLabel.placed = false;
                    target.nameLabel.dx = 0.0;
                    target.nameLabel.dy = 0.0;
                }
                return 1;
            }
            return 0;
        });
    }
    if (tint) {
        // 只改自动给的颜色（没设过、相别色、量测白），属性窗、格式栏里另设过的保留。
        const QColor color = measureTextColor(binding.signalName);
        m_editor->edit(trPage("相别色"), [element, color](SceneData &d) -> int {
            Element *target = d.findElement(element);
            if (target == nullptr || !isAutoMeasureColor(target->style.textColor) ||
                target->style.textColor == color) {
                return 0;
            }
            target->style.textColor = color;
            return 1;
        });
    }
    if (describe || tint) {
        m_editor->undoStack()->endMacro();
    }
    if (kind == PointTableKind::RtAnalog) {
        bindChartToAnalog(element);
    }
    m_context->report(arp::studio::MessageLevel::Info, moduleName(),
                      trPage("图元 %1 关联到 %2").arg(element, binding.signalName), pageKey(), element);
    return true;
}

/* 信号拖到信号表格上（用户 2026-11-23「按拖动到表格上顺序显示」）：排到下一个空行；
 * 遥测表格只接遥测、遥信表格只接遥信；已在表里的不重复排；行排满了拒绝并在状态栏说明
 * （不自动加行，行数在属性窗里改）。 */
bool PicturePage::dropOnTable(const QString &elementId, PointTableKind kind, qint64 signalId,
                              const QString &signalName) {
    const Element *target = m_document.sceneData().findElement(elementId);
    if (target == nullptr) {
        return false;
    }
    TableStyle style = tableStyleOf(*target);
    const QString unit =
        kind == PointTableKind::RtAnalog ? m_catalog->analogUnit(signalId) : QString();
    const TableDropResult result = appendTableSignal(&style, kind, signalId, signalName, unit);
    if (result != TableDropResult::Added) {
        m_context->report(arp::studio::MessageLevel::Warning, moduleName(),
                          trPage("%1 不能放进表格 %2：%3")
                              .arg(signalName, elementId, tableDropMessage(result, style.type)),
                          pageKey(), elementId);
        return false;
    }
    const bool changed =
        m_editor->edit(trPage("表格加入信号"), [elementId, style](SceneData &d) -> int {
            Element *element = d.findElement(elementId);
            if (element == nullptr) {
                return 0;
            }
            element->table = style;
            return 1;
        });
    if (changed) {
        m_context->report(arp::studio::MessageLevel::Info, moduleName(),
                          trPage("表格 %1 第 %2 行显示 %3")
                              .arg(elementId)
                              .arg(style.rows.size())
                              .arg(signalName),
                          pageKey(), elementId);
    }
    return changed;
}

/* 遥信拖到双网元件上（用户 2026-11-17）：A网没关联时关联 A网，否则关联 B网；别的点拒绝。 */
bool PicturePage::dropOnDualNet(const QString &elementId, PointTableKind kind, qint64 signalId,
                                const QString &signalName) {
    if (kind != PointTableKind::RtDigital) {
        m_context->report(
            arp::studio::MessageLevel::Warning, moduleName(),
            trPage("%1 不能关联到双网元件 %2：A网、B网只接遥信").arg(signalName, elementId),
            pageKey(), elementId);
        return false;
    }
    return m_editor->edit(trPage("关联双网信号"), [elementId, signalId](SceneData &d) -> int {
        for (int i = 0; i < d.elements().size(); ++i) {
            Element &e = d.elements()[i];
            if (e.id != elementId) {
                continue;
            }
            if (e.netAYxId <= 0) {
                e.netAYxId = signalId;
            } else if (e.netAYxId != signalId) {
                e.netBYxId = signalId;
            }
            return 1;
        }
        return 0;
    });
}

/* 遥测拖到曲线图元上：曲线的实时数据跟着这个遥测，历史曲线和统计图取它的第一条日存储。 */
void PicturePage::bindChartToAnalog(const QString &elementId) {
    const PointBinding *found = m_document.sceneData().bindingForElement(elementId);
    if (found == nullptr || found->tableKind != PointTableKind::RtAnalog) {
        return;
    }
    const PointBinding binding = *found;
    const StorePointCatalog *catalog = m_catalog;
    m_editor->edit(trPage("关联曲线"), [elementId, binding, catalog](SceneData &d) -> int {
        for (int i = 0; i < d.elements().size(); ++i) {
            Element &e = d.elements()[i];
            if (e.id != elementId || chartKindOf(e) == ChartElementKind::None) {
                continue;
            }
            // 图元库拖出来的曲线元件只有 GRAID，关联时把种类一起记上。
            e.chart.kind = chartKindOf(e);
            if (!ChartDataService(catalog).bindRealtimeFromAnalog(&e, binding)) {
                return 0;
            }
            if (e.chart.kind == ChartElementKind::HistoryCurve ||
                e.chart.kind == ChartElementKind::StatisticChart) {
                const QList<HtDayStoreDataRow> days = catalog->dayStoreForLink(e.chart.linkId);
                if (!days.isEmpty()) {
                    e.chart.dayStoreId = days.first().ID;
                }
            }
            return 1;
        }
        return 0;
    });
}

int PicturePage::findElements(const QString &text) {
    const QString needle = text.trimmed();
    if (needle.isEmpty()) {
        return 0;
    }
    QStringList ids = findElementsByName(m_document.sceneData(), needle);
    bool number = false;
    const qint64 point = needle.toLongLong(&number);
    if (number) {
        const PointTableKind kinds[] = {PointTableKind::RtAnalog, PointTableKind::RtDigital, PointTableKind::RtControl,
                                        PointTableKind::RtPower, PointTableKind::ArpSet};
        for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i) {
            const QStringList found = findElementsByPoint(m_document.sceneData(), kinds[i], point);
            for (int f = 0; f < found.size(); ++f) {
                if (!ids.contains(found.at(f))) {
                    ids.append(found.at(f));
                }
            }
        }
    }
    m_scene->selectIds(ids);
    if (!ids.isEmpty()) {
        m_view->centerOn(m_scene->elementRect(ids.first()).center());
    }
    m_context->report(arp::studio::MessageLevel::Info, moduleName(),
                      trPage("查找「%1」：%2 个图元").arg(needle).arg(ids.size()), pageKey());
    return ids.size();
}

int PicturePage::checkAssociations(bool report) {
    const arp::studio::StudioStore *activeStore =
        (m_context != nullptr && m_context->checkStore() != nullptr) ? m_context->checkStore()
                                                                     : nullptr;
    const PointIndex idx = (activeStore != nullptr && activeStore != m_context->store())
                               ? StorePointCatalog(activeStore).pointIndex()
                               : m_catalog->pointIndex();
    QList<AssociationIssue> issues =
        arp::canvas::checkAssociations(m_document.sceneData(), idx);
    issues += inferVoltages(m_document.sceneData(), m_equipVoltages).issues;
    if (report) {
        for (int i = 0; i < issues.size(); ++i) {
            const QString detail = issues.at(i).detail.isEmpty() ? QString()
                                                                 : QStringLiteral("（%1）").arg(issues.at(i).detail);
            m_context->report(arp::studio::MessageLevel::Warning, moduleName(),
                              trPage("%1：图元 %2 %3%4")
                                  .arg(pageTitle(), issues.at(i).elementId, problemText(issues.at(i).problem), detail),
                              pageKey(), issues.at(i).elementId);
        }
        if (issues.isEmpty()) {
            m_context->report(arp::studio::MessageLevel::Info, moduleName(),
                              trPage("%1：关联检查通过").arg(pageTitle()), pageKey());
        }
    }
    return issues.size();
}

const EquipVoltageMap &PicturePage::equipVoltages() const {
    return m_equipVoltages;
}

/* 画面打开后第一次可以编辑时、库里设备的电压等级改了时走这里。画面上按接线识别的结果与保存时不同
 * （设备电压改了，或第 13 版之前的画面头一回识别），要保存后运行画面才按新的颜色显示，所以作为一条
 * 修改写进画面并提示。 */
int PicturePage::refreshVoltages() {
    m_equipVoltages = m_catalog->equipVoltages();
    if (!m_loaded || !isEditable() || m_previewPanel->isActive()) {
        return 0;
    }
    const EquipVoltageMap voltages = m_equipVoltages;
    int count = 0;
    if (!m_editor->edit(trPage("按接线识别电压等级"),
                        [voltages, &count](SceneData &d) -> int {
                            count = applyInferredVoltages(d, voltages);
                            return count;
                        })) {
        return 0;
    }
    m_context->report(
        arp::studio::MessageLevel::Info, moduleName(),
        trPage("%1：按接线重新识别了 %2 个图元的电压等级，保存后运行画面按新的颜色显示")
            .arg(pageTitle())
            .arg(count),
        pageKey());
    return count;
}

/* 点表的信号描述和遥测单位交给画面：信号表格里描述、单位留空的行（老画面、拖入时点表还没填的）
 * 编辑和预览时都按点表显示（用户 2026-11-23「信号描述与单位都应该从拖动数据关联时自动填入」）。 */
void PicturePage::refreshPointNames() {
    const RuntimeCatalog catalog = m_catalog->runtimeCatalog();
    m_scene->setPointNames(PointTableKind::RtDigital, catalog.digitalNames);
    m_scene->setPointNames(PointTableKind::RtAnalog, catalog.analogNames);
    m_scene->setAnalogUnits(catalog.analogUnits);
}

void PicturePage::focusObject(const QString &objectKey) {
    m_scene->selectIds(QStringList() << objectKey);
    const QRectF rect = m_scene->elementRect(objectKey);
    if (!rect.isNull()) {
        m_view->centerOn(rect.center());
    }
    m_view->setFocus();
}

void PicturePage::runCheck(arp::studio::StudioContext *context) {
    Q_UNUSED(context);
    checkAssociations(true);
}

void PicturePage::setEditable(bool editable) {
    ConfigPage::setEditable(editable);
    const bool live = editable && !m_previewPanel->isActive();
    m_scene->setEditable(live);
    m_layerPanel->setEditable(live);
    for (int i = 0; i < m_editActions.size(); ++i) {
        m_editActions.at(i)->setEnabled(live);
    }
    if (m_formatBar != nullptr) {
        m_formatBar->setEnabled(live);
    }
    // 只读时画面照保存的颜色显示（与运行画面一致）；第一次可以编辑时按接线识别一遍。
    if (live && !m_voltagesChecked) {
        m_voltagesChecked = true;
        refreshVoltages();
    }
    emit editStateChanged();
}

QString PicturePage::statusHint() const {
    const int selected = m_scene->selectedElementCount();
    QString hint = m_cursorKnown ? trPage("X %1，Y %2").arg(m_cursor.x(), 0, 'f', 0).arg(m_cursor.y(), 0, 'f', 0)
                                 : QString();
    hint += (hint.isEmpty() ? QString() : trPage("　")) + trPage("缩放 %1%").arg(qRound(m_view->zoom() * 100.0));
    if (selected > 0) {
        hint += trPage("　选中 %1 个").arg(selected);
    }
    if (m_previewPanel->isActive()) {
        hint += trPage("　运行预览");
    }
    return hint;
}

void PicturePage::onEditorChanged() {
    m_editor->setGridStep(m_document.sceneData().props().gridStep);
    m_scene->setGridVisible(m_document.sceneData().props().gridVisible);
    m_scene->setSnapEnabled(m_document.sceneData().props().snapToGrid);
    m_gridAction->setChecked(m_scene->gridVisible());
    m_snapAction->setChecked(m_scene->snapEnabled());
    if (!m_previewPanel->isActive()) {
        m_suppressSelectionRefresh = true;
        m_scene->rebuild();
        m_suppressSelectionRefresh = false;
    }
    m_layerPanel->refresh();
    if (m_formatBar != nullptr) {
        m_formatBar->refresh();
    }
    emit editStateChanged();
    emit statusHintChanged();
}

void PicturePage::onContextMenu(const QPoint &screenPos, const QString &elementId) {
    // 点在没选中的图元上：先只选它；点在选中的图元或空白处：对当前选中的一起改。
    if (!elementId.isEmpty() && !m_scene->selectedIds().contains(elementId)) {
        m_scene->selectIds(QStringList() << elementId);
    }
    const QStringList ids = m_scene->selectedIds();
    const SceneData &data = m_document.sceneData();
    const Element *clicked = nullptr;
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == elementId) {
            clicked = &data.elements().at(i);
        }
    }
    const bool editable = isEditable() && !m_previewPanel->isActive();
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("picture.contextMenu"));
    if (clicked != nullptr) {
        QAction *props = menu.addAction(trPage("属性…"));
        props->setObjectName(QStringLiteral("context.properties"));
        connect(props, &QAction::triggered, this, [this, elementId]() { showElementProperties(elementId); });
    }
    // 画面属性（长宽、背景颜色和图片、比例、刷新间隔、选项、图层）照 NS3000 也在右键里（用户 2026-11-25
    // 「接线图缺少界面属性无法自定义尺寸」）；双击空白处、视图菜单里也有。
    QAction *pictureProps = menu.addAction(trPage("画面属性…"));
    pictureProps->setObjectName(QStringLiteral("context.pictureProperties"));
    connect(pictureProps, &QAction::triggered, this, &PicturePage::showPictureProperties);
    menu.addSeparator();
    QAction *text = menu.addAction(trPage("文字样式…"));
    text->setObjectName(QStringLiteral("context.textStyle"));
    text->setEnabled(editable && (!ids.isEmpty() || !m_scene->selectedWireIds().isEmpty()));
    connect(text, &QAction::triggered, this, [this]() {
        QFont font;
        QColor color;
        if (pickTextStyle(this, &font, &color)) {
            m_formatBar->applyTextStyle(font, color);
        }
    });
    QAction *copyDecision = menu.addAction(trPage("复制决策样式"));
    copyDecision->setObjectName(QStringLiteral("context.copyDecision"));
    copyDecision->setEnabled(clicked != nullptr && clicked->decision.GRPID > 0);
    connect(copyDecision, &QAction::triggered, this, [this, elementId]() {
        const Element *el = m_document.sceneData().findElement(elementId);
        if (el != nullptr && el->decision.GRPID > 0) {
            m_decisionClip = el->decision;
            m_hasDecisionClip = true;
        }
    });
    QAction *pasteDecision = menu.addAction(trPage("粘贴决策样式"));
    pasteDecision->setObjectName(QStringLiteral("context.pasteDecision"));
    pasteDecision->setEnabled(editable && m_hasDecisionClip && !ids.isEmpty());
    connect(pasteDecision, &QAction::triggered, this, [this, ids]() {
        const ElementDecisionConfig clip = m_decisionClip;
        // 只给同一符号组的图元：策略按符号组定义；关联的信号不动。
        m_editor->edit(trPage("粘贴决策样式"), [ids, clip](SceneData &d) {
            QSet<QString> lockedLayers;
            for (int i = 0; i < d.layers().size(); ++i) {
                if (d.layers().at(i).locked) {
                    lockedLayers.insert(d.layers().at(i).id);
                }
            }
            QSet<QString> idSet;
            idSet.reserve(ids.size());
            for (int i = 0; i < ids.size(); ++i) {
                idSet.insert(ids.at(i));
            }
            int changed = 0;
            for (int i = 0; i < d.elements().size(); ++i) {
                Element &e = d.elements()[i];
                const qint64 grp =
                    symbols::SymbolKindTable::info(static_cast<symbols::SymbolKind>(e.graId)).grpId;
                if (!idSet.contains(e.id) || e.locked || lockedLayers.contains(e.layerId) ||
                    grp != clip.GRPID) {
                    continue;
                }
                if (e.decision.policyRowId == clip.policyRowId && e.decision.POLID == clip.POLID &&
                    e.decision.symbolFileId == clip.symbolFileId && e.decision.remark == clip.remark &&
                    e.decision.GRPID == clip.GRPID) {
                    continue;
                }
                e.decision.GRPID = clip.GRPID;
                e.decision.policyRowId = clip.policyRowId;
                e.decision.POLID = clip.POLID;
                e.decision.symbolFileId = clip.symbolFileId;
                e.decision.remark = clip.remark;
                ++changed;
            }
            return changed;
        });
    });
    menu.addSeparator();
    QAction *saveTemplate = menu.addAction(trPage("存为模板…"));
    saveTemplate->setObjectName(QStringLiteral("context.saveTemplate"));
    saveTemplate->setEnabled(editable && !ids.isEmpty());
    connect(saveTemplate, &QAction::triggered, this, [this]() {
        bool ok = false;
        const QString name = QInputDialog::getText(this, trPage("存为模板"), trPage("模板名称："),
                                                   QLineEdit::Normal, QString(), &ok);
        if (ok && !name.trimmed().isEmpty()) {
            saveSelectionAsTemplate(name);
        }
    });
    QAction *rebind = menu.addAction(trPage("替换装置关联…"));
    rebind->setObjectName(QStringLiteral("context.rebind"));
    rebind->setEnabled(editable && !ids.isEmpty());
    connect(rebind, &QAction::triggered, this, [this, ids]() {
        SameModelCopyDialog dialog(m_editor, &m_document, m_catalog, this, ids, true);
        dialog.exec();
    });
    QAction *copy = menu.addAction(trPage("按间隔复制…"));
    copy->setObjectName(QStringLiteral("context.sameModelCopy"));
    copy->setEnabled(editable);
    connect(copy, &QAction::triggered, this, [this]() {
        SameModelCopyDialog dialog(m_editor, &m_document, m_catalog, this);
        dialog.exec();
    });
    menu.exec(screenPos);
}

void PicturePage::onSelectionChanged() {
    if (m_suppressSelectionRefresh) {
        return;
    }
    if (m_formatBar != nullptr) {
        m_formatBar->refresh();
    }
    emit editStateChanged();
    emit statusHintChanged();
}

void PicturePage::onCursorMoved(const QPointF &scenePos) {
    m_cursor = scenePos;
    m_cursorKnown = true;
    emit statusHintChanged();
}

void PicturePage::onNudge(int cellsX, int cellsY) {
    if (isEditable() && !m_previewPanel->isActive()) {
        m_editor->nudge(m_scene->selectedIds(), cellsX, cellsY);
    }
}

}  // namespace canvas
}  // namespace arp
