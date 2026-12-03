# 报文监视库。只能从 qt/ 顶层配置。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_proto_debug 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/proto_debug。")
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)

find_package(Qt5 REQUIRED COMPONENTS Core Network)

# 监视通道（发布方、订阅方）走本地套接字，所以链 Qt5::Network。
add_library(arp_proto_debug SHARED
  include/arp/proto_debug/export.h
  include/arp/proto_debug/monitor_publisher.h
  include/arp/proto_debug/monitor_subscriber.h
  src/schema_columns.cpp
  src/monitor_types.cpp
  src/debug_filter.cpp
  src/debug_ring_buffer.cpp
  src/monitor_channel.cpp
  src/monitor_publisher.cpp
  src/monitor_subscriber.cpp
  include/arp/proto_debug/frame_fields.h
  src/field_writer.h
  src/field_writer.cpp
  src/frame_fields.cpp
  src/iec104_fields.cpp
  src/iec103_fields.cpp
  src/modbus_fields.cpp
  src/can_fields.cpp
  src/iec61850_fields.cpp
)

target_include_directories(arp_proto_debug PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(arp_proto_debug PUBLIC Qt5::Core Qt5::Network)

arp_target_defaults(arp_proto_debug EXTRA_WARNINGS -Wpedantic -Werror)
arp_shared_export(arp_proto_debug ARP_PROTO_DEBUG)

target_compile_definitions(arp_proto_debug PRIVATE
  QT_NO_CAST_FROM_ASCII
  QT_NO_CAST_TO_ASCII
)

if(MSVC)
  target_compile_options(arp_proto_debug PRIVATE /W4)
endif()

# 自检：顶层 ARP_BUILD_TESTS（缺省 ON）时编入，单独配置本目录时也编入，并注册成 CTest。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    enable_testing()
  endif()
  add_executable(arp_proto_debug_monitor_check tests/selfcheck.cpp)
  target_link_libraries(arp_proto_debug_monitor_check PRIVATE arp_proto_debug)
  arp_target_defaults(arp_proto_debug_monitor_check EXTRA_WARNINGS -Wpedantic -Werror)
  target_compile_definitions(arp_proto_debug_monitor_check PRIVATE
    QT_NO_CAST_FROM_ASCII
    QT_NO_CAST_TO_ASCII
  )
  add_test(NAME proto_debug_monitor COMMAND arp_proto_debug_monitor_check)

  # 报文逐字段解析：IEC 104、IEC 103、Modbus TCP、Modbus RTU 的各项与解析失败的位置。
  add_executable(arp_proto_debug_fields_check tests/fields_check.cpp)
  target_link_libraries(arp_proto_debug_fields_check PRIVATE arp_proto_debug)
  arp_target_defaults(arp_proto_debug_fields_check EXTRA_WARNINGS -Wpedantic -Werror)
  target_compile_definitions(arp_proto_debug_fields_check PRIVATE
    QT_NO_CAST_FROM_ASCII
    QT_NO_CAST_TO_ASCII
  )
  add_test(NAME proto_debug_fields COMMAND arp_proto_debug_fields_check)
endif()
