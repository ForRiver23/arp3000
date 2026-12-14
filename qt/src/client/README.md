# arp_client（运行主程序）

厂站运行主程序，由三个顶层窗口组成（docs/ROADMAP.md「界面框架决定」）：

- **底部任务栏**（`TaskBar`，程序主窗口）：停靠在屏幕底部，按 NS3000 任务栏排：「开始」菜单（用户横幅，系统运行（主接线图、画面、告警窗、实时数据）、应用功能、维护工具、调试工具，用户登录、关于、退出系统）、快捷按钮（主接线图、告警窗、实时数据、组态工具，统一工具条：只显示图标，悬停显示文字）、信息区、当前用户、告警灯、时钟。本机后台进程由任务栏守护（`ProcessGuard`，用 `arp_launcher_engine` 按 `conf/launcher.ini` 拉起、崩溃重启，配置里指向任务栏自己的一项跳过）；任务栏不显示守护状态，后台进程异常退出、重启超限、因上游故障未启动时写进信息区；「退出系统」先确认，再逆序停止后台进程。本机已有 `arp_launcher` 在同名状态套接字上应答时不重复拉起。「组态工具」（启动 `arp_studio`）要登录：未登录时点它先弹登录框，登录成功后接着打开，取消则不打开；「维护工具 → 系统维护」（启动 `arp_maint`）门槛相同，另外只给维护角色，找程序的办法同组态工具（与任务栏同目录，构建目录里在 `../maint`）；「退出系统」不要求登录。
- **主接线图窗口**（`SldView`）：无边框，占满任务栏上方；只显示图元和实时动画。给了 `--db-config` 时显示组态工具存进库的画面（docs/ui/sld-runtime.md 第 8 节）：起始画面取 `--picture`、本机记住的上一次画面（`conf/sld_view.ini`）或编号最小、存过的那幅；点画面上的跳转控件换画面，画面上连了系统量的控件做全站总复归、事故试音、报警试音、清音、画面清闪、全站清闪，或显示系统时间、遥控性质（`TaskBar::runSystemFunction`，docs/ui/sld-runtime.md 8.2），空白处右键「返回上一幅画面」，「开始 → 系统运行 → 画面」列出全部画面；库里没有画面或画面没存过时画面区写出提示。没给 `--db-config` 时是内置样例画面（开发、自检）。单击图元只用于变位确认。鼠标在有关联的图元上停约 0.5 s 弹出悬停信息卡（`ElementCard`，docs/ui/sld-runtime.md 第 6 节）：设备名、厂站与间隔、位置、挂牌、各关联信号的描述、当前值、品质、时标，以及这个设备的未确认告警，移开即收。右键有关联的图元做封锁与解除封锁（要值班员或维护登录，sld-runtime.md 第 7 节；人工置数收敛至维护角色专属的「调试工具 → 调试对点」窗口），图元上如实画「置」「封」标记，被拒时信息区写出操作记录里的原因。整库断链时顶部显示「实时数据中断」；部分点通讯中断时顶部显示「本画面 N 个点通讯中断」和唯一的按钮「定位」（依次框出中断的图元），全部恢复后收起（docs/ui/sld-runtime.md 第 2 节）。
- **五防与操作票**（docs/ui/wf-client.md，库 `arp_client_wf`）：主接线图右键有关联遥控的开关「遥控…」打开遥控确认对话框（经五防入口校验，不通过不让下发，核对操作人、监护人，选择、返校、执行，命令带五防结果与人名）；「加入操作票 → 拉开 / 合上」点图开票。「开始 → 应用功能 → 操作票」打开操作票窗口（清单、编辑、预演、执行、历史票）。给了 `--db-config` 时五防配置从库装、操作票存库（`TaskBar::attachWf`）；给了 `--instance` 时遥控写实时库命令队列，结论读实时库结果队列的只读游标（只在主机的实时库里有）。
- **告警窗**（`AlarmWindow`）：独立弹窗。分级闪烁与声音（docs/ui/alarm-window.md 第 6 节）：事故闪烁、长鸣到确认、自动弹出告警窗；预告和越限闪烁、响 3 遍；告知和变位只闪；确认后停闪停响，多级按最高级响。声音命令经本地套接字发给 `arp_soundplay`（实例名同 `--instance`）；告警窗「设置」按级别改响声、次数、声音文件和自动弹出，存本机 `conf/alarm_sound.ini`；任务栏告警灯旁有「静音」开关。「打印」先预览再打印当前分类的列表。

## 对应的表

给了 `--db-config` 时下面这些从库里读；没给时用内存样例（开发和自检）。

- `PICFILEINFO`（`QTCONTENT`）、`SCENEFILEINFO`：运行画面与画面清单，读取与组态工具共用 `arp/canvas/picture_store.h`；`SIGNDATA`：换画面时只重读这幅画面的挂牌。
- `RTDIGITAL.ALARMSIGNALTYPE`：遥信变位的告警级别（事故、预告、告知），决定闪烁、响声和自动弹出。
- `CFGSYSUSER`、`CFGSYSUSERGROUP`：给了 `--db-config` 时登录按库里的用户核对（`arp::operate::DbUserDirectory`）；没连库时只有内存样例用户（开发和自检用）。
- 实时数据不直接读表，经 `arp_realtime` 的实时库接入（L4-3）。实时数据窗口：给了 `--db-config` 时点表目录（RTANALOG、RTDIGITAL、RTPOWER、RTCONTROL、RTCALCULATION 和厂站、间隔、装置、量纲名称）由 `arp_realtime` 经 `arp_config` 从库里装，越限记录页增量读 HTBREAKLIMITLOG；给了 `--instance` 时值、品质、时标、越限、未确认每秒从实时库断面批量读（与主接线图同一个附着）。没给 `--db-config` 时窗口里是样例数据。第七页「对点」按装置列遥测、遥信、遥脉点和最近的值、品质、时标，「已对」和备注存本机设置（`arp3000/realtime`），按装置导出 UTF-8 的 CSV。各页的代理不随值自动重排、重筛（`setDynamicSortFilter(false)`）：按当前值、时间排序后每秒的刷新不挪行，右键置数不点错行；点表头、改筛选词、切页签时排一次。
- 历史查询双击事件定位图元（`TaskBar::locateFromHistory`）：遥信、遥测按点号；操作记录按遥控号（`CTRLSIGID`），先找关联这个遥控的遥控、遥调按钮，再找遥控关联的位置遥信（`RTDIGITAL.LINKCTRLID`）的开关、刀闸。当前画面没有时到别的存过的画面里找，找到就切过去（记进「返回」）再框出来；哪幅都没用到时历史查询里写「没有画面用到这个点」。

## 运行中重装配置

任务栏（`TaskBar`）接上配置库后，`attachPictures` 之后每 2 秒（`kConfigPollMs`）读一次实时库段头里的配置版本（只读共享内存，不碰库）。版本变了才查库，由 `arp::operate::ConfigWatch` 判断要不要重装（见 `qt/src/operate/modify/README.md`）：

- 改到的表与人机用的表无关（运行目录用的表：RTANALOG、RTDIGITAL、RTPOWER、RTCONTROL、ARPSET、STDVALUNIT、SIGNDATA、SYMBOLGRPPOLICYINFO、CFGSITE、CFGBAY、CFGEQUIP、HTDAYSTORE、PICFILEINFO、SCENEFILEINFO）：不动。
- 要重装：重读运行目录和画面清单；告警分类换上新的遥信类型（`DbAlarmFeed::setSignalTypes`）；开着的实时数据、调试对点窗口马上重读点表，藏着的只记一笔，下次打开窗口时再读（`TaskBar::realtimeReloadPending`），不在界面线程里白读两份内存表。
- 改到 PICFILEINFO、SCENEFILEINFO、SIGNDATA 或 SYMBOLGRPPOLICYINFO（或全部重装）时，当前画面整幅重载，停在原来的画面；只改了点名、单位等时只换名称和绑定，开着的信息卡不收。
- 当前画面被删了：回到编号最小、存过的那幅，「返回」的历史清掉；库里已经没有存过的画面时画面区提示。
- 信息区写「配置已修改，画面和点表已按最新配置更新」；重读失败写「配置已修改，但重新读取没有成功，画面仍按修改前的显示」，原因只进日志。

`pollConfiguration()` 是这一轮的入口（定时器调用，自检也直接调），`configReloads()` 是重装过的次数，`runtimeCatalog()` 是当前的运行目录。前置不在这里重装。

## 目标清单

- `arp_client`：运行主程序。
- `client_pictures`（ctest，运行 `arp_client --pictures-check <arp_db_sqlite> <01_schema.sql>`）：临时 SQLite 库里放合成画面，核对起始画面、跳转按钮、目标为 0 的按钮不跳、返回、开始菜单的画面清单、没存过的画面的提示、换画面失败画面不变、本机记住上一次画面、库里没有画面时的提示；运行画面上的历史曲线与统计图从 `HTDAYSTORE` / `HTDAYSTORE_DATA` 取数（`checkHistoryCharts`）。运行中重装（`checkReload`）：段头版本没变不重装；改的是 CFGWFRULE（人机不用）不重装；改了画面（1 号画面多一个按钮、多一条挂牌、多一幅 4 号画面）时重载，仍停在 1 号画面，按钮、挂牌、画面清单和信息区都对上；同一版本不再重装一次。
- `client_check`（ctest，运行 `arp_client --check`）：离屏核对以下内容：
  - 主接线图是独立窗口、只含图元（唯一的按钮是通讯中断提示里的「定位」），任务栏和主接线图的摆放；
  - 通讯中断：部分点读不到时顶部显示点数，「定位」依次框出中断的图元，开关画在白底块上、数值量显示 `***`，恢复后收起，整库断链时只显示「实时数据中断」；
  - 悬停信息卡：停 0.5 s 才弹、内容（信号描述、品质、未确认告警、挂牌）、品质变成无效后卡上跟着变、没关联的图元不弹、移开即收；运行画面不给 Qt 悬停提示；
  - 主接线图封锁与运行态隔离：正常运行态主接线图与普通实时数据窗口不显示人工置数入口且拒绝置数下发，保留封锁/解除封锁；调试对点窗口（维护专属）开放置数入口且注销自动关闭；若点已在调试侧置数，画面与信息卡仍如实显示「置」标记与「置数」，置数中封锁被拒并写出操作记录原因；
  - 告警窗与告警灯；告警分级接到任务栏上：来了事故就长鸣、告警灯闪、告警窗弹出，在主接线图上确认该开关的变位后停响停闪，静音后不再响；
  - 组态工具、系统维护的登录门槛；
  - 实时数据七页（六张表加对点）、零样式表、单击变位确认；进程守护：任务栏不显示守护状态，配置里的任务栏自己跳过，后台进程故障进信息区，已有守护时不重复拉起，停止后状态套接字关闭。

- `arp_client_wf`：静态库，五防的客户端一侧（遥控通道 `control_channel`、装配 `WfService`、人员核对 `DutyPeopleBox`、遥控确认对话框 `ControlDialog`、操作票窗口 `TicketWindow`）。
- 挂牌与摘牌（docs/ui/wf-client.md 第 4 节）：主接线图右键「挂牌…」（`PlaceSignDialog`）「摘牌…」（`RemoveSignDialog`，非本人摘牌要监护人代摘确认），落库后 `WfService::reloadSigns` 发 `signsChanged`，任务栏按 `signInfoByEquip`（`sld_signs`）重画角标（sld-runtime.md 第 8.3 节）。操作票窗口另有加挂牌项、加摘牌项，审核一栏（提交审核、审核批准、退回修改），「打印 / 导出票面…」（`TicketPrintDialog`），预演时发模拟遥信覆盖信号，主接线图进入模拟预演态（sld-runtime.md 第 8.4 节）。
- `arp_client_wf_check`（ctest `client_wf`）：见 docs/ui/wf-client.md 第 5 节。参数：`<arp_db_sqlite> <01_schema.sql> <tests/wf_fixture.sql> <arp_rtdbmng> [--snap <目录>]`。

- `arp_client_sound_check`（ctest `client_sound`）：分类 → 级别、闪烁、响声次数、自动弹出的对照表；用记录的声音去处核对事故响到确认、事故响着时来预告不打断、预告 3 遍、告知不响、已确认的不响、多级按最高级、静音；设置 ini 往返（临时目录）、坏值按缺省、设置窗；告警打印到 PDF（临时目录）非空、页签灯随闪烁相位亮灭。

- `client_layout_1k100 … client_layout_2k150`（ctest，运行 `arp_client --layout-check <宽x高>`）：1920x1080、2560x1440 在 100%、125%、150% 缩放下，任务栏、主接线图、告警窗、实时数据、报表、报文监视、登录窗逐窗做版面检查（`arp_ui::LayoutAudit`）。

## 命令行

- `--check`：离屏自检，通过返回 0。ctest 中设置 `QT_QPA_PLATFORM=offscreen`。
- `--help`、`-v`、`--version`：输出到 stdout，返回 0；`-v`、`--version` 输出版本、提交号和编译时间（与开始菜单「关于」同一份）。未知选项输出到 stderr，格式 `arp_client: 内容`，返回 2。
- `--picture <画面号>`：与 `--db-config` 同用，起始画面（`PICFILEINFO.PICID`）。
- `--pictures-check <arp_db_sqlite> <01_schema.sql>`：运行画面的自检，见目标清单。
- `--instance <实例名>`：接入实时库；「报文监视」同时订阅本机 `arp_front` 的报文监视通道（`arp_monitor_<实例名>`，见 `qt/src/front/README.md`），前置进程没起来时每秒重连。没给时报文监视写明没有报文来源。`--db-config <ini>`：运行画面和运行目录从库装入，告警窗从事件表取数（`--alarm-poll-ms` 设周期，缺省 2000）。历史数据从哪里读由同一目录的 `history.ini` 决定（没有就是配置库），配置写错时启动报错退出，见 `qt/src/hisstore/README.md`「历史数据存放位置」。
- `--launcher-config <ini>`：后台进程配置，缺省安装根的 `conf/launcher.ini`，文件不存在就不拉起；`--snap` 截图时不拉起。
- `--layout-check <宽x高>`：按该屏幕物理像素摆好全部窗口（不上屏），找出文字放不下的控件，问题逐条写到 stderr，通过返回 0。缩放的给法同 `--snap`。
- `--snap <文件> --snap-size <宽x高>`：后台静默截图。所有窗口设 `WA_DontShowOnScreen`，不上屏、不抢焦点，尺寸也不受屏幕限制。
  - 主接线图和任务栏按屏幕位置拼成一张图，尺寸等于 snap-size（物理像素，允许差 1 像素）；
  - 告警窗开着时另存 `<文件>-alarm.png`；
  - 另存一张悬停信息卡 `<文件>-card.png`（画面里第一个有关联的图元）；
  - 缩放比例用 `QT_SCALE_FACTOR` 给，同时设 `QT_ENABLE_HIGHDPI_SCALING=0` 和 `QT_FONT_DPI=96`（关掉本机的系统缩放，字体按 96 DPI，结果与本机显示设置无关）。

## 环境变量

- `ARP_CLIENT_SAMPLE_PASSWORD`：内存样例中值班员的口令。未设置时值班员无法登录。M3 接入 `CFGSYSUSER` 后删除。

## 界面约定

- 零 QSS：整个程序（任务栏、登录、告警窗、实时数据、报表、报文监视）用 `arp_ui` 的纸面调色板；状态提示、按钮角色、图标和工具条都用 `arp_ui` 的统一组件，本模块不定义颜色。只有时钟按 NS3000 任务栏用黑底亮绿字（颜色也在 `arp_ui::Palette`）。
- 主接线图只读展示（关闭拖放）。画面编辑在组态工具 `arp_studio` 里，运行程序不内嵌任何组态页面。
- 中文 `tr()` 源串，C++11。

## 告警流

`alarm_feed` 增量读取事件表，把新行交给告警模型（`AlarmModel::addEvent`，事件 id 原样保留）。游标：HTCOSLOG、HTSOELOG、HTBREAKLIMITLOG、HTOPERATIONLOG、HTRLYSOELOG、HTVQCLOG、SYSERRORINFO 用 `LOCALID`，WFEXECUTETICKET、WFHISTORYTICKET 用 `ID`。头一轮每张表取最新 2000 条（COS 另补更早的未确认 5000 条）；之后每轮每张表最多 2000 条，事件风暴时一轮拉不完的下一轮沿游标接着拉，不一次拉几万行卡住界面。

| 页签 | 来源 |
| --- | --- |
| 事故、预告、告知 | HTCOSLOG 的遥信，信号类型取 `RTDIGITAL.ALARMSIGNALTYPE`（0 事故、1 预告、2 告知，待现场确认） |
| COS | HTCOSLOG，信号类型为空或不在三者之内 |
| SOE | HTSOELOG |
| 越限告警 | HTBREAKLIMITLOG |
| 操作记录 | HTOPERATIONLOG |
| 保护 | HTRLYSOELOG |
| VQC | HTVQCLOG |
| 系统通讯 | SYSERRORINFO |
| 五防 | WFEXECUTETICKET（执行中）、WFHISTORYTICKET（完成）；历史票的正文是票名、运行方式（`RUNMODE`）加执行结果（`EXECUTERESULT`：0 执行中、1 完成、2 中止，同 `wf_convention.h`，别的取值写「执行结果 N」） |

确认写回：只有 COS 写确认队列（`DbAlarmFeed::acknowledgeCos`，与主接线图的单击确认同一条路）。其它表的确认只改告警模型，不写回。是不是 COS 按事件 id 的表标记认（`isCos`），不看缓存：遥信号、时标缓存最近 4 万条 COS，被挤出缓存的早期未确认 COS 按 `LOCALID` 回查 HTCOSLOG 一行还原后照样写确认队列（库里已确认的不再写），查不到、写不进队列的仍是未确认——不会当成别的表「假确认」。写过队列的留在缓存里挡住重复确认。

尚未接入：「系统通讯」的节点与装置通讯状态变化（实时库的单元状态，不在事件表里）；五防「设备闭锁、解锁状态变化」（`RTDIGITAL.WFSTATUS` 是点值，要靠实时库比较变化，待做）。

## 源码

- `src/`：全部源码。本模块是程序，不对外提供头文件，没有 `include/`。
