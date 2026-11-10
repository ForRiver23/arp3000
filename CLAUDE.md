# arp3000 工作规则

arp3000 是 NS3000-S V2.01beta 厂站 SCADA 的 Qt 5 / C++11 重写。现在按**产品**做，不再做演示：真实数据路径、真实通讯、产品可执行文件。分道和里程碑见 [docs/ROADMAP.md](docs/ROADMAP.md)。

## 硬约束

- **表和列只来自** `db/ghlxagc-scada/source/oracle_structure.sql`。不新建表，不新造列，不建外键。内存结构的字段名与原列一致。导出缺口（如 `ALARMSCHEME`）只记录，不编列。
- **C++11**：不用 `std::make_unique`、`std::optional`、`std::variant`、`std::string_view`、结构化绑定、泛型 lambda。`unique_ptr` 用 `reset(new T)`。Linux g++ 上是严格 C++11；MSVC 最低只有 C++14，版本守卫在 MSVC 上只拒绝 C++17+，但写法仍守 C++11。
- **Qt 5 Widgets**，不用 Qt 6。可用模块：Core、Gui、Widgets、Sql、Network、SerialPort、Test。
- **界面文字**：中文写在 `tr()` / `QCoreApplication::translate` 里做源串，不写死在无法抽取的包装里。不给文字控件设固定宽度。
- **口令**只从环境变量 `ARP_DB_PASSWORD` 读。仓库、ini、命令行示例、界面默认值里都不出现口令、主机地址、节点 IP、现场站名。
- **不写本机路径**进仓库。本机路径只通过环境变量给（见下）。
- 跨平台：Windows MSVC 与 Linux g++ 都要能编。GCC 专用警告参数用 `"$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>"` 这样的生成器表达式；不要用 `gmtime_r`、`__attribute__` 这类单平台接口而不加分支。

## 构建与验证（Windows 本机）

先在 shell 里设两个变量（值只在本机给，不提交）：

```bat
set ARP_QT_DIR=<Qt 5 msvc2019_64 前缀>
set ARP_VCVARS=<vcvars64.bat 完整路径>
```

整树配置并构建（缺省构建目录 `qt\build-msvc`，已被 gitignore）：

```bat
qt\tools\build-msvc.bat
qt\tools\build-msvc.bat qt\build-msvc arp_protocol arp_protocol_sim_smoke
```

运行程序（自动把 Qt bin 放进 PATH；无界面自检先 `set QT_QPA_PLATFORM=offscreen`）：

```bat
qt\tools\run-msvc.bat qt\build-msvc\src\protocol\arp_protocol_sim_smoke.exe
```

总是从 `qt/` 顶层配置构建，不要单独 `cmake -S src/xxx`（单独配置拿不到全树的 `/utf-8` 等设置）。

## 分道协作

- 每条分道只改自己拥有的目录（见 ROADMAP）。需要别的分道的接口时，先在自己目录里定义最小接口或适配层，并在报告里写明需要对方提供什么，不要直接改对方目录。
- `qt/CMakeLists.txt` 归工程化分道。其他分道只允许**追加**自己新目录的 `if(EXISTS ...) add_subdirectory(...) endif()` 块。
- 每个任务开始前先 `git merge product/integration`，拿到已验收的别人的工作。
- 在自己的分支上提交，提交说明一句话讲清改了什么。不 push，不改 `main`，不改 `product/integration`。
- 新功能要带可自动运行的自检（独立可执行文件或 `--check`，返回 0 表示通过），并在报告里贴出实际运行输出。没跑过的不要说通过。

## 自检注册

顶层有 `ARP_BUILD_TESTS`（缺省 ON）并已 `enable_testing()`。各分道在自己模块的 `CMakeLists.txt` 里：自检目标用 `if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)` 包起来，并 `add_test(NAME <模块>_<名字> COMMAND <目标> [参数])`。有界面的自检用 `--check` 且必须自己退出，不能停在事件循环里。
