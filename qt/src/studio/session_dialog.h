#ifndef ARP_STUDIO_SESSION_DIALOG_H
#define ARP_STUDIO_SESSION_DIALOG_H

#include "arp/ui/login_dialog.h"

namespace arp {
namespace studio {

class StudioStore;

/* 组态工具的登录框：外观和交互是 arp_ui 的共享登录框，用户来自 CFGSYSUSER。
 * 下拉框显示 PERSONNAME（为空时显示 PERSONID），下面写用户组名（CFGSYSUSERGROUP.USERGROUPNAME）；
 * PASSWORD 非空就算已设置口令。口令只用于这次核对，不留在界面和记录里。 */
class SessionDialog : public arp::ui::LoginDialog {
    Q_OBJECT
public:
    explicit SessionDialog(StudioStore* store, QWidget* parent = nullptr);

    void reload();

protected:
    void changeEvent(QEvent* event) override;

private:
    void retranslateHeading();

    StudioStore* m_store;
};

}  // namespace studio
}  // namespace arp

#endif
