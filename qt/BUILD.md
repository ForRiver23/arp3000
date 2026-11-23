# arp3000 Qt 构建说明

测试环境是 Linux，语言标准是 C++11，界面是 Qt 5 Widgets。不要使用 Qt 6。

本沙箱用系统包里的 Qt 5。CMake 能自己找到 `Qt5Config.cmake` 时，不要设置 `CMAKE_PREFIX_PATH`。Qt 5 装在别的前缀时，把 `CMAKE_PREFIX_PATH` 指到该前缀（其下应有 `lib/cmake/Qt5/Qt5Config.cmake`）。不要把本机路径写进仓库。

## 依赖

需要 CMake 3.16 或更新（顶层 `cmake_minimum_required` 是 3.16；模块里仍有写 3.5 的，见「编码与规范」里的 cmake-min 检查）。安装规则（`cmake/products.cmake`）用 `cmake_language(DEFER)`，需要 CMake 3.19；更低版本配置时给一条警告并跳过安装规则，构建不受影响。

还需要支持 C++11 的 g++（Linux）或 Visual Studio 2022 的 C++ 工具集（Windows），以及 Qt 5 的 Core、Gui、Widgets、Sql、Network、SerialPort、PrintSupport。

Debian/Ubuntu（与 CI 相同的包）：

```bash
sudo apt-get update
sudo apt-get install -y build-essential cmake qtbase5-dev libqt5network5-dev \
  libqt5sql5-dev libqt5serialport5-dev qttools5-dev-tools
```

Qt 自带对话框（选颜色、选文件、「确定」「取消」）的中文译文 `qtbase_zh_CN.qm` 在 `qttranslations5-l10n` 包里。不装它也能编译和运行，只是这些对话框是英文；CI 装它，`ui_qt_translation` 自检要用它。

本目录在 `qt/`。

## 一次配置整个 qt 树（Linux）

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

也可以用脚本，缺省构建目录是 `qt/build-linux`（已被 gitignore）：

```bash
sh qt/tools/build-linux.sh                 # 整树
sh qt/tools/build-linux.sh qt/build-linux arp_db_mysql   # 指定目录和目标
```

环境变量：`ARP_QT_DIR`（可选，Qt 5 前缀，其下有 `lib/cmake/Qt5`；系统包能找到时不设）、`ARP_CXX`（可选，缺省 `g++`）、`ARP_JOBS`（可选，`build-linux.sh` 的并行编译数，缺省为 CPU 数）。不带数字的 `--parallel` 在 Makefile 生成器下不限并发，内存紧的机器上整个构建会被终止，所以脚本不用它。

顶层 `arp_cxx11_check` 只链接 `Qt5::Core`，用来确认 C++11 锁定。Widgets 模块在各自的 `CMakeLists.txt` 里 `find_package(Qt5 REQUIRED COMPONENTS Widgets)`。有对应 `CMakeLists.txt` 的目录才会被 `add_subdirectory`。

配置成功后，产品程序（当前是维护配置壳）在：

```bash
./build/src/studio/arp_studio
```

顶层的自检程序 `arp_cxx11_check` 在 `./build/arp_cxx11_check`（Windows 上是 `.exe`）。它打印两行后退出，`--help`、`--version` 输出到 stdout 并返回 0，未知选项输出到 stderr 并返回 2：

```text
arp3000
C++11
```

顶层构建还会编入库：`arp_model`、`arp_acquire`、`arp_operate` 下的库与 `arp_db_*`、`arp_standby`、`arp_studio_core`、`arp_proto_debug`、`arp_proto_page`、`arp_symbols`、`arp_dbsync`、`arp_dbmodify`、`arp_rtdb`、`arp_netbus`、`arp_protocol`、`arp_scada_run`、`arp_import`、`arp_canvas`、`arp_commcfg`、`arp_dbcfg`、`arp_report`、`arp_dbmaint`、`arp_realtime`。其中始终生成的可执行文件还有 `arp_standby_selftest`、`arp_dbsync_memory_once`，以及 `src/operate` 里的 `arp_db_config_check`、`arp_db_load_example`。

## Windows（MSVC）

环境：Visual Studio 2022（C++ 工具集）、Qt 5.15.2 msvc2019_64、CMake 3.19 或更新、Ninja。两个环境变量只在本机 shell 里给，值不进仓库：

- `ARP_QT_DIR`：Qt 5 msvc2019_64 前缀，其下有 `lib\cmake\Qt5`。
- `ARP_VCVARS`：`vcvars64.bat` 的完整路径。

```bat
set ARP_QT_DIR=<Qt 5 msvc2019_64 前缀>
set ARP_VCVARS=<vcvars64.bat 完整路径>
qt\tools\build-msvc.bat
```

脚本都在 `qt\tools\`，都从 `qt\` 顶层配置，缺省构建目录 `qt\build-msvc`（已被 gitignore）：

| 脚本 | 用途 |
| --- | --- |
| `build-msvc.bat [构建目录] [目标 ...]` | 配置（Ninja，Release）并构建，`-k 0` 出错后继续 |
| `test-msvc.bat [构建目录] [ctest 参数 ...]` | 把 Qt bin 放进 PATH，设 `QT_QPA_PLATFORM=offscreen`，在构建目录跑 `ctest --output-on-failure`，返回 ctest 的退出码 |
| `run-msvc.bat <exe> [参数 ...]` | 把 Qt bin 放进 PATH 后运行一个程序 |
| `package-msvc.bat [暂存目录] [构建目录]` | 构建整树，`cmake --install` 到暂存目录（缺省 `qt\build-msvc\stage`），再用只含暂存目录 bin 的 PATH 运行 `arp_studio --check` |

运行程序（自动把 Qt bin 放进 PATH；无界面自检先 `set QT_QPA_PLATFORM=offscreen`）：

```bat
qt\tools\run-msvc.bat qt\build-msvc\src\protocol\arp_protocol_sim_smoke.exe
```

只编某几个目标，例如协议模拟：

```bat
qt\tools\build-msvc.bat qt\build-msvc arp_protocol arp_protocol_sim_smoke
```

### MSVC 与 C++11

MSVC 没有 C++11 档位，最低是 C++14（CMake 不加 `/std`，MSVC 缺省就是 C++14）。源码仍按 C++11 写，C++11 的锁定以 g++ 为准：

- `cmake/cxx11.cmake` 只放 C++11 三项（`CMAKE_CXX_STANDARD`、`REQUIRED`、`EXTENSIONS OFF`），在 `project()` 之前 `include`。
- `cmake/compiler_flags.cmake` 放编译器选项，在 `project()` 之后 `include`：MSVC 加 `/utf-8`（源码和 `tr()` 串是 UTF-8）；GCC/Clang 加 `-Wall -Wextra`，并用 `-include cmake/cxx11_check.h` 检查 `__cplusplus == 201103L`。这个检查只给 GCC/Clang，MSVC 的 `__cplusplus` 不会报 `201103L`。
- `cmake/target_defaults.cmake` 紧接着 `include`，定义各目标用的 `arp_target_defaults`（见「C++11」一节的「目标的公共设置」）。
- `src/main.cpp` 在 MSVC 上不做 `static_assert`，因为 MSVC 的 `__cplusplus` 不等于 C++11；模块里的版本守卫在 MSVC 上只拒绝 C++17 及以上。

总是从 `qt/` 顶层配置构建，不要单独 `cmake -S src/xxx`：单独配置拿不到全树的 `/utf-8` 等设置。

## CMake 预设（CMakePresets.json）

`qt/CMakePresets.json`（预设格式第 3 版，要 CMake 3.21 或更新）把上面两种平台的配置写成了预设。构建目录是 `qt/build-<预设名>`，被 `.gitignore` 的 `qt/build-*/` 忽略。预设里没有本机路径：Qt 5 前缀取环境变量 `ARP_QT_DIR`（Linux 上系统包能找到 Qt 时不设）。

| 预设 | 平台 | 内容 |
| --- | --- | --- |
| `linux-release`、`linux-debug` | Linux | Ninja、g++，Release / Debug |
| `windows-release`、`windows-debug` | Windows | Ninja、MSVC x64，Release（带 PDB，见「崩溃报告与符号」）/ Debug |

每个配置预设都有同名的构建预设和测试预设。测试预设设好 `QT_QPA_PLATFORM=offscreen`，失败时输出自检的日志；Windows 的测试预设还把 `%ARP_QT_DIR%\bin` 放到 PATH 前面。只列出当前系统能用的配置预设（`cmake --list-presets`）。

Linux，在 `qt/` 下：

```bash
cmake --preset linux-release
cmake --build --preset linux-release -j 4
ctest --preset linux-release -j 4
```

Windows，在 `qt\` 下。先让 `cl`、`cmake`、`ninja` 进 PATH（`call "%ARP_VCVARS%"`，或打开 VS 的「x64 Native Tools」命令提示符）：

```bat
set ARP_QT_DIR=<Qt 5 msvc2019_64 前缀>
call "%ARP_VCVARS%"
cmake --preset windows-release
cmake --build --preset windows-release
ctest --preset windows-release
```

自己的变体（换编译器、加 `ARP_BUILD_DEMOS=ON`）写在 `qt/CMakeUserPresets.json` 里，用 `inherits` 继承这里的预设。这个文件只在本机，已被 `.gitignore` 忽略。

## 用 Qt Creator 打开

整棵树是一个 CMake 工程，没有 qmake 的 `.pro` 文件，也不需要另建：用 Qt Creator 直接打开 `qt/CMakeLists.txt`。

1. 「文件 → 打开文件或项目」，选 `qt/CMakeLists.txt`。只打开这个顶层文件，不要打开 `qt/src/<模块>/CMakeLists.txt`：模块只能从 `qt/` 顶层配置，有的模块单独配置会直接报错。
2. 选 Kit（构建套件）：
   - Windows：「Desktop Qt 5.15.2 MSVC2019 64bit」。编译器是 Microsoft Visual C++ x64（装 VS 2022 也可以，它的工具集能用 msvc2019_64 的 Qt），CMake 生成器选 Ninja；调试器用 Windows SDK 里的 CDB。
   - Linux：系统 Qt 5 加 GCC 的 Kit。`/usr/bin/c++` 不是 g++ 时，在 Kit 里把 C++ 编译器改成 g++（原因见「一次配置整个 qt 树」）。
   - 不要选 Qt 6 的 Kit；Windows 上不要选 MinGW 的 Kit。
3. 构建目录：Qt Creator 9 及以上会读 `qt/CMakePresets.json`，「配置项目」页里可以直接勾 `linux-release`、`windows-release` 这些预设，构建目录就是 `qt/build-<预设名>`；预设里的 Qt 前缀来自环境变量 `ARP_QT_DIR`，要在启动 Qt Creator 的环境里设好。不用预设时，按 Kit 配置，构建目录放在 `qt/build-<名字>`（例如 `qt/build-creator`）或仓库外面，构建类型选 Release 或 Debug。初始 CMake 参数不用另加：Kit 已经给了 Qt 前缀和编译器；要编演示加 `ARP_BUILD_DEMOS=ON`。
4. 运行：在「项目 → 运行」里选程序（例如 `arp_studio`、`arp_client`、`arp_maint`），命令行参数照各程序 `--help` 的说明填，例如 `--db-config <ini 文件>`。Windows 上 Qt Creator 运行时会把 Kit 的 Qt `bin` 放进 PATH，不需要 `run-msvc.bat`。
5. 数据库口令只放在运行环境里的 `ARP_DB_PASSWORD`。最好在启动 Qt Creator 之前的 shell 里设好，程序从环境继承。也可以在「项目 → 运行 → 环境」里加，但那里的值会明文存进本机的 `qt/CMakeLists.txt.user`。这个文件已被 `.gitignore` 忽略，不要提交；口令也不要写进 ini、运行参数或预设。
6. 自检：
   - 单个界面自检，例如 `arp_studio --check`：在这个运行配置的环境里加 `QT_QPA_PLATFORM=offscreen`，参数填 `--check`。
   - 整套自检在终端里跑：`ctest --preset <预设名>`（测试预设已设 offscreen），或 `sh qt/tools/test-linux.sh <构建目录>`、`qt\tools\test-msvc.bat <构建目录>`。

## 测试（CTest）

顶层 `ARP_BUILD_TESTS`（缺省 ON）打开 `enable_testing()`。各模块的自检程序在模块自己的 `CMakeLists.txt` 里注册，用 `if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)` 包起来，`add_test(NAME <模块>_<内容> ...)`。顶层自己注册：

- `arp3000_cxx11`：运行 `arp_cxx11_check`，`PASS_REGULAR_EXPRESSION` 核对输出含 `C++11`。
- `core_text`、`core_cli`：公共库 `arp_core` 的自检（见下文「公共库 arp_core」）；`core_runtime`：崩溃报告、运行日志与轮换（见「崩溃报告与符号」）。

模块自己的自检也在 ctest 里。`hisstore_query` 的 ClickHouse 部分：本机对替身服务（`qt/src/hisstore/tests/fake_clickhouse.*`）跑，不需要服务端。设了环境变量 `ARP_CLICKHOUSE_URL`（可选 `ARP_CLICKHOUSE_USER`）时另连真实的 ClickHouse，在临时库里用 `db/ghlxagc-scada/clickhouse/01_schema.sql` 建表，跑同一套核对，最后删库。测试不用口令。CI 的 Linux 作业起 `clickhouse/clickhouse-server:24.8` 容器，设 `ARP_CLICKHOUSE_URL=http://127.0.0.1:8123`。本机例：

```bash
ARP_CLICKHOUSE_URL=http://<主机>:<HTTP 端口> sh qt/tools/test-linux.sh -R hisstore_query -V
```

`db_dialect`（`arp_db_dialect_check`，`qt/src/operate/tests/dialect_check.cpp`）核对 `arp::db::SqlDialect` 在四种库上的写法，SQLite 总是真跑一遍（带保留字列名的表，按方言写日期、筛选、读日期、分页）。设了 `ARP_MYSQL_HOST` 时再在 MySQL 上跑，核对驱动把会话设成 `ANSI_QUOTES` 之后双引号是标识符。可选的环境变量：`ARP_MYSQL_PORT`（缺省 3306）、`ARP_MYSQL_DATABASE`、`ARP_MYSQL_USER`；这个服务端不用口令。CI 的 Linux 作业起 `mysql:8.0` 容器（root 空口令，库 `arp_check`），装了 `libqt5sql5-mysql`，设 `ARP_MYSQL_HOST=127.0.0.1`。本机例：

```bash
ARP_MYSQL_HOST=<主机> ARP_MYSQL_DATABASE=<库名> ARP_MYSQL_USER=<账号> sh qt/tools/test-linux.sh -R db_dialect -V
```

运行：

```bash
sh qt/tools/test-linux.sh                    # 缺省 qt/build-linux
sh qt/tools/test-linux.sh qt/build-linux -R protocol -V
```

```bat
qt\tools\test-msvc.bat
qt\tools\test-msvc.bat qt\build-msvc -R protocol -V
```

两个脚本都先设 `QT_QPA_PLATFORM=offscreen`，只跑测试不构建，构建目录里没有 `CTestTestfile.cmake` 时返回 2。有界面的自检用 `--check`，并且必须自己退出，不能停在事件循环里。

## 版本与编译时间

- 版本号只有一个来源：`qt/CMakeLists.txt` 的 `project(arp3000 VERSION …)`；提交号配置时取 `git describe --always --dirty`。
- 编译时间：每次构建由 `arp_build_stamp_gen` 运行 `cmake/build_stamp.cmake` 重新生成一个小源文件，只链进产品程序（`ARP_PRODUCT_TARGETS`），所以每次构建这几个程序都会重新链接；自检和演示程序不链它，不显示编译时间。
- 全部程序 `-v` / `--version` 输出同一份说明（`arp/core/build_info.h` 的 `versionText`）：第一行「程序名 版本 (提交号)」，产品程序第二行「编译时间：…」。界面程序的「关于」（客户端开始菜单、组态工具和系统维护的「帮助」菜单）显示同样的内容和 Qt 版本（`arp/ui/about.h`）。

## 崩溃报告与符号

- **MSVC Release 生成 PDB**（`qt/cmake/compiler_flags.cmake`）：Release 也带调试信息（`/Z7`，链接时 `/DEBUG`），分析现场的 minidump 要用同一次构建的 PDB。`/DEBUG` 缺省会关掉 `/OPT:REF`、`/OPT:ICF`，这里重新打开，生成的代码与不带调试信息时相同。
- **symbols 安装组件**（`qt/cmake/products.cmake`）：每个产品程序和驱动的 PDB 装到安装目录的 `symbols/`，是单独的组件，`EXCLUDE_FROM_ALL`，不进产品包：

  ```bat
  cmake --install <构建目录> --config Release --component symbols --prefix <目录>
  ```

- **符号包**：`qt\tools\package-msvc.bat` 在产品 ZIP 旁边另出 `arp3000-<版本>-win64-symbols.zip`，里面是顶层 `symbols/`。
- **Linux**：产品程序链接时加 `-rdynamic`（`qt/cmake/products.cmake`），崩溃报告的调用栈直接带函数名。Linux 没有单独的符号文件，分析要用同一次构建、未剥离的程序。
- 报告的格式、目录、保留份数和分析步骤见 [docs/deploy.md](../docs/deploy.md) 的「日志与状态」「分析崩溃报告」，运行日志与报告的目录规则见 `qt/src/core/README.md`。

## 安装与打包

安装布局由 `cmake/products.cmake` 集中决定，`cmake --install <构建目录> --prefix <安装目录>`：

| 安装目录 | 内容 |
| --- | --- |
| `bin/` | 产品程序（`arp_studio`，以及入树后的 `arp_client`）；运行时用 QLibrary 按名加载的数据库驱动 `arp_db_mysql`、`arp_db_oracle`、`arp_db_dameng`，以及入树后的 `arp_db_sqlite`，与程序同目录 |
| `bin/i18n/` | `qt/i18n/*.qm`。`StudioI18n` 先找可执行文件旁的 `i18n`，与 `qt/i18n/README.md` 一致 |
| `bin/translations/` | Qt 自带文字的中文译文 `qtbase_zh_CN.qm`，从 Qt 的译文目录复制（Linux 装 `qttranslations5-l10n`；找不到时配置时给一条提示，安装目录的对话框是英文）。Windows 上 windeployqt 还会在这里写 `qt_zh_CN.qm`。`arp::ui::QtTranslation` 先找这里，见 `qt/src/ui/README.md`「Qt 自带文字的中文」 |
| `conf/` | `database.ini.example`，取 `qt/src/operate/db/` 那一份（`arp_db` 的主样例） |
| `share/arp3000/db/<方言>/` | `db/ghlxagc-scada/<方言>/01_schema.sql`；`share/arp3000/db/README.md` |

产品清单是 `ARP_PRODUCT_TARGETS`，驱动清单是 `ARP_DRIVER_TARGETS`，都用 `if(TARGET)` 判断：目标还没入树就跳过，不报错。清单里出现 `_demo` 或 `_check` 结尾的名字会直接报错，演示和自检不安装。

安装段在整个 `qt/` 配置结束时才计算（`cmake_language(DEFER)`），所以模块分道在 `CMakeLists.txt` 末尾追加的 `add_subdirectory` 块也会被看见。

Windows 上安装后会在安装目录的 `bin` 里运行 `windeployqt`，让 Qt 运行库、平台插件和 Sql 驱动插件就位，安装目录可以直接运行。`windeployqt.exe` 在 Qt 5 前缀的 `bin` 里找，找不到给一条警告，安装目录不带 Qt 运行库。

Windows 打包：

```bat
qt\tools\package-msvc.bat
qt\tools\package-msvc.bat D:\stage-out qt\build-msvc
```

第一条用缺省暂存目录 `qt\build-msvc\stage`。脚本依次：构建整树、安装到暂存目录、用 PATH 只含暂存目录 `bin` 的环境运行 `arp_studio.exe --check`（offscreen），返回它的退出码。这样能证明安装结果不靠构建目录和 Qt 的 PATH 也能跑。

## 进程守护 arp_launcher

产品程序 `arp_launcher`（`qt/src/launcher`，细节见该目录的 README.md）：按依赖顺序拉起自启动进程，崩溃后指数退避重启，超限标记失败并停掉下游，收到 SIGINT 或 SIGTERM 后逆序停止。

配置是安装目录的 `conf/launcher.ini`，仓库只有 `launcher.ini.example`（安装时装到 `conf/launcher.ini.example`）。只检查配置、不启动：

```bat
bin\arp_launcher.exe --config conf\launcher.ini --check
```

自检：`launcher_config`（配置读取与检查）、`launcher_run`（用本程序的 `--child` 模式作为受管子进程，验证依赖顺序、就绪后启动下游、逆序停止、退避重启、超限停下游、状态套接字查询）。两者都用每次运行唯一的套接字名和 `QTemporaryDir`。

## 本机 g++ 语法检查

MSVC 查不出 GCC 才报的问题（例如 `-Wreorder`、未使用变量），而 Linux CI 上的 `-Werror` 会因此失败。`qt/tools/gcc-check.py` 用本机的 g++ 对源文件做 `-std=c++11 -fsyntax-only -Wall -Wextra`，开了 `-Werror` 的模块加 `-Werror`。

准备：

- 环境变量 `ARP_GCC`：本机 `g++.exe` 的完整路径。不写进仓库，只在本机的 shell 里设：

  ```powershell
  $env:ARP_GCC = '<完整路径>\g++.exe'
  ```

  找 g++.exe：用 winget 装的话，WinLibs 的包名是 `BrechtSanders.WinLibs.POSIX.UCRT`，里面是 `mingw64\bin\g++.exe`；LLVM-MinGW 的包名是 `MartinStorsjo.LLVM-MinGW.UCRT`，里面是 `bin\g++.exe`。两者都在 `%LOCALAPPDATA%\Microsoft\WinGet\Packages` 下，按包名找。两者都用 MinGW 的 g++，都定义 `_WIN32`，所以只查得到 Windows 一侧（见 CLAUDE.md）。
- 环境变量 `ARP_QT_DIR`（可选）：Qt 5 前缀，其下的 `include` 作为 `-isystem`。编译数据库里已有 Qt 的包含目录，通常不需要。
- 构建目录里要有 `compile_commands.json`：顶层 CMake 已打开 `CMAKE_EXPORT_COMPILE_COMMANDS`，用 `build-msvc.bat` 配置一次就有了。

用法：

```bat
python qt\tools\gcc-check.py                 # 全树
python qt\tools\gcc-check.py front launcher  # 指定模块（qt/src 下的目录名，或 tests）
python qt\tools\gcc-check.py --build qt\build-msvc core
```

输出按模块汇总文件数、跳过数、警告数、错误数；完整诊断写进构建目录里的 `gcc-check.log`。有警告或错误返回 1，干净返回 0。需要 moc、uic、rcc 生成文件的源文件会被跳过并计入「跳过」，不算问题。

## 演示开关

`ARP_BUILD_DEMOS` 缺省是 `OFF`：日常构建不编入各模块的演示程序（`arp_*_demo`、演示窗口、编辑器等）。打开它用 `-DARP_BUILD_DEMOS=ON`；在 Linux 上可以用 `ARP_CMAKE_ARGS="-DARP_BUILD_DEMOS=ON" qt/tools/build-linux.sh qt/build-demos`。CI 的 `linux-demos` 作业打开它编整树并跑 ctest，所以 `proto_page_smoke` 这类只在演示开关下存在的自检只在那个作业里跑；缺省构建的 ctest 数会少它们。产品安装本来就不含演示，与这个开关无关。

## Widgets 演示目标

这些目标链接 `Qt5::Widgets`。`arp_studio`、`arp_dbmaint_demo` 和 `arp_realtime_demo` 在 `qt/` 顶层配置时就会生成。其余只在该目录自己作为 CMake 源码根时生成（`CMAKE_SOURCE_DIR` 等于该目录）。

| 目标 | 配置目录 | 说明 |
| --- | --- | --- |
| `arp_studio` | `qt/` | 组态工具（统一框架见 docs/ui/studio-frame.md）。顶层构建即生成 |
| `arp_proto_page_demo` | `qt/src/proto_page` | 报文监视页。单独配置时默认打开；也可在顶层加 `-DARP_PROTO_PAGE_DEMO=ON` |
| `arp_import_demo` | `qt/src/import` | 外部工程导入向导 |
| `arp_canvas_demo` | `qt/src/canvas` | 接线画布 |
| `arp_commcfg_demo` | `qt/src/commcfg` | 通讯配置页 |
| `arp_dbcfg_app` | `qt/src/dbcfg` | 数据库配置与表浏览 |
| `arp_report_demo` | `qt/src/report` | 报表编辑和运行 |
| `arp_dbmaint_demo` | `qt/src/dbmaint` | 数据库维护演示（`ARP_BUILD_DEMOS` 下编）|
| `arp_dbmaint_flow_check` | `qt/src/dbmaint` | 数据库维护自检：`--self-test`、`--self-test-sqlite`，对应 ctest `dbmaint_selfcheck`、`dbmaint_sqlite` |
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

## 编码与规范

### 格式（clang-format）

仓库根的 `.clang-format` 基于 Google，按 CLAUDE.md 调整：缩进 4、行宽 100、指针靠右（`T *p`）、大括号 Attach。只格式化自己改动的行，不整文件重排别人的代码：

```bash
git clang-format --diff     # 预览：只看自己改动的行会怎么改
git clang-format            # 应用到暂存区的改动（先 git add）
```

`git clang-format` 需要 `clang-format` 在 PATH 上。本机装的 LLVM 不进仓库，路径只在命令里给。

### 编码规则

换行与编码由 `.editorconfig` 和 `.gitattributes` 固定：文本以 LF 入库、检出也是 LF；`.bat`、`.cmd` 检出为 CRLF；`.sh` 固定 LF；`.exe`、`.dll`、`.qm` 等二进制不做换行转换。

源码、脚本、SQL、文档、`.ts`：UTF-8 无 BOM、LF 换行；`.bat` 用 CRLF。跨平台文本转换只走 `arp/core/text.h`，不用 `fromLocal8Bit` / `toLocal8Bit`、`QTextCodec`、`MultiByteToWideChar`；`QTextStream` 构造后要 `setCodec("UTF-8")`。

### 公共库 arp_core

`qt/src/core`，目标 `arp_core`，命名空间 `arp::core`。只依赖 C++11 标准库，不依赖 Qt，其他模块都可以链它。

- `arp/core/text.h`：`utf8ToWide`、`wideToUtf8` 做 UTF-8 与宽字符互转（Windows 上 wchar_t 是 UTF-16，Linux 上是 UTF-32），非法输入返回 `false`，不抛异常；`setupConsoleUtf8()` 在 Windows 上把控制台输入输出代码页设为 UTF-8，其他平台什么也不做。
- `arp/core/cli.h`：`arp::core::Cli`，按 GNU 约定处理命令行：`--help`、`--version` 输出到 stdout 并返回 0；长选项支持 `--name value` 与 `--name=value`；`--` 之后全是非选项；用法错误写到 stderr，格式「程序名: 内容」，返回 2。返回码常量 `kExitOk`（0）、`kExitFailure`（1）、`kExitUsage`（2）。

```cpp
#include "arp/core/cli.h"
#include "arp/core/text.h"

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    arp::core::Cli cli("arp_xxx", "arp_xxx 开发版", "用法：arp_xxx [选项]");
    cli.addOption("config", true, "配置文件");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    // cli.value("config")、cli.has(...)、cli.positional() 取解析结果。
    return arp::core::kExitOk;
}
```

`Cli` 不可复制，要原地构造。在 Windows 上 `main` 的 argv 是本地代码页编码；需要 UTF-8 参数的 Qt 程序用 `QCoreApplication::arguments()`。

自检：`core_text`（中文、BMP 之外的生僻字、空串、非法 UTF-8）、`core_cli`（`--help`、`--version`、两种长选项写法、`--`、用法错误）、`core_runtime`（轮换、运行日志、四种崩溃各自的报告、清理旧报告、日志目录规则）。

### 规范检查

只读检查，不改任何文件：

```bash
python3 qt/tools/check-conventions.py                 # 扫描 qt/src、qt/cmake、qt/tools、qt/tests 和 qt/CMakeLists.txt
python3 qt/tools/check-conventions.py qt/src/protocol  # 只查指定目录
python3 qt/tools/check-conventions.py --strict-new    # 只查相对 product/integration 有改动的文件（供 CI 用）
```

它检查 CMake 目标是否以 `arp_` 开头、头文件守卫是否以 `ARP_` 开头、`#pragma once`、全局命名空间里的类、文件名是否 snake_case、`.qss` 与 `setStyleSheet`，以及编码（BOM、非 UTF-8、换行）、跨编码 API 和 `QTextStream` 的 `setCodec`。输出按模块汇总，有问题返回 1。换行的判断以 git 索引为准，所以 Windows 上 `core.autocrlf` 检出的 CRLF 不算问题。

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

## C++11

语言标准在 `cmake/cxx11.cmake`，顶层在 `project()` 之前 `include`。全树锁定 ISO C++11：

| 变量 | 值 |
| --- | --- |
| `CMAKE_CXX_STANDARD` | `11` |
| `CMAKE_CXX_STANDARD_REQUIRED` | `ON` |
| `CMAKE_CXX_EXTENSIONS` | `OFF` |

这三项是普通 `set`，配置阶段优先于命令行 `-D`，因此不会被抬到 C++14/17，也不会变成 `gnu++11`。源码保持 C++11：可以用 `nullptr`、`override`、`auto`、范围 for、`enum class`、`std::unique_ptr`（用 `reset(new T)` 创建）。不要使用 `std::make_unique`、`std::optional`、`std::variant`、`std::string_view`、结构化绑定。

`src/main.cpp` 在 GCC/Clang 上用 `static_assert` 确认 `__cplusplus` 落在 C++11；MSVC 见上一节。

### 目标的公共设置（arp_target_defaults）

`qt/cmake/target_defaults.cmake` 定义 `arp_target_defaults(<目标>... [EXTRA_WARNINGS <选项>...])`：给目标设 C++11 三项（`CXX_STANDARD 11`、`CXX_STANDARD_REQUIRED ON`、`CXX_EXTENSIONS OFF`），GCC/Clang 上加 `-Wall -Wextra` 和 `EXTRA_WARNINGS` 给的选项，MSVC 上不加。新目标建好后调用一次：

```cmake
add_library(arp_xxx STATIC src/xxx.cpp)
arp_target_defaults(arp_xxx)                                        # -Wall -Wextra
add_executable(arp_xxx_check tests/xxx_check.cpp)
arp_target_defaults(arp_xxx_check EXTRA_WARNINGS -Wpedantic -Werror)
```

`AUTOMOC`、`POSITION_INDEPENDENT_CODE`、`WIN32_EXECUTABLE` 这类与目标用途有关的属性仍在模块里用 `set_target_properties` 写。

2026-11-17 的整理：各模块原来每个目标各写一遍的 `set_target_properties(<目标> PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)` 和 `target_compile_options(<目标> PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra...>")`（有的包在 `if(NOT MSVC)`、`if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")` 或 `else()` 里）都换成了一个 `arp_target_defaults` 调用，共 113 处、35 个文件（`cmake/products.cmake`、`tests/` 和 `src/` 下的模块）。各目标原有的附加选项（`-Wpedantic`、`-pedantic`、`-Werror`）原样放进 `EXTRA_WARNINGS`；模块里自带的包装函数（`arp_use_cxx11`、`arp_calc_use_cxx11`、`arp_dbcfg_cxx11`、`arp_dbmaint_cxx11`、`arp_draw_use_cxx11`、`arp_report_use_cxx11`、`arp_wf_use_cxx11`）名字和调用处不变，函数体改成调用它。整理前后各配置一次（缺省和 `ARP_BUILD_DEMOS=ON`），`compile_commands.json` 逐条相同：`-Wall -Wextra` 本来就由 `compiler_flags.cmake` 加给全树，CMake 合并编译选项时去掉重复。

没有动的：`src/canvas`、`src/symbols`、`src/client` 三个目录（整理时这些目录另有改动在进行），仍是逐个目标写属性和警告选项的老写法，效果相同，以后照同样的方法替换；各模块目录级的 `set(CMAKE_CXX_STANDARD 11)` 等三行与顶层重复，也没有删。目录结构和目标名都没有改。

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

CI 的 Linux 作业起一个 MySQL 8.0 服务容器并设置 `ARP_MYSQL_HOST` / `ARP_MYSQL_DATABASE` / `ARP_MYSQL_USER`，由 `db_dialect`（方言核对）和 `mysql_flow`（组态保存、画面保存、导入、SCADA 事件入库、报表五条主流程）在隔离的临时库上验证真实 MySQL 读写；未设置 `ARP_MYSQL_HOST` 时两者只跑 SQLite。

## 其他系统

本测试环境是 Linux。在别的系统上仍用 Qt 5、C++11，并把 `CMAKE_PREFIX_PATH` 指到那台机器自己的 Qt 5 前缀。不要把本机安装路径、口令、地址或站名写进仓库。
