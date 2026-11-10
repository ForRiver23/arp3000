#ifndef ARP_STUDIO_ACCESS_POLICY_H
#define ARP_STUDIO_ACCESS_POLICY_H

#include <QString>

namespace arp {
namespace studio {

class StudioStore;

/* 与右侧 QStackedWidget 的顺序一致。 */
enum StudioPage {
    PagePrimary = 0,
    PagePoints = 1,
    PagePorts = 2,
    PageNodes = 3,
    PageMessages = 4,
    PageUsers = 5,
    PageAccess = 6,
    PageDatabase = 7,
    PageDbMaint = 8,
    PageRealtime = 9,
    kStudioPageCount = 10
};

struct PageGrant {
    bool visible;
    bool writable;
    PageGrant() : visible(false), writable(false) {}
};

struct MenuGrant {
    bool loggedIn;
    QString personId;
    QString personName;
    PageGrant pages[kStudioPageCount];
    MenuGrant() : loggedIn(false) {}
};

QString studioPageTitle(int page);

/*
 * 只用 CFGSYSUSER、CFGSYSUSERGROUP、STDUSERGROUPAUTHORITY 的已有列。
 * 对象级权限（站、间隔、点）不在这里实现。
 */
MenuGrant resolveMenu(const StudioStore* store, const QString& personId);


}  // namespace studio
}  // namespace arp

#endif
