# arp_studio（组态工具）

在一个程序里完成数据库、通讯和系统维护的组态。外框按 [docs/ui/studio-frame.md](../../../docs/ui/studio-frame.md)：菜单、常用工具条、左侧「配置导航」、中间文档页签、底部「信息输出」、状态栏；外观来自 `arp_ui` 的深色调色板，零 QSS。实现到哪一步见该文第 6 节。

## 对应的表

- 一次设备：`CFGSITE`、`CFGBAY`、`CFGEQUIP`；四遥点表：`RTANALOG`、`RTDIGITAL`、`RTCONTROL`、`RTPOWER`、`ARPSET`；装置：`RTUNITINFO`；节点：`RTNODEINFO`。
- 用户与权限：`CFGSYSUSER`、`CFGSYSUSERGROUP`、`STDUSERGROUPAUTHORITY`。登录按这几张表的已有列算出每页是否可见、是否可改；对象级权限（按厂站、间隔、点过滤）未实现。
- 登录记录可选写入 `USERLOGINFO`、`HTUSERLOG` 的已有列，没有这两张表时不新建。

## 目标清单

- `arp_studio`：组态工具。
- `arp_studio_core`：外框和页面的静态库。
- `arp_login_demo`：只有登录框的小程序。
- `studio_shell`（ctest，`arp_studio --check`）：离屏核对外框（菜单、工具条、导航五个分区、文档页签、信息输出、状态栏）、零样式表和共享调色板、登录框、菜单隔离、文档打开和关闭、信息输出定位、状态图例、口令不进记录和设置、中英文切换。
- `studio_sqlite`（ctest，`arp_studio --check-db`）：在临时 SQLite 库上核对接库读写。

## 命令行

- `--db-config <ini>`：启动即连接配置库，口令只从环境变量 `ARP_DB_PASSWORD` 读；连不上时报错退出。
- `--check`：离屏自检，通过返回 0；`--check --snap <目录>` 同时把外框和每一页存成 PNG。
- `--snap <文件> --snap-size <宽x高>`：后台静默截图，用第一个未设口令的用户登录，存外框整窗和 `<文件>-login.png`。
- `--help`、`--version`：输出到 stdout，返回 0。未知选项输出到 stderr，格式 `arp_studio: 内容`，返回 2。

## 源码

- `studio_window.*`：外框。`output_model.*`：信息输出。`session_dialog.*`：从 `CFGSYSUSER` 填用户的登录框（外观是 `arp::ui::LoginDialog`）。
- `table_page.*`、`record_model.*`、`record_dialog.*`、`node_page.*`、`access_page.*`：页面。`studio_mount.*`：挂进来的外部页面（报文监视、前置端口、数据库、数据库维护、实时数据）。
- `studio_style.*`：转接 `arp_ui` 的字体、间距和状态色。
