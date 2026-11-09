#ifndef ARP_STUDIO_TEXTUTIL_H
#define ARP_STUDIO_TEXTUTIL_H

#include <QString>

inline QString zh(const char* utf8) {
    return QString::fromUtf8(utf8);
}

#endif
