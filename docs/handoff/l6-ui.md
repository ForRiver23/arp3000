# L6 界面分道交接（2026-11-14 更新）

> 归档说明（2026-12-01）：本文为 2026-11-14 的 L6 界面分道历史交接快照，不代表当前状态。当前界面规范以 [docs/ui/](../ui/) 为准，模块现状以对应 `qt/src/<模块>/README.md` 为准。

分支 `lane/l6-ui-dev`（工作树 `arp3000-wt/ui`）。工作树干净，最后一个提交能编过、相关自检通过。

## 已完成的提交

| 提交 | 内容 |
|---|---|
| `445322f` | studio：关闭页或外框时撤销栈的信号不再落到拆了一半的页上（studio_frame 段错误）；标题用 `[*]` 占位，setWindowModified 不再告警 |
| `f2d413f` | canvas：小数缩放下编辑画布拖动残影（铺底盖满边上像素、框选框补画旧边），编辑视图改回局部重画；自检 `canvas_repaint_100/125/150/175` |
| `d7035c3` | canvas：双击图元弹出按种类的模态属性窗（「设备」「数值量」照 NS3000 截图，其余同风格待确认）、数据库链接/取消链接、隐藏关联、四种决策存 `SYMBOLGRPPOLICYINFO.REMARK`；画面属性窗模态；画面内容格式 11 |
| `97e8745` | canvas、client：通讯中断时开关和状态信号画白底块、数值量显示 `***`；画面顶部「本画面 N 个点通讯中断」+「定位」 |
| `02ae12d` | canvas：属性窗关联的点在配置库里找不到时另起一行说明 |
| `ffcca7c` | soundplay：新模块 `arp_soundplay`（告警声音进程）与 `soundplay_command` 自检；越限闪烁按 `RTANALOG.ALARMFLASHFLAG` |
| `f1ba53c` | client：分级闪烁与声音（B）：`alarm_sound`、告警窗「设置」「打印」、任务栏「静音」、告警灯闪烁、画面上确认变位一并确认告警；自检 `client_sound`；`launcher.ini.example` 加 `[arp_soundplay]` |
| `3359720` | canvas、studio：元件与文字描述分离（`NameLabelItem`、文字属性窗、画面内容格式 12）；sld-style 第 6 节 |
| `9711f27` | canvas、client：运行主接线图悬停信息卡（`element_info`、`ElementCard`），运行目录补遥控/遥脉/遥设名称、单位、厂站间隔设备；sld-runtime 第 6 节 |
| `d9e4367` | maint、studio、client：系统维护拆成 `arp_maint`（`StudioProduct`、`registerMaintenance`、`studio_snapshot.h`），任务栏「维护工具 → 系统维护」；自检 `maint_frame`、`maint_layout_*` |
| `af6f20a` | ui、studio、client：界面图标改朴素单色线框（原稿 `qt/src/ui/tests/icon_painter.cpp`，`arp_ui_icon_check --generate-png` 重画），新增 Mute、Folder、Document；导航树缩进、行高、细折线箭头、悬停、节点图标；studio-frame 2.1 |
| `e016f58` | realtime、canvas、client：主接线图右键人工置数/封锁（`LiveDataSource::requestManual/manualState`、`DisplayState.manual`、「置」「封」标记、被拒原因取 `HTOPERATIONLOG.OPERATIONRESULT`、信息卡显示置数与操作人）；sld-style 第 11 节、sld-runtime 第 7 节；置数告警名前缀定为「【置数】」 |
| `3032214` | canvas、studio：图元库预览黑底、一次设备按所选电压等级着色（缺省 35kV，可选不着色），拖到画布带上电压；自检 `canvas_palette`；studio-frame 4.2「模板」 |
| `3e0dc2d` | canvas、studio：一次设备电压等级按库（`CFGEQUIP.VOLTID` → `STDVOLTAGETYPE`）和接线自动识别，遇变压器停、没接线按位置；属性窗「自动（按接线）」缺省并显示结果，手工优先；冲突进关联检查（双击定位）；画面内容格式 13；自检 `canvas_voltage`；studio-frame 4.2「电压等级」 |
| `080f970` | canvas、realtime、client：通讯中断按 `quality.h` 的品质位判（无效 0x80 为品质无效、非当前值 0x40 按过期，溢出、测试位不算）；样例的通讯中断由 STATUS=1 改为 0x80；`canvas_station` 加断面无效位的端到端核对；sld-runtime 第 2 节 |
| `11ddc55` | docs/ui：报表窗口、报文监视、历史查询、曲线查询四份设计稿（已发用户，等答复，先不实现） |
| `74408f9` | client、ui：五防的客户端一侧：遥控确认对话框（经 Gate 校验，不通过不让下发，超时断线按不通过，核对操作人与监护人，命令带五防结果与人名）、操作票窗口（清单、点图开票、逐项预演、执行、历史票）、遥控通道适配层；自检 `client_wf`、`client_check` 加右键遥控与开票；命令按钮不可用时用灰字；docs/ui/wf-client.md |
| `4446818` | client：遥控结论接实时库结果队列的只读游标（rtdb 布局 11），回到遥控对话框和 `TicketRunner::controlFinished`；`client_wf` 起 `arp_rtdbmng` 核对被拒与完成两张票 |
| `346ecdf` | client：按 2026-11-14 的统一规则（五防闭锁是总开关，合入协议分道 6b4de94、05847a2）：对话框照实显示 `CheckResult::message`，按 `permit` 定颜色和图标（按设置允许、闭锁退出用提醒色），预演按是否允许下发、提示写在该项上；夹具 WFLOCK 改 1，`client_wf` 补闭锁退出、按设置允许 |

## B 分级闪烁与声音（2026-11-14 完成）

`ffcca7c` 的 `arp_soundplay` 之后，客户端部分单独一个提交：`client/src/alarm_sound.{h,cpp}`（级别映射、本机 ini 设置、`AlarmSoundController`、发给声音进程的 `ChannelSoundSink`）、`alarm_settings_dialog.{h,cpp}`（告警窗「设置」）、告警窗「打印」（预览后打印当前分类）、任务栏「静音」开关与告警灯闪烁、主接线图上确认变位时一并确认告警窗里该点的告警（`SldRefresher::bindingOf`）；自检 `client_sound` 与 `client_check` 里的接线检查；`launcher.ini.example` 加 `[arp_soundplay]` 段（归工程化分道，已在报告里写明）；规范 `docs/ui/alarm-window.md` 第 6 节。

## 剩余任务（按顺序）

1. ~~B 分级闪烁与声音~~（已完成，见上）。
2. ~~元件与文字描述分离~~（已完成，见上表）
3. ~~悬停信息卡~~（已完成，见上表）
4. ~~主接线图右键人工置数/封锁~~（已完成，见上表）
5. ~~系统维护拆程序~~（已完成，见上表）
6. ~~图标与树形菜单~~（已完成，见上表；程序启动图标是否也改朴素，主线在问用户，先不动）
7. ~~图元库预览带颜色~~（已完成，`3032214`）
8. ~~图元电压等级自动识别~~（已完成，`3e0dc2d`；主变低压侧按兜底做，原系统怎么存仍待用户回答）
9. **报表界面**（qt/src/report 的外观与版面）、10. **报文监视界面**（qt/src/proto_page）、11. **历史数据查询**（新界面，告警窗「历史查询」接入，数据走 hisstore 的 HistoryQuery）、12. **曲线查询**（新界面，CURVEVALUE 用 hisstore 的 CurveCodec 解）：**设计稿已写**（`docs/ui/rpt-window.md`、`protocol-monitor.md`、`history-query.md`、`curve-query.md`，各文末有要问用户的问题和要别的分道提供的接口），**等用户确认后再实现**；非视觉的查询逻辑要改 hisstore 或 report 的，写明接口需求交对应分道。主线转来的需求要点：
   - 曲线查询：多点同屏（按 厂站→间隔→装置→点 的树或搜索，从 HTDAYSTORE 登记里选，遥测 SIGTYPE=1、遥脉 SIGTYPE=3），同一时间轴，按单位分多条纵轴；同点不同日期叠加（今日/昨日/上周同日/任选），点间对比，「绝对时间」与「按一天内时刻对齐」切换；竖线游标同时读出各曲线的值与品质，缩放、平移、复位，显示/隐藏、颜色图例；每条曲线的最大/最小（带时间）、平均、时间加权平均、累计/电量增量；秒级、分钟级原始值及按小时/日统计，无效和缺数断开不连线；导出 CSV、存图片；历史与实时滚动切换。
   - 历史数据查询：采样值（选点、时间范围、粒度 原始/分钟/小时/日，表格 时间/值/品质，表尾统计含越限次数与时长，导出、打印，一键「转到曲线」）；事件历史（HTCOSLOG、HTSOELOG、HTBREAKLIMITLOG、HTRLYSOELOG、HTRLYSELFCHECKLOG、HTOPERATIONLOG、SYSERRORINFO、HTUSERLOG、USERLOGINFO、WFHISTORYTICKET、HTVQCLOG、SERVEREXITLOG、HISSIGNDATA、CFGMODIFYLOG）；筛选（时间、厂站/间隔/设备、类别、告警级别、确认状态、关键字），排序、导出，双击打开画面并框出图元；告警窗「历史查询」打开这里并带上当前分类。

## 待用户确认

- 属性窗：「设备」「数值量」以外各种图元的标题、页签、分组（清单见 `docs/ui/studio-frame.md` 4.2 的表）；关联路径末段（遥控「控制」、遥设「设定值」）；隐藏关联取值（暂定遥信为 1 时隐藏）；显示格式 `ddd` 补 0 还是补空格；颜色决策对开关只设显隐。
- 通讯中断白底块上按浅底画（深色墨线条，合红分绿不变），原因是 35kV 黄线在白底上看不清。
- 告警分级：保护事件、SOE、操作记录、系统通讯等分类暂不响不弹；无类型的遥信变位按「告知」。
- `RTDIGITAL.ALARMSIGNALTYPE` 的取值（暂定 0 事故、1 预告、2 告知，常量在 `client/src/alarm_feed.h`）。
- 主变低压侧电压在原系统里怎么存（现在的兜底：低压侧接线上母线或设备在库里的电压，或属性窗里手填）。
- 电压等级自动识别：库里电压名称是非标准值（10.5kV、0.38kV、0.315kV）时是否按最近的标准等级着色（现在按原值，配色表外的不着色）；逆变器是否也像变压器一样分开两侧（现在只有变压器类）；没接线的图元按最近一台变压器的上方、下方取电压是否合适；第 13 版之前的画面里设过的电压按手工保留是否合适。
- 9～12 设计稿文末的问题（报表的设计放客户端还是组态工具、换日期自动运行、合并单元格；报文监视双网列缺省隐藏、采集开关、保存格式；历史查询类别清单与名称、分页与导出上限、越限按记录算；曲线的阶梯或折线、同屏条数、实时窗口长度、遥脉回零算法）。

- 系统维护的权限：仓库里没有 access_policy，`arp_maint` 只按 `CFGSYSUSERGROUP.SUPERUSERGROUP` 非零映射出的维护角色放行；是否需要更细的「系统维护」权限位。
- 运行画面上没挪过位置的避雷器名称沿用「不标」的约定（编辑画面淡显），是否保持。

## 需要其他分道的接口

- hisstore 分道：分桶聚合、多登记读取、登记清单（报表、曲线、历史查询共用）、遥脉电量增量（表底回零），见 curve-query.md 第 7 节。
- 数据配置分道（`qt/src/operate/db`）：分页查询的方言、日期参数写法提到 `arp_db` 公共处，见 history-query.md 第 6 节。
- report 分道：设计修改可撤销、合并单元格与列宽（`REPORTFILEINFOU` 格式）、存档列表带周期、试算不改文档，见 rpt-window.md 第 7 节。
- 前置通讯分道：字段级解析、端口清单与通断状态、收发计数、保存格式、采集开关，见 protocol-monitor.md 第 6 节。
- L3：`synthetic_fixture.cpp` 离线间隔的 STATUS 由 1 改为 0x80。

- 性能分道：人工置数/封锁的命令接口（任务 4 等它）。
- 数据层（studio 的合成库）：组态工具合成库与合成画面的点不配套（画面绑测试光伏电站的点，库里只有示例 1～3），主线已决定先不动。
- 工程化分道：`products.cmake` 是否把 arp_soundplay 列为产品（arp_maint 已由 L6 加进清单）。
- 图标任务要给 `arp_maint` 画专用的程序图标（现在借用组态工具的）。

## 五防客户端一侧（2026-11-14）

- 代码：`qt/src/client/src` 的 `control_channel`、`wf_service`、`duty_people`、`control_dialog`、`ticket_window`（库 `arp_client_wf`），任务栏 `attachWf`、主接线图右键「遥控…」「加入操作票」、开始菜单「应用功能 → 操作票」。规范 docs/ui/wf-client.md。
- 独立五防装置没有厂家驱动：产品里该方式的结论一律是「五防不可用（没有接入五防装置）」，是否允许下发照统一规则（qt/src/wf/README.md 第一节）。scada 的放行切换在 lane/perf-wf-switch 上，本分道的自检不依赖它。
- 遥控结论只写在主机的实时库里，客户端连备机时读不到（等到超时）。

## 本轮另查清的

- 通讯中断显示（`080f970`）：前置在通讯中断时把端口下全部点的品质置无效位 0x80、值保持（协议分道 `16f2e4a`）；主接线图的白底块、`***`、顶部「本画面 N 个点通讯中断」与定位都经 `credibilityOf` 判，现按 `quality.h` 的位：0x80 品质无效、0x40 按过期、0x10/0x20 是人工操作另画标记、0x01 溢出与 0x100 测试不算通讯中断。`docs/handoff/cleanup.md` 第 8 条（mock 用 STATUS=1 与溢出位冲突）已解决。
- `qt/src/studio/src/synthetic_fixture.cpp`（L3）里离线间隔的点仍写 STATUS=1，需要 L3 改成 0x80，否则组态工具合成库里第 8 间隔不再显示通讯中断（没有自检依赖它）。

## 续做时的第一步

1. `git merge lane/l6-ui`（拿主线验收后的最新状态）。
2. 看主线转来的用户答复：9～12 的设计稿确认了哪几项、问题怎么答的，按确认的版本实现（报表、报文监视只改外观与版面，非视觉的接口等对应分道）。
3. 主变低压侧电压原系统怎么存，用户答复后按答复改 `voltage_inference`（现在是兜底：低压侧接线上的库内电压或属性里手填）。
4. 图元电压等级识别的问题（见「待用户确认」）有答复后按答复调整。
5. 不要用 `git stash`：所有工作树共用一个 `refs/stash`，会拿错别的分道的条目。半成品用临时 WIP 提交或 `git diff > 文件`。
6. 构建目录放在会话的暂存目录里（`cmake -S qt -B <构建目录> -DCMAKE_CXX_COMPILER=g++`，`-j2`）；格式化只用 `git clang-format --binary /usr/bin/clang-format HEAD -- qt/src`。UI 相关自检：`ctest -R 'studio|ui_|canvas|symbols|client|realtime|soundplay|maint'`（要先编 `arp_maint`、`arp_dbmaint_archive_check` 等目标，否则显示 Not Run）。
