#include "picture_panels.h"

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/same_model_copy_panel.h"
#include "arp/canvas/same_model_copy_service.h"
#include "arp/canvas/scene_edit.h"
#include "arp/canvas/scene_editor.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/sld_refresher.h"
#include "arp/studio/studio_context.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/ui/metrics.h"
#include "arp/ui/widgets.h"
#include "editor_scene.h"
#include "arp/canvas/picture_repository.h"
#include "store_point_catalog.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QSet>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QTableView>
#include <QTableWidget>
#include <QToolButton>
#include <QUndoStack>
#include <QVBoxLayout>

namespace arp {
namespace canvas {

namespace {

QString trPanel(const char *text) {
    return QCoreApplication::translate("arp::canvas::PicturePanels", text);
}

QDoubleSpinBox *spin(QWidget *parent, double low, double high, int decimals) {
    QDoubleSpinBox *box = new QDoubleSpinBox(parent);
    box->setRange(low, high);
    box->setDecimals(decimals);
    box->setKeyboardTracking(false);
    return box;
}

void paintSwatch(QToolButton *button, const QColor &color) {
    const int side = button->fontMetrics().height();
    QPixmap swatch(side * 2, side);
    swatch.fill(color.isValid() ? color : QColor(0, 0, 0, 0));
    if (!color.isValid()) {
        QPainter painter(&swatch);
        painter.drawRect(0, 0, swatch.width() - 1, swatch.height() - 1);
        painter.drawLine(0, swatch.height() - 1, swatch.width() - 1, 0);
    }
    button->setIcon(QIcon(swatch));
    button->setIconSize(swatch.size());
    button->setToolTip(color.isValid() ? color.name() : trPanel("缺省"));
}

}  // namespace

LayerPanel::LayerPanel(SceneEditor *editor, EditorScene *scene, QWidget *parent)
    : QWidget(parent), m_editor(editor), m_scene(scene), m_updating(false), m_table(new QTableWidget(this)) {
    const int gap = arp::ui::Metrics::gap();
    m_table->setColumnCount(3);
    m_table->setHorizontalHeaderLabels(QStringList() << trPanel("图层") << trPanel("显示") << trPanel("锁定"));
    m_table->verticalHeader()->setVisible(false);
    // 列宽按内容，表格右边多出来的宽度留空（用户 2026-11-17）。
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    const QStringList names = QStringList() << trPanel("新建") << trPanel("重命名") << trPanel("删除")
                                            << trPanel("选中图元移到此层");
    QHBoxLayout *buttons = new QHBoxLayout;
    for (int i = 0; i < names.size(); ++i) {
        QPushButton *button = new QPushButton(names.at(i), this);
        m_buttons.append(button);
        buttons->addWidget(button);
    }
    buttons->addStretch(1);
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap, gap, gap, gap);
    root->setSpacing(gap);
    root->addWidget(m_table, 1);
    root->addLayout(buttons);
    root->addWidget(new arp::ui::WrapLabel(trPanel("选中的那一层用来放新图元。"), this));

    connect(m_buttons.at(0), &QPushButton::clicked, this, [this]() {
        bool ok = false;
        const QString name = QInputDialog::getText(this, trPanel("新建图层"), trPanel("图层名称"), QLineEdit::Normal,
                                                   QString(), &ok);
        if (ok && !name.trimmed().isEmpty()) {
            m_scene->setCurrentLayer(m_editor->addLayer(name.trimmed()));
        }
    });
    connect(m_buttons.at(1), &QPushButton::clicked, this, [this]() {
        const QString id = currentLayerId();
        bool ok = false;
        const QString name = QInputDialog::getText(this, trPanel("重命名图层"), trPanel("图层名称"),
                                                   QLineEdit::Normal, QString(), &ok);
        if (ok && !id.isEmpty() && !name.trimmed().isEmpty()) {
            m_editor->renameLayer(id, name.trimmed());
        }
    });
    connect(m_buttons.at(2), &QPushButton::clicked, this, [this]() { m_editor->removeLayer(currentLayerId()); });
    connect(m_buttons.at(3), &QPushButton::clicked, this,
            [this]() { m_editor->moveToLayer(m_scene->selectedIds(), currentLayerId()); });
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (m_updating || item->column() == 0) {
            return;
        }
        const QString id = m_table->item(item->row(), 0)->data(Qt::UserRole).toString();
        const bool on = item->checkState() == Qt::Checked;
        if (item->column() == 1) {
            m_editor->setLayerVisible(id, on);
        } else {
            m_editor->setLayerLocked(id, on);
        }
    });
    connect(m_table, &QTableWidget::currentCellChanged, this, [this](int, int, int, int) {
        if (!m_updating) {
            m_scene->setCurrentLayer(currentLayerId());
        }
    });
    refresh();
}

QString LayerPanel::currentLayerId() const {
    const int row = m_table->currentRow();
    return row < 0 || m_table->item(row, 0) == nullptr ? QString()
                                                       : m_table->item(row, 0)->data(Qt::UserRole).toString();
}

void LayerPanel::refresh() {
    m_updating = true;
    const QList<CanvasLayer> &layers = m_scene->document()->sceneData().layers();
    const QString current = m_scene->currentLayer();
    m_table->setRowCount(layers.size());
    for (int i = 0; i < layers.size(); ++i) {
        QTableWidgetItem *name = new QTableWidgetItem(layers.at(i).name);
        name->setData(Qt::UserRole, layers.at(i).id);
        m_table->setItem(i, 0, name);
        QTableWidgetItem *visible = new QTableWidgetItem;
        visible->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
        visible->setCheckState(layers.at(i).visible ? Qt::Checked : Qt::Unchecked);
        m_table->setItem(i, 1, visible);
        QTableWidgetItem *locked = new QTableWidgetItem;
        locked->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
        locked->setCheckState(layers.at(i).locked ? Qt::Checked : Qt::Unchecked);
        m_table->setItem(i, 2, locked);
        if (layers.at(i).id == current) {
            m_table->setCurrentCell(i, 0);
        }
    }
    m_updating = false;
}

void LayerPanel::setEditable(bool editable) {
    m_table->setEnabled(editable);
    for (int i = 0; i < m_buttons.size(); ++i) {
        m_buttons.at(i)->setEnabled(editable);
    }
}

PicturePropsPanel::PicturePropsPanel(SceneEditor *editor, EditorScene *scene, QWidget *parent)
    : QWidget(parent), m_editor(editor), m_scene(scene) {
    const int gap = arp::ui::Metrics::gap();
    m_width = spin(this, 0.0, 100000.0, 0);
    m_height = spin(this, 0.0, 100000.0, 0);
    m_width->setSpecialValueText(trPanel("按图元范围"));
    m_height->setSpecialValueText(trPanel("按图元范围"));
    m_background = new QToolButton(this);
    m_grid = spin(this, 1.0, 200.0, 0);
    m_gridVisible = new QCheckBox(trPanel("显示网格"), this);
    m_snap = new QCheckBox(trPanel("吸附到网格"), this);
    QFormLayout *form = new QFormLayout(this);
    form->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    form->addRow(trPanel("宽"), m_width);
    form->addRow(trPanel("高"), m_height);
    form->addRow(trPanel("背景色"), m_background);
    form->addRow(trPanel("网格间距"), m_grid);
    form->addRow(QString(), m_gridVisible);
    form->addRow(QString(), m_snap);
    m_width->setObjectName(QStringLiteral("picture.width"));
    m_height->setObjectName(QStringLiteral("picture.height"));
    m_grid->setObjectName(QStringLiteral("picture.grid"));
    connect(m_background, &QToolButton::clicked, this, [this]() {
        const QColor color = QColorDialog::getColor(Qt::black, this, trPanel("背景色"));
        if (color.isValid()) {
            m_props.background = color;
            paintSwatch(m_background, color);
        }
    });
    refresh();
}

void PicturePropsPanel::collect() {
    m_props.width = m_width->value();
    m_props.height = m_height->value();
    m_props.gridStep = m_grid->value();
    m_props.gridVisible = m_gridVisible->isChecked();
    m_props.snapToGrid = m_snap->isChecked();
}

bool PicturePropsPanel::commit() {
    if (!isEnabled()) {
        return false;
    }
    collect();
    const CanvasPictureProps props = m_props;
    return m_editor->edit(trPanel("修改画面属性"), [props](CanvasSceneData &d) -> int {
        const CanvasPictureProps before = d.props();
        d.props() = props;
        return before.width != props.width || before.height != props.height ||
                       before.background != props.background || before.gridStep != props.gridStep ||
                       before.gridVisible != props.gridVisible ||
                       before.snapToGrid != props.snapToGrid
                   ? 1
                   : 0;
    });
}

void PicturePropsPanel::refresh() {
    m_props = m_scene->document()->sceneData().props();
    m_width->setValue(m_props.width);
    m_height->setValue(m_props.height);
    paintSwatch(m_background, m_props.background);
    m_grid->setValue(m_props.gridStep);
    m_gridVisible->setChecked(m_props.gridVisible);
    m_snap->setChecked(m_props.snapToGrid);
}

PicturePropsDialog::PicturePropsDialog(SceneEditor *editor, EditorScene *scene, QWidget *parent)
    : QDialog(parent), m_panel(new PicturePropsPanel(editor, scene, this)), m_apply(nullptr) {
    setObjectName(QStringLiteral("picture.propsDialog"));
    setWindowTitle(trPanel("画面属性"));
    // 模态：开着时不能动画布（用户 2026-11-13 要求）。
    setWindowModality(Qt::WindowModal);
    QDialogButtonBox *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply, this);
    buttons->button(QDialogButtonBox::Ok)->setText(trPanel("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(trPanel("取消"));
    m_apply = buttons->button(QDialogButtonBox::Apply);
    m_apply->setText(trPanel("应用"));
    m_apply->setObjectName(QStringLiteral("picture.propsApply"));
    const int gap = arp::ui::Metrics::gap();
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    root->setSpacing(gap * 2);
    root->addWidget(m_panel, 1);
    root->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() {
        m_panel->commit();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_apply, &QPushButton::clicked, this, [this]() { m_panel->commit(); });
}

PicturePropsPanel *PicturePropsDialog::panel() const { return m_panel; }

void PicturePropsDialog::present(bool editable) {
    m_panel->refresh();
    m_panel->setEditable(editable);
    m_apply->setEnabled(editable);
    open();
}

void PicturePropsPanel::setEditable(bool editable) {
    setEnabled(editable);
}

PreviewPanel::PreviewPanel(CanvasDocument *document, EditorScene *scene, StorePointCatalog *catalog,
                           QWidget *parent)
    : QWidget(parent),
      m_document(document),
      m_scene(scene),
      m_catalog(catalog),
      m_refresher(new SldRefresher(this)),
      m_table(new QTableWidget(this)),
      m_active(false),
      m_filling(false) {
    const int gap = arp::ui::Metrics::gap();
    // 信号一列写点的完整描述（厂站 / 间隔 / 装置 / 信号名），不写点号（用户 2026-11-17）。
    m_table->setColumnCount(4);
    m_table->setHorizontalHeaderLabels(QStringList() << trPanel("图元") << trPanel("类型") << trPanel("信号")
                                                     << trPanel("值"));
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap, gap, gap, gap);
    root->setSpacing(gap);
    root->addWidget(m_table, 1);
    m_refresher->setSource(&m_source);
    m_refresher->setPeriodMs(250);
    connect(m_refresher, &SldRefresher::stateChanged, scene, &WiringScene::applyDisplayState);
    connect(m_refresher, &SldRefresher::flashPhaseChanged, scene, &WiringScene::setFlashPhase);
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (m_filling || item->column() != 3) {
            return;
        }
        const bool digital = m_table->item(item->row(), 1)->data(Qt::UserRole).toBool();
        setPointValue(digital, m_table->item(item->row(), 2)->data(Qt::UserRole).toLongLong(),
                      item->text().toDouble());
    });
}

PreviewPanel::~PreviewPanel() {
    m_refresher->stop();
}

bool PreviewPanel::isActive() const {
    return m_active;
}

void PreviewPanel::fillTable() {
    m_filling = true;
    const QList<PointBinding> &bindings = m_document->sceneData().bindings();
    m_table->setRowCount(0);
    for (int i = 0; i < bindings.size(); ++i) {
        const PointBinding &b = bindings.at(i);
        const bool digital = b.tableKind == PointTableKind::RtDigital;
        if (!digital && b.tableKind != PointTableKind::RtAnalog) {
            continue;
        }
        const int row = m_table->rowCount();
        m_table->insertRow(row);
        QTableWidgetItem *element = new QTableWidgetItem(elementTitle(b.elementId));
        element->setFlags(Qt::ItemIsEnabled);
        QTableWidgetItem *kind = new QTableWidgetItem(pointTableTitle(b.tableKind));
        kind->setData(Qt::UserRole, digital);
        kind->setFlags(Qt::ItemIsEnabled);
        QTableWidgetItem *signal = new QTableWidgetItem(signalDescription(b));
        signal->setData(Qt::UserRole, b.signalId);
        signal->setFlags(Qt::ItemIsEnabled);
        arp::realtime::LivePoint point;
        const bool known = digital ? m_source.digital(b.signalId, &point) : m_source.analog(b.signalId, &point);
        QTableWidgetItem *value = new QTableWidgetItem(QString::number(known ? point.value : 0.0));
        m_table->setItem(row, 0, element);
        m_table->setItem(row, 1, kind);
        m_table->setItem(row, 2, signal);
        m_table->setItem(row, 3, value);
    }
    m_filling = false;
}

QString PreviewPanel::elementTitle(const QString &elementId) const {
    const QList<CanvasElement> &elements = m_document->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        const CanvasElement &e = elements.at(i);
        if (e.id != elementId) {
            continue;
        }
        if (!e.label.trimmed().isEmpty()) {
            return e.label.trimmed();
        }
        const QString kindName =
            symbols::SymbolKindTable::info(static_cast<symbols::SymbolKind>(e.graId)).name;
        return kindName.isEmpty() ? elementId : kindName;
    }
    return elementId;
}

/* 厂站 / 间隔 / 装置 / 信号名，缺的一段不写；点不在点表里时写点表名和点号。 */
QString PreviewPanel::signalDescription(const PointBinding &binding) const {
    PointPlace place;
    if (m_catalog->pointPlace(binding.tableKind, binding.signalId, &place)) {
        QStringList parts;
        const QString names[] = {place.siteName, place.bayName, place.unitName, place.signalName};
        for (int i = 0; i < 4; ++i) {
            if (!names[i].trimmed().isEmpty()) {
                parts << names[i].trimmed();
            }
        }
        if (!parts.isEmpty()) {
            return parts.join(QStringLiteral(" / "));
        }
    }
    if (!binding.signalName.trimmed().isEmpty()) {
        return binding.signalName.trimmed();
    }
    return trPanel("%1 %2").arg(pointTableTitle(binding.tableKind)).arg(binding.signalId);
}

void PreviewPanel::setActive(bool active) {
    if (active == m_active) {
        return;
    }
    m_active = active;
    if (!active) {
        m_refresher->stop();
        m_scene->setRuntimeLook(false);
        m_scene->rebuild();
        return;
    }
    m_scene->setRuntimeLook(true);
    m_refresher->setBindings(compileBindings(m_document->sceneData(), m_catalog->runtimeCatalog()));
    fillTable();
    m_refresher->start();
    m_refresher->refreshAt(QDateTime::currentMSecsSinceEpoch());
}

void PreviewPanel::setPointValue(bool digital, qint64 signalId, double value) {
    arp::realtime::LivePoint point;
    point.value = value;
    point.timeTag = QDateTime::currentMSecsSinceEpoch();
    if (digital) {
        m_source.setDigital(signalId, point);
    } else {
        m_source.setAnalog(signalId, point);
    }
    if (m_active) {
        m_refresher->refreshAt(QDateTime::currentMSecsSinceEpoch());
    }
}

SameModelCopyDialog::SameModelCopyDialog(SceneEditor *editor, CanvasDocument *document, StorePointCatalog *catalog,
                                         QWidget *parent, const QStringList &onlyIds, bool rebind)
    : QDialog(parent),
      m_editor(editor),
      m_document(document),
      m_catalog(catalog),
      m_source(new QComboBox(this)),
      m_target(new QComboBox(this)),
      m_rows(new QTableView(this)),
      m_model(new RemapPreviewModel(this)),
      m_status(new QLabel(this)),
      m_apply(nullptr),
      m_template(new SameModelTemplate),
      m_onlyIds(onlyIds),
      m_rebind(rebind) {
    setWindowTitle(rebind ? trPanel("替换装置关联") : trPanel("按间隔复制"));
    const SameModelCopyService service(catalog);
    const QList<qint64> sources = service.sourceEquipIdsOnDiagram(*document);
    // 只处理选中的图元时，源设备只列选中的图元关联的设备。
    QSet<qint64> selected;
    for (int i = 0; i < document->sceneData().elements().size(); ++i) {
        const CanvasElement &e = document->sceneData().elements().at(i);
        if (onlyIds.contains(e.id)) {
            const PointBinding *b = document->sceneData().bindingForElement(e.id);
            selected.insert(e.equipId);
            if (b != nullptr) {
                selected.insert(b->equipId);
            }
        }
    }
    for (int i = 0; i < sources.size(); ++i) {
        if (!onlyIds.isEmpty() && !selected.contains(sources.at(i))) {
            continue;
        }
        CfgEquipRow row;
        catalog->findEquip(sources.at(i), &row);
        m_source->addItem(row.EQUIPNAME.isEmpty() ? QString::number(sources.at(i)) : row.EQUIPNAME,
                          sources.at(i));
    }
    m_rows->setModel(m_model);
    m_rows->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_status->setWordWrap(true);
    QFormLayout *form = new QFormLayout;
    form->addRow(rebind ? trPanel("原设备") : trPanel("从（画面上已有的设备）"), m_source);
    form->addRow(rebind ? trPanel("换成（同型号的设备）") : trPanel("复制到（同型号的设备）"), m_target);
    QPushButton *previewButton = new QPushButton(trPanel("预览"), this);
    QDialogButtonBox *buttons = new QDialogButtonBox(this);
    m_apply = buttons->addButton(rebind ? trPanel("替换") : trPanel("复制"), QDialogButtonBox::AcceptRole);
    buttons->addButton(trPanel("取消"), QDialogButtonBox::RejectRole);
    m_apply->setEnabled(false);
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setSpacing(arp::ui::Metrics::gap() * 2);
    root->addLayout(form);
    root->addWidget(previewButton, 0, Qt::AlignLeft);
    root->addWidget(m_rows, 1);
    root->addWidget(m_status);
    root->addWidget(buttons);
    connect(m_source, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this](int) { refillTargets(); });
    connect(previewButton, &QPushButton::clicked, this, [this]() { preview(); });
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() { confirm(); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    refillTargets();
    const QFontMetrics metrics(font());
    resize(metrics.averageCharWidth() * 100, metrics.height() * 28);
}

SameModelCopyDialog::~SameModelCopyDialog() {
    delete m_template;
}

void SameModelCopyDialog::refillTargets() {
    m_target->clear();
    m_apply->setEnabled(false);
    const qint64 source = m_source->currentData().toLongLong();
    if (source <= 0) {
        m_status->setText(trPanel("画面上还没有关联了设备的图元，先把「设备」页签里的设备拖到画面上。"));
        return;
    }
    const SameModelCopyService service(m_catalog);
    QString error;
    if (!service.buildTemplate(*m_document, source, m_onlyIds, m_template, &error)) {
        m_status->setText(error);
        return;
    }
    const QList<CfgEquipRow> equips = m_catalog->equipRows();
    for (int i = 0; i < equips.size(); ++i) {
        EquipModelKey key;
        if (equips.at(i).EQUIPID != source && m_catalog->resolveEquipModelKey(equips.at(i).EQUIPID, &key) &&
            key.equipType == m_template->modelKey.equipType && key.unitModelId == m_template->modelKey.unitModelId) {
            m_target->addItem(equips.at(i).EQUIPNAME.isEmpty() ? QString::number(equips.at(i).EQUIPID)
                                                                : equips.at(i).EQUIPNAME,
                              equips.at(i).EQUIPID);
        }
    }
    m_status->setText(m_target->count() == 0 ? trPanel("没有同型号的其他设备。") : QString());
}

void SameModelCopyDialog::preview() {
    const qint64 target = m_target->currentData().toLongLong();
    QList<SameModelRemapRow> rows;
    QString error;
    const SameModelCopyService service(m_catalog);
    if (target <= 0 || !service.previewRemap(*m_document, *m_template, target, &rows, &error)) {
        m_status->setText(error.isEmpty() ? trPanel("先选要复制到的设备。") : error);
        m_apply->setEnabled(false);
        return;
    }
    m_model->setRows(rows);
    const int missing = countMissingRemapRows(rows);
    m_status->setText(missing > 0
                          ? (m_rebind ? trPanel("%1 个点在目标设备上找不到对应的点，不能替换。")
                                      : trPanel("%1 个点在目标设备上找不到对应的点，不能复制。"))
                                .arg(missing)
                          : trPanel("%1 个点全部能对上。").arg(rows.size()));
    m_apply->setEnabled(missing == 0);
}

void SameModelCopyDialog::confirm() {
    const qint64 target = m_target->currentData().toLongLong();
    const CanvasSceneData before = m_document->sceneData();
    QString error;
    const SameModelCopyService service(m_catalog);
    if (m_rebind) {
        if (!service.applyRebind(m_document, *m_template, target, m_model->rows(), &error)) {
            m_status->setText(error);
            return;
        }
        m_editor->commitLiveEdit(trPanel("替换装置关联"), before);
        accept();
        return;
    }
    const qreal offset = m_editor->gridStep() * 4.0;
    if (!service.applyCopy(m_document, *m_template, target, m_model->rows(), QPointF(offset, offset), &error)) {
        m_status->setText(error);
        return;
    }
    m_editor->commitLiveEdit(trPanel("按间隔复制"), before);
    accept();
}

}  // namespace canvas
}  // namespace arp
