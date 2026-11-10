#ifndef ARP_PROTO_PAGE_STYLE_H
#define ARP_PROTO_PAGE_STYLE_H

#include <QString>

class QWidget;

namespace arp {
namespace proto_page {

QString protoPageStyleSheet();
void applyProtoPageStyle(QWidget* root);

}  // namespace proto_page
}  // namespace arp

#endif
