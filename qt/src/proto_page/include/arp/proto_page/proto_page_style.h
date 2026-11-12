#ifndef ARP_PROTO_PAGE_STYLE_H
#define ARP_PROTO_PAGE_STYLE_H

class QWidget;

namespace arp {
namespace proto_page {

/* 零 QSS：报文监视页跟随程序的调色板（运行和组态都是 arp_ui 的深色调色板），
 * 这里只定标签粗体、状态框边框和筛选框高度。 */
void applyProtoPageStyle(QWidget* root);

}  // namespace proto_page
}  // namespace arp

#endif
