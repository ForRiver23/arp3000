#include "format_bar.h"

#include "arp/canvas/scene_editor.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/symbol_colors.h"
#include "editor_scene.h"

#include <QAction>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QFontComboBox>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QSet>
#include <QToolButton>

namespace arp {
namespace canvas {

namespace {

QString trFormat(const char *text) {
    return QCoreApplication::translate("arp::canvas::FormatBar", text);
}

enum ColorTarget { ColorText = 0, ColorLine = 1, ColorFill = 2 };

bool isShape(const CanvasElement &element) {
    return !shapeKindOf(element).isEmpty();
}

/* 有字的基本图形：文字、控件、遥测文本框。 */
bool hasText(const CanvasElement &element) {
    const QString shape = shapeKindOf(element);
    return shape == QLatin1String("text") || shape == QLatin1String("button") ||
           shape == QLatin1String("analog");
}

/* 能填充的基本图形。 */
bool fillable(const CanvasElement &element) {
    const QString shape = shapeKindOf(element);
    return shape == QLatin1String("rect") || shape == QLatin1String("roundrect") ||
           shape == QLatin1String("ellipse") || shape == QLatin1String("polygon") ||
           shape == QLatin1String("text") || shape == QLatin1String("button") ||
           shape == QLatin1String("analog");
}

template <typename T>
bool assign(T *field, const T &value) {
    if (*field == value) {
        return false;
    }
    *field = value;
    return true;
}

/* 颜色按钮的图标：上面一个记号（文字 A、线条一道斜线、填充一块方块），下面一条颜色带；颜色无效时
 * 颜色带画成斜线。 */
QIcon colorIcon(int target, const QColor &color, int side) {
    QPixmap pixmap(side, side);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor ink = arp::ui::Palette::iconInk();
    const qreal s = side;
    const QRectF glyph(s * 0.18, s * 0.06, s * 0.64, s * 0.6);
    QPen pen(ink, qMax<qreal>(1.2, s / 14.0));
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    if (target == ColorText) {
        p.drawLine(QPointF(glyph.left(), glyph.bottom()), QPointF(glyph.center().x(), glyph.top()));
        p.drawLine(QPointF(glyph.center().x(), glyph.top()), QPointF(glyph.right(), glyph.bottom()));
        p.drawLine(QPointF(glyph.left() + glyph.width() * 0.25, glyph.top() + glyph.height() * 0.62),
                   QPointF(glyph.right() - glyph.width() * 0.25, glyph.top() + glyph.height() * 0.62));
    } else if (target == ColorLine) {
        p.drawLine(glyph.bottomLeft(), glyph.topRight());
    } else {
        p.setBrush(Qt::NoBrush);
        p.drawRect(glyph.adjusted(glyph.width() * 0.1, glyph.height() * 0.1, -glyph.width() * 0.1, 0.0));
    }
    const QRectF band(s * 0.1, s * 0.74, s * 0.8, s * 0.2);
    if (color.isValid()) {
        // 一圈细边：白色、浅色在浅色工具条上也看得出。
        p.setPen(QPen(ink, 1.0));
        p.setBrush(color);
        p.drawRect(band);
    } else {
        p.setPen(QPen(ink, 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRect(band);
        p.drawLine(band.bottomLeft(), band.topRight());
    }
    return QIcon(pixmap);
}

/* 线型、线宽下拉框里的样例：一段横线。 */
QIcon lineIcon(Qt::PenStyle style, qreal width, const QSize &size) {
    QPixmap pixmap(size);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(arp::ui::Palette::iconInk(), width, style, Qt::FlatCap));
    p.drawLine(QPointF(2.0, size.height() / 2.0), QPointF(size.width() - 2.0, size.height() / 2.0));
    return QIcon(pixmap);
}

const qreal kWidths[] = {0.5, 1.0, 1.5, 2.0, 3.0, 4.0, 6.0};
const int kPointSizes[] = {8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 32, 36, 48};

}  // namespace

FormatBar::FormatBar(SceneEditor *editor, EditorScene *scene, QWidget *parent)
    : arp::ui::ToolBar(trFormat("格式"), QStringLiteral("toolbar.pictureFormat"), parent),
      m_editor(editor),
      m_scene(scene),
      m_layer(new QComboBox(this)),
      m_font(new QFontComboBox(this)),
      m_size(new QComboBox(this)),
      m_bold(nullptr),
      m_italic(nullptr),
      m_underline(nullptr),
      m_textColor(new QToolButton(this)),
      m_lineColor(new QToolButton(this)),
      m_fillColor(new QToolButton(this)),
      m_lineStyle(new QComboBox(this)),
      m_lineWidth(new QComboBox(this)),
      m_syncing(false) {
    m_colors[ColorText] = QColor(255, 255, 255);
    m_colors[ColorLine] = QColor(255, 255, 255);
    m_colors[ColorFill] = QColor();

    m_layer->setObjectName(QStringLiteral("format.layer"));
    m_layer->setToolTip(trFormat("图层：选中的图元移到这一层，新放的图元也放在这一层"));
    m_layer->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    addWidget(m_layer);
    addSeparator();

    m_font->setObjectName(QStringLiteral("format.font"));
    m_font->setToolTip(trFormat("字体"));
    m_font->setEditable(false);
    m_font->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    // 编辑区按当前字体名的长度留宽，换字体时跟着变（不给文字控件定死宽度）。
    const auto fitFontName = [this](const QFont &font) {
        m_font->setMinimumContentsLength(qMax(10, font.family().length() + 4));
    };
    fitFontName(m_font->currentFont());
    connect(m_font, &QFontComboBox::currentFontChanged, this, fitFontName);
    addWidget(m_font);
    m_size->setObjectName(QStringLiteral("format.size"));
    m_size->setToolTip(trFormat("字号"));
    for (size_t i = 0; i < sizeof(kPointSizes) / sizeof(kPointSizes[0]); ++i) {
        m_size->addItem(QString::number(kPointSizes[i]), kPointSizes[i]);
    }
    m_size->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_size->setCurrentIndex(m_size->findData(10));
    addWidget(m_size);

    const struct {
        const char *text;
        const char *tip;
        const char *name;
        QAction **slot;
    } styles[] = {{"B", "粗体", "format.bold", &m_bold},
                  {"I", "斜体", "format.italic", &m_italic},
                  {"U", "下划线", "format.underline", &m_underline}};
    for (size_t i = 0; i < sizeof(styles) / sizeof(styles[0]); ++i) {
        QAction *action = addAction(QLatin1String(styles[i].text));
        action->setObjectName(QLatin1String(styles[i].name));
        action->setToolTip(trFormat(styles[i].tip));
        action->setCheckable(true);
        QFont font = action->font();
        font.setBold(i == 0);
        font.setItalic(i == 1);
        font.setUnderline(i == 2);
        action->setFont(font);
        *styles[i].slot = action;
    }
    addSeparator();

    const struct {
        QToolButton *button;
        const char *name;
        const char *tip;
    } colors[] = {{m_textColor, "format.textColor", "文字颜色"},
                  {m_lineColor, "format.lineColor", "线条颜色"},
                  {m_fillColor, "format.fillColor", "填充颜色"}};
    for (int i = 0; i < 3; ++i) {
        colors[i].button->setObjectName(QLatin1String(colors[i].name));
        colors[i].button->setToolTip(trFormat(colors[i].tip));
        colors[i].button->setAutoRaise(true);
        addWidget(colors[i].button);
        connect(colors[i].button, &QToolButton::clicked, this, [this, i]() { pickColor(i); });
    }
    // 填充颜色另有「无填充」。
    QMenu *fillMenu = new QMenu(m_fillColor);
    QAction *pick = fillMenu->addAction(trFormat("选择颜色…"));
    connect(pick, &QAction::triggered, this, [this]() { pickColor(ColorFill); });
    QAction *none = fillMenu->addAction(trFormat("无填充"));
    none->setObjectName(QStringLiteral("format.noFill"));
    connect(none, &QAction::triggered, this, [this]() {
        m_colors[ColorFill] = QColor();
        updateColorIcons();
        apply(trFormat("无填充"),
              [](CanvasElement &e) { return fillable(e) && assign(&e.style.filled, false); },
              WireChange());
    });
    m_fillColor->setMenu(fillMenu);
    m_fillColor->setPopupMode(QToolButton::MenuButtonPopup);
    addSeparator();

    const QSize sample(fontMetrics().averageCharWidth() * 6, fontMetrics().height());
    m_lineStyle->setObjectName(QStringLiteral("format.lineStyle"));
    m_lineStyle->setToolTip(trFormat("线型"));
    m_lineStyle->setIconSize(sample);
    const struct {
        const char *text;
        Qt::PenStyle style;
    } lineStyles[] = {{"实线", Qt::SolidLine},
                      {"虚线", Qt::DashLine},
                      {"点线", Qt::DotLine},
                      {"点划线", Qt::DashDotLine}};
    for (size_t i = 0; i < sizeof(lineStyles) / sizeof(lineStyles[0]); ++i) {
        m_lineStyle->addItem(lineIcon(lineStyles[i].style, 1.5, sample), trFormat(lineStyles[i].text),
                             static_cast<int>(lineStyles[i].style));
    }
    m_lineStyle->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    addWidget(m_lineStyle);
    m_lineWidth->setObjectName(QStringLiteral("format.lineWidth"));
    m_lineWidth->setToolTip(trFormat("线宽（设备图元是线条粗细的倍数）"));
    m_lineWidth->setIconSize(sample);
    for (size_t i = 0; i < sizeof(kWidths) / sizeof(kWidths[0]); ++i) {
        m_lineWidth->addItem(lineIcon(Qt::SolidLine, kWidths[i], sample), QString::number(kWidths[i]),
                             kWidths[i]);
    }
    m_lineWidth->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_lineWidth->setCurrentIndex(m_lineWidth->findData(1.0));
    addWidget(m_lineWidth);
    updateColorIcons();

    connect(m_layer, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
        const QString layerId = m_layer->itemData(index).toString();
        m_scene->setCurrentLayer(layerId);
        const QStringList ids = m_scene->selectedIds();
        if (!ids.isEmpty()) {
            m_editor->moveToLayer(ids, layerId);
        }
    });
    // 按「选了哪一项」而不是「字体变了」生效：选中的图元没设字体时下拉框显示的是界面字体，
    // 再选同一个字体也要写进图元（用户 2026-11-19「修改字体与线条没有实际应用」）。
    connect(m_font, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        const QString family = m_font->currentFont().family();
        apply(trFormat("设置字体"),
              [family](CanvasElement &e) {
                  if (hasText(e)) {
                      return assign(&e.style.fontFamily, family);
                  }
                  if (isShape(e)) {
                      return false;
                  }
                  // 图元：名称标注和图元里写的字（光字牌、双网、动态元件）一起改。
                  const bool styled = assign(&e.nameLabel.styled, true);
                  const bool label = assign(&e.nameLabel.fontFamily, family);
                  return assign(&e.style.fontFamily, family) || label || styled;
              },
              WireChange());
    });
    connect(m_size, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
        const int size = m_size->itemData(index).toInt();
        apply(trFormat("设置字号"),
              [size](CanvasElement &e) {
                  if (hasText(e)) {
                      return assign(&e.style.fontPointSize, size);
                  }
                  if (isShape(e)) {
                      return false;
                  }
                  const bool styled = assign(&e.nameLabel.styled, true);
                  return assign(&e.nameLabel.fontPointSize, size) || styled;
              },
              WireChange());
    });
    connect(m_bold, &QAction::triggered, this, [this](bool on) {
        apply(trFormat("粗体"),
              [on](CanvasElement &e) {
                  if (hasText(e)) {
                      return assign(&e.style.bold, on);
                  }
                  if (isShape(e)) {
                      return false;
                  }
                  const bool styled = assign(&e.nameLabel.styled, true);
                  const bool label = assign(&e.nameLabel.bold, on);
                  return assign(&e.style.bold, on) || label || styled;
              },
              WireChange());
    });
    connect(m_italic, &QAction::triggered, this, [this](bool on) {
        apply(trFormat("斜体"),
              [on](CanvasElement &e) {
                  if (hasText(e)) {
                      return assign(&e.style.italic, on);
                  }
                  if (isShape(e)) {
                      return false;
                  }
                  const bool styled = assign(&e.nameLabel.styled, true);
                  const bool label = assign(&e.nameLabel.italic, on);
                  return assign(&e.style.italic, on) || label || styled;
              },
              WireChange());
    });
    connect(m_underline, &QAction::triggered, this, [this](bool on) {
        apply(trFormat("下划线"),
              [on](CanvasElement &e) { return hasText(e) && assign(&e.style.underline, on); }, WireChange());
    });
    connect(m_lineStyle, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
        const int style = m_lineStyle->itemData(index).toInt();
        apply(trFormat("设置线型"), [style](CanvasElement &e) { return assign(&e.style.lineStyle, style); },
              [style](CanvasWire &w) { return assign(&w.lineStyle, style); });
    });
    connect(m_lineWidth, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
        const qreal width = m_lineWidth->itemData(index).toDouble();
        apply(trFormat("设置线宽"), [width](CanvasElement &e) { return assign(&e.style.lineWidth, width); },
              [width](CanvasWire &w) { return assign(&w.lineWidth, width); });
    });
    refresh();
}

bool FormatBar::apply(const QString &text, const ElementChange &element, const WireChange &wire) {
    if (m_syncing) {
        return false;
    }
    const QStringList ids = m_scene->selectedIds();
    const QStringList wires = m_scene->selectedWireIds();
    if (ids.isEmpty() && wires.isEmpty()) {
        return false;
    }
    return m_editor->edit(text, [ids, wires, element, wire](CanvasSceneData &data) {
        QSet<QString> idSet;
        idSet.reserve(ids.size());
        for (int i = 0; i < ids.size(); ++i) {
            idSet.insert(ids.at(i));
        }
        QSet<QString> wireSet;
        wireSet.reserve(wires.size());
        for (int i = 0; i < wires.size(); ++i) {
            wireSet.insert(wires.at(i));
        }
        int changed = 0;
        QList<CanvasElement> &elements = data.elements();
        for (int i = 0; element && i < elements.size(); ++i) {
            if (idSet.contains(elements.at(i).id) && !elements.at(i).locked && element(elements[i])) {
                ++changed;
            }
        }
        QList<CanvasWire> &links = data.wires();
        for (int i = 0; wire && i < links.size(); ++i) {
            if (wireSet.contains(links.at(i).id) && wire(links[i])) {
                ++changed;
            }
        }
        return changed;
    });
}

bool FormatBar::applyTextStyle(const QFont &font, const QColor &color) {
    const QString family = font.family();
    const int size = font.pointSize() > 0 ? font.pointSize() : 0;
    const bool bold = font.bold();
    const bool italic = font.italic();
    const bool underline = font.underline();
    return apply(trFormat("设置文字样式"),
                 [=](CanvasElement &e) {
                     bool changed = false;
                     if (hasText(e)) {
                         changed = assign(&e.style.fontFamily, family) || changed;
                         changed = assign(&e.style.fontPointSize, size) || changed;
                         changed = assign(&e.style.bold, bold) || changed;
                         changed = assign(&e.style.italic, italic) || changed;
                         changed = assign(&e.style.underline, underline) || changed;
                         if (color.isValid()) {
                             changed = assign(&e.style.textColor, color) || changed;
                         }
                         return changed;
                     }
                     if (isShape(e)) {
                         return false;
                     }
                     changed = assign(&e.nameLabel.styled, true) || changed;
                     changed = assign(&e.nameLabel.fontFamily, family) || changed;
                     changed = assign(&e.nameLabel.fontPointSize, size) || changed;
                     changed = assign(&e.nameLabel.bold, bold) || changed;
                     changed = assign(&e.nameLabel.italic, italic) || changed;
                     // 图元里写的字（光字牌、双网、动态元件）跟名称标注用同一字体、粗体、斜体。
                     changed = assign(&e.style.fontFamily, family) || changed;
                     changed = assign(&e.style.bold, bold) || changed;
                     changed = assign(&e.style.italic, italic) || changed;
                     if (color.isValid()) {
                         changed = assign(&e.nameLabel.color, color) || changed;
                     }
                     return changed;
                 },
                 WireChange());
}

void FormatBar::pickColor(int which) {
    const char *titles[] = {"文字颜色", "线条颜色", "填充颜色"};
    const QColor start = m_colors[which].isValid() ? m_colors[which] : QColor(255, 255, 255);
    const QColor color = QColorDialog::getColor(start, this, trFormat(titles[which]));
    if (!color.isValid()) {
        return;
    }
    m_colors[which] = color;
    updateColorIcons();
    if (which == ColorText) {
        apply(trFormat("设置文字颜色"),
              [color](CanvasElement &e) {
                  if (hasText(e)) {
                      return assign(&e.style.textColor, color);
                  }
                  return !isShape(e) && assign(&e.nameLabel.color, color);
              },
              WireChange());
    } else if (which == ColorLine) {
        apply(trFormat("设置线条颜色"), [color](CanvasElement &e) { return isShape(e) && assign(&e.style.lineColor, color); },
              [color](CanvasWire &w) { return assign(&w.color, color); });
    } else {
        apply(trFormat("设置填充颜色"),
              [color](CanvasElement &e) {
                  if (!fillable(e)) {
                      return false;
                  }
                  const bool filled = assign(&e.style.filled, true);
                  return assign(&e.style.fillColor, color) || filled;
              },
              WireChange());
    }
}

void FormatBar::updateColorIcons() {
    const int side = iconSize().height() > 0 ? iconSize().height() : 24;
    m_textColor->setIcon(colorIcon(ColorText, m_colors[ColorText], side));
    m_lineColor->setIcon(colorIcon(ColorLine, m_colors[ColorLine], side));
    m_fillColor->setIcon(colorIcon(ColorFill, m_colors[ColorFill], side));
}

void FormatBar::refresh() {
    m_syncing = true;
    const CanvasSceneData &data = *m_editor->data();
    // 图层。
    const QString current = m_scene->currentLayer();
    m_layer->clear();
    for (int i = 0; i < data.layers().size(); ++i) {
        m_layer->addItem(data.layers().at(i).name, data.layers().at(i).id);
    }
    // 按第一个选中的对象显示各项。
    const QString firstId = m_scene->firstSelectedId();
    const CanvasElement *first = firstId.isEmpty() ? nullptr : data.findElement(firstId);
    const QString layerId = first != nullptr ? first->layerId : current;
    const int layerIndex = m_layer->findData(layerId);
    m_layer->setCurrentIndex(layerIndex >= 0 ? layerIndex : 0);
    if (first != nullptr) {
        const bool text = hasText(*first);
        // 没设字体时显示实际画出来的界面字体，不留着上一个选中对象的字体。
        const QString family = text ? first->style.fontFamily : first->nameLabel.fontFamily;
        m_font->setCurrentFont(
            QFont(family.isEmpty() ? arp::ui::Metrics::fontFamily() : family));
        const int size = text ? first->style.fontPointSize : first->nameLabel.fontPointSize;
        const int sizeIndex = m_size->findData(size);
        if (sizeIndex >= 0) {
            m_size->setCurrentIndex(sizeIndex);
        }
        m_bold->setChecked(text ? first->style.bold : first->nameLabel.bold);
        m_italic->setChecked(text ? first->style.italic : first->nameLabel.italic);
        m_underline->setChecked(text && first->style.underline);
        const int styleIndex = m_lineStyle->findData(first->style.lineStyle);
        m_lineStyle->setCurrentIndex(styleIndex >= 0 ? styleIndex : 0);
        int widthIndex = 0;
        for (int i = 0; i < m_lineWidth->count(); ++i) {
            if (qFuzzyCompare(m_lineWidth->itemData(i).toDouble(), first->style.lineWidth)) {
                widthIndex = i;
            }
        }
        m_lineWidth->setCurrentIndex(widthIndex);
    }
    m_syncing = false;
}

}  // namespace canvas
}  // namespace arp
