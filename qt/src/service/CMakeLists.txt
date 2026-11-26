# 后台服务插件统一宿主 arp_service：按 --module 加载 bin/modules/ 下的后台插件。
# 只从 qt/CMakeLists.txt 引入，排在 src/core 之后。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_service 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>。")
endif()

add_executable(arp_service src/main.cpp)
target_link_libraries(arp_service PRIVATE arp_core arp_core_runtime ${CMAKE_DL_LIBS})
arp_target_defaults(arp_service EXTRA_WARNINGS -Wpedantic -Werror)

if(ARP_BUILD_TESTS)
    find_package(Qt5 REQUIRED COMPONENTS Core)

    arp_add_service_plugin(arp_mod_service_test tests/test_plugin.cpp)
    target_link_libraries(arp_mod_service_test PRIVATE arp_core)
    arp_target_defaults(arp_mod_service_test EXTRA_WARNINGS -Wpedantic -Werror)

    add_executable(arp_service_host_check tests/service_host_check.cpp)
    target_link_libraries(arp_service_host_check PRIVATE arp_core arp_core_runtime Qt5::Core)
    arp_target_defaults(arp_service_host_check EXTRA_WARNINGS -Wpedantic -Werror)
    add_dependencies(arp_service_host_check arp_service arp_mod_service_test)
    add_test(NAME service_host
        COMMAND arp_service_host_check $<TARGET_FILE:arp_service> $<TARGET_FILE:arp_mod_service_test>)
endif()
