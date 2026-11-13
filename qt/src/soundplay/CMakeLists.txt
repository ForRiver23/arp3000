cmake_minimum_required(VERSION 3.10)

# 告警声音进程 arp_soundplay（对应 NS3000 的 soundplay）与 arp_client 用的命令通道。
# 只用 Qt Core、Network；声卡在运行时接：Windows 链 winmm，Linux 运行时加载 libasound.so.2。
find_package(Qt5 REQUIRED COMPONENTS Core Network)
find_package(Threads REQUIRED)

set(CMAKE_AUTOMOC ON)

add_library(arp_soundplay_core STATIC
    include/arp/soundplay/sound_command.h
    include/arp/soundplay/sound_clip.h
    include/arp/soundplay/sound_backend.h
    include/arp/soundplay/sound_player.h
    include/arp/soundplay/sound_server.h
    include/arp/soundplay/sound_channel.h
    src/sound_command.cpp
    src/sound_clip.cpp
    src/sound_backend.cpp
    src/system_backend.cpp
    src/sound_player.cpp
    src/sound_server.cpp
    src/sound_channel.cpp
)
target_include_directories(arp_soundplay_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(arp_soundplay_core PUBLIC Qt5::Core Qt5::Network
    PRIVATE "$<$<PLATFORM_ID:Windows>:winmm>" "$<$<NOT:$<PLATFORM_ID:Windows>>:Threads::Threads>")
target_compile_options(arp_soundplay_core PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
set_target_properties(arp_soundplay_core PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)

add_executable(arp_soundplay src/main.cpp)
target_link_libraries(arp_soundplay PRIVATE arp_soundplay_core arp_core)
target_compile_options(arp_soundplay PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
set_target_properties(arp_soundplay PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)

# 自检：命令编解码、WAV 读取与内置提示音、假后端上的放音次数（事故一直响到停、预告 3 遍、静音），
# 以及起一个 arp_soundplay 进程（record 后端）经本地套接字核对收到的命令序列。不碰真声卡。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_soundplay_check tests/soundplay_check.cpp)
    target_link_libraries(arp_soundplay_check PRIVATE arp_soundplay_core Qt5::Core Qt5::Network)
    target_compile_options(arp_soundplay_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
    set_target_properties(arp_soundplay_check PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    add_dependencies(arp_soundplay_check arp_soundplay)
    add_test(NAME soundplay_command COMMAND arp_soundplay_check $<TARGET_FILE:arp_soundplay>)
endif()
