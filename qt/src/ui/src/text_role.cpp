#include "arp/ui/text_role.h"

#include <QFont>
#include <QPalette>
#include <QWidget>

namespace arp {
namespace ui {

void TextRoles::apply(QWidget *widget, TextRole role)
{
    if (widget == nullptr) {
        return;
    }
    switch (role) {
    case TextRole::Title: {
        QFont font = widget->font();
        font.setBold(true);
        widget->setFont(font);
        break;
    }
    case TextRole::Hint: {
        // 弱化色取调色板的占位字色，纸面和深色两套各自定义（Palette）。
        QPalette palette = widget->palette();
        const QColor muted = palette.color(QPalette::Active, QPalette::PlaceholderText);
        palette.setColor(QPalette::WindowText, muted);
        palette.setColor(QPalette::Text, muted);
        widget->setPalette(palette);
        break;
    }
    }
}

} // namespace ui
} // namespace arp
