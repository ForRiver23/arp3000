#ifndef ARP_STUDIO_ACCESS_PAGE_H
#define ARP_STUDIO_ACCESS_PAGE_H

#include "access_policy.h"

#include <QWidget>

class QLabel;

class AccessPage : public QWidget {
public:
    explicit AccessPage(QWidget* parent = nullptr);
    void showGrant(const MenuGrant& grant);

private:
    QLabel* m_user;
    QLabel* m_summary;
    QLabel* m_gap;
};

#endif
