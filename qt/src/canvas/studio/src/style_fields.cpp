#include "style_fields.h"

#include "arp/ui/palette.h"
#include "arp/ui/widgets.h"
#include "color_button.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QFontComboBox>
#include <QFontMetrics>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QSpinBox>

namespace arp {
namespace canvas {

namespace {

QString trFields(const char *text) {
    return QCoreApplication::translate("arp::canvas::StyleFields", text);
}

// 字号范围（磅）：有「缺省」时从 0 起。
const int kMinPoints = 6;
const int kMaxPoints = 200;

}  // namespace

QIcon lineSampleIcon(Qt::PenStyle style, qreal width, const QSize &size) {
    QPixmap pixmap(size);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(arp::ui::Palette::iconInk(), width, style, Qt::FlatCap));
    p.drawLine(QPointF(2.0, size.height() / 2.0), QPointF(size.width() - 2.0, size.height() / 2.0));
    return QIcon(pixmap);
}

QComboBox *createLineStyleCombo(QWidget *parent) {
    QComboBox *combo = new QComboBox(parent);
    const QFontMetrics metrics(combo->font());
    const QSize sample(metrics.averageCharWidth() * 6, metrics.height());
    combo->setIconSize(sample);
    const struct {
        const char *text;
        Qt::PenStyle style;
    } styles[] = {{"实线", Qt::SolidLine},
                  {"虚线", Qt::DashLine},
                  {"点线", Qt::DotLine},
                  {"点划线", Qt::DashDotLine}};
    for (size_t i = 0; i < sizeof(styles) / sizeof(styles[0]); ++i) {
        combo->addItem(lineSampleIcon(styles[i].style, 1.5, sample), trFields(styles[i].text),
                       static_cast<int>(styles[i].style));
    }
    combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    return combo;
}

void setLineStyle(QComboBox *combo, int lineStyle) {
    combo->setCurrentIndex(qMax(0, combo->findData(lineStyle)));
}

int lineStyleOf(const QComboBox *combo) {
    bool ok = false;
    const int style = combo->currentData().toInt(&ok);
    return ok ? style : static_cast<int>(Qt::SolidLine);
}

TextStyleFields addTextStyleRows(QFormLayout *form, QWidget *parent,
                                 const TextStyleOptions &options) {
    TextStyleFields fields;
    fields.family = arp::ui::FontBox::create(parent);
    fields.size = new QSpinBox(parent);
    fields.size->setRange(options.defaultSize ? 0 : kMinPoints, kMaxPoints);
    fields.size->setSuffix(trFields(" 磅"));
    if (options.defaultSize) {
        fields.size->setSpecialValueText(trFields("缺省"));
    }
    fields.bold = new QCheckBox(trFields("粗体"), parent);
    fields.italic = new QCheckBox(trFields("斜体"), parent);
    QHBoxLayout *styles = new QHBoxLayout;
    styles->addWidget(fields.bold);
    styles->addWidget(fields.italic);
    if (options.underline) {
        fields.underline = new QCheckBox(trFields("下划线"), parent);
        styles->addWidget(fields.underline);
    }
    styles->addStretch(1);
    fields.color = new ColorButton(options.noColor, trFields("文字颜色"), parent);
    form->addRow(trFields("字体："), fields.family);
    form->addRow(trFields("字号："), fields.size);
    form->addRow(trFields("字形："), styles);
    form->addRow(trFields("颜色："), fields.color);
    return fields;
}

}  // namespace canvas
}  // namespace arp
