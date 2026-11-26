#ifndef ARP_CALC_LIBRARY_SOURCE_H
#define ARP_CALC_LIBRARY_SOURCE_H

namespace arp {
namespace calc {

/* 公共函数库的 Lua 源码（分段以守住 MSVC 单字符串字面量 16 KB 上限，见 library_source.cpp）。 */
const char *librarySource();
const char *librarySourcePart2();
const char *librarySourcePart3();

} // namespace calc
} // namespace arp

#endif
