#include "color_button.h"

#include "color_swatch.h"

#include <QAction>
#include <QColorDialog>
#include <QMenu>
#include <QPointer>

namespace arp {
namespace canvas {

ColorButton::ColorButton(const QString &noneText, const QString &dialogTitle, QWidget *parent)
    : QToolButton(parent), m_fallback(Qt::white), m_none(noneText), m_title(dialogTitle) {
    connect(this, &QToolButton::clicked, this, &ColorButton::pick);
    if (!m_none.isEmpty()) {
        QMenu *menu = new QMenu(this);
        connect(menu->addAction(tr("选择颜色…")), &QAction::triggered, this, &ColorButton::pick);
        connect(menu->addAction(m_none), &QAction::triggered, this,
                [this]() { choose(QColor()); });
        setMenu(menu);
        setPopupMode(QToolButton::MenuButtonPopup);
    }
    paintSwatch(this, m_color, m_none);
}

void ColorButton::setColor(const QColor &color) {
    m_color = color;
    paintSwatch(this, m_color, m_none);
}

void ColorButton::pick() {
    // 取色窗挂在顶层窗口上、不挂在按钮上：开着取色窗时按钮所在的表格重建、按钮被删，取色窗不跟着
    // 被删；按钮已经没了就不再改。
    QPointer<ColorButton> self(this);
    const QColor picked =
        QColorDialog::getColor(m_color.isValid() ? m_color : m_fallback, window(), m_title);
    if (picked.isValid() && !self.isNull()) {
        choose(picked);
    }
}

void ColorButton::choose(const QColor &color) {
    setColor(color);
    emit colorChanged(color);
}

}  // namespace canvas
}  // namespace arp
