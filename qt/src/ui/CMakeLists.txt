cmake_minimum_required(VERSION 3.10)

# 共享界面库 arp_ui：调色板、状态色、字号间距、公共控件、页面注册、会话角色与登录共享通道。只能从 qt/ 顶层配置。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_ui 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/ui。")
endif()

find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets Network)

add_library(arp_ui STATIC
    src/palette.cpp
    src/status_tone.cpp
    src/symbol_colors.cpp
    src/metrics.cpp
    src/session.cpp
    src/session_channel.cpp
    src/session_publisher.cpp
    src/session_subscriber.cpp
    src/user_directory.cpp
    src/page_registry.cpp
    src/widgets.cpp
    src/login_dialog.cpp
    include/arp/ui/session_publisher.h
    include/arp/ui/session_subscriber.h
    include/arp/ui/login_dialog.h
)

target_include_directories(arp_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(arp_ui PUBLIC Qt5::Core Qt5::Gui Qt5::Widgets Qt5::Network)
target_compile_options(arp_ui PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_ui PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    AUTOMOC ON
)

if(ARP_BUILD_TESTS)
    add_executable(arp_ui_palette_check tests/palette_check.cpp)
    target_link_libraries(arp_ui_palette_check PRIVATE arp_ui)
    add_test(NAME ui_palette COMMAND arp_ui_palette_check)
    set_tests_properties(ui_palette PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 登录共享通道：一个发布方、两个订阅方，验证登录、注销、发布方退出、重启重连。
    add_executable(arp_ui_session_check tests/session_check.cpp)
    target_link_libraries(arp_ui_session_check PRIVATE arp_ui)
    add_test(NAME ui_session COMMAND arp_ui_session_check)
    set_tests_properties(ui_session PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
