#include "arp/canvas/picture_page.h"

#include "arp/canvas/scene_association.h"
#include "arp/canvas/scene_editor.h"
#include "arp/studio/drag_mime.h"
#include "arp/studio/studio_context.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/ui/metrics.h"
#include "editor_scene.h"
#include "editor_view.h"
#include "picture_panels.h"
#include "picture_repository.h"
#include "store_point_catalog.h"

#include <QAction>
#include <QCoreApplication>
#include <QGridLayout>
#include <QLineEdit>
#include <QMenu>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QUndoStack>

namespace arp {
namespace canvas {

namespace {

QString trPage(const char *text) {
    return QCoreApplication::translate("arp::canvas::PicturePage", text);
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
      m_cursorKnown(false) {
    setObjectName(QStringLiteral("page.picture"));
    QString error;
    m_loaded = m_repository->load(picId, &m_document, &error);
    if (!m_loaded) {
        context->report(arp::studio::MessageLevel::Error, moduleName(), error);
    }
    m_editor = new SceneEditor(&m_document.sceneData(), this);
    m_editor->setGridStep(m_document.sceneData().props().gridStep);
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

    connect(m_editor, &SceneEditor::changed, this, &PicturePage::onEditorChanged, Qt::QueuedConnection);
    connect(m_editor->undoStack(), &QUndoStack::cleanChanged, this,
            [this](bool clean) { emit modifiedChanged(!clean); });
    connect(m_scene, &EditorScene::selectionIdsChanged, this, &PicturePage::onSelectionChanged);
    connect(m_scene, &EditorScene::cursorMoved, this, &PicturePage::onCursorMoved);
    connect(m_view, &EditorView::nudgeRequested, this, &PicturePage::onNudge);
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

PicturePage::~PicturePage() {
    delete m_properties;
    delete m_catalog;
}

void PicturePage::buildPanels() {
    m_properties = new QTabWidget(nullptr);
    m_properties->setObjectName(QStringLiteral("picture.properties"));
    m_elementPanel = new ElementPanel(m_editor, m_scene, m_context, m_properties);
    m_bindingPanel = new BindingPanel(m_editor, m_scene, &m_document, m_catalog, m_context, pageKey(), m_properties);
    m_layerPanel = new LayerPanel(m_editor, m_scene, m_properties);
    m_propsPanel = new PicturePropsPanel(m_editor, m_scene, m_properties);
    m_previewPanel = new PreviewPanel(&m_document, m_scene, m_catalog, m_properties);
    m_properties->addTab(m_elementPanel, trPage("属性"));
    m_properties->addTab(m_bindingPanel, trPage("关联"));
    m_properties->addTab(m_layerPanel, trPage("图层"));
    m_properties->addTab(m_propsPanel, trPage("画面"));
    m_properties->addTab(m_previewPanel, trPage("预览"));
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
    m_arrangeBar = new QToolBar(trPage("排列"), this);
    m_arrangeBar->setObjectName(QStringLiteral("toolbar.pictureArrange"));
    m_viewBar = new QToolBar(trPage("画面视图"), this);
    m_viewBar->setObjectName(QStringLiteral("toolbar.pictureView"));
    m_insertMenu = new QMenu(trPage("插入"), this);
    m_arrangeMenu = new QMenu(trPage("排列"), this);
    m_viewMenu = new QMenu(trPage("画面"), this);

    const struct {
        const char *shape;
        const char *text;
    } shapes[] = {{"line", "直线"},     {"polyline", "折线"}, {"rect", "矩形"},  {"roundrect", "圆角矩形"},
                  {"ellipse", "椭圆"},  {"arc", "圆弧"},      {"polygon", "多边形"}, {"text", "文字"},
                  {"image", "图片"},    {"button", "按钮（画面跳转）"}, {"analog", "遥测文本框"}};
    for (size_t i = 0; i < sizeof(shapes) / sizeof(shapes[0]); ++i) {
        const QString shape = QLatin1String(shapes[i].shape);
        QAction *action = m_insertMenu->addAction(trPage(shapes[i].text));
        action->setObjectName(QStringLiteral("insert.") + shape);
        connect(action, &QAction::triggered, this, [this, shape]() { insertShape(shape, insertPoint()); });
        m_editActions.append(action);
    }
    m_insertMenu->addSeparator();
    QAction *symbolHint = m_insertMenu->addAction(trPage("模板图元：从「模板」页签拖到画布上"));
    symbolHint->setEnabled(false);
    QAction *wireHint = m_insertMenu->addAction(trPage("连线：右键点起点端子，再右键点终点端子"));
    wireHint->setEnabled(false);

    QMenu *alignMenu = m_arrangeMenu->addMenu(trPage("对齐"));
    const struct {
        const char *text;
        AlignMode mode;
    } aligns[] = {{"左对齐", AlignMode::Left},     {"右对齐", AlignMode::Right},
                  {"上对齐", AlignMode::Top},      {"下对齐", AlignMode::Bottom},
                  {"水平居中", AlignMode::HorizontalCenter}, {"垂直居中", AlignMode::VerticalCenter}};
    for (size_t i = 0; i < sizeof(aligns) / sizeof(aligns[0]); ++i) {
        const AlignMode mode = aligns[i].mode;
        addArrange(alignMenu, m_arrangeBar, trPage(aligns[i].text),
                   [this, mode]() { m_editor->align(m_scene->selectedIds(), mode); });
    }
    m_arrangeBar->addSeparator();
    QMenu *spreadMenu = m_arrangeMenu->addMenu(trPage("分布与尺寸"));
    addArrange(spreadMenu, m_arrangeBar, trPage("水平等距"),
               [this]() { m_editor->distribute(m_scene->selectedIds(), true); });
    addArrange(spreadMenu, m_arrangeBar, trPage("垂直等距"),
               [this]() { m_editor->distribute(m_scene->selectedIds(), false); });
    addArrange(spreadMenu, nullptr, trPage("等宽"), [this]() { m_editor->equalSize(m_scene->selectedIds(), true); });
    addArrange(spreadMenu, nullptr, trPage("等高"), [this]() { m_editor->equalSize(m_scene->selectedIds(), false); });
    QMenu *orderMenu = m_arrangeMenu->addMenu(trPage("层次"));
    const struct {
        const char *text;
        RestackMode mode;
    } orders[] = {{"置于顶层", RestackMode::ToFront}, {"置于底层", RestackMode::ToBack},
                  {"上移一层", RestackMode::Up},      {"下移一层", RestackMode::Down}};
    for (size_t i = 0; i < sizeof(orders) / sizeof(orders[0]); ++i) {
        const RestackMode mode = orders[i].mode;
        addArrange(orderMenu, nullptr, trPage(orders[i].text),
                   [this, mode]() { m_editor->restack(m_scene->selectedIds(), mode); });
    }
    m_arrangeMenu->addSeparator();
    m_arrangeBar->addSeparator();
    addArrange(m_arrangeMenu, m_arrangeBar, trPage("旋转 90°"), [this]() { m_editor->rotate90(m_scene->selectedIds()); });
    addArrange(m_arrangeMenu, m_arrangeBar, trPage("水平翻转"),
               [this]() { m_editor->flip(m_scene->selectedIds(), true); });
    addArrange(m_arrangeMenu, m_arrangeBar, trPage("垂直翻转"),
               [this]() { m_editor->flip(m_scene->selectedIds(), false); });
    m_arrangeMenu->addSeparator();
    addArrange(m_arrangeMenu, nullptr, trPage("组合"), [this]() { m_editor->group(m_scene->selectedIds()); });
    addArrange(m_arrangeMenu, nullptr, trPage("取消组合"), [this]() { m_editor->ungroup(m_scene->selectedIds()); });
    addArrange(m_arrangeMenu, nullptr, trPage("锁定"), [this]() { m_editor->setLocked(m_scene->selectedIds(), true); });
    addArrange(m_arrangeMenu, nullptr, trPage("解锁"), [this]() { m_editor->setLocked(m_scene->selectedIds(), false); });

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
    QAction *props = m_viewMenu->addAction(trPage("画面属性…"));
    m_gridAction->setCheckable(true);
    m_snapAction->setCheckable(true);
    m_rulerAction->setCheckable(true);
    m_previewAction->setCheckable(true);
    m_gridAction->setChecked(m_scene->gridVisible());
    m_snapAction->setChecked(m_scene->snapEnabled());
    m_rulerAction->setChecked(true);
    m_previewAction->setObjectName(QStringLiteral("picture.preview"));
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
        m_bindingPanel->flush();
        m_previewPanel->setActive(on);
        if (on) {
            m_properties->setCurrentWidget(m_previewPanel);
        }
        setEditable(isEditable());
    });
    connect(props, &QAction::triggered, this, [this]() { m_properties->setCurrentWidget(m_propsPanel); });
}

bool PicturePage::isLoaded() const {
    return m_loaded;
}

CanvasDocument *PicturePage::document() {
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
    m_bindingPanel->flush();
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
    return QList<QToolBar *>() << m_arrangeBar << m_viewBar;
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

QWidget *PicturePage::propertyWidget() {
    return m_properties;
}

bool PicturePage::supportsEdit(arp::studio::EditAction action) const {
    const bool editable = isEditable() && !m_previewPanel->isActive();
    const bool selected = !m_scene->selectedIds().isEmpty();
    switch (action) {
    case arp::studio::EditAction::New:
        return editable;
    case arp::studio::EditAction::Copy:
        return selected;
    case arp::studio::EditAction::Cut:
    case arp::studio::EditAction::Delete:
        return editable && selected;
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
    CanvasElement element;
    element.kind = QLatin1String(kShapeKindPrefix) + shape;
    element.layerId = m_scene->currentLayer();
    const QPointF at = m_scene->snap(scenePos);
    element.x = at.x();
    element.y = at.y();
    if (shape == QLatin1String("text")) {
        element.label = trPage("文字");
    } else if (shape == QLatin1String("button")) {
        element.label = trPage("按钮");
    } else if (shape == QLatin1String("analog")) {
        element.style.valueFormat = QStringLiteral("##.##");
    }
    const QString id = m_editor->addElement(element);
    if (!id.isEmpty()) {
        QTimer::singleShot(0, this, [this, id]() { m_scene->selectIds(QStringList() << id); });
    }
    return id;
}

QString PicturePage::insertSymbol(qint64 graId, const QString &label, const QPointF &scenePos) {
    if (!isEditable()) {
        return QString();
    }
    const symbols::SymbolKindInfo info = symbols::SymbolKindTable::info(static_cast<symbols::SymbolKind>(graId));
    CanvasElement element;
    element.graId = graId;
    element.label = label.isEmpty() ? info.name : label;
    element.kind = element.label;
    element.layerId = m_scene->currentLayer();
    element.decision.GRPID = info.grpId;
    const QPointF at = m_scene->snap(scenePos);
    element.x = at.x();
    element.y = at.y();
    const QString id = m_editor->addElement(element);
    if (!id.isEmpty()) {
        QTimer::singleShot(0, this, [this, id]() { m_scene->selectIds(QStringList() << id); });
    }
    return id;
}

bool PicturePage::dropData(const QString &mimeType, const QByteArray &data, const QPointF &scenePos,
                           const QString &targetId) {
    if (!isEditable()) {
        return false;
    }
    if (mimeType == QLatin1String(arp::studio::kSymbolMimeType)) {
        const QString text = QString::fromUtf8(data);
        return !insertSymbol(text.section(QLatin1Char('|'), 0, 0).toLongLong(), text.section(QLatin1Char('|'), 1),
                             scenePos)
                    .isEmpty();
    }
    if (mimeType == QLatin1String(arp::studio::kEquipMimeType)) {
        CfgEquipRow equip;
        if (!m_catalog->findEquip(QString::fromUtf8(data).toLongLong(), &equip)) {
            return false;
        }
        if (!targetId.isEmpty()) {
            const qint64 equipId = equip.EQUIPID;
            return m_editor->edit(trPage("关联设备"), [targetId, equipId](CanvasSceneData &d) -> int {
                for (int i = 0; i < d.elements().size(); ++i) {
                    if (d.elements().at(i).id == targetId && d.elements().at(i).equipId != equipId) {
                        d.elements()[i].equipId = equipId;
                        return 1;
                    }
                }
                return 0;
            });
        }
        /* 设备类型号与图形类型号同值（qt/src/symbols/README.md）；对不上的设备放一个断路器。 */
        const qint64 graId = symbols::SymbolKindTable::contains(static_cast<symbols::SymbolKind>(equip.EQUIPTYPE))
                                 ? equip.EQUIPTYPE
                                 : qint64(symbols::SymbolKindBreaker);
        const QString id = insertSymbol(graId, equip.EQUIPNAME, scenePos);
        const qint64 equipId = equip.EQUIPID;
        return !id.isEmpty() && m_editor->edit(trPage("关联设备"), [id, equipId](CanvasSceneData &d) -> int {
            for (int i = 0; i < d.elements().size(); ++i) {
                if (d.elements().at(i).id == id) {
                    d.elements()[i].equipId = equipId;
                    return 1;
                }
            }
            return 0;
        });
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
    QString element = targetId;
    if (element.isEmpty()) {
        element = insertSymbol(defaultSymbolFor(kind), binding.signalName, scenePos);
        if (element.isEmpty()) {
            return false;
        }
    }
    binding.elementId = element;
    QString reason;
    if (!m_editor->bindPoint(element, binding, &reason)) {
        m_context->report(arp::studio::MessageLevel::Warning, moduleName(),
                          trPage("%1 不能关联到图元 %2：%3").arg(binding.signalName, element, reason), pageKey(),
                          element);
        return false;
    }
    m_context->report(arp::studio::MessageLevel::Info, moduleName(),
                      trPage("图元 %1 关联到 %2").arg(element, binding.signalName), pageKey(), element);
    return true;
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
    const QList<AssociationIssue> issues =
        arp::canvas::checkAssociations(m_document.sceneData(), m_catalog->pointIndex());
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
    m_bindingPanel->flush();
    checkAssociations(true);
}

void PicturePage::setEditable(bool editable) {
    ConfigPage::setEditable(editable);
    const bool live = editable && !m_previewPanel->isActive();
    m_scene->setEditable(live);
    m_elementPanel->setEditable(live);
    m_bindingPanel->setEditable(live);
    m_layerPanel->setEditable(live);
    m_propsPanel->setEditable(live);
    for (int i = 0; i < m_editActions.size(); ++i) {
        m_editActions.at(i)->setEnabled(live);
    }
    emit editStateChanged();
}

QString PicturePage::statusHint() const {
    const int selected = m_scene->selectedIds().size();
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
    m_bindingPanel->rebase();
    m_editor->setGridStep(m_document.sceneData().props().gridStep);
    m_scene->setGridVisible(m_document.sceneData().props().gridVisible);
    m_scene->setSnapEnabled(m_document.sceneData().props().snapToGrid);
    m_gridAction->setChecked(m_scene->gridVisible());
    m_snapAction->setChecked(m_scene->snapEnabled());
    if (!m_previewPanel->isActive()) {
        m_scene->rebuild();
    }
    m_elementPanel->refresh();
    m_bindingPanel->refresh();
    m_layerPanel->refresh();
    m_propsPanel->refresh();
    emit editStateChanged();
    emit statusHintChanged();
}

void PicturePage::onSelectionChanged() {
    m_elementPanel->refresh();
    m_bindingPanel->refresh();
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
