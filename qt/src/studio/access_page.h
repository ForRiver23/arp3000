#ifndef ARP_STUDIO_ACCESS_PAGE_H
#define ARP_STUDIO_ACCESS_PAGE_H

#include "access_policy.h"

#include <QWidget>

class QEvent;
class QLabel;
namespace arp {
namespace studio {


class AccessPage : public QWidget {
public:
    explicit AccessPage(QWidget* parent = nullptr);
    void showGrant(const MenuGrant& grant);

protected:
    void changeEvent(QEvent* event) override;

private:
    QLabel* m_user;
    QLabel* m_summary;
    QLabel* m_gap;
    MenuGrant m_grant;
};


}  // namespace studio
}  // namespace arp

#endif
