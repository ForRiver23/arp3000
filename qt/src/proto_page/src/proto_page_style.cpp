#include "arp/proto_page/proto_page_style.h"

#include <QComboBox>
#include <QFont>
#include <QFontMetrics>
#include <QLabel>
#include <QList>
#include <QWidget>

namespace arp {
namespace proto_page {

void applyProtoPageStyle(QWidget* root) {
    if (root == 0) {
        return;
    }
    const QList<QLabel*> labels = root->findChildren<QLabel*>();
    for (int i = 0; i < labels.size(); ++i) {
        QLabel* label = labels.at(i);
        const QString name = label->objectName();
        if (name == QLatin1String("MonitorFilterLabel") || name == QLatin1String("DualNetStatusBarTitle")) {
            QFont bold = label->font();
            bold.setBold(true);
            label->setFont(bold);
        } else if (name == QLatin1String("DualNetStatusBarDetail")) {
            // 选中报文的双网通道摘要：带边框的一栏，与筛选框对齐。
            label->setFrameShape(QFrame::StyledPanel);
            label->setMargin(4);
        }
    }
    QWidget* filters = root->findChild<QWidget*>(QLatin1String("MonitorFilterBar"));
    if (filters != 0) {
        const QList<QComboBox*> combos = filters->findChildren<QComboBox*>();
        for (int i = 0; i < combos.size(); ++i) {
            combos.at(i)->setMinimumHeight(combos.at(i)->fontMetrics().height() + 12);
        }
    }
}

}  // namespace proto_page
}  // namespace arp
