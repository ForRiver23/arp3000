cmake_minimum_required(VERSION 3.10)

# 共享界面库 arp_ui：调色板、状态色、字号间距、公共控件、页面注册与会话角色。只能从 qt/ 顶层配置。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_ui 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/ui。")
endif()

find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets)

add_library(arp_ui STATIC
    include/arp/ui/login_dialog.h
    src/palette.cpp
    src/status_tone.cpp
    src/symbol_colors.cpp
    src/metrics.cpp
    src/role.cpp
    src/session.cpp
    src/user_directory.cpp
    src/page_registry.cpp
    src/widgets.cpp
    src/login_dialog.cpp
)

target_include_directories(arp_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(arp_ui PUBLIC Qt5::Core Qt5::Gui Qt5::Widgets)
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
endif()
