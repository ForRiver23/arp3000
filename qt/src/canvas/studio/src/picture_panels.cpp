#include "picture_panels.h"

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/chart_bind_panel.h"
#include "arp/canvas/point_bind_panel.h"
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
#include "picture_repository.h"
#include "store_point_catalog.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFontComboBox>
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
#include <QScrollArea>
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

CanvasElement *findElement(CanvasSceneData &data, const QString &id) {
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            return &data.elements()[i];
        }
    }
    return nullptr;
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

QWidget *scrolled(QWidget *body, QWidget *parent) {
    QScrollArea *area = new QScrollArea(parent);
    area->setWidget(body);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    return area;
}

}  // namespace

ElementPanel::ElementPanel(SceneEditor *editor, EditorScene *scene, arp::studio::StudioContext *context,
                           QWidget *parent)
    : QWidget(parent),
      m_editor(editor),
      m_scene(scene),
      m_context(context),
      m_updating(false),
      m_editable(false) {
    build();
    refresh();
}

void ElementPanel::build() {
    const int gap = arp::ui::Metrics::gap();
    m_summary = new QLabel(this);
    m_summary->setWordWrap(true);
    m_form = new QWidget(this);
    QVBoxLayout *formRoot = new QVBoxLayout(m_form);
    formRoot->setContentsMargins(0, 0, 0, 0);
    formRoot->setSpacing(gap * 2);

    QGroupBox *basic = new QGroupBox(trPanel("图元"), m_form);
    QFormLayout *basicForm = new QFormLayout(basic);
    m_label = new QLineEdit(basic);
    m_kind = new QLabel(basic);
    m_x = spin(basic, -100000.0, 100000.0, 1);
    m_y = spin(basic, -100000.0, 100000.0, 1);
    m_width = spin(basic, 0.0, 100000.0, 1);
    m_height = spin(basic, 0.0, 100000.0, 1);
    m_width->setSpecialValueText(trPanel("缺省"));
    m_height->setSpecialValueText(trPanel("缺省"));
    m_rotation = new QComboBox(basic);
    m_rotation->addItems(QStringList() << QStringLiteral("0°") << QStringLiteral("90°") << QStringLiteral("180°")
                                       << QStringLiteral("270°"));
    m_flipX = new QCheckBox(trPanel("水平翻转"), basic);
    m_flipY = new QCheckBox(trPanel("垂直翻转"), basic);
    m_locked = new QCheckBox(trPanel("锁定"), basic);
    m_voltage = spin(basic, 0.0, 1000.0, 1);
    m_voltage->setSuffix(QStringLiteral(" kV"));
    m_voltage->setSpecialValueText(trPanel("不着色"));
    m_handcart = new QCheckBox(trPanel("手车开关"), basic);
    QHBoxLayout *flips = new QHBoxLayout;
    flips->addWidget(m_flipX);
    flips->addWidget(m_flipY);
    flips->addWidget(m_locked);
    flips->addStretch(1);
    basicForm->addRow(trPanel("名称"), m_label);
    basicForm->addRow(trPanel("种类"), m_kind);
    basicForm->addRow(trPanel("X"), m_x);
    basicForm->addRow(trPanel("Y"), m_y);
    basicForm->addRow(trPanel("宽"), m_width);
    basicForm->addRow(trPanel("高"), m_height);
    basicForm->addRow(trPanel("旋转"), m_rotation);
    basicForm->addRow(QString(), flips);
    basicForm->addRow(trPanel("电压等级"), m_voltage);
    basicForm->addRow(QString(), m_handcart);

    QGroupBox *style = new QGroupBox(trPanel("样式"), m_form);
    QFormLayout *styleForm = new QFormLayout(style);
    m_lineColor = new QToolButton(style);
    m_lineWidth = spin(style, 0.0, 20.0, 1);
    m_lineStyle = new QComboBox(style);
    m_lineStyle->addItems(QStringList() << trPanel("实线") << trPanel("虚线") << trPanel("点线"));
    m_filled = new QCheckBox(trPanel("填充"), style);
    m_fillColor = new QToolButton(style);
    m_font = new QFontComboBox(style);
    m_fontSize = new QSpinBox(style);
    m_fontSize->setRange(0, 200);
    m_fontSize->setSpecialValueText(trPanel("缺省"));
    m_bold = new QCheckBox(trPanel("粗体"), style);
    m_italic = new QCheckBox(trPanel("斜体"), style);
    m_underline = new QCheckBox(trPanel("下划线"), style);
    m_align = new QComboBox(style);
    m_align->addItem(trPanel("左对齐"), int(Qt::AlignLeft | Qt::AlignVCenter));
    m_align->addItem(trPanel("居中"), int(Qt::AlignCenter));
    m_align->addItem(trPanel("右对齐"), int(Qt::AlignRight | Qt::AlignVCenter));
    m_format = new QLineEdit(style);
    m_format->setPlaceholderText(QStringLiteral("##.####"));
    m_target = new QComboBox(style);
    m_image = new QLineEdit(style);
    QHBoxLayout *fill = new QHBoxLayout;
    fill->addWidget(m_filled);
    fill->addWidget(m_fillColor);
    fill->addStretch(1);
    QHBoxLayout *fontStyle = new QHBoxLayout;
    fontStyle->addWidget(m_bold);
    fontStyle->addWidget(m_italic);
    fontStyle->addWidget(m_underline);
    fontStyle->addStretch(1);
    QPushButton *browse = new QPushButton(trPanel("选择…"), style);
    QHBoxLayout *image = new QHBoxLayout;
    image->addWidget(m_image, 1);
    image->addWidget(browse);
    styleForm->addRow(trPanel("线色"), m_lineColor);
    styleForm->addRow(trPanel("线宽"), m_lineWidth);
    styleForm->addRow(trPanel("线型"), m_lineStyle);
    styleForm->addRow(QString(), fill);
    styleForm->addRow(trPanel("字体"), m_font);
    styleForm->addRow(trPanel("字号"), m_fontSize);
    styleForm->addRow(QString(), fontStyle);
    styleForm->addRow(trPanel("文字对齐"), m_align);
    styleForm->addRow(trPanel("显示格式"), m_format);
    styleForm->addRow(trPanel("跳转画面"), m_target);
    styleForm->addRow(trPanel("图片"), image);

    formRoot->addWidget(basic);
    formRoot->addWidget(style);
    formRoot->addStretch(1);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap, gap, gap, gap);
    root->setSpacing(gap);
    root->addWidget(m_summary);
    root->addWidget(scrolled(m_form, this), 1);

    connect(m_label, &QLineEdit::editingFinished, this, [this]() {
        const QString text = m_label->text();
        apply(trPanel("修改名称"), [text](CanvasElement &e) { e.label = text; });
    });
    const struct {
        QDoubleSpinBox *box;
        int field;
    } spins[] = {{m_x, 0}, {m_y, 1}, {m_width, 2}, {m_height, 3}, {m_voltage, 4}, {m_lineWidth, 5}};
    for (size_t i = 0; i < sizeof(spins) / sizeof(spins[0]); ++i) {
        const int field = spins[i].field;
        connect(spins[i].box, static_cast<void (QDoubleSpinBox::*)(double)>(&QDoubleSpinBox::valueChanged), this,
                [this, field](double value) {
                    apply(trPanel("修改属性"), [field, value](CanvasElement &e) {
                        switch (field) {
                        case 0: e.x = value; break;
                        case 1: e.y = value; break;
                        case 2: e.width = value; break;
                        case 3: e.height = value; break;
                        case 4: e.voltageKv = value; break;
                        default: e.style.lineWidth = value; break;
                        }
                    });
                });
    }
    connect(m_rotation, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this, [this](int index) {
        apply(trPanel("旋转"), [index](CanvasElement &e) { e.rotation = index * 90; });
    });
    const struct {
        QCheckBox *box;
        int field;
    } checks[] = {{m_flipX, 0}, {m_flipY, 1},   {m_locked, 2},   {m_handcart, 3},
                  {m_filled, 4}, {m_bold, 5}, {m_italic, 6}, {m_underline, 7}};
    for (size_t i = 0; i < sizeof(checks) / sizeof(checks[0]); ++i) {
        const int field = checks[i].field;
        connect(checks[i].box, &QCheckBox::toggled, this, [this, field](bool on) {
            apply(trPanel("修改属性"), [field, on](CanvasElement &e) {
                switch (field) {
                case 0: e.flipX = on; break;
                case 1: e.flipY = on; break;
                case 2: e.locked = on; break;
                case 3: e.handcart = on; break;
                case 4: e.style.filled = on; break;
                case 5: e.style.bold = on; break;
                case 6: e.style.italic = on; break;
                default: e.style.underline = on; break;
                }
            });
        });
    }
    connect(m_lineStyle, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this, [this](int index) {
        apply(trPanel("修改线型"), [index](CanvasElement &e) { e.style.lineStyle = index + 1; });
    });
    connect(m_align, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this, [this](int index) {
        const int align = m_align->itemData(index).toInt();
        apply(trPanel("修改对齐"), [align](CanvasElement &e) { e.style.textAlign = align; });
    });
    connect(m_font, &QFontComboBox::currentFontChanged, this, [this](const QFont &font) {
        const QString family = font.family();
        apply(trPanel("修改字体"), [family](CanvasElement &e) { e.style.fontFamily = family; });
    });
    connect(m_fontSize, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), this, [this](int size) {
        apply(trPanel("修改字号"), [size](CanvasElement &e) { e.style.fontPointSize = size; });
    });
    connect(m_format, &QLineEdit::editingFinished, this, [this]() {
        const QString format = m_format->text().trimmed();
        apply(trPanel("修改显示格式"), [format](CanvasElement &e) { e.style.valueFormat = format; });
    });
    connect(m_target, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this, [this](int index) {
        const qint64 target = m_target->itemData(index).toLongLong();
        apply(trPanel("修改跳转画面"), [target](CanvasElement &e) { e.style.targetPicId = target; });
    });
    connect(m_image, &QLineEdit::editingFinished, this, [this]() {
        const QString path = m_image->text().trimmed();
        apply(trPanel("修改图片"), [path](CanvasElement &e) { e.style.imagePath = path; });
    });
    connect(browse, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(this, trPanel("选择图片"), QString(),
                                                          trPanel("图片 (*.png *.jpg *.bmp *.svg)"));
        if (!path.isEmpty()) {
            m_image->setText(path);
            apply(trPanel("修改图片"), [path](CanvasElement &e) { e.style.imagePath = path; });
        }
    });
    connect(m_lineColor, &QToolButton::clicked, this, [this]() { chooseColor(false); });
    connect(m_fillColor, &QToolButton::clicked, this, [this]() { chooseColor(true); });
}

QString ElementPanel::selectedId() const {
    const QStringList ids = m_scene->selectedIds();
    return ids.size() == 1 ? ids.first() : QString();
}

void ElementPanel::apply(const QString &text, const std::function<void(CanvasElement &)> &change) {
    const QString id = selectedId();
    if (m_updating || !m_editable || id.isEmpty()) {
        return;
    }
    m_editor->edit(text, [id, change](CanvasSceneData &d) -> int {
        CanvasElement *e = findElement(d, id);
        if (e == nullptr) {
            return 0;
        }
        const CanvasElement before = *e;
        change(*e);
        CanvasSceneData probe;
        probe.elements().append(before);
        CanvasSceneData after;
        after.elements().append(*e);
        return probe.toQtContent() == after.toQtContent() ? 0 : 1;
    });
}

void ElementPanel::chooseColor(bool fill) {
    const QString id = selectedId();
    if (id.isEmpty() || !m_editable) {
        return;
    }
    const QColor color = QColorDialog::getColor(Qt::white, this, fill ? trPanel("填充色") : trPanel("线色"));
    if (!color.isValid()) {
        return;
    }
    apply(fill ? trPanel("修改填充色") : trPanel("修改线色"), [fill, color](CanvasElement &e) {
        if (fill) {
            e.style.fillColor = color;
            e.style.filled = true;
        } else {
            e.style.lineColor = color;
        }
    });
}

void ElementPanel::setEditable(bool editable) {
    m_editable = editable;
    m_form->setEnabled(editable);
}

void ElementPanel::refresh() {
    const QStringList ids = m_scene->selectedIds();
    m_updating = true;
    if (ids.size() != 1) {
        m_summary->setText(ids.isEmpty() ? trPanel("在画布上选中一个图元，这里显示它的属性。")
                                         : trPanel("选中了 %1 个图元。对齐、分布、组合在「排列」菜单里。").arg(ids.size()));
        m_form->setVisible(false);
        m_updating = false;
        return;
    }
    const CanvasSceneData &data = m_scene->document()->sceneData();
    const CanvasElement *element = nullptr;
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == ids.first()) {
            element = &data.elements().at(i);
        }
    }
    if (element == nullptr) {
        m_form->setVisible(false);
        m_updating = false;
        return;
    }
    m_form->setVisible(true);
    m_summary->setText(trPanel("图元 %1").arg(element->id));
    m_label->setText(element->label);
    const QString shape = shapeKindOf(*element);
    m_kind->setText(shape.isEmpty() ? QStringLiteral("%1（%2）")
                                          .arg(symbols::SymbolKindTable::info(
                                                   static_cast<symbols::SymbolKind>(element->graId)).name)
                                          .arg(element->graId)
                                    : trPanel("基本图形 %1").arg(shape));
    m_x->setValue(element->x);
    m_y->setValue(element->y);
    m_width->setValue(element->width);
    m_height->setValue(element->height);
    m_rotation->setCurrentIndex((element->rotation / 90) % 4);
    m_flipX->setChecked(element->flipX);
    m_flipY->setChecked(element->flipY);
    m_locked->setChecked(element->locked);
    m_voltage->setValue(element->voltageKv);
    m_handcart->setChecked(element->handcart);
    paintSwatch(m_lineColor, element->style.lineColor);
    m_lineWidth->setValue(element->style.lineWidth);
    m_lineStyle->setCurrentIndex(qBound(0, element->style.lineStyle - 1, 2));
    m_filled->setChecked(element->style.filled);
    paintSwatch(m_fillColor, element->style.fillColor);
    if (!element->style.fontFamily.isEmpty()) {
        m_font->setCurrentFont(QFont(element->style.fontFamily));
    }
    m_fontSize->setValue(element->style.fontPointSize);
    m_bold->setChecked(element->style.bold);
    m_italic->setChecked(element->style.italic);
    m_underline->setChecked(element->style.underline);
    m_align->setCurrentIndex(qMax(0, m_align->findData(element->style.textAlign)));
    m_format->setText(element->style.valueFormat);
    m_target->clear();
    m_target->addItem(trPanel("不跳转"), qint64(0));
    const QList<PictureEntry> pictures = PictureRepository::of(m_context)->pictures();
    for (int i = 0; i < pictures.size(); ++i) {
        m_target->addItem(pictures.at(i).name, pictures.at(i).picId);
    }
    m_target->setCurrentIndex(qMax(0, m_target->findData(element->style.targetPicId)));
    m_image->setText(element->style.imagePath);
    m_updating = false;
}

BindingPanel::BindingPanel(SceneEditor *editor, EditorScene *scene, CanvasDocument *document,
                           StorePointCatalog *catalog, arp::studio::StudioContext *context, const QString &pageKey,
                           QWidget *parent)
    : QWidget(parent),
      m_editor(editor),
      m_scene(scene),
      m_document(document),
      m_catalog(catalog),
      m_context(context),
      m_pageKey(pageKey),
      m_index(-1),
      m_current(new QLabel(this)),
      m_clear(new QPushButton(trPanel("清除关联"), this)),
      m_copy(new QPushButton(trPanel("按间隔复制…"), this)),
      m_points(new PointBindPanel(this)),
      m_chart(new ChartBindPanel(this)) {
    const int gap = arp::ui::Metrics::gap();
    rebase();
    m_current->setWordWrap(true);
    m_current->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_points->setDocument(document);
    m_points->setScene(scene);
    m_points->setPointTables(catalog->analogRows(), catalog->digitalRows(), catalog->controlRows(),
                             catalog->powerRows(), catalog->setRows());
    m_chart->setContext(document, scene, catalog);
    QHBoxLayout *buttons = new QHBoxLayout;
    buttons->addWidget(m_clear);
    buttons->addWidget(m_copy);
    buttons->addStretch(1);
    QWidget *body = new QWidget(this);
    QVBoxLayout *bodyLayout = new QVBoxLayout(body);
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->setSpacing(gap * 2);
    bodyLayout->addWidget(m_current);
    bodyLayout->addLayout(buttons);
    bodyLayout->addWidget(m_points, 1);
    bodyLayout->addWidget(m_chart);
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap, gap, gap, gap);
    root->addWidget(scrolled(body, this), 1);

    connect(m_points, &PointBindPanel::bindingApplied, this, [this](const QString &) { flush(); });
    connect(m_clear, &QPushButton::clicked, this, [this]() {
        if (!m_elementId.isEmpty()) {
            m_editor->clearBinding(m_elementId);
        }
    });
    connect(m_copy, &QPushButton::clicked, this, [this]() {
        flush();
        SameModelCopyDialog dialog(m_editor, m_document, m_catalog, this);
        dialog.exec();
    });
    refresh();
}

void BindingPanel::rebase() {
    m_before = m_document->sceneData();
    m_index = m_editor->undoStack()->index();
}

void BindingPanel::flush() {
    if (m_editor->undoStack()->index() == m_index) {
        m_editor->commitLiveEdit(trPanel("关联"), m_before);
    }
    rebase();
}

void BindingPanel::setEditable(bool editable) {
    m_points->setEnabled(editable);
    m_chart->setEnabled(editable);
    m_clear->setEnabled(editable);
    m_copy->setEnabled(editable);
}

void BindingPanel::refresh() {
    flush();
    const QStringList ids = m_scene->selectedIds();
    m_elementId = ids.size() == 1 ? ids.first() : QString();
    m_points->setSelectedElementId(m_elementId);
    m_chart->setSelectedElementId(m_elementId);
    describe(m_elementId);
}

void BindingPanel::describe(const QString &elementId) {
    if (elementId.isEmpty()) {
        m_current->setText(trPanel("选中一个图元后在这里看、改、清除关联。也可以把「信号」页签里的点直接拖到图元上。"));
        m_clear->setVisible(false);
        return;
    }
    const PointBinding *binding = m_document->sceneData().bindingForElement(elementId);
    if (binding == nullptr || binding->signalId <= 0) {
        m_current->setText(trPanel("图元 %1 还没有关联。").arg(elementId));
        m_clear->setVisible(false);
        return;
    }
    m_clear->setVisible(true);
    QString detail = trPanel("关联 %1 %2：%3").arg(pointTableTitle(binding->tableKind))
                         .arg(binding->signalId)
                         .arg(m_catalog->signalName(binding->tableKind, binding->signalId));
    if (binding->tableKind == PointTableKind::RtDigital) {
        const RuntimeCatalog runtime = m_catalog->runtimeCatalog();
        const DigitalPointInfo info = runtime.digital.value(binding->signalId);
        detail += trPanel("\n点类型 %1；合位点 %2，分位点 %3（在装置页的遥信表里修改）")
                      .arg(info.pointType)
                      .arg(info.closedPointId)
                      .arg(info.openPointId);
    } else if (binding->tableKind == PointTableKind::RtAnalog) {
        const RuntimeCatalog runtime = m_catalog->runtimeCatalog();
        const AnalogLimits limits = runtime.analog.value(binding->signalId);
        detail += trPanel("\n上限 %1，下限 %2；显示格式在「属性」页设置")
                      .arg(limits.hasTop ? QString::number(limits.top) : trPanel("无"))
                      .arg(limits.hasBottom ? QString::number(limits.bottom) : trPanel("无"));
    } else if (binding->tableKind == PointTableKind::RtControl) {
        detail += trPanel("\n控制点 %1").arg(binding->pointId);
    }
    m_current->setText(detail);
}

LayerPanel::LayerPanel(SceneEditor *editor, EditorScene *scene, QWidget *parent)
    : QWidget(parent), m_editor(editor), m_scene(scene), m_updating(false), m_table(new QTableWidget(this)) {
    const int gap = arp::ui::Metrics::gap();
    m_table->setColumnCount(3);
    m_table->setHorizontalHeaderLabels(QStringList() << trPanel("图层") << trPanel("显示") << trPanel("锁定"));
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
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
    : QWidget(parent), m_editor(editor), m_scene(scene), m_updating(false) {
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
    connect(m_width, static_cast<void (QDoubleSpinBox::*)(double)>(&QDoubleSpinBox::valueChanged), this,
            [this](double v) { apply([v](CanvasPictureProps &p) { p.width = v; }); });
    connect(m_height, static_cast<void (QDoubleSpinBox::*)(double)>(&QDoubleSpinBox::valueChanged), this,
            [this](double v) { apply([v](CanvasPictureProps &p) { p.height = v; }); });
    connect(m_grid, static_cast<void (QDoubleSpinBox::*)(double)>(&QDoubleSpinBox::valueChanged), this,
            [this](double v) { apply([v](CanvasPictureProps &p) { p.gridStep = v; }); });
    connect(m_gridVisible, &QCheckBox::toggled, this,
            [this](bool on) { apply([on](CanvasPictureProps &p) { p.gridVisible = on; }); });
    connect(m_snap, &QCheckBox::toggled, this,
            [this](bool on) { apply([on](CanvasPictureProps &p) { p.snapToGrid = on; }); });
    connect(m_background, &QToolButton::clicked, this, [this]() {
        const QColor color = QColorDialog::getColor(Qt::black, this, trPanel("背景色"));
        if (color.isValid()) {
            apply([color](CanvasPictureProps &p) { p.background = color; });
        }
    });
    refresh();
}

void PicturePropsPanel::apply(const std::function<void(CanvasPictureProps &)> &change) {
    if (m_updating) {
        return;
    }
    m_editor->edit(trPanel("画面属性"), [change](CanvasSceneData &d) -> int {
        const CanvasPictureProps before = d.props();
        change(d.props());
        const CanvasPictureProps &after = d.props();
        return before.width != after.width || before.height != after.height ||
                       before.background != after.background || before.gridStep != after.gridStep ||
                       before.gridVisible != after.gridVisible || before.snapToGrid != after.snapToGrid
                   ? 1
                   : 0;
    });
}

void PicturePropsPanel::refresh() {
    m_updating = true;
    const CanvasPictureProps &props = m_scene->document()->sceneData().props();
    m_width->setValue(props.width);
    m_height->setValue(props.height);
    paintSwatch(m_background, props.background);
    m_grid->setValue(props.gridStep);
    m_gridVisible->setChecked(props.gridVisible);
    m_snap->setChecked(props.snapToGrid);
    m_updating = false;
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
      m_hint(new QLabel(this)),
      m_active(false),
      m_filling(false) {
    const int gap = arp::ui::Metrics::gap();
    m_hint->setWordWrap(true);
    m_table->setColumnCount(5);
    m_table->setHorizontalHeaderLabels(QStringList() << trPanel("图元") << trPanel("类型") << trPanel("点号")
                                                     << trPanel("名称") << trPanel("值"));
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setStretchLastSection(true);
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap, gap, gap, gap);
    root->setSpacing(gap);
    root->addWidget(m_hint);
    root->addWidget(m_table, 1);
    m_refresher->setSource(&m_source);
    m_refresher->setPeriodMs(250);
    connect(m_refresher, &SldRefresher::stateChanged, scene, &WiringScene::applyDisplayState);
    connect(m_refresher, &SldRefresher::flashPhaseChanged, scene, &WiringScene::setFlashPhase);
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (m_filling || item->column() != 4) {
            return;
        }
        const bool digital = m_table->item(item->row(), 1)->data(Qt::UserRole).toBool();
        setPointValue(digital, m_table->item(item->row(), 2)->text().toLongLong(), item->text().toDouble());
    });
    m_hint->setText(trPanel("打开「运行预览」后，画面按 arp_client 的画法显示。改「值」一列看动画：遥信填 0 或 1。"));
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
        QTableWidgetItem *element = new QTableWidgetItem(b.elementId);
        element->setFlags(Qt::ItemIsEnabled);
        QTableWidgetItem *kind = new QTableWidgetItem(pointTableTitle(b.tableKind));
        kind->setData(Qt::UserRole, digital);
        kind->setFlags(Qt::ItemIsEnabled);
        QTableWidgetItem *id = new QTableWidgetItem(QString::number(b.signalId));
        id->setFlags(Qt::ItemIsEnabled);
        QTableWidgetItem *name = new QTableWidgetItem(m_catalog->signalName(b.tableKind, b.signalId));
        name->setFlags(Qt::ItemIsEnabled);
        arp::realtime::LivePoint point;
        const bool known = digital ? m_source.digital(b.signalId, &point) : m_source.analog(b.signalId, &point);
        QTableWidgetItem *value = new QTableWidgetItem(QString::number(known ? point.value : 0.0));
        m_table->setItem(row, 0, element);
        m_table->setItem(row, 1, kind);
        m_table->setItem(row, 2, id);
        m_table->setItem(row, 3, name);
        m_table->setItem(row, 4, value);
    }
    m_filling = false;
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
                                         QWidget *parent)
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
      m_template(new SameModelTemplate) {
    setWindowTitle(trPanel("按间隔复制"));
    const SameModelCopyService service(catalog);
    const QList<qint64> sources = service.sourceEquipIdsOnDiagram(*document);
    for (int i = 0; i < sources.size(); ++i) {
        CfgEquipRow row;
        catalog->findEquip(sources.at(i), &row);
        m_source->addItem(QStringLiteral("%1（%2）").arg(row.EQUIPNAME).arg(sources.at(i)), sources.at(i));
    }
    m_rows->setModel(m_model);
    m_rows->horizontalHeader()->setStretchLastSection(true);
    m_status->setWordWrap(true);
    QFormLayout *form = new QFormLayout;
    form->addRow(trPanel("从（画面上已有的设备）"), m_source);
    form->addRow(trPanel("复制到（同型号的设备）"), m_target);
    QPushButton *previewButton = new QPushButton(trPanel("预览"), this);
    QDialogButtonBox *buttons = new QDialogButtonBox(this);
    m_apply = buttons->addButton(trPanel("复制"), QDialogButtonBox::AcceptRole);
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
    if (!service.buildTemplate(*m_document, source, QStringList(), m_template, &error)) {
        m_status->setText(error);
        return;
    }
    const QList<CfgEquipRow> equips = m_catalog->equipRows();
    for (int i = 0; i < equips.size(); ++i) {
        EquipModelKey key;
        if (equips.at(i).EQUIPID != source && m_catalog->resolveEquipModelKey(equips.at(i).EQUIPID, &key) &&
            key.equipType == m_template->modelKey.equipType && key.unitModelId == m_template->modelKey.unitModelId) {
            m_target->addItem(QStringLiteral("%1（%2）").arg(equips.at(i).EQUIPNAME).arg(equips.at(i).EQUIPID),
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
    m_status->setText(missing > 0 ? trPanel("%1 个点在目标设备上找不到对应的点，不能复制。").arg(missing)
                                  : trPanel("%1 个点全部能对上。").arg(rows.size()));
    m_apply->setEnabled(missing == 0);
}

void SameModelCopyDialog::confirm() {
    const qint64 target = m_target->currentData().toLongLong();
    const CanvasSceneData before = m_document->sceneData();
    QString error;
    const SameModelCopyService service(m_catalog);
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
