#include "label_dialog.h"

#include "arp/canvas/name_label_item.h"
#include "arp/canvas/scene_editor.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/ui/metrics.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"
#include "color_swatch.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

namespace arp {
namespace canvas {

namespace {

QString trLabel(const char *text) {
    return QCoreApplication::translate("arp::canvas::LabelDialog", text);
}

const CanvasElement *findElement(const CanvasSceneData &data, const QString &id) {
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            return &data.elements().at(i);
        }
    }
    return nullptr;
}

/* 母线这类横向图元的名称缺省 16pt 粗体，与 NameLabelItem 一样按图形的宽高比判断。 */
bool isBusKind(qint64 graId) {
    const QSizeF size =
        arp::symbols::SymbolKindTable::info(static_cast<arp::symbols::SymbolKind>(graId)).size;
    return size.height() > 0.0 && size.width() >= 2.0 * size.height();
}

/* 字号按磅：像素字号按 96 DPI 折回去。 */
int pointsOf(const QFont &font) { return qRound(font.pixelSize() * 72.0 / 96.0); }

}  // namespace

LabelDialog::LabelDialog(SceneEditor *editor, const QString &elementId,
                         const QPointF &currentOffset, bool editable, QWidget *parent)
    : QDialog(parent),
      m_editor(editor),
      m_id(elementId),
      m_graId(0),
      m_offset(currentOffset),
      m_bus(false) {
    setObjectName(QStringLiteral("label.dialog"));
    setWindowTitle(trLabel("文字属性"));
    setModal(true);
    const CanvasElement *element = findElement(*editor->data(), elementId);
    if (element != nullptr) {
        m_text = element->label;
        m_label = element->nameLabel;
        m_graId = element->graId;
        m_bus = isBusKind(element->graId);
    }
    m_color = m_label.color;
    const QFont font = nameLabelFont(m_label, m_bus);

    m_textEdit = new QLineEdit(m_text, this);
    m_textEdit->setObjectName(QStringLiteral("label.text"));
    m_family = new QFontComboBox(this);
    m_family->setObjectName(QStringLiteral("label.family"));
    m_family->setCurrentFont(QFont(font.family()));
    m_shownFamily = m_family->currentFont().family();
    m_size = new QSpinBox(this);
    m_size->setObjectName(QStringLiteral("label.size"));
    m_size->setRange(6, 96);
    m_size->setSuffix(trLabel(" 磅"));
    m_size->setValue(pointsOf(font));
    m_bold = new QCheckBox(trLabel("粗体"), this);
    m_bold->setObjectName(QStringLiteral("label.bold"));
    m_bold->setChecked(font.bold());
    m_italic = new QCheckBox(trLabel("斜体"), this);
    m_italic->setObjectName(QStringLiteral("label.italic"));
    m_italic->setChecked(font.italic());
    m_colorButton = new QToolButton(this);
    m_colorButton->setObjectName(QStringLiteral("label.color"));
    paintSwatch(m_colorButton, m_color, trLabel("缺省（白色）"));
    QPushButton *resetColor = new QPushButton(trLabel("用缺省颜色"), this);
    m_hidden = new QCheckBox(trLabel("运行画面上不显示"), this);
    m_hidden->setObjectName(QStringLiteral("label.hidden"));
    m_hidden->setChecked(nameLabelHidden(m_label, m_graId));
    m_autoPlace = new QCheckBox(trLabel("放回图形旁边的缺省位置"), this);
    m_autoPlace->setObjectName(QStringLiteral("label.autoPlace"));
    m_autoPlace->setEnabled(m_label.placed);
    connect(m_colorButton, &QToolButton::clicked, this, &LabelDialog::pickColor);
    connect(resetColor, &QPushButton::clicked, this, [this]() {
        m_color = QColor();
        paintSwatch(m_colorButton, m_color, trLabel("缺省（白色）"));
    });

    QHBoxLayout *styles = new QHBoxLayout;
    styles->addWidget(m_bold);
    styles->addWidget(m_italic);
    styles->addStretch(1);
    QHBoxLayout *colors = new QHBoxLayout;
    colors->addWidget(m_colorButton);
    colors->addWidget(resetColor);
    colors->addStretch(1);
    QFormLayout *form = new QFormLayout;
    form->addRow(trLabel("文字："), m_textEdit);
    form->addRow(trLabel("字体："), m_family);
    form->addRow(trLabel("字号："), m_size);
    form->addRow(QString(), styles);
    form->addRow(trLabel("颜色："), colors);
    form->addRow(QString(), m_hidden);
    form->addRow(QString(), m_autoPlace);
    arp::ui::WrapLabel *hint =
        new arp::ui::WrapLabel(trLabel("名称可以在画面上单独拖动，移动图形时名称跟着走。"), this);
    arp::ui::TextRoles::apply(hint, arp::ui::TextRole::Hint);

    QDialogButtonBox *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(trLabel("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(trLabel("取消"));
    buttons->button(QDialogButtonBox::Ok)->setEnabled(editable && element != nullptr);
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() {
        apply();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    if (!editable) {
        const QList<QWidget *> inputs = QList<QWidget *>()
                                        << m_textEdit << m_family << m_size << m_bold << m_italic
                                        << m_colorButton << resetColor << m_hidden << m_autoPlace;
        for (int i = 0; i < inputs.size(); ++i) {
            inputs.at(i)->setEnabled(false);
        }
    }

    const int gap = arp::ui::Metrics::gap();
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap * 3, gap * 3, gap * 3, gap * 3);
    root->setSpacing(gap * 2);
    root->addLayout(form);
    root->addWidget(hint);
    root->addWidget(buttons);
}

void LabelDialog::pickColor() {
    const QColor picked = QColorDialog::getColor(
        m_color.isValid() ? m_color : QColor(255, 255, 255), this, trLabel("文字颜色"));
    if (picked.isValid()) {
        m_color = picked;
        paintSwatch(m_colorButton, m_color, trLabel("缺省（白色）"));
    }
}

QString LabelDialog::text() const { return m_textEdit->text(); }

/* 字体、字号、粗斜体和缺省一样时不记（styled 为假），以后缺省改了跟着变。 */
NameLabel LabelDialog::nameLabel() const {
    NameLabel label = m_label;
    const QFont defaults = nameLabelFont(NameLabel(), m_bus);
    const QString picked = m_family->currentFont().family();
    const QString family =
        picked != m_shownFamily
            ? picked
            : (m_label.styled && !m_label.fontFamily.isEmpty() ? m_label.fontFamily
                                                               : defaults.family());
    label.styled = family != defaults.family() || m_size->value() != pointsOf(defaults) ||
                   m_bold->isChecked() != defaults.bold() ||
                   m_italic->isChecked() != defaults.italic();
    label.fontFamily = label.styled ? family : QString();
    label.fontPointSize = label.styled ? m_size->value() : 0;
    label.bold = label.styled && m_bold->isChecked();
    label.italic = label.styled && m_italic->isChecked();
    label.color = m_color;
    label.hidden = m_hidden->isChecked();
    if (m_autoPlace->isChecked()) {
        label.placed = false;
        label.dx = 0.0;
        label.dy = 0.0;
    }
    // 没挪过位置的避雷器名称缺省不显示；要显示就把现在的位置记下来。
    if (!label.hidden && nameLabelHidden(label, m_graId)) {
        label.placed = true;
        label.dx = m_offset.x();
        label.dy = m_offset.y();
    }
    return label;
}

bool LabelDialog::apply() {
    const QString id = m_id;
    const QString newText = text();
    const NameLabel next = nameLabel();
    return m_editor->edit(trLabel("文字属性"), [id, newText, next](CanvasSceneData &d) -> int {
        for (int i = 0; i < d.elements().size(); ++i) {
            CanvasElement &e = d.elements()[i];
            if (e.id != id) {
                continue;
            }
            const NameLabel &old = e.nameLabel;
            const bool same = e.label == newText && old.placed == next.placed &&
                              old.dx == next.dx && old.dy == next.dy && old.hidden == next.hidden &&
                              old.styled == next.styled && old.fontFamily == next.fontFamily &&
                              old.fontPointSize == next.fontPointSize && old.bold == next.bold &&
                              old.italic == next.italic && old.color == next.color;
            if (same) {
                return 0;
            }
            e.label = newText;
            e.nameLabel = next;
            return 1;
        }
        return 0;
    });
}

}  // namespace canvas
}  // namespace arp
