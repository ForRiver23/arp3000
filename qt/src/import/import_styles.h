#ifndef ARP_IMPORT_STYLES_H
#define ARP_IMPORT_STYLES_H

#include <QString>

class QWidget;

namespace arp {
namespace import {

class ImportStyles {
public:
    static QString loadStylesheet();
    static void apply(QWidget *widget);
};

} // namespace import
} // namespace arp

#endif
