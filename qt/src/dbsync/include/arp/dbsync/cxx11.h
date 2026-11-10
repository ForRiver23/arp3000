#ifndef ARP_DBSYNC_CXX11_H
#define ARP_DBSYNC_CXX11_H

#if !defined(_MSC_VER) && __cplusplus < 201103L
#error "arp_dbsync requires C++11"
#endif

#if (defined(_MSC_VER) && _MSVC_LANG > 201402L) || (!defined(_MSC_VER) && __cplusplus >= 201402L)
#error "arp_dbsync forbids C++14 and C++17"
#endif

#endif
