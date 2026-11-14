# arp_maint（系统维护）

系统维护是单独的程序（用户 2026-11-13 要求从组态工具里拆出来），窗口标题「系统维护」。外框和组态工具是同一套：`arp_studio_core` 的 `StudioApp`、`StudioWindow`，按 `arp::studio::StudioProduct` 区分标题、关于框和注册哪些分区，本模块不复制外框代码。规范见 [docs/ui/studio-frame.md](../../../docs/ui/studio-frame.md) 第 1 节、第 4.5 节。

导航里只有「系统维护」一个分区：

| 节点 | 页 | 注册方 |
| --- | --- | --- |
| 用户与权限 | `maint.users` | `arp::studio::registerMaintenance`（`arp_studio_core`） |
| 数据导入 | `maint.import` | `arp::import::registerStudio`（`arp_import_studio`） |
| 数据库维护 | `maint.dbmaint` | `arp::dbmaint::registerStudio`（`arp_dbmaint_studio`） |
| 连接配置 | `maint.connection` | `arp::studio::registerMaintenance`（`arp_studio_core`） |

## 权限

只给维护角色用。库里没有单独的「系统维护」权限位，维护角色按 `CFGSYSUSERGROUP.SUPERUSERGROUP` 非零映射（`qt/src/operate/users/README.md`，假定，待现场确认）：

- 别的角色登录：提示「没有系统维护权限」，不登录；
- 任务栏（登录共享通道）送来的别的角色的登录不算，写一条警告到信息输出；
- 没有维护用户登录时，配置导航不能用，已开的页全部关掉。

## 对应的表

经各页读写：`CFGSYSUSER`、`CFGSYSUSERGROUP`、`STDUSERGROUPAUTHORITY`（用户与权限），数据导入、数据库维护见各自模块的 README。本模块自己不读写表。

## 目标清单

| 目标 | 说明 |
| --- | --- |
| `arp_maint` | 产品程序 |
| ctest `maint_frame` | `arp_maint --check`：标题、只有系统维护一个分区和四个节点、没登录时导航不能用、监视用户被拒、维护用户登录后四页都能开能改、注销后页全关、任务栏的监视角色登录不算而维护角色带进来（通道名带进程号） |
| ctest `maint_layout_1k100 … maint_layout_2k150` | `arp_maint --layout-check <宽x高>`：1920x1080、2560x1440 在 100%、125%、150% 缩放下逐页做版面检查 |

## 命令行

`arp_maint [--db-config <ini>] [--session-channel <名字>] [--check] [--snap <文件> --snap-size <宽x高>] [--layout-check <宽x高>] [--help] [--version]`，含义同 `arp_studio`。口令只从环境变量 `ARP_DB_PASSWORD` 读。

## 源码

- `src/main.cpp`：命令行与启动；
- `src/maint_product.{h,cpp}`：`maintProduct()`，注册系统维护的分区和页；
- `src/maint_check.{h,cpp}`：自检、截图、版面检查（截图和版面检查的共用部分在 `arp/studio/studio_snapshot.h`）。
