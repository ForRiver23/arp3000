# arp3000 Qt 构建说明

测试环境是 Linux，语言标准是 C++11，界面是 Qt 5 Widgets。不要使用 Qt 6。

本沙箱用系统包里的 Qt 5。CMake 能自己找到 `Qt5Config.cmake` 时，不要设置 `CMAKE_PREFIX_PATH`。Qt 5 装在别的前缀时，把 `CMAKE_PREFIX_PATH` 指到该前缀（其下应有 `lib/cmake/Qt5/Qt5Config.cmake`）。不要把本机路径写进仓库。

## 依赖

需要 CMake 3.16 或更新（`src/commcfg`、`src/scada` 写了 3.16；顶层最低仍是 3.5）、支持 C++11 的 g++，以及 Qt 5 的 Core、Widgets、Sql。

Debian/Ubuntu：

```bash
sudo apt-get update
sudo apt-get install -y build-essential cmake qtbase5-dev
```

`qtbase5-dev` 提供 Core、Widgets 和 Sql。本目录在 `qt/`。

## 一次配置整个 qt 树

在 `qt/` 下。本沙箱的 `/usr/bin/c++` 指向 Clang，链接时找不到 `libstdc++`，所以指定 `g++`：

```bash
cmake -S . -B build -DCMAKE_CXX_COMPILER=g++
cmake --build build
```

`/usr/bin/c++` 已经是能链接 `libstdc++` 的 g++ 时，可以省略 `-DCMAKE_CXX_COMPILER=g++`。

系统包不在 CMake 默认搜索路径时，再加上 Qt 5 前缀：

```bash
cmake -S . -B build -DCMAKE_CXX_COMPILER=g++ -DCMAKE_PREFIX_PATH=/path/to/qt5
cmake --build build
```

把 `/path/to/qt5` 换成这台机器上的 Qt 5 前缀。不要把具体路径提交进仓库。

使用 Ninja 时加上 `-G Ninja`，构建命令仍然是 `cmake --build build`。

顶层 `arp3000` 只链接 `Qt5::Core`，用来确认 C++11 锁定。Widgets 模块在各自的 `CMakeLists.txt` 里 `find_package(Qt5 REQUIRED COMPONENTS Widgets)`。有对应 `CMakeLists.txt` 的目录才会被 `add_subdirectory`。

配置成功后，Widgets 壳在：

```bash
./build/src/studio/arp_studio_main
```

`arp3000` 在 `./build/arp3000`。它打印两行后退出：

```text
arp3000
C++11
```

顶层构建还会编入库：`arp_model`、`arp_acquire`、`arp_operate` 下的库与 `arp_db_*`、`arp_standby`、`arp_studio`、`arp_proto_debug`、`arp_proto_page`、`arp_symbols`、`arp_dbsync`、`arp_dbmodify`、`arp_rtdb`、`arp_netbus`、`arp_protocol`、`arp_scada_run`、`arp_import`、`arp_canvas`、`arp_commcfg`、`arp_dbcfg`、`arp_report`、`arp_draw`、`arp_dbmaint`、`arp_realtime`。其中始终生成的可执行文件还有 `arp_standby_selftest`、`arp_dbsync_memory_once`，以及 `src/operate` 里的 `arp_db_config_check`、`arp_db_load_example`。

## Widgets 演示目标

这些目标链接 `Qt5::Widgets`。`arp_studio_main`、`arp_dbmaint_demo` 和 `arp_realtime_demo` 在 `qt/` 顶层配置时就会生成。其余只在该目录自己作为 CMake 源码根时生成（`CMAKE_SOURCE_DIR` 等于该目录）。

| 目标 | 配置目录 | 说明 |
| --- | --- | --- |
| `arp_studio_main` | `qt/` | 维护配置壳。顶层构建即生成 |
| `arp_proto_page_demo` | `qt/src/proto_page` | 报文监视页。单独配置时默认打开；也可在顶层加 `-DARP_PROTO_PAGE_DEMO=ON` |
| `arp_import_demo` | `qt/src/import` | 外部工程导入向导 |
| `arp_canvas_demo` | `qt/src/canvas` | 接线画布 |
| `arp_commcfg_demo` | `qt/src/commcfg` | 通讯配置页 |
| `arp_dbcfg_app` | `qt/src/dbcfg` | 数据库配置与表浏览 |
| `arp_report_demo` | `qt/src/report` | 报表编辑和运行 |
| `arp_draw_editor` | `qt/src/draw` | 图形组态快速编辑 |
| `arp_draw_writeback_check` | `qt/src/draw` | 图形组态回写检查 |
| `arp_dbmaint_demo` | `qt/src/dbmaint` | 数据库维护。顶层构建也会生成 |
| `arp_realtime_demo` | `qt/src/realtime` | 实时数据六页签。顶层构建也会生成。壳先不挂这页 |

单独配置一个演示（以报表为例）：

```bash
cmake -S src/report -B build-report -DCMAKE_CXX_COMPILER=g++
cmake --build build-report
./build-report/arp_report_demo
```

其余演示把 `src/report` 换成上表里的目录，可执行文件名换成对应目标名。产物在该构建目录下，不在 `qt/build/` 里。

`arp_proto_page_demo` 在单独配置 `src/proto_page` 时会自己编进旁边的 `arp_proto_debug`。顶层已经编过 `arp_proto_debug` 时，用：

```bash
cmake -S . -B build -DCMAKE_CXX_COMPILER=g++ -DARP_PROTO_PAGE_DEMO=ON
cmake --build build --target arp_proto_page_demo
```

## C++11

语言标准在 `cmake/cxx11.cmake`，顶层在 `project()` 之前 `include`。全树锁定 ISO C++11：

| 变量 | 值 |
| --- | --- |
| `CMAKE_CXX_STANDARD` | `11` |
| `CMAKE_CXX_STANDARD_REQUIRED` | `ON` |
| `CMAKE_CXX_EXTENSIONS` | `OFF` |

这三项是普通 `set`，配置阶段优先于命令行 `-D`，因此不会被抬到 C++14/17，也不会变成 `gnu++11`。源码保持 C++11：可以用 `nullptr`、`override`、`auto`、范围 for、`enum class`、`std::unique_ptr`（用 `reset(new T)` 创建）。不要使用 `std::make_unique`、`std::optional`、`std::variant`、`std::string_view`、结构化绑定。

`src/main.cpp` 用 `static_assert` 确认 `__cplusplus` 落在 C++11。

## 数据库口令

连接口令只放在环境变量 `ARP_DB_PASSWORD`。不要把口令写进仓库、ini、命令行示例或界面默认值。

`qt/src/operate/db/database.ini.example` 和 `qt/src/dbcfg/database.ini.example` 只写：

```ini
password_env=ARP_DB_PASSWORD
```

`host`、`database`、`user` 留空，由部署时在环境里填写，不提交具体值。打开连接前在当前 shell 设置变量，值不要写入文件：

```bash
export ARP_DB_PASSWORD
```

该命令只声明变量名。口令由操作者在 shell 里另行提供。

## 执行 MySQL 结构脚本

`db/ghlxagc-scada/mysql/01_schema.sql` 按 **MySQL 8** 编写（InnoDB，`utf8mb4`，排序规则 `utf8mb4_0900_ai_ci`）。文件头和 `db/ghlxagc-scada/README.md` 都是这样写的。MySQL 5.7 没有 `utf8mb4_0900_ai_ci`，不能原样执行这份脚本。本测试环境不要改脚本去迁就 5.7，也不要在仓库里另造一份结构。

脚本会 `CREATE DATABASE IF NOT EXISTS GHLXAGC` 并建已有业务表。它不建用户、不写口令、不含行数据。

安装客户端后，在仓库根目录执行。`-p` 会提示输入口令，口令不要出现在命令里。不要写主机地址或站名；需要连远程库时，在 shell 环境里提供主机，不要写进仓库。

```bash
sudo apt-get install -y mysql-client
mysql --default-character-set=utf8mb4 --user="$MYSQL_USER" -p \
  < db/ghlxagc-scada/mysql/01_schema.sql
```

`MYSQL_USER` 只是本机环境里的账号名，不要写进仓库。

## 分钟级数据性能

10 万个遥测、每个测点一天 1440 个分钟值，存储周期 60 秒。模拟器是开源库 libmodbus 3.1.11 的 Modbus TCP 从站，源码不进本仓库。采集使用本仓库的 Modbus TCP 编解码，曲线写入 SQLite 的 `HTDAYSTORE` / `HTDAYSTORE_DATA`。`CURVEVALUE` 与画面曲线相同，是 Qt 5.0 的 `QDataStream` 大端格式。

一张 Modbus 表放不下 10 万个寄存器，所以前一半用功能码 3，后一半用功能码 4，从站号都是 1。脚本只在本机回环上监听。

```bash
qt/src/acquire/minute_perf/run_minute_perf.sh
qt/src/acquire/minute_perf/run_minute_perf.sh 2000 3
```

第一行是完整的 10 万点、1440 分钟。第二行是较短的核对。库文件、模拟器和结果库都在 `/tmp`，不提交。

## 其他系统

本测试环境是 Linux。在别的系统上仍用 Qt 5、C++11，并把 `CMAKE_PREFIX_PATH` 指到那台机器自己的 Qt 5 前缀。不要把本机安装路径、口令、地址或站名写进仓库。
