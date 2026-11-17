# 进程拉起与守护（arp_launcher）

产品程序 `arp_launcher`。读配置，按依赖顺序拉起自启动进程，子进程崩溃后指数退避重启，超限后标记失败并停掉下游，收到 SIGINT 或 SIGTERM 后逆序停止。进程状态通过本地套接字只读查询。

引擎库是 `arp_launcher_engine`（名字里不用 `arp_launcher`，那个留给产品程序）。命名空间 `arp::launcher`，对外头文件在 `include/arp/launcher/`。

## 结构

| 文件 | 作用 |
| --- | --- |
| `include/arp/launcher/config.h`、`src/config.cpp` | 读 `launcher.ini`，检查配置（段名、依赖、环、程序是否存在），求启动顺序，解析程序路径。 |
| `include/arp/launcher/launcher.h`、`src/launcher.cpp` | 引擎：按依赖启动、就绪判定、崩溃退避重启、超限停下游、逆序停止，每个进程一个日志文件。 |
| `include/arp/launcher/status_server.h`、`src/status_server.cpp` | 状态查询：本地套接字服务端，以及 `readStatus` 客户端。 |
| `src/main.cpp` | 产品程序 `arp_launcher`。 |
| `launcher.ini.example` | 配置样例。安装时装到 `conf/launcher.ini.example`，现场复制为 `conf/launcher.ini` 再改。 |
| `tests/config_check.cpp` | 自检 `arp_launcher_config_check`（ctest `launcher_config`）。 |
| `tests/run_check.cpp` | 自检 `arp_launcher_run_check`（ctest `launcher_run`），受管子进程就是它自己（`--child` 模式）。各场景见文件开头的注释，其中场景 F 验证真实崩溃记成 `crash` 事件并带报告文件名。 |

## 配置

导出 `oracle_structure.sql` 里没有进程或自启动相关的表和列，所以配置放在 `conf/launcher.ini`，不建表。

```ini
[launcher]
log_dir=logs                 ; 相对配置文件目录；每个进程 <name>.log，引擎自己的事件在 arp_launcher.log
stop_timeout_ms=5000         ; 逆序停止时 terminate 之后等这么久再 kill
backoff_base_ms=1000         ; 崩溃重启的第一次退避，之后每次翻倍
backoff_max_ms=60000         ; 退避上限
restart_window_ms=600000     ; 统计重启次数的时间窗口
status_name=arp_launcher_status

[arp_rtdbmng]                ; 段名就是进程名：字母、数字、下划线
program=arp_rtdbmng          ; 程序名（arp_launcher 同目录或 PATH），或绝对路径
args=                        ; 空格分隔
depends=                     ; 依赖的进程名，逗号分隔
autostart=true               ; false 的进程不自动启动，自启动进程不能依赖它
restart_limit=3              ; restart_window_ms 之内允许的重启次数，超过就 failed
ready_ms=1000                ; 没打印就绪行时，存活这么久算就绪
ready_text=ARP_READY         ; 子进程 stdout 出现这一行即就绪
optional=false               ; true：程序没安装不报错，标为 blocked，依赖它的进程不启动
```

`[launcher]` 段还有 `workdir`（缺省 `..`，即安装根，相对配置文件目录解析）：所有子进程的工作目录，所以 `args` 里的 `conf/database.ini` 之类相对路径相对安装根找。

### 样例里的进程链

`launcher.ini.example` 写的是 ROADMAP 里的进程链，所有进程用同一个实例名 `main`：

| 进程 | 命令行 | 依赖 | 说明 |
| --- | --- | --- | --- |
| `arp_rtdbmng` | `--instance main --db-config conf/database.ini` | — | 实时库，先于其他所有进程；宿主重启时接管仍在用的段，依赖它的进程不因此停掉（见 `qt/src/rtdb/README.md`「宿主重启与接管段」）；按配置库点数定容量，`ready_ms=30000`（数点数要连库，就绪行可能晚于 1 秒；打出 `ARP_READY` 就算就绪，不会真等满 30 秒），容量说明见 `qt/src/rtdb/README.md`「容量」 |
| `arp_front` | `--instance main --config conf/front.ini` | rtdbmng | 前置通讯，`front.ini` 由现场提供 |
| `arp_hisstore` | `--instance main --db-config conf/database.ini` | rtdbmng | 历史存储，连数据库 |
| `arp_scada` | `--instance main --db-config conf/database.ini` | rtdbmng、front | SCADA：写 HTCOSLOG、HTSOELOG 等事件表。是必需进程，不是 optional |
| `arp_rtcalc` | `--instance main --db-config conf/database.ini` | rtdbmng | 实时计算：按 RTCALCULATION 求计算量，写回实时库的计算点 |
| `arp_standby` | `--instance main --name <本机节点名> --db-config conf/database.ini` | rtdbmng | 主备节点，只在双机部署时用（样例里 `autostart=false`、`optional=true`）；A、B 网地址和主备偏好从节点表 RTNODEINFO 读 |
| `arp_soundplay` | `--instance main` | — | 告警声音，`optional=true` |
| `arp_client` | `--instance main --db-config conf/database.ini` | rtdbmng | 运行主程序：主接线图读配置库里的画面，告警窗读事件表 |

`netbus` 是占位段（`autostart=false`，没有 `program`）：总线不是单独的进程，A、B 两网的传输在主备节点 `arp_standby` 里。`--db-config` 指向的数据库配置只放口令的环境变量名，口令从 `ARP_DB_PASSWORD` 读。

`--check` 只检查配置：文件能读出来、段名合法且不重复、依赖存在、依赖无环、自启动进程只依赖自启动进程、数值在范围内、自启动进程的程序能找到。通过返回 0，否则逐条列出并返回 1。

## 启动顺序与就绪

- 启动顺序是自启动进程的依赖拓扑序，依赖在前。下游只在上游**就绪**后启动。
- 就绪：子进程 stdout 出现 `ready_text`（缺省 `ARP_READY`），或存活满 `ready_ms` 毫秒。两个条件任一满足即就绪。
- **就绪约定**：受管程序启动完成后，往 stdout 打印一行 `ARP_READY`（UTF-8，LF 结尾）。没有打印的程序靠 `ready_ms` 判定。
- 总线（netbus）不是单独的进程（在 `arp_standby` 里），样例里的 `[netbus] autostart=false` 只是占位。

## 崩溃重启与停止

- 非预期退出（包括启动失败）后，在 `restart_window_ms` 窗口内统计重启次数。次数少于 `restart_limit` 时，等 `base * 2^n` 毫秒（不超过 `max`）再拉起：1 秒、2 秒、4 秒……
- 窗口内次数达到 `restart_limit`，进程标记 `failed`，停掉所有依赖它的下游（标记 `blocked`）。
- 停止（`stopAll`，收到 SIGINT、SIGTERM 时调用）：逆序。每个进程先请求优雅退出，等 `stop_timeout_ms`，超时 `kill`。停止之后不再重启任何进程。
  - Unix：请求优雅退出就是发 SIGTERM（`terminate`）。
  - Windows：子进程用 `CREATE_NEW_PROCESS_GROUP` 启动，并继承 arp_launcher 的控制台（Qt 默认的隐藏新控制台会让控制台事件送不到子进程，所以去掉了那几个标志）。请求优雅退出就是给它的进程组发 `CTRL_BREAK_EVENT`。子进程收到后应该收尾退出。没有控制台、发送失败时回落到 `terminate`，Qt 对控制台程序的 `terminate` 基本无效，最终靠 `kill`。
  - 子进程要优雅退出，就在 SIGTERM（Unix）或 `CTRL_BREAK_EVENT`（Windows）上收尾，不要忽略它们。

## 日志

- `<log_dir>/<进程名>.log`：每行一条，行首是 ISO 时间戳（ASCII），之后是子进程输出的原字节。子进程应输出 UTF-8。stdout 和 stderr 都写进去。
- `<log_dir>/arp_launcher.log`：引擎的事件，每行一条，UTF-8。
- 两者都按大小轮换（`arp/core/rotating_file.h`）：单份 5 MB，共 5 份。写满后 `<文件>` 依次改名为 `<文件>.1` … `<文件>.4`，最老的删掉。
- 子进程的环境变量 `ARP_LOG_DIR` 设成 `log_dir`。产品程序的运行日志 `<程序>.run.log` 和崩溃报告（`dumps/`）因此与这里放在一处，见 `qt/src/core/README.md` 的「崩溃报告与运行日志」。

事件（`arp_launcher.log` 和 `events()`，格式「动作 进程名 其他」），主要的几种：

| 动作 | 含义 |
| --- | --- |
| `start <进程名>` | 拉起 |
| `ready <进程名>` | 就绪 |
| `exit <进程名> <退出码>` | 正常退出 |
| `exit <进程名> failed-to-start` | 启动失败 |
| `crash <进程名> signal=<信号号>` | 崩溃退出（Linux）；Windows 上是 `code=0x<异常码>` |
| `restart <进程名> delay=<毫秒>` | 退避后重启 |
| `failed <进程名>` | 窗口内重启次数超过 `restart_limit`，不再拉起 |
| `blocked <进程名> <原因>` | 上游失败，本进程不启动或被停掉 |
| `stopped <进程名>` | 被停止 |

`crash` 事件找到报告时末尾带 ` report=<文件名>`，报告在 `<log_dir>/dumps/` 下；找不到就不带。

## 状态查询（给界面底栏用）

本地套接字（Linux 上是 Unix 域套接字，Windows 上是命名管道），名字取配置的 `status_name`。只读：客户端连上来，服务端写一份快照，然后断开。

协议（UTF-8，LF）：

```text
arp_launcher_status 2
<进程名>\t<状态>\t<进程号>\t<重启次数>\t<运行毫秒>\t<上次退出码>\t<原因>
...
end
```

- `进程号`：仅 `starting`、`ready` 且进程确实在运行时是正整数，其余为 `-`。
- `状态`：`pending`（未启动）、`starting`（已拉起，未就绪）、`ready`（就绪）、`restarting`（等退避）、`failed`（超限）、`stopped`（已停止）、`blocked`（上游失败）。
- `运行毫秒`：仅 `starting`、`ready` 时非零。
- `上次退出码`：从未退出过为 `-`；启动失败记为 `-1`。
- `原因`：没有时为 `-`。崩溃退出后是「崩溃（信号 11），报告 xxx」这样的中文，找不到报告时只写到「崩溃（…）」。
- 进程顺序与配置里的段顺序一致（按段名排序）。

客户端：`arp::launcher::readStatus(name, timeoutMs, &lines, &error)`，`lines` 每行一个进程，格式同上，不含协议头和 `end`。读取时同时接受版本 1 的快照（`arp_launcher_status 1`，没有进程号字段）：读出来统一成版本 2 的字段，进程号补 `-`。

版本变更记录：版本 1 → 2：每行加进程号字段（第三列）。

L4 的 `ProcessStatusSource` 按这个协议取数即可。字段的名字和顺序如果要改，先改这里，再改 `Launcher::statusLines`。

## 自检隔离

`arp_launcher_run_check` 的状态套接字名是 `arp_launcher_run_check_<进程号>_<随机数>`，每次运行唯一。临时配置和日志放在 `QTemporaryDir` 里，结束即删。（CLAUDE.md「自检隔离」）

## 设计边界

- 只用 Qt Core 和 Qt Network（`QProcess`、`QTimer`、`QLocalServer`）。不做界面。
- 退避、就绪、停止的时间参数都可配置；自检用很短的退避（50 毫秒起）和停止超时（300 毫秒）跑完全部场景。
- 不管理进程以外的资源，不做开机自启、守护进程化（以后再说）。
- 进程以 `QProcess` 的子进程形式运行，`arp_launcher` 退出时逆序停止它们。
