cmake_minimum_required(VERSION 3.10)

# 共享界面库 arp_ui：调色板、状态色、字号间距、公共控件、页面注册、会话角色与登录共享通道。只能从 qt/ 顶层配置。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_ui 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/ui。")
endif()

find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets Network)

add_library(arp_ui SHARED
    include/arp/ui/export.h
    src/about.cpp
    include/arp/ui/about.h
    src/palette.cpp
    src/style.cpp
    src/line_glyphs.cpp
    src/line_glyphs.h
    src/line_controls.cpp
    src/line_controls.h
    src/line_icon_engine.cpp
    src/line_icon_engine.h
    src/icons.cpp
    icons/arp_ui_icons.qrc
    src/text_role.cpp
    src/tool_bar.cpp
    src/layout_audit.cpp
    src/status_tone.cpp
    src/symbol_colors.cpp
    src/curve_colors.cpp
    include/arp/ui/curve_colors.h
    src/metrics.cpp
    src/qt_translation.cpp
    src/session.cpp
    src/session_channel.cpp
    src/session_publisher.cpp
    src/session_subscriber.cpp
    src/user_directory.cpp
    src/page_registry.cpp
    src/widgets.cpp
    src/csv_text.cpp
    src/login_dialog.cpp
    src/single_instance_guard.cpp
    include/arp/ui/session_publisher.h
    include/arp/ui/session_subscriber.h
    include/arp/ui/login_dialog.h
    include/arp/ui/single_instance_guard.h
    include/arp/ui/tool_bar.h
    include/arp/ui/layout_audit.h
)

target_include_directories(arp_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
# arp_core：「关于」与命令行 -v 用同一份版本说明（arp/core/build_info.h）。
target_link_libraries(arp_ui PUBLIC arp_core Qt5::Core Qt5::Gui Qt5::Widgets Qt5::Network)
arp_target_defaults(arp_ui EXTRA_WARNINGS -Wpedantic)
arp_shared_export(arp_ui ARP_UI)
set_target_properties(arp_ui PROPERTIES
    AUTOMOC ON
    AUTORCC ON
)

# 产品程序的启动图标：Windows 上把 icons/apps/<名字>.ico 编进可执行文件（资源 IDI_ICON1，资源管理器、
# 任务栏和 Qt 的缺省窗口图标都取它）。.ico 由 arp_ui_icon_check --export-ico 从 icons/apps/<边长>/ 的 PNG
# 生成后提交。
# 函数是全局的，ui 之后配置的模块都能用：arp_ui_app_icon(arp_client client)。
set_property(GLOBAL PROPERTY ARP_UI_APP_ICON_DIR ${CMAKE_CURRENT_SOURCE_DIR}/icons/apps)
# 产品程序的启动图标统一在 cmake/products.cmake 里按产品清单配（模块里不必再调）；
# 模块里调过的，products.cmake 看 ARP_APP_ICON 属性跳过。
function(arp_ui_app_icon target name)
    set_property(TARGET ${target} PROPERTY ARP_APP_ICON ${name})
    if(NOT WIN32)
        return()
    endif()
    get_property(dir GLOBAL PROPERTY ARP_UI_APP_ICON_DIR)
    # 配置时直接写 .rc 到 generated/icons/（内容没变不重写，免得每次配置都重编资源）。不用 file(GENERATE)：
    # cmake/products.cmake 在顶层目录延迟调用本函数，GENERATE 的输出只在调用目录标成已生成，
    # 目标所在目录找不到这个文件，Windows 上配置失败。
    set(_icon_rc_dir "${CMAKE_BINARY_DIR}/generated/icons")
    file(MAKE_DIRECTORY "${_icon_rc_dir}")
    set(rc "${_icon_rc_dir}/${target}_icon.rc")
    set(content "IDI_ICON1 ICON \"${dir}/${name}.ico\"\n")
    set(old "")
    if(EXISTS ${rc})
        file(READ ${rc} old)
    endif()
    if(NOT old STREQUAL content)
        file(WRITE ${rc} "${content}")
    endif()
    if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.18)
        set_source_files_properties(${rc} TARGET_DIRECTORY ${target} PROPERTIES OBJECT_DEPENDS ${dir}/${name}.ico)
    else()
        set_source_files_properties(${rc} PROPERTIES OBJECT_DEPENDS ${dir}/${name}.ico)
    endif()
    target_sources(${target} PRIVATE ${rc})
endfunction()

if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    # 图标自检：每种图标各边长的 PNG 齐全可读、尺寸对、互不相同，启动图标的 .ico 与 PNG 一致。
    add_executable(arp_ui_icon_check tests/icon_check.cpp tests/icon_painter.cpp
        tests/app_icon_painter.cpp)
    target_link_libraries(arp_ui_icon_check PRIVATE arp_ui)
    arp_target_defaults(arp_ui_icon_check EXTRA_WARNINGS -Wpedantic)
    add_test(NAME ui_icons COMMAND arp_ui_icon_check --ico-dir ${CMAKE_CURRENT_SOURCE_DIR}/icons/apps)
    set_tests_properties(ui_icons PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

if(ARP_BUILD_TESTS)
    add_executable(arp_ui_palette_check tests/palette_check.cpp)
    target_link_libraries(arp_ui_palette_check PRIVATE arp_ui)
    arp_target_defaults(arp_ui_palette_check)
    add_test(NAME ui_palette COMMAND arp_ui_palette_check)
    set_tests_properties(ui_palette PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 登录共享通道：一个发布方、两个订阅方，验证登录、注销、发布方退出、重启重连。
    add_executable(arp_ui_session_check tests/session_check.cpp)
    target_link_libraries(arp_ui_session_check PRIVATE arp_ui)
    arp_target_defaults(arp_ui_session_check)
    add_test(NAME ui_session COMMAND arp_ui_session_check)
    set_tests_properties(ui_session PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # Qt 自带对话框（选颜色、标准按钮）的中文译文：查找顺序、装上、卸下。
    add_executable(arp_ui_qt_translation_check tests/qt_translation_check.cpp)
    target_link_libraries(arp_ui_qt_translation_check PRIVATE arp_ui)
    arp_target_defaults(arp_ui_qt_translation_check)
    add_test(NAME ui_qt_translation COMMAND arp_ui_qt_translation_check)
    set_tests_properties(ui_qt_translation PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 图形产品程序单实例守卫：重复启动时唤起主实例并退出，释放后可重新接管。
    add_executable(arp_ui_single_instance_check tests/single_instance_check.cpp)
    target_link_libraries(arp_ui_single_instance_check PRIVATE arp_ui)
    arp_target_defaults(arp_ui_single_instance_check EXTRA_WARNINGS -Wpedantic)
    add_test(NAME ui_single_instance COMMAND arp_ui_single_instance_check)
    set_tests_properties(ui_single_instance PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# 版面检查的 ctest：<prefix>_layout_<屏幕><缩放>，1920x1080（1k）和 2560x1440（2k）各在 100%、125%、150%
# 下跑一遍 target --layout-check <宽x高>（arp_ui::LayoutAudit）。量字要真字库：Windows 的 offscreen 没有字库，
# 用 windows 平台（窗口不上屏）。关掉系统缩放、字体按 96 DPI，缩放只由 QT_SCALE_FACTOR 给，结果和跑测试的
# 机器自己的显示设置无关。
function(arp_ui_add_layout_tests prefix target)
    if(WIN32)
        set(platform windows)
    else()
        set(platform offscreen)
    endif()
    foreach(case 1k100 1k125 1k150 2k100 2k125 2k150)
        string(SUBSTRING ${case} 0 2 screen)
        string(SUBSTRING ${case} 2 3 percent)
        if(screen STREQUAL "1k")
            set(size 1920x1080)
        else()
            set(size 2560x1440)
        endif()
        if(percent STREQUAL "100")
            set(scale 1)
        elseif(percent STREQUAL "125")
            set(scale 1.25)
        else()
            set(scale 1.5)
        endif()
        add_test(NAME ${prefix}_layout_${case} COMMAND ${target} --layout-check ${size})
        set_tests_properties(${prefix}_layout_${case} PROPERTIES ENVIRONMENT
            "QT_QPA_PLATFORM=${platform};QT_ENABLE_HIGHDPI_SCALING=0;QT_FONT_DPI=96;QT_SCALE_FACTOR=${scale}")
    endforeach()
endfunction()
