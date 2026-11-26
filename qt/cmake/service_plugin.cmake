# 共享基础库与后台服务插件的公共 CMake 辅助函数。
# 由 qt/CMakeLists.txt 在 target_defaults.cmake 之后 include。

# arp_shared_export(<目标> <宏前缀>)
# 为 SHARED 库统一设置导出/导入宏与 Linux 可见性/RPATH：
#   PRIVATE <前缀>_BUILD    构建本库时导出符号
#   PUBLIC  <前缀>_SHARED   调用方链接本库时导入符号（静态独立构建时不定义，宏为空）
function(arp_shared_export target_name macro_prefix)
    target_compile_definitions(${target_name}
        PRIVATE ${macro_prefix}_BUILD
        PUBLIC ${macro_prefix}_SHARED)
    set_target_properties(${target_name} PROPERTIES
        POSITION_INDEPENDENT_CODE ON)
    if(UNIX AND NOT APPLE)
        set_target_properties(${target_name} PROPERTIES
            INSTALL_RPATH "$ORIGIN:$ORIGIN/../lib")
    endif()
endfunction()

# arp_add_service_plugin(<目标名> <源文件>...)
# 声明一个由统一宿主 arp_service 加载的后台服务插件（MODULE 动态库），
# 输出到构建目录的 bin/modules/，只导出 C ABI 符号 arp_service_run（arp/core/service_plugin_api.h）。
function(arp_add_service_plugin target_name)
    add_library(${target_name} MODULE ${ARGN})
    target_compile_definitions(${target_name} PRIVATE ARP_SERVICE_PLUGIN_BUILD)
    set_target_properties(${target_name} PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/modules"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/modules"
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
    if(UNIX AND NOT APPLE)
        set_target_properties(${target_name} PROPERTIES
            INSTALL_RPATH "$ORIGIN/../../lib:$ORIGIN/..:$ORIGIN")
        set_property(TARGET ${target_name} APPEND_STRING PROPERTY
            LINK_FLAGS " -Wl,--version-script=${CMAKE_SOURCE_DIR}/src/core/service_plugin_export.map")
    endif()
endfunction()
