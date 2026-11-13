# Lua 5.4.6 库，按 C 编译。只有本目录用 C，所以在这里打开 C 语言。
enable_language(C)

# 第三方代码不开本项目的警告选项：清掉从上层继承的目录级编译选项（-Wall -Wextra 等）。
# MSVC 仍加 /utf-8，与全树一致；源码都是 ASCII，加不加不影响结果。
set_property(DIRECTORY PROPERTY COMPILE_OPTIONS "")
if(MSVC)
    add_compile_options(/utf-8)
endif()

set(ARP_LUA_SOURCES
    src/lapi.c
    src/lauxlib.c
    src/lbaselib.c
    src/lcode.c
    src/lcorolib.c
    src/lctype.c
    src/ldblib.c
    src/ldebug.c
    src/ldo.c
    src/ldump.c
    src/lfunc.c
    src/lgc.c
    src/linit.c
    src/liolib.c
    src/llex.c
    src/lmathlib.c
    src/lmem.c
    src/loadlib.c
    src/lobject.c
    src/lopcodes.c
    src/loslib.c
    src/lparser.c
    src/lstate.c
    src/lstring.c
    src/lstrlib.c
    src/ltable.c
    src/ltablib.c
    src/ltm.c
    src/lundump.c
    src/lutf8lib.c
    src/lvm.c
    src/lzio.c)

add_library(arp_lua STATIC ${ARP_LUA_SOURCES})
target_include_directories(arp_lua PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(arp_lua PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF)
if(MSVC)
    target_compile_definitions(arp_lua PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
