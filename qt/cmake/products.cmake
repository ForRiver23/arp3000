# 产品清单与安装布局。由 qt/CMakeLists.txt 在 find_package(Qt5) 之后 include，
# 然后调用 arp_products_schedule()。
#
# 为什么用 DEFER：产品目标要等各模块 add_subdirectory 之后才存在。安装段排到整个 qt/ 配置
# 结束时才计算，所以模块分道在 CMakeLists.txt 末尾追加自己的块，产品目标也不会被漏掉。
# cmake_language(DEFER) 需要 CMake 3.19。更低版本只给一条警告，不做安装规则，构建不受影响。
#
# 安装布局（CMAKE_INSTALL_PREFIX 下）：
#   bin/                 产品程序、数据库驱动、共享基础库（Windows）、Qt 运行库（Windows 上 windeployqt）
#   bin/modules/         后台服务插件库（由统一宿主 arp_service 加载，运行时保持多进程隔离）
#   lib/                 共享基础库（Linux，各可执行文件与插件通过 $ORIGIN RPATH 自动定位）
#   symbols/             MSVC 的 PDB，只在单独安装 symbols 组件时才有，不进产品包
#   bin/i18n/            qt/i18n/*.qm（StudioI18n 找的是可执行文件旁的 i18n）
#   bin/translations/    Qt 的中文译文 qtbase_zh_CN.qm（选颜色、选文件、确定取消等 Qt 自带文字；arp::ui::QtTranslation）
#   bin/platforms/       Windows 上的 qoffscreen.dll（无界面自检用）
#   conf/                database.ini.example（取 operate/db 那份，arp_db 的主样例）
#   share/arp3000/db/    db/ghlxagc-scada/<方言>/01_schema.sql、README.md
#   share/arp3000/db/source/  oracle_structure.sql（表结构的权威来源）
# 演示程序（arp_*_demo、arp_*_app 等）不安装。

get_filename_component(ARP_QT_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
get_filename_component(ARP_REPO_ROOT "${ARP_QT_ROOT}/.." ABSOLUTE)

# 产品可执行程序。后台 7 个服务已插件化到 ARP_SERVICE_MODULE_TARGETS，由统一宿主 arp_service 加载。
# 界面程序：运行主程序、组态工具、系统维护；进程守护 arp_launcher 按 conf/launcher.ini 拉起；
# 另有命令行的数据库备份恢复工具 arp_dbarchive。
set(ARP_PRODUCT_TARGETS
    arp_studio
    arp_maint
    arp_client
    arp_launcher
    arp_service
    arp_dbarchive
    arp_fep_deploy
    arp_fep_view)

# 后台服务插件库。MODULE 库，安装到 bin/modules/，运行时由 arp_service 按 --module 加载。
set(ARP_SERVICE_MODULE_TARGETS
    arp_mod_rtdbmng
    arp_mod_front
    arp_mod_scada
    arp_mod_rtcalc
    arp_mod_hisstore
    arp_mod_soundplay
    arp_mod_standby
    arp_mod_fep_hub
    arp_mod_fep_link
    arp_mod_agvc
    arp_mod_seqctrl)

# 平台共享库（借鉴 NS3000-S lib/ 分层：L1 平台基础库 + L2 界面/图形/组态公共库）。
# Windows 装到 bin/，Linux 装到 lib/。
set(ARP_SHARED_LIB_TARGETS
    arp_core
    arp_core_runtime
    arp_db
    arp_operate_modify
    arp_operate_users
    arp_model
    arp_rtdb
    arp_config
    arp_scada_run
    arp_calc
    arp_hisstore_query
    arp_protocol
    arp_front_transport
    arp_front_io
    arp_proto_debug
    arp_wf
    arp_launcher_engine
    arp_soundplay_core
    arp_dbmaint_archive
    arp_ui
    arp_symbols
    arp_realtime
    arp_canvas
    arp_report
    arp_studio_core
    arp_canvas_studio
    arp_report_studio
    arp_commcfg_studio
    arp_agvc_studio
    arp_dbmaint_studio)

# 独立前置机专用精简安装组件（cmake --install <构建目录> --component fep --prefix <目录>）：
# 只包含前置通讯、双网桥接与无库实时显示，不含任何数据库驱动（arp_db_*）、建库脚本、SCADA/历史存储/计算/组态程序。
set(ARP_FEP_PRODUCT_TARGETS
    arp_launcher
    arp_service
    arp_fep_view)

set(ARP_FEP_SERVICE_MODULE_TARGETS
    arp_mod_rtdbmng
    arp_mod_front
    arp_mod_fep_link)

set(ARP_FEP_SHARED_LIB_TARGETS
    arp_core
    arp_core_runtime
    arp_db
    arp_operate_modify
    arp_model
    arp_rtdb
    arp_config
    arp_scada_run
    arp_calc
    arp_protocol
    arp_front_transport
    arp_front_io
    arp_proto_debug
    arp_wf
    arp_launcher_engine
    arp_ui
    arp_realtime)

# 数据库驱动。MODULE 库，运行时由 QLibrary 按名字加载，与产品程序同装到 bin/。
set(ARP_DRIVER_TARGETS
    arp_db_mysql
    arp_db_oracle
    arp_db_dameng
    arp_db_sqlite)

function(arp_products_schedule)
    if(CMAKE_VERSION VERSION_LESS 3.19)
        message(WARNING "CMake ${CMAKE_VERSION} 早于 3.19，跳过产品安装规则（需要 cmake_language(DEFER)）。")
        return()
    endif()

    # windeployqt 找在 Qt5Core 同一前缀的 bin 里；找不到再从 PATH 找。
    if(WIN32)
        get_filename_component(_arp_qt_bin "${Qt5Core_DIR}/../../../bin" ABSOLUTE)
        find_program(ARP_WINDEPLOYQT NAMES windeployqt HINTS "${_arp_qt_bin}")
    endif()

    cmake_language(DEFER DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" CALL arp_products_install)
endfunction()

# 产品程序的启动图标（qt/src/ui/icons/apps/<名字>.ico，原稿 qt/src/ui/tests/app_icon_painter.cpp）。
# 有界面的程序各一种亮色图标，后台程序深石墨色、图形各一种颜色。模块里自己配过的不再配。
set(ARP_PRODUCT_ICONS
    arp_studio studio
    arp_maint maint
    arp_client client
    arp_launcher launcher
    arp_service scada
    arp_dbarchive archive
    arp_fep_deploy front
    arp_fep_view fep_view)

function(arp_products_icons)
    if(NOT COMMAND arp_ui_app_icon)
        return()
    endif()
    set(_pairs ${ARP_PRODUCT_ICONS})
    while(_pairs)
        list(GET _pairs 0 _target)
        list(GET _pairs 1 _icon)
        list(REMOVE_AT _pairs 0 1)
        if(TARGET ${_target})
            get_property(_set TARGET ${_target} PROPERTY ARP_APP_ICON SET)
            if(NOT _set)
                arp_ui_app_icon(${_target} ${_icon})
            endif()
        endif()
    endwhile()
endfunction()

# 递归整理构建目录里的输出位置：
#   - 自检可执行文件（*_check）与测试专用 MODULE 插件放到 build/bin/tests/，避免和产品程序混在 bin/ 里；
#   - 演示与示例可执行文件（*_demo、*_app、*_example）放到 build/bin/demos/；
#   - Windows 上给全部 ctest 项追加 build/bin 到 PATH，使 bin/tests/*.exe 无需拷贝 DLL 即可直接加载共享库。
function(arp_organize_build_dir dir)
    get_directory_property(_targets DIRECTORY "${dir}" BUILDSYSTEM_TARGETS)
    foreach(_t IN LISTS _targets)
        get_target_property(_type "${_t}" TYPE)
        if(_type STREQUAL "EXECUTABLE")
            if(_t MATCHES "_check$")
                set_target_properties(${_t} PROPERTIES
                    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/tests")
            elseif(_t MATCHES "(_demo|_app|_example)$")
                set_target_properties(${_t} PROPERTIES
                    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/demos")
            endif()
        elseif(_type STREQUAL "MODULE_LIBRARY")
            # 业务驱动（bin/）与后台服务插件（含 arp_mod_service_test，arp_service 按名在 bin/modules/ 查找）
            # 保持原位；其余测试专用插件（如 arp_db_version_probe）收口到 bin/tests/。
            list(FIND ARP_DRIVER_TARGETS "${_t}" _is_driver)
            list(FIND ARP_SERVICE_MODULE_TARGETS "${_t}" _is_service)
            if(_is_driver EQUAL -1 AND _is_service EQUAL -1 AND NOT _t STREQUAL "arp_mod_service_test")
                set_target_properties(${_t} PROPERTIES
                    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/tests"
                    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/tests")
            endif()
        endif()
    endforeach()

    if(WIN32 AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.28)
        get_directory_property(_tests DIRECTORY "${dir}" TESTS)
        foreach(_test IN LISTS _tests)
            set_property(TEST "${_test}" DIRECTORY "${dir}" APPEND PROPERTY
                ENVIRONMENT_MODIFICATION "PATH=path_list_append:${CMAKE_BINARY_DIR}/bin")
        endforeach()
    endif()

    get_directory_property(_subdirs DIRECTORY "${dir}" SUBDIRECTORIES)
    foreach(_sub IN LISTS _subdirs)
        arp_organize_build_dir("${_sub}")
    endforeach()
endfunction()

function(arp_products_install)
    arp_organize_build_dir("${CMAKE_SOURCE_DIR}")
    arp_products_icons()
    set(_products)
    foreach(_t IN LISTS ARP_PRODUCT_TARGETS)
        if(_t MATCHES "_demo$|_check$")
            message(FATAL_ERROR "产品清单里不能有演示或自检目标：${_t}")
        endif()
        if(TARGET ${_t})
            list(APPEND _products ${_t})
        else()
            message(STATUS "安装：产品目标 ${_t} 尚未入树，跳过")
        endif()
    endforeach()

    set(_drivers)
    foreach(_t IN LISTS ARP_DRIVER_TARGETS)
        if(TARGET ${_t})
            list(APPEND _drivers ${_t})
        else()
            message(STATUS "安装：驱动目标 ${_t} 尚未入树，跳过")
        endif()
    endforeach()

    set(_service_modules)
    foreach(_t IN LISTS ARP_SERVICE_MODULE_TARGETS)
        if(TARGET ${_t})
            list(APPEND _service_modules ${_t})
        else()
            message(STATUS "安装：服务插件目标 ${_t} 尚未入树，跳过")
        endif()
    endforeach()

    set(_shared_libs)
    foreach(_t IN LISTS ARP_SHARED_LIB_TARGETS)
        if(TARGET ${_t})
            list(APPEND _shared_libs ${_t})
        else()
            message(STATUS "安装：共享库目标 ${_t} 尚未入树，跳过")
        endif()
    endforeach()

    # 编译时间：每次构建重新生成一个小源文件，只链进产品程序（自检、演示不链，免得每次构建都重新链接它们）。
    set(_stamp "${CMAKE_BINARY_DIR}/generated/arp_build_stamp.cpp")
    if(NOT EXISTS "${_stamp}")
        execute_process(COMMAND "${CMAKE_COMMAND}" -DOUT=${_stamp} -P "${ARP_QT_ROOT}/cmake/build_stamp.cmake")
    endif()
    add_custom_target(arp_build_stamp_gen ALL
        COMMAND "${CMAKE_COMMAND}" -DOUT=${_stamp} -P "${ARP_QT_ROOT}/cmake/build_stamp.cmake"
        BYPRODUCTS "${_stamp}"
        COMMENT "记下编译时间"
        VERBATIM)
    add_library(arp_build_stamp OBJECT "${_stamp}")
    add_dependencies(arp_build_stamp arp_build_stamp_gen)
    # 生成的源文件同时装上崩溃报告和运行日志（arp_core_runtime），见 build_stamp.cmake。
    target_link_libraries(arp_build_stamp PUBLIC arp_core_runtime)
    arp_target_defaults(arp_build_stamp)
    foreach(_t IN LISTS _products)
        target_link_libraries(${_t} PRIVATE arp_build_stamp)
        # Linux：导出可执行文件里的符号，崩溃报告的调用栈直接带函数名（backtrace_symbols 只认动态符号表）。
        target_link_options(${_t} PRIVATE "$<$<PLATFORM_ID:Linux>:-rdynamic>")
    endforeach()

    if(_products)
        install(TARGETS ${_products} RUNTIME DESTINATION bin)
    endif()
    if(_shared_libs)
        install(TARGETS ${_shared_libs} RUNTIME DESTINATION bin LIBRARY DESTINATION lib)
    endif()
    if(_drivers)
        install(TARGETS ${_drivers} RUNTIME DESTINATION bin LIBRARY DESTINATION bin)
    endif()
    if(_service_modules)
        install(TARGETS ${_service_modules} RUNTIME DESTINATION bin/modules LIBRARY DESTINATION bin/modules)
    endif()

    # MSVC：每个程序、共享库、驱动与服务插件的 PDB 装到 symbols/，单独的安装组件，不进产品包（EXCLUDE_FROM_ALL）。
    # 分析现场的 minidump 要用同一次构建的 PDB：cmake --install <构建目录> --component symbols。
    if(MSVC)
        foreach(_t IN LISTS _products _shared_libs _drivers _service_modules)
            install(FILES "$<TARGET_PDB_FILE:${_t}>" DESTINATION symbols
                    COMPONENT symbols EXCLUDE_FROM_ALL OPTIONAL)
        endforeach()
    endif()

    # 译文：只装 .qm。.ts 是编辑源，不进安装目录。
    file(GLOB _qm "${ARP_QT_ROOT}/i18n/*.qm")
    if(_qm)
        install(FILES ${_qm} DESTINATION bin/i18n)
    endif()

    # Qt 自带对话框的中文：Qt 译文目录里的 qtbase_zh_CN.qm 装到 bin/translations，arp::ui::QtTranslation
    # 先找这里。Windows 上 windeployqt 还会在同一目录写合成的 qt_zh_CN.qm。
    set(_qt_tr_dir)
    if(TARGET Qt5::qmake)
        get_target_property(_qmake Qt5::qmake IMPORTED_LOCATION)
        execute_process(COMMAND "${_qmake}" -query QT_INSTALL_TRANSLATIONS
            OUTPUT_VARIABLE _qt_tr_dir OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    endif()
    if(_qt_tr_dir AND EXISTS "${_qt_tr_dir}/qtbase_zh_CN.qm")
        install(FILES "${_qt_tr_dir}/qtbase_zh_CN.qm" DESTINATION bin/translations)
    else()
        message(STATUS "没找到 Qt 的中文译文 qtbase_zh_CN.qm（Linux 装 qttranslations5-l10n），安装目录里选颜色等 Qt 自带对话框会是英文。")
    endif()

    # 连接样例。
    set(_ini "${ARP_QT_ROOT}/src/operate/db/database.ini.example")
    if(EXISTS "${_ini}")
        install(FILES "${_ini}" DESTINATION conf)
    endif()

    # 进程配置样例。现场复制为 conf/launcher.ini 后修改，仓库里不放 launcher.ini 本身。
    set(_launcher_ini "${ARP_QT_ROOT}/src/launcher/launcher.ini.example")
    if(EXISTS "${_launcher_ini}")
        install(FILES "${_launcher_ini}" DESTINATION conf)
    endif()
    set(_launcher_fep_ini "${ARP_QT_ROOT}/src/launcher/launcher-fep.ini.example")
    if(EXISTS "${_launcher_fep_ini}")
        install(FILES "${_launcher_fep_ini}" DESTINATION conf)
    endif()

    # 历史数据存放位置样例。现场要把历史数据存到 ClickHouse 时复制为 conf/history.ini 后修改。
    set(_history_ini "${ARP_QT_ROOT}/src/hisstore/history.ini.example")
    if(EXISTS "${_history_ini}")
        install(FILES "${_history_ini}" DESTINATION conf)
    endif()

    # 前置配置样例。现场复制为 conf/front.ini 后填本机的网口地址与设备名。
    set(_front_ini "${ARP_QT_ROOT}/src/front/conf/front.ini.example")
    if(EXISTS "${_front_ini}")
        install(FILES "${_front_ini}" DESTINATION conf)
    endif()

    # systemd 单元模板：不自动启用，用 arp_launcher --print-service-unit 生成真正的单元文件。
    set(_systemd_unit "${ARP_QT_ROOT}/src/launcher/systemd/arp3000.service.in")
    if(EXISTS "${_systemd_unit}")
        install(FILES "${_systemd_unit}" DESTINATION share/arp3000/systemd)
    endif()

    # 建表脚本：每个方言目录下的 01_schema.sql。以后 sqlite/ 入树会自动带上。
    file(GLOB _schemas "${ARP_REPO_ROOT}/db/ghlxagc-scada/*/01_schema.sql")
    foreach(_f IN LISTS _schemas)
        get_filename_component(_dialect "${_f}" DIRECTORY)
        get_filename_component(_dialect "${_dialect}" NAME)
        install(FILES "${_f}" DESTINATION share/arp3000/db/${_dialect})
    endforeach()
    set(_db_readme "${ARP_REPO_ROOT}/db/ghlxagc-scada/README.md")
    if(EXISTS "${_db_readme}")
        install(FILES "${_db_readme}" DESTINATION share/arp3000/db)
    endif()

    # 结构源：studio 无界面自检按 db/ghlxagc-scada/source/oracle_structure.sql 比对表结构，
    # 装上它，安装目录里的自检才能做同样的比对。
    set(_structure "${ARP_REPO_ROOT}/db/ghlxagc-scada/source/oracle_structure.sql")
    if(EXISTS "${_structure}")
        install(FILES "${_structure}" DESTINATION share/arp3000/db/source)
    endif()

    # Windows：安装后在 bin 里跑 windeployqt，让安装目录可以直接运行。
    if(WIN32)
        # windeployqt 只带 qwindows 平台插件。无界面自检用 QT_QPA_PLATFORM=offscreen，要补 offscreen 插件。
        get_filename_component(_arp_qt_prefix "${Qt5Core_DIR}/../../.." ABSOLUTE)
        set(_offscreen "${_arp_qt_prefix}/plugins/platforms/qoffscreen.dll")
        if(EXISTS "${_offscreen}")
            install(FILES "${_offscreen}" DESTINATION bin/platforms)
        else()
            message(WARNING "没找到 Qt 的 offscreen 平台插件 ${_offscreen}，安装目录不能用 offscreen 跑 --check。")
        endif()

        set(_wd_names)
        foreach(_t IN LISTS _products)
            list(APPEND _wd_names "${_t}.exe")
        endforeach()
        foreach(_t IN LISTS _shared_libs _drivers)
            list(APPEND _wd_names "${_t}.dll")
        endforeach()
        foreach(_t IN LISTS _service_modules)
            list(APPEND _wd_names "modules/${_t}.dll")
        endforeach()
        if(NOT ARP_WINDEPLOYQT)
            message(WARNING "找不到 windeployqt：安装目录不会带 Qt 运行库，不能直接运行。把 Qt 的 bin 放进 PATH，或用 -DARP_WINDEPLOYQT=<路径> 指定。")
        elseif(_wd_names)
            install(CODE "set(ARP_WD_TOOL \"${ARP_WINDEPLOYQT}\")")
            install(CODE "set(ARP_WD_NAMES \"${_wd_names}\")")
            install(SCRIPT "${ARP_QT_ROOT}/cmake/windeployqt_install.cmake")
        endif()
    endif()

    # 独立前置机精简安装组件（EXCLUDE_FROM_ALL，仅通过 --component fep 显式导出）：
    # 零数据库驱动、零历史存储、零 SCADA/组态/运行主程序，仅交付前置通讯 + 双网桥接 + 无库轻量实时监视。
    set(_fep_products)
    foreach(_t IN LISTS ARP_FEP_PRODUCT_TARGETS)
        if(TARGET ${_t})
            list(APPEND _fep_products ${_t})
        endif()
    endforeach()
    set(_fep_modules)
    foreach(_t IN LISTS ARP_FEP_SERVICE_MODULE_TARGETS)
        if(TARGET ${_t})
            list(APPEND _fep_modules ${_t})
        endif()
    endforeach()
    set(_fep_libs)
    foreach(_t IN LISTS ARP_FEP_SHARED_LIB_TARGETS)
        if(TARGET ${_t})
            list(APPEND _fep_libs ${_t})
        endif()
    endforeach()

    if(_fep_products)
        install(TARGETS ${_fep_products}
                RUNTIME DESTINATION bin COMPONENT fep EXCLUDE_FROM_ALL)
    endif()
    if(_fep_libs)
        install(TARGETS ${_fep_libs}
                RUNTIME DESTINATION bin COMPONENT fep EXCLUDE_FROM_ALL
                LIBRARY DESTINATION lib COMPONENT fep EXCLUDE_FROM_ALL)
    endif()
    if(_fep_modules)
        install(TARGETS ${_fep_modules}
                RUNTIME DESTINATION bin/modules COMPONENT fep EXCLUDE_FROM_ALL
                LIBRARY DESTINATION bin/modules COMPONENT fep EXCLUDE_FROM_ALL)
    endif()
    if(_qm)
        install(FILES ${_qm} DESTINATION bin/i18n COMPONENT fep EXCLUDE_FROM_ALL)
    endif()
    if(_qt_tr_dir AND EXISTS "${_qt_tr_dir}/qtbase_zh_CN.qm")
        install(FILES "${_qt_tr_dir}/qtbase_zh_CN.qm" DESTINATION bin/translations
                COMPONENT fep EXCLUDE_FROM_ALL)
    endif()
    if(EXISTS "${_launcher_fep_ini}")
        install(FILES "${_launcher_fep_ini}" DESTINATION conf
                COMPONENT fep EXCLUDE_FROM_ALL)
    endif()
    if(EXISTS "${_front_ini}")
        install(FILES "${_front_ini}" DESTINATION conf
                COMPONENT fep EXCLUDE_FROM_ALL)
    endif()
    if(EXISTS "${_systemd_unit}")
        install(FILES "${_systemd_unit}" DESTINATION share/arp3000/systemd
                COMPONENT fep EXCLUDE_FROM_ALL)
    endif()
    if(WIN32)
        if(EXISTS "${_offscreen}")
            install(FILES "${_offscreen}" DESTINATION bin/platforms
                    COMPONENT fep EXCLUDE_FROM_ALL)
        endif()
        set(_fep_wd_names)
        foreach(_t IN LISTS _fep_products)
            list(APPEND _fep_wd_names "${_t}.exe")
        endforeach()
        foreach(_t IN LISTS _fep_libs)
            list(APPEND _fep_wd_names "${_t}.dll")
        endforeach()
        foreach(_t IN LISTS _fep_modules)
            list(APPEND _fep_wd_names "modules/${_t}.dll")
        endforeach()
        if(ARP_WINDEPLOYQT AND _fep_wd_names)
            install(CODE "set(ARP_WD_TOOL \"${ARP_WINDEPLOYQT}\")"
                    COMPONENT fep EXCLUDE_FROM_ALL)
            install(CODE "set(ARP_WD_NAMES \"${_fep_wd_names}\")"
                    COMPONENT fep EXCLUDE_FROM_ALL)
            install(SCRIPT "${ARP_QT_ROOT}/cmake/windeployqt_install.cmake"
                    COMPONENT fep EXCLUDE_FROM_ALL)
        endif()
    endif()
endfunction()
