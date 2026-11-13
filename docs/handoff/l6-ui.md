# L6 界面分道交接（2026-11-13）

分支 `lane/l6-ui-dev`（工作树 `arp3000-wt/ui`）。额度用尽前收尾，工作树干净，最后一个提交能编过、相关自检通过。

## 已完成的提交

| 提交 | 内容 |
|---|---|
| `445322f` | studio：关闭页或外框时撤销栈的信号不再落到拆了一半的页上（studio_frame 段错误）；标题用 `[*]` 占位，setWindowModified 不再告警 |
| `f2d413f` | canvas：小数缩放下编辑画布拖动残影（铺底盖满边上像素、框选框补画旧边），编辑视图改回局部重画；自检 `canvas_repaint_100/125/150/175` |
| `d7035c3` | canvas：双击图元弹出按种类的模态属性窗（「设备」「数值量」照 NS3000 截图，其余同风格待确认）、数据库链接/取消链接、隐藏关联、四种决策存 `SYMBOLGRPPOLICYINFO.REMARK`；画面属性窗模态；画面内容格式 11 |
| `97e8745` | canvas、client：通讯中断时开关和状态信号画白底块、数值量显示 `***`；画面顶部「本画面 N 个点通讯中断」+「定位」 |
| `02ae12d` | canvas：属性窗关联的点在配置库里找不到时另起一行说明 |
| `ffcca7c` | soundplay：新模块 `arp_soundplay`（告警声音进程）与 `soundplay_command` 自检；越限闪烁按 `RTANALOG.ALARMFLASHFLAG` |

## 进行中：B 分级闪烁与声音

已提交（`ffcca7c`）：`qt/src/soundplay` 整个模块（命令协议、WAV/内置提示音、系统后端 winmm/ALSA 运行时加载、放音排程、服务端、客户端通道 `SoundChannel`、自检），顶层 `qt/CMakeLists.txt` 只追加了它的 `add_subdirectory` 块；运行目录装 `ALARMFLASHFLAG`，越限闪烁。

未提交（存成补丁 `docs/handoff/l6-ui-b-client-wip.patch`，`git apply` 干净，**还没编译过**）：

- `client/src/alarm_sound.{h,cpp}`：`soundLevelOf(category)`（事故→事故；预告、越限→预告；告知、无类型的 COS→告知；其余不响不弹），`AlarmSoundSettings`（本机 `conf/alarm_sound.ini`，缺省：事故响、一直响到确认、自动弹出；预告 3 遍、不弹；告知不响不弹；静音），`SoundSink` 接口，`AlarmSoundController`（新来的未确认告警里最高一级、开了声音就 play，比正在响的低不打断；正在响的那一级全部确认后 stop；开了自动弹出就 `popupRequested`；静音发 `mute`）。
- `client/src/alarm_settings_dialog.{h,cpp}`：告警窗「设置」（每级：响声、响几遍（0=一直响到确认）、声音文件、自动弹出），模态。
- `alarm_window`：「打印」用 `QPrintPreviewDialog`（`printHtml()`、`printTo(QPrinter*)`），「设置」发 `settingsRequested`；样例告警加一条「事故跳闸」（启动自检要求告警窗自动弹出，以后只有开了自动弹出的级别才弹）。
- `alarm_model`：`AlarmEvent::signalId`（COS、SOE 的 YXID），`AlarmModel::ackSignals(ids)`；`alarm_feed` 填 signalId。

续做 B 还要：

1. 打补丁，`client/CMakeLists.txt` 加两对源文件，链 `arp_soundplay_core` 和 `Qt5::PrintSupport`（`find_package` 加 PrintSupport）。
2. `TaskBar`：持有 `AlarmSoundSettings`（`defaultPath()` 读）、`SoundChannel`（实例名同 `--instance`，缺省 main）与一个 `SoundSink` 适配、`AlarmSoundController`；`onAlarmPoll` 里新事件交给 `eventsArrived`；`refreshAlarmChrome` 的自动弹出改成 `controller->wantsPopup()`，`popupRequested` 接 `showAlarmWindow`；`settingsRequested` 弹设置窗，确定后存 ini；任务栏加「静音」开关（可勾的按钮，需新图标 `IconKind::Mute`，图标任务里统一画）；`confirmSwitch` 成功后按该图元的合位、分位点调 `ackSignals`，让声音停。
3. 自检：级别 →（闪、响几遍、弹窗）映射表；用记录型 `SoundSink` 核对：事故 play 0 直到确认后 stop、预告 play 3、告知不发、事故响时来预告不打断、静音不发；打印到 PDF（`QPrinter::PdfFormat`，临时目录）非空；设置存取 ini 往返。
4. `qt/src/launcher/launcher.ini.example` 加最小的一段（归工程化分道，报告里写明）：
   ```ini
   ; 告警声音：arp_client 经本地套接字发命令。没有声卡时只记日志。
   [arp_soundplay]
   program=arp_soundplay
   args=--instance main
   optional=true
   restart_limit=5
   ready_ms=1000
   ```
5. `docs/ui/alarm-window.md`：第 2 节「打印」「设置」改为已做；新增第 6 节「闪烁与声音」（级别来源 `RTDIGITAL.ALARMSIGNALTYPE`，常量在 `client/src/alarm_feed.h`；映射表；确认后停闪停响；多级按最高级；arp_soundplay 协议；设置存本机 ini）。

## 剩余任务（按顺序）

1. **B 分级闪烁与声音（续）**，见上。用户原话要点：事故闪烁、告警窗自动弹出、声音连续长鸣直到确认；预告和越限闪烁、响 3 次；告知只闪不响；确认后停闪停响；多级按最高级响；声音由独立进程 arp_soundplay；告警窗「设置」接通（每级声音文件和次数、是否自动弹出，存本机 conf 的 ini，不进库）；任务栏加静音开关；告警窗打印（PrintSupport 已放开）。
2. **元件与文字描述分离**：名称/设备编号作为元件的附属对象，可单独拖动、单独设字体/字号/颜色、可隐藏；偏移随画面内容保存（格式升到 12，旧版照读、按 sld-style 第 6 节自动摆放）；移动元件时文字保持相对位置；双击文字打开文字属性（模态、可撤销）；运行画面按保存的位置画；`canvas_repaint` 自检覆盖文字。
3. **悬停信息卡**（运行主接线图）：有关联的图元停约 0.5 s 弹出、移开即收；内容：设备名与厂站、间隔；每个关联信号（合位、分位、遥控、数据关联、隐藏关联）的描述、当前值与单位、品质（正常/中断/无效/过期）、时标；未确认告警及级别（与 B 同源）；挂牌状态；没关联不弹；外观随运行画面、零 QSS、不露表名列名；客户端补齐遥控、遥脉、遥设名称装载（`RuntimeCatalog`）；编辑器提示保持简短（图元名 + 关联信号描述，不显示实时值）；自检：弹出、内容、无关联不弹、品质变化后刷新。
4. **主接线图右键人工置数/封锁**（等性能分道的置数命令接口，主线通知后再做）：右键有关联的图元「人工置数…」「取消置数」「封锁」「解除封锁」，开关类「置合」「置分」；要操作权限；品质为置数/封锁时图元上有标记（规范写进 sld-style）；悬停信息卡显示置数状态与操作人。
5. **系统维护拆程序** `arp_maint`（标题「系统维护」）：内容是 arp_studio 现在的「系统维护」分区（maint.users、maint.import、maint.dbmaint、maint.connection），复用 arp_studio_core 外框，不复制代码；arp_studio 去掉该分区（studio_check、--help 同步）；只给有维护权限的用户（按现有 access_policy 的位，没有合适的位在报告里提出，不造列）；arp_client「维护工具」加「系统维护」，找程序同 arp_studio；同步 `qt/cmake/products.cmake`、`qt/tools/package-msvc.bat`、`qt/tools/ui-snap.py`（APP_DIRS）、`docs/deploy.md`、`docs/ui/studio-frame.md`（这次由 L6 一并改，提交说明写明）；`--check`、`--snap`、`--help`、`--version`；ctest `maint_frame` 和布局检查；`ctest -R 'studio|maint|client'` 全过。
6. **图标与树形菜单**（用户原话「优化组态界面图标与树形菜单」「图标过于花哨」）：`arp_ui` 图标改朴素统一的单色线框（统一线宽和尺寸，颜色只表示状态），浅色纸面上清楚；现在图标是 `qt/src/ui/icons/<边长>/*.png`（16/24/32/36/48），自检 `tests/icon_check.cpp`，建议加一个 QPainter 画图标的生成器（icon_check 的导出选项）统一重画全部 PNG；组态工具左侧导航树：层级缩进、展开指示、选中与悬停、图标与文字对齐、行高、分区标题；改前改后截图；规范写进 `docs/ui/studio-frame.md`（图标规则一节）。
7. **图元库预览带颜色**（用户原话「画面组态的元件预览应该需要携带颜色」）：编辑画布是黑底（`EditorScene` 调 `setDarkCanvas(true)`，与 ROADMAP、studio-frame、sld-style 一致，无矛盾）；预览用 `SymbolRenderer` 画，背景与画布一致；一次设备按电压等级着色（`SymbolColors::voltage`），曲线、信号灯、压板、目录型标注不取电压色；图元库上方加电压等级选择（缺省 35kV，可选「不着色」，带色块；`SymbolColors::voltageLevels()/voltageName()` 已有），拖到画布的一次设备带所选 `voltageKv`；母线这类扁长图元在小预览里保留最小厚度；自检按色调比对（`studio_check.cpp` 里已有 `pixelsOfHue` 可参考）；自检建议 `arp_canvas_palette_check`（ctest `canvas_palette`，`--snap <目录>` 存预览总表和面板截图）。
8. **图元电压等级自动识别**：有设备关联的从库取 `CFGEQUIP.VOLTID → STDVOLTAGETYPE.VOLTAGENAME`（解析成千伏）；主变高压侧取自身 VOLTID，低压侧库里没有列——取低压侧母线/设备在库里的电压或主变属性里手填（存 `lowVoltageKv`），原系统怎么存待用户回答；按接线推断：从电压已知的图元沿连线传播（经开关、互感器、避雷器等），遇主变停止，接主变上方端子取高压、下方取低压，没连线的按位于主变上方/下方判断；属性窗电压下拉加「自动（按接线）」作缺省并显示推断结果，手工指定优先；冲突写进关联检查和信息输出、双击定位；自检：推断、手工覆盖、冲突。
9. **报表界面**（qt/src/report 的外观与版面）、10. **报文监视界面**（qt/src/proto_page）、11. **历史数据查询**（新界面，告警窗「历史查询」接入，数据走 hisstore 的 HistoryQuery）、12. **曲线查询**（新界面，CURVEVALUE 用 hisstore 的 CurveCodec 解）：**先写设计**（docs/ui/ 下新文件）给主线和用户看，确认后再实现；非视觉的查询逻辑要改 hisstore 或 report 的，写明接口需求交对应分道。主线转来的需求要点：
   - 曲线查询：多点同屏（按 厂站→间隔→装置→点 的树或搜索，从 HTDAYSTORE 登记里选，遥测 SIGTYPE=1、遥脉 SIGTYPE=3），同一时间轴，按单位分多条纵轴；同点不同日期叠加（今日/昨日/上周同日/任选），点间对比，「绝对时间」与「按一天内时刻对齐」切换；竖线游标同时读出各曲线的值与品质，缩放、平移、复位，显示/隐藏、颜色图例；每条曲线的最大/最小（带时间）、平均、时间加权平均、累计/电量增量；秒级、分钟级原始值及按小时/日统计，无效和缺数断开不连线；导出 CSV、存图片；历史与实时滚动切换。
   - 历史数据查询：采样值（选点、时间范围、粒度 原始/分钟/小时/日，表格 时间/值/品质，表尾统计含越限次数与时长，导出、打印，一键「转到曲线」）；事件历史（HTCOSLOG、HTSOELOG、HTBREAKLIMITLOG、HTRLYSOELOG、HTRLYSELFCHECKLOG、HTOPERATIONLOG、SYSERRORINFO、HTUSERLOG、USERLOGINFO、WFHISTORYTICKET、HTVQCLOG、SERVEREXITLOG、HISSIGNDATA、CFGMODIFYLOG）；筛选（时间、厂站/间隔/设备、类别、告警级别、确认状态、关键字），排序、导出，双击打开画面并框出图元；告警窗「历史查询」打开这里并带上当前分类。

## 待用户确认

- 属性窗：「设备」「数值量」以外各种图元的标题、页签、分组（清单见 `docs/ui/studio-frame.md` 4.2 的表）；关联路径末段（遥控「控制」、遥设「设定值」）；隐藏关联取值（暂定遥信为 1 时隐藏）；显示格式 `ddd` 补 0 还是补空格；颜色决策对开关只设显隐。
- 通讯中断白底块上按浅底画（深色墨线条，合红分绿不变），原因是 35kV 黄线在白底上看不清。
- 告警分级：保护事件、SOE、操作记录、系统通讯等分类暂不响不弹；无类型的遥信变位按「告知」。
- `RTDIGITAL.ALARMSIGNALTYPE` 的取值（暂定 0 事故、1 预告、2 告知，常量在 `client/src/alarm_feed.h`）。
- 主变低压侧电压在原系统里怎么存。

## 需要其他分道的接口

- 性能分道：人工置数/封锁的命令接口（任务 4 等它）。
- 数据层（studio 的合成库）：组态工具合成库与合成画面的点不配套（画面绑测试光伏电站的点，库里只有示例 1～3），主线已决定先不动。
- 工程化分道：`launcher.ini.example` 加 arp_soundplay 一段（见上）；`products.cmake` 是否把 arp_soundplay 列为产品（现在清单里只有 studio、client、launcher）。

## 续做时的第一步

1. `git merge lane/l6-ui`（拿主线验收后的最新状态）。
2. `git apply docs/handoff/l6-ui-b-client-wip.patch`，按上面「续做 B 还要」的 1～5 做完 B，编译、`ctest -R 'soundplay|client|canvas|studio'` 全过后单独提交；补丁文件在同一提交里删掉。
3. 构建目录放在会话的暂存目录里（`cmake -S qt -B <构建目录> -DCMAKE_CXX_COMPILER=g++`，`-j2`）；格式化只用 `git clang-format --binary /usr/bin/clang-format HEAD -- qt/src`。
