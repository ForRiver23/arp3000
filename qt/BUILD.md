# arp3000 Qt 构建说明

## Qt 5

本目录使用 **Qt 5**，建议 **5.12** 或 **5.15**。不要使用 Qt 6。

顶层 `CMakeLists.txt` 只做这一次查找：

```cmake
find_package(Qt5 REQUIRED COMPONENTS Core)
```

可执行文件 `arp3000` 只链接 `Qt5::Core`。顶层不查找、不链接 Gui、Widgets 或其他尚未存在的库。

## C++11 锁定

语言标准写在 `cmake/cxx11.cmake`，由顶层在 `project()` 之前 `include`。全树因此固定为 ISO C++11：

| 变量 | 值 | 作用 |
| --- | --- | --- |
| `CMAKE_CXX_STANDARD` | `11` | 目标使用 C++11 |
| `CMAKE_CXX_STANDARD_REQUIRED` | `ON` | 编译器不支持 C++11 时配置直接失败 |
| `CMAKE_CXX_EXTENSIONS` | `OFF` | 使用 `-std=c++11`，不使用 `gnu++11` 一类扩展 |

这三项用普通 `set` 写在该文件里。配置阶段这个普通变量优先于命令行 `-D`，所以目标不会被抬到 C++14/17，也不会变成 `gnu++11`。缓存里可能仍留着传入的 `-D` 原值；以编译命令为准。

源码保持 C++11。可以使用 `nullptr`、`override`、`auto`、范围 for、`enum class`、`std::unique_ptr`（用 `reset(new T)` 创建）、参数类型写明的 lambda、`static_assert`。

不要使用 C++14/17 特性，包括：`std::make_unique`、`std::optional`、`std::variant`、`std::string_view`、`std::any`、泛型 lambda（`auto` 参数）、二进制字面量、数字分隔符、结构化绑定、if 初始化语句、折叠表达式、嵌套命名空间。

`src/main.cpp` 是 `QCoreApplication`。它在编译期用 `static_assert` 确认 `__cplusplus` 落在 C++11，运行时打印工程名和标准名。

## 模块目录

`src/model`、`src/acquire`、`src/operate`、`src/studio`、`src/standby`、`src/proto_debug` 各自拥有自己的 `CMakeLists.txt`。顶层只在对应文件已经存在时才 `add_subdirectory`：

```cmake
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/model/CMakeLists.txt)
    add_subdirectory(src/model)
endif()
```

`src/acquire`、`src/operate`、`src/studio`、`src/standby`、`src/proto_debug` 同样处理。目录还没有，或目录里还没有自己的 `CMakeLists.txt` 时，顶层仍然可以配置和编译。不要在这些目录出现之前就在顶层链接它们的库。

## 如何构建

需要已安装的 Qt 5（含 `Qt5Config.cmake` 与 Core）以及支持 C++11 的编译器。在本目录（`qt/`）执行：

```bash
cmake -S . -B build -DCMAKE_PREFIX_PATH=/opt/qt/5.15.2/gcc_64
cmake --build build
./build/arp3000
```

`CMAKE_PREFIX_PATH` 指向 Qt 5 的安装前缀，该前缀下应有 `lib/cmake/Qt5/Qt5Config.cmake`。系统包已经把 Qt 5 放进 CMake 默认搜索路径时，可以省略 `-DCMAKE_PREFIX_PATH=...`。

使用 Ninja 时加上 `-G Ninja`，构建命令仍然是 `cmake --build build`。

要核对锁定是否生效，可以故意传入更高标准再看编译命令：

```bash
cmake -S . -B build -DCMAKE_CXX_STANDARD=17 -DCMAKE_CXX_EXTENSIONS=ON
cmake --build build --verbose
```

编译 `src/main.cpp` 的那一行应包含 `-std=c++11`。

运行 `./build/arp3000` 后，标准输出为两行：

```text
arp3000
C++11
```

程序打印后立即退出，不进入事件循环。
