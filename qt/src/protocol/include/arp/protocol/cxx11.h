#ifndef ARP_PROTOCOL_CXX11_H
#define ARP_PROTOCOL_CXX11_H

#if (defined(_MSC_VER) && _MSVC_LANG > 201402L) || (!defined(_MSC_VER) && (__cplusplus < 201103L || __cplusplus >= 201402L))
#error "arp_protocol is C++11 only (CMAKE_CXX_STANDARD 11, no C++14/17)"
#endif

#endif
