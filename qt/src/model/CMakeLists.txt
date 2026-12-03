if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_model 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/model。")
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt5 REQUIRED COMPONENTS Core)

add_library(arp_model SHARED
    src/model_factory.cpp
)

arp_target_defaults(arp_model)
arp_shared_export(arp_model ARP_MODEL)

target_include_directories(arp_model PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(arp_model PUBLIC Qt5::Core)
