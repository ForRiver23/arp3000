#include "picture_panels.h"

#include "arp/canvas/document.h"
#include "arp/canvas/chart_style.h"
#include "arp/canvas/table_style.h"
#include "arp/canvas/remap_preview_model.h"
#include "arp/canvas/model_copy_service.h"
#include "arp/canvas/scene_edit.h"
#include "arp/canvas/scene_editor.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/sld_refresher.h"
#include "arp/studio/studio_context.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/symbols/symbol_renderer.h"
#include "arp/ui/metrics.h"
#include "arp/ui/symbol_colors.h"
#include "arp/ui/widgets.h"
#include "color_button.h"
#include "editor_scene.h"
#include "arp/canvas/picture_repository.h"
#include "store_point_catalog.h"

#include <QCheckBox>
#include <QRadioButton>
#include <QImage>
#include <QPair>
#include <QGridLayout>
#include <QFileInfo>
#include <QFileDialog>
#include <QFile>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QSet>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QWindow>
#include <QScrollArea>
#include <QSpinBox>
#include <QTableView>
#include <QTableWidget>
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
    const QList<Layer> &layers = m_scene->document()->sceneData().layers();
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
    // 版面照 NS3000 的「画面属性」（用户 2026-11-17 截图）：长宽、背景、比例、刷新间隔、选项、图层。
    const int gap = arp::ui::Metrics::gap();
    m_width = spin(this, 0.0, 100000.0, 0);
    m_height = spin(this, 0.0, 100000.0, 0);
    m_width->setSpecialValueText(trPanel("按图元范围"));
    m_height->setSpecialValueText(trPanel("按图元范围"));
    m_width->setSuffix(trPanel(" 像素"));
    m_height->setSuffix(trPanel(" 像素"));
    // 背景颜色按钮同属性窗里的颜色按钮（color_button.h）：「缺省」是运行画面的纯黑底。
    m_background = new ColorButton(trPanel("缺省"), trPanel("背景颜色"), this);
    m_background->setFallback(arp::ui::SymbolColors::runtimeBackground());
    m_background->setToolTip(trPanel("没设背景颜色时是纯黑底"));
    m_imageName = new QLineEdit(this);
    m_imageName->setReadOnly(true);
    m_imageName->setObjectName(QStringLiteral("picture.backgroundImage"));
    QPushButton *importImage = new QPushButton(trPanel("导入…"), this);
    importImage->setObjectName(QStringLiteral("picture.importImage"));
    QPushButton *clearImage = new QPushButton(trPanel("清除"), this);
    clearImage->setObjectName(QStringLiteral("picture.clearImage"));
    QHBoxLayout *imageRow = new QHBoxLayout;
    imageRow->addWidget(m_imageName, 1);
    imageRow->addWidget(importImage);
    imageRow->addWidget(clearImage);

    QGroupBox *scale = new QGroupBox(trPanel("比例"), this);
    m_fit = new QRadioButton(trPanel("自适应"), scale);
    m_fitMode = new QComboBox(scale);
    m_fitMode->addItems(QStringList() << trPanel("长与宽") << trPanel("长") << trPanel("宽"));
    m_custom = new QRadioButton(trPanel("自定义"), scale);
    m_scaleX = spin(scale, 10.0, 1000.0, 0);
    m_scaleY = spin(scale, 10.0, 1000.0, 0);
    m_scaleX->setSuffix(QStringLiteral(" %"));
    m_scaleY->setSuffix(QStringLiteral(" %"));
    QGridLayout *scaleGrid = new QGridLayout(scale);
    scaleGrid->addWidget(m_fit, 0, 0);
    scaleGrid->addWidget(m_fitMode, 0, 1, 1, 4);
    scaleGrid->addWidget(m_custom, 1, 0);
    scaleGrid->addWidget(new QLabel(trPanel("长："), scale), 1, 1);
    scaleGrid->addWidget(m_scaleX, 1, 2);
    scaleGrid->addWidget(new QLabel(trPanel("宽："), scale), 1, 3);
    scaleGrid->addWidget(m_scaleY, 1, 4);
    connect(m_fit, &QRadioButton::toggled, this, [this](bool on) {
        m_fitMode->setEnabled(on);
        m_scaleX->setEnabled(!on);
        m_scaleY->setEnabled(!on);
    });

    m_refresh = new QSpinBox(this);
    m_refresh->setRange(100, 60000);
    m_refresh->setSingleStep(100);
    m_refresh->setSuffix(trPanel(" 毫秒"));
    m_refresh->setObjectName(QStringLiteral("picture.refresh"));

    QGroupBox *options = new QGroupBox(trPanel("选项"), this);
    m_realtimeCurve = new QCheckBox(trPanel("实时曲线"), options);
    m_allowControl = new QCheckBox(trPanel("遥控允许"), options);
    m_allowSetpoint = new QCheckBox(trPanel("遥调允许"), options);
    m_allowGroundTest = new QCheckBox(trPanel("接地试跳允许"), options);
    m_allowControl->setObjectName(QStringLiteral("picture.allowControl"));
    QHBoxLayout *optionRow = new QHBoxLayout(options);
    optionRow->addWidget(m_realtimeCurve);
    optionRow->addWidget(m_allowControl);
    optionRow->addWidget(m_allowSetpoint);
    optionRow->addWidget(m_allowGroundTest);
    optionRow->addStretch(1);

    m_layerTable = new QTableWidget(this);
    m_layerTable->setObjectName(QStringLiteral("picture.layerTable"));
    m_layerTable->setColumnCount(3);
    m_layerTable->setHorizontalHeaderLabels(QStringList() << trPanel("图层") << trPanel("监控") << trPanel("五防"));
    m_layerTable->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_layerTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    const int layerLine = fontMetrics().height();
    m_layerTable->setMinimumHeight(layerLine * 4);
    m_layerTable->setMaximumHeight(layerLine * 7);

    m_grid = spin(this, 1.0, 200.0, 0);
    m_gridVisible = new QCheckBox(trPanel("显示网格"), this);
    m_snap = new QCheckBox(trPanel("吸附到网格"), this);
    QHBoxLayout *gridRow = new QHBoxLayout;
    gridRow->addWidget(m_grid);
    gridRow->addWidget(m_gridVisible);
    gridRow->addWidget(m_snap);
    gridRow->addStretch(1);

    QFormLayout *form = new QFormLayout;
    form->addRow(trPanel("画面长："), m_width);
    form->addRow(trPanel("画面宽："), m_height);
    form->addRow(trPanel("背景颜色："), m_background);
    form->addRow(trPanel("背景图片："), imageRow);
    form->addRow(trPanel("刷新间隔："), m_refresh);
    form->addRow(trPanel("网格间距："), gridRow);
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    root->setSpacing(gap * 2);
    root->addLayout(form);
    root->addWidget(scale);
    root->addWidget(options);
    root->addWidget(m_layerTable, 1);
    m_width->setObjectName(QStringLiteral("picture.width"));
    m_height->setObjectName(QStringLiteral("picture.height"));
    m_grid->setObjectName(QStringLiteral("picture.grid"));
    connect(m_background, &ColorButton::colorChanged, this,
            [this](const QColor &color) { m_props.background = color; });
    connect(importImage, &QPushButton::clicked, this, [this]() {
        const QString path =
            QFileDialog::getOpenFileName(this, trPanel("背景图片"), QString(), pictureFileFilter());
        if (!path.isEmpty() && !importBackground(path)) {
            arp::ui::Notice::warning(this, trPanel("背景图片"),
                                     trPanel("读不出这个文件里的图片。"));
        }
    });
    connect(clearImage, &QPushButton::clicked, this, [this]() {
        m_props.backgroundImage.clear();
        m_props.backgroundImageName.clear();
        showImageName();
    });
    refresh();
}

bool readPictureFile(const QString &path, QByteArray *bytes, QSize *size) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray data = file.readAll();
    const QImage image = QImage::fromData(data);
    if (image.isNull()) {
        return false;
    }
    *bytes = data;
    if (size != nullptr) {
        *size = image.size();
    }
    return true;
}

QString pictureFileFilter() {
    return trPanel("图片 (*.png *.jpg *.jpeg *.bmp *.gif)");
}

bool PicturePropsPanel::importBackground(const QString &path) {
    QByteArray bytes;
    if (!readPictureFile(path, &bytes, nullptr)) {
        return false;
    }
    m_props.backgroundImage = bytes;
    m_props.backgroundImageName = QFileInfo(path).fileName();
    showImageName();
    return true;
}

void PicturePropsPanel::showImageName() {
    m_imageName->setText(m_props.backgroundImage.isEmpty() ? QString() : m_props.backgroundImageName);
}

void PicturePropsPanel::collect() {
    m_props.width = m_width->value();
    m_props.height = m_height->value();
    m_props.gridStep = m_grid->value();
    m_props.gridVisible = m_gridVisible->isChecked();
    m_props.snapToGrid = m_snap->isChecked();
    m_props.customScale = m_custom->isChecked();
    m_props.fitMode = m_fitMode->currentIndex();
    m_props.scaleX = m_scaleX->value();
    m_props.scaleY = m_scaleY->value();
    m_props.refreshMs = m_refresh->value();
    m_props.realtimeCurve = m_realtimeCurve->isChecked();
    m_props.allowControl = m_allowControl->isChecked();
    m_props.allowSetpoint = m_allowSetpoint->isChecked();
    m_props.allowGroundTest = m_allowGroundTest->isChecked();
    for (int i = 0; i < m_layers.size() && i < m_layerTable->rowCount(); ++i) {
        m_layers[i].monitor = m_layerTable->item(i, 1)->checkState() == Qt::Checked;
        m_layers[i].interlock = m_layerTable->item(i, 2)->checkState() == Qt::Checked;
    }
}

namespace {

bool sameProps(const PictureProps &a, const PictureProps &b) {
    return a.width == b.width && a.height == b.height && a.background == b.background &&
           a.gridStep == b.gridStep && a.gridVisible == b.gridVisible && a.snapToGrid == b.snapToGrid &&
           a.backgroundImage == b.backgroundImage && a.backgroundImageName == b.backgroundImageName &&
           a.customScale == b.customScale && a.fitMode == b.fitMode && a.scaleX == b.scaleX &&
           a.scaleY == b.scaleY && a.refreshMs == b.refreshMs && a.realtimeCurve == b.realtimeCurve &&
           a.allowControl == b.allowControl && a.allowSetpoint == b.allowSetpoint &&
           a.allowGroundTest == b.allowGroundTest;
}

}  // namespace

bool PicturePropsPanel::commit() {
    if (!isEnabled()) {
        return false;
    }
    collect();
    const PictureProps props = m_props;
    const QList<Layer> flags = m_layers;
    return m_editor->edit(trPanel("修改画面属性"), [props, flags](SceneData &d) -> int {
        int changed = sameProps(d.props(), props) ? 0 : 1;
        d.props() = props;
        for (int i = 0; i < d.layers().size(); ++i) {
            for (int k = 0; k < flags.size(); ++k) {
                if (flags.at(k).id == d.layers().at(i).id &&
                    (d.layers().at(i).monitor != flags.at(k).monitor ||
                     d.layers().at(i).interlock != flags.at(k).interlock)) {
                    d.layers()[i].monitor = flags.at(k).monitor;
                    d.layers()[i].interlock = flags.at(k).interlock;
                    ++changed;
                }
            }
        }
        return changed;
    });
}

void PicturePropsPanel::refresh() {
    const SceneData &data = m_scene->document()->sceneData();
    m_props = data.props();
    m_layers = data.layers();
    m_width->setValue(m_props.width);
    m_height->setValue(m_props.height);
    m_background->setColor(m_props.background);
    showImageName();
    m_fit->setChecked(!m_props.customScale);
    m_custom->setChecked(m_props.customScale);
    m_fitMode->setCurrentIndex(qBound(0, m_props.fitMode, 2));
    m_scaleX->setValue(m_props.scaleX);
    m_scaleY->setValue(m_props.scaleY);
    m_refresh->setValue(m_props.refreshMs);
    m_realtimeCurve->setChecked(m_props.realtimeCurve);
    m_allowControl->setChecked(m_props.allowControl);
    m_allowSetpoint->setChecked(m_props.allowSetpoint);
    m_allowGroundTest->setChecked(m_props.allowGroundTest);
    m_layerTable->setRowCount(m_layers.size());
    for (int i = 0; i < m_layers.size(); ++i) {
        m_layerTable->setItem(i, 0, new QTableWidgetItem(m_layers.at(i).name));
        QTableWidgetItem *monitor = new QTableWidgetItem;
        monitor->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        monitor->setCheckState(m_layers.at(i).monitor ? Qt::Checked : Qt::Unchecked);
        m_layerTable->setItem(i, 1, monitor);
        QTableWidgetItem *interlock = new QTableWidgetItem;
        interlock->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        interlock->setCheckState(m_layers.at(i).interlock ? Qt::Checked : Qt::Unchecked);
        m_layerTable->setItem(i, 2, interlock);
    }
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
    QScrollArea *scroll = new QScrollArea(this);
    scroll->setWidget(m_panel);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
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
    root->addWidget(scroll, 1);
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
    const int gap = arp::ui::Metrics::gap();
    const int scrollBar = style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    const QSize content = m_panel->sizeHint();
    QSize size(content.width() + scrollBar + gap * 6,
               content.height() + fontMetrics().height() * 4 + gap * 6);
    const QWidget *host = parentWidget() != nullptr ? parentWidget()->window() : nullptr;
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
    resize(size);
    open();
}

void PicturePropsPanel::setEditable(bool editable) {
    setEnabled(editable);
}

PreviewPanel::PreviewPanel(Document *document, EditorScene *scene, StorePointCatalog *catalog,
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
    connect(m_refresher, &SldRefresher::chartSampled, scene, &WiringScene::applyChartSeries);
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

/* 表里列的点：图元的关联，加上不在关联里的双网 A网、B网遥信、新能源动态元件的辅助遥测、
 * 曲线第二条以后的遥测和信号表格各行的点，这些点改值也能看到画面变化。 */
QList<PointBinding> PreviewPanel::previewPoints() const {
    QList<PointBinding> points = m_document->sceneData().bindings();
    const QList<Element> &elements = m_document->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        const Element &e = elements.at(i);
        QList<QPair<PointTableKind, qint64> > extra;
        if (symbols::SymbolRenderer::isDualNet(static_cast<symbols::SymbolKind>(e.graId))) {
            extra << qMakePair(PointTableKind::RtDigital, e.netAYxId)
                  << qMakePair(PointTableKind::RtDigital, e.netBYxId);
        }
        if (symbols::SymbolRenderer::isGauge(static_cast<symbols::SymbolKind>(e.graId))) {
            extra << qMakePair(PointTableKind::RtAnalog, e.auxYcId);
        }
        if (chartKindOf(e) != ChartElementKind::None) {
            const ChartStyle style = chartStyleOf(e);
            for (int c = 1; c < style.curves.size(); ++c) {
                extra << qMakePair(PointTableKind::RtAnalog, style.curves.at(c).signalId);
            }
        }
        if (isSignalTable(e.graId)) {
            // 信号表格各行的点（用户 2026-11-23）：预览里改值，表格那一行跟着变。
            const TableStyle table = tableStyleOf(e);
            for (int r = 0; r < table.rows.size(); ++r) {
                extra << qMakePair(tablePointKind(table.type), table.rows.at(r).signalId);
            }
        }
        for (int k = 0; k < extra.size(); ++k) {
            if (extra.at(k).second <= 0) {
                continue;
            }
            PointBinding point;
            point.elementId = e.id;
            point.tableKind = extra.at(k).first;
            point.signalId = extra.at(k).second;
            points.append(point);
        }
    }
    return points;
}

void PreviewPanel::fillTable() {
    m_filling = true;
    const QList<PointBinding> bindings = previewPoints();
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
    const QList<Element> &elements = m_document->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        const Element &e = elements.at(i);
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

SameModelCopyDialog::SameModelCopyDialog(SceneEditor *editor, Document *document, StorePointCatalog *catalog,
                                         QWidget *parent, const QStringList &onlyIds, bool rebind)
    : QDialog(parent),
      m_editor(editor),
      m_document(document),
      m_catalog(catalog),
      m_source(new QComboBox(this)),
      m_target(new QComboBox(this)),
      m_rows(new QTableView(this)),
      m_model(new RemapPreviewModel(this)),
      m_status(new arp::ui::StatusLabel(QString(), this)),
      m_apply(nullptr),
      m_template(new ModelTemplate),
      m_onlyIds(onlyIds),
      m_rebind(rebind) {
    setWindowTitle(rebind ? trPanel("替换装置关联") : trPanel("按间隔复制"));
    const ModelCopyService service(catalog);
    const QList<qint64> sources = service.sourceEquipIdsOnDiagram(*document);
    // 只处理选中的图元时，源设备只列选中的图元关联的设备。
    QSet<qint64> selected;
    for (int i = 0; i < document->sceneData().elements().size(); ++i) {
        const Element &e = document->sceneData().elements().at(i);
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
    form->addRow(rebind ? trPanel("原设备：") : trPanel("从（画面上已有的设备）："), m_source);
    form->addRow(rebind ? trPanel("换成（同型号的设备）：") : trPanel("复制到（同型号的设备）："),
                 m_target);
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
    connect(m_target, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this](int) {
                m_apply->setEnabled(false);
                m_model->setRows(QList<ModelRemapRow>());
                m_status->setText(QString());
                m_status->setTone(arp::ui::StatusTone::Normal);
            });
    connect(previewButton, &QPushButton::clicked, this, [this]() { preview(); });
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() { confirm(); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    refillTargets();
    const QFontMetrics metrics(font());
    QSize size(metrics.averageCharWidth() * 100, metrics.height() * 24);
    const QWidget *host = parentWidget() != nullptr ? parentWidget()->window() : nullptr;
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
    resize(size);
}

namespace {

void showStatus(arp::ui::StatusLabel *label, const QString &text, arp::ui::StatusTone tone) {
    label->setText(text);
    label->setTone(text.isEmpty() ? arp::ui::StatusTone::Normal : tone);
}

}  // namespace

SameModelCopyDialog::~SameModelCopyDialog() {
    delete m_template;
}

void SameModelCopyDialog::refillTargets() {
    m_target->clear();
    m_apply->setEnabled(false);
    const qint64 source = m_source->currentData().toLongLong();
    if (source <= 0) {
        showStatus(m_status,
                   trPanel("画面上还没有关联了设备的图元，先把「设备」页签里的设备拖到画面上。"),
                   arp::ui::StatusTone::LowAlarm);
        return;
    }
    const ModelCopyService service(m_catalog);
    QString error;
    if (!service.buildTemplate(*m_document, source, m_onlyIds, m_template, &error)) {
        showStatus(m_status, error, arp::ui::StatusTone::Alarm);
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
    showStatus(m_status, m_target->count() == 0 ? trPanel("没有同型号的其他设备。") : QString(),
               arp::ui::StatusTone::LowAlarm);
}

void SameModelCopyDialog::preview() {
    const qint64 target = m_target->currentData().toLongLong();
    QList<ModelRemapRow> rows;
    QString error;
    const ModelCopyService service(m_catalog);
    if (target <= 0 || !service.previewRemap(*m_document, *m_template, target, &rows, &error)) {
        if (error.isEmpty()) {
            showStatus(m_status, trPanel("先选要复制到的设备。"), arp::ui::StatusTone::LowAlarm);
        } else {
            showStatus(m_status, error, arp::ui::StatusTone::Alarm);
        }
        m_apply->setEnabled(false);
        return;
    }
    m_model->setRows(rows);
    const int missing = countMissingRemapRows(rows);
    showStatus(m_status,
               missing > 0
                   ? (m_rebind ? trPanel("%1 个点在目标设备上找不到对应的点，不能替换。")
                               : trPanel("%1 个点在目标设备上找不到对应的点，不能复制。"))
                         .arg(missing)
                   : trPanel("%1 个点全部能对上。").arg(rows.size()),
               missing > 0 ? arp::ui::StatusTone::Alarm : arp::ui::StatusTone::Normal);
    m_apply->setEnabled(missing == 0);
}

void SameModelCopyDialog::confirm() {
    const qint64 target = m_target->currentData().toLongLong();
    const SceneData before = m_document->sceneData();
    QString error;
    const ModelCopyService service(m_catalog);
    if (m_rebind) {
        if (!service.applyRebind(m_document, *m_template, target, m_model->rows(), &error)) {
            showStatus(m_status, error, arp::ui::StatusTone::Alarm);
            return;
        }
        m_editor->commitLiveEdit(trPanel("替换装置关联"), before);
        accept();
        return;
    }
    const qreal offset = m_editor->gridStep() * 4.0;
    if (!service.applyCopy(m_document, *m_template, target, m_model->rows(), QPointF(offset, offset), &error)) {
        showStatus(m_status, error, arp::ui::StatusTone::Alarm);
        return;
    }
    m_editor->commitLiveEdit(trPanel("按间隔复制"), before);
    accept();
}

}  // namespace canvas
}  // namespace arp
