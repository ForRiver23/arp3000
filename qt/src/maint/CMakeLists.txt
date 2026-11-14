cmake_minimum_required(VERSION 3.10)

# 系统维护 arp_maint：组态工具的外框（arp_studio_core）上只装「系统维护」分区——用户与权限、
# 连接配置（arp_studio_core 注册），数据导入（arp_import_studio），数据库维护（arp_dbmaint_studio）。
# 只给维护角色用。只能从 qt/ 顶层配置。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_maint 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/maint。")
endif()

find_package(Qt5 REQUIRED COMPONENTS Core Widgets)

add_executable(arp_maint
    src/main.cpp
    src/maint_check.h
    src/maint_check.cpp
    src/maint_product.h
    src/maint_product.cpp
)
target_include_directories(arp_maint PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
# arp_import_studio、arp_dbmaint_studio 按目标名链接，生成时才解析。
target_link_libraries(arp_maint PRIVATE arp_studio_core arp_import_studio arp_dbmaint_studio
    arp_operate_users arp_ui arp_db arp_core Qt5::Widgets Qt5::Core)
target_compile_options(arp_maint PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
set_target_properties(arp_maint PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    AUTOMOC ON)
arp_ui_app_icon(arp_maint studio)

# 自检：arp_maint --check 自己退出，返回 0 表示通过；1920x1080、2560x1440 各缩放下的版面检查。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_test(NAME maint_frame COMMAND arp_maint --check)
    if(WIN32)
        set_tests_properties(maint_frame PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    else()
        set_tests_properties(maint_frame PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
    arp_ui_add_layout_tests(maint arp_maint)
endif()
