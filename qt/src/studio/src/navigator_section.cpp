#include "arp/studio/navigator_section.h"

namespace arp {
namespace studio {

NavigatorSection::~NavigatorSection() {}

QString NavigatorSection::selectedPageKey(QWidget *widget) const {
    Q_UNUSED(widget);
    return QString();
}

QUndoStack *NavigatorSection::undoStack(QWidget *widget) const {
    Q_UNUSED(widget);
    return nullptr;
}

}  // namespace studio
}  // namespace arp
