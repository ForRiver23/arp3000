# 安装后在安装目录的 bin 里运行 windeployqt，让 Qt 运行库、平台插件和 Sql 驱动插件就位。
# 由 products.cmake 通过 install(SCRIPT) 调用。调用前 install(CODE) 已经设好：
#   ARP_WD_TOOL   windeployqt.exe 的完整路径
#   ARP_WD_NAMES  bin 里要部署的文件名列表（产品 .exe 与驱动 .dll）

set(_arp_wd_bin "${CMAKE_INSTALL_PREFIX}/bin")
set(_arp_wd_files)
foreach(_arp_wd_name IN LISTS ARP_WD_NAMES)
    if(EXISTS "${_arp_wd_bin}/${_arp_wd_name}")
        list(APPEND _arp_wd_files "${_arp_wd_bin}/${_arp_wd_name}")
    endif()
endforeach()

if(_arp_wd_files)
    execute_process(
        COMMAND "${ARP_WD_TOOL}" --verbose 0 --dir "${_arp_wd_bin}" ${_arp_wd_files}
        RESULT_VARIABLE _arp_wd_rc
        OUTPUT_VARIABLE _arp_wd_out
        ERROR_VARIABLE _arp_wd_err)
    if(NOT _arp_wd_rc EQUAL 0)
        message(FATAL_ERROR "windeployqt 失败（${_arp_wd_rc}）:\n${_arp_wd_out}${_arp_wd_err}")
    endif()
    message(STATUS "windeployqt 已把 Qt 运行库部署到 ${_arp_wd_bin}")
else()
    message(WARNING "bin 里没有可部署的程序，跳过 windeployqt")
endif()
