# 第三方源码。每个子目录有自己的 README（版本、来源、校验和、许可）。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/lua/CMakeLists.txt)
    add_subdirectory(lua)
endif()
