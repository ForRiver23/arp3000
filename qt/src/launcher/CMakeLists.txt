# 进程拉起与守护：产品程序 arp_launcher，引擎库 arp_launcher_engine（配置、拉起、状态套接字）。
# 库没有叫 arp_launcher，是因为那个名字留给产品程序（规范：产品程序 arp_<名字>）。
# 只从 qt/CMakeLists.txt 引入，总是从顶层配置构建。

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Network)

add_library(arp_launcher_engine STATIC
    include/arp/launcher/config.h
    include/arp/launcher/launcher.h
    include/arp/launcher/status_server.h
    include/arp/launcher/service.h
    src/config.cpp
    src/launcher.cpp
    src/status_server.cpp
    src/service.cpp
)

target_include_directories(arp_launcher_engine
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

if(WIN32)
    # 服务控制管理器的注册、分派 API 在 advapi32 里。
    target_link_libraries(arp_launcher_engine PRIVATE advapi32)
endif()

target_link_libraries(arp_launcher_engine
    PUBLIC
        arp_core
        Qt5::Core
        Qt5::Network
    PRIVATE
        # 日志轮换、崩溃报告的目录与文件名（arp/core/rotating_file.h、product_runtime.h）。
        arp_core_runtime
)

set_target_properties(arp_launcher_engine PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_compile_options(arp_launcher_engine PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic;-Werror>")

# 产品程序。
add_executable(arp_launcher src/main.cpp)
target_link_libraries(arp_launcher PRIVATE arp_launcher_engine arp_core Qt5::Core Qt5::Network)
# 启动图标只编进可执行文件（控制台程序没有窗口）；函数在 src/ui 里定义，单独配置本模块时没有它。
if(COMMAND arp_ui_app_icon)
    arp_ui_app_icon(arp_launcher launcher)
endif()
set_target_properties(arp_launcher PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_compile_options(arp_launcher PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic;-Werror>")

# 自检：顶层 ARP_BUILD_TESTS（缺省 ON）时编入并注册成 CTest：launcher_config、launcher_run。
# 配置自检额外拿示例配置做结构检查。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_launcher_config_check tests/config_check.cpp)
    target_link_libraries(arp_launcher_config_check PRIVATE arp_launcher_engine arp_core Qt5::Core)
    set_target_properties(arp_launcher_config_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    add_test(NAME launcher_config
             COMMAND arp_launcher_config_check ${CMAKE_CURRENT_SOURCE_DIR}/launcher.ini.example)

    add_executable(arp_launcher_run_check tests/run_check.cpp)
    target_link_libraries(arp_launcher_run_check PRIVATE arp_launcher_engine arp_core_runtime arp_core Qt5::Core Qt5::Network)
    set_target_properties(arp_launcher_run_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    add_test(NAME launcher_run COMMAND arp_launcher_run_check)

    add_executable(arp_launcher_service_check tests/service_check.cpp)
    target_link_libraries(arp_launcher_service_check PRIVATE arp_launcher_engine arp_core Qt5::Core)
    set_target_properties(arp_launcher_service_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    add_test(NAME launcher_service
             COMMAND arp_launcher_service_check ${CMAKE_CURRENT_SOURCE_DIR}/systemd/arp3000.service.in)
endif()
