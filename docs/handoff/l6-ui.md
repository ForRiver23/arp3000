# L6 界面分道交接（2026-11-14 更新）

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
| `f1ba53c` | client：分级闪烁与声音（B）：`alarm_sound`、告警窗「设置」「打印」、任务栏「静音」、告警灯闪烁、画面上确认变位一并确认告警；自检 `client_sound`；`launcher.ini.example` 加 `[arp_soundplay]` |
| `3359720` | canvas、studio：元件与文字描述分离（`NameLabelItem`、文字属性窗、画面内容格式 12）；sld-style 第 6 节 |
| `9711f27` | canvas、client：运行主接线图悬停信息卡（`element_info`、`ElementCard`），运行目录补遥控/遥脉/遥设名称、单位、厂站间隔设备；sld-runtime 第 6 节 |
| `d9e4367` | maint、studio、client：系统维护拆成 `arp_maint`（`StudioProduct`、`registerMaintenance`、`studio_snapshot.h`），任务栏「维护工具 → 系统维护」；自检 `maint_frame`、`maint_layout_*` |
| `af6f20a` | ui、studio、client：界面图标改朴素单色线框（原稿 `qt/src/ui/tests/icon_painter.cpp`，`arp_ui_icon_check --generate-png` 重画），新增 Mute、Folder、Document；导航树缩进、行高、细折线箭头、悬停、节点图标；studio-frame 2.1 |
| `e016f58` | realtime、canvas、client：主接线图右键人工置数/封锁（`LiveDataSource::requestManual/manualState`、`DisplayState.manual`、「置」「封」标记、被拒原因取 `HTOPERATIONLOG.OPERATIONRESULT`、信息卡显示置数与操作人）；sld-style 第 11 节、sld-runtime 第 7 节；置数告警名前缀定为「【置数】」 |

## B 分级闪烁与声音（2026-11-14 完成）

`ffcca7c` 的 `arp_soundplay` 之后，客户端部分单独一个提交：`client/src/alarm_sound.{h,cpp}`（级别映射、本机 ini 设置、`AlarmSoundController`、发给声音进程的 `ChannelSoundSink`）、`alarm_settings_dialog.{h,cpp}`（告警窗「设置」）、告警窗「打印」（预览后打印当前分类）、任务栏「静音」开关与告警灯闪烁、主接线图上确认变位时一并确认告警窗里该点的告警（`SldRefresher::bindingOf`）；自检 `client_sound` 与 `client_check` 里的接线检查；`launcher.ini.example` 加 `[arp_soundplay]` 段（归工程化分道，已在报告里写明）；规范 `docs/ui/alarm-window.md` 第 6 节。

## 剩余任务（按顺序）

1. ~~B 分级闪烁与声音~~（已完成，见上）。
2. ~~元件与文字描述分离~~（已完成，见上表）
3. ~~悬停信息卡~~（已完成，见上表）
4. ~~主接线图右键人工置数/封锁~~（已完成，见上表）
5. ~~系统维护拆程序~~（已完成，见上表）
6. ~~图标与树形菜单~~（已完成，见上表；程序启动图标是否也改朴素，主线在问用户，先不动）
7. **图元库预览带颜色**（进行中：代码已写完，存成补丁 `docs/handoff/l6-ui-palette-wip.patch`，`git apply` 干净；`arp_canvas_palette_check` 48 项已通过，studio_check 的拖放断言已改成「GRAID|名称|35」并核对 voltageKv，**studio_frame 还没跑**）（用户原话「画面组态的元件预览应该需要携带颜色」）：编辑画布是黑底（`EditorScene` 调 `setDarkCanvas(true)`，与 ROADMAP、studio-frame、sld-style 一致，无矛盾）；预览用 `SymbolRenderer` 画，背景与画布一致；一次设备按电压等级着色（`SymbolColors::voltage`），曲线、信号灯、压板、目录型标注不取电压色；图元库上方加电压等级选择（缺省 35kV，可选「不着色」，带色块；`SymbolColors::voltageLevels()/voltageName()` 已有），拖到画布的一次设备带所选 `voltageKv`；母线这类扁长图元在小预览里保留最小厚度；自检按色调比对（`studio_check.cpp` 里已有 `pixelsOfHue` 可参考）；自检建议 `arp_canvas_palette_check`（ctest `canvas_palette`，`--snap <目录>` 存预览总表和面板截图）。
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

- 系统维护的权限：仓库里没有 access_policy，`arp_maint` 只按 `CFGSYSUSERGROUP.SUPERUSERGROUP` 非零映射出的维护角色放行；是否需要更细的「系统维护」权限位。
- 运行画面上没挪过位置的避雷器名称沿用「不标」的约定（编辑画面淡显），是否保持。

## 需要其他分道的接口

- 性能分道：人工置数/封锁的命令接口（任务 4 等它）。
- 数据层（studio 的合成库）：组态工具合成库与合成画面的点不配套（画面绑测试光伏电站的点，库里只有示例 1～3），主线已决定先不动。
- 工程化分道：`products.cmake` 是否把 arp_soundplay 列为产品（arp_maint 已由 L6 加进清单）。
- 图标任务要给 `arp_maint` 画专用的程序图标（现在借用组态工具的）。

## 续做时的第一步

1. `git merge lane/l6-ui`（拿主线验收后的最新状态）。
2. **单跑与 `-j3` 全跑 `front_dispatch`**，核对它在 e016f58 合入基线后的那次失败是否与 e016f58（`LiveDataSource` 加虚函数、`credibilityOf` 不把 0x10/0x20 当无效）有关；有关就修，无关告诉主线。
3. `git apply docs/handoff/l6-ui-palette-wip.patch`（补丁里含新文件 `qt/src/canvas/tests/palette_check.cpp`），编 `arp_studio arp_canvas_palette_check`，跑 `ctest -R 'studio|canvas'` 全过后单独提交，补丁文件同一提交里删掉；规范还没写：在 `docs/ui/studio-frame.md` 4.2「模板」那条补「预览黑底、一次设备按所选电压等级着色、电压等级下拉（缺省 35kV、可选不着色）、拖出数据 GRAID|名称|电压」，canvas README 目标清单加 `canvas_palette`。
4. 接着按「剩余任务」做 8（电压等级自动识别），再做 9～12 的设计稿。
5. 不要用 `git stash`：所有工作树共用一个 `refs/stash`，会拿错别的分道的条目。半成品用临时 WIP 提交或 `git diff > 文件`。
6. 构建目录放在会话的暂存目录里（`cmake -S qt -B <构建目录> -DCMAKE_CXX_COMPILER=g++`，`-j2`）；格式化只用 `git clang-format --binary /usr/bin/clang-format HEAD -- qt/src`。UI 相关自检：`ctest -R 'studio|ui_|canvas|symbols|client|realtime|soundplay|maint'`（要先编 `arp_maint`、`arp_dbmaint_archive_check` 等目标，否则显示 Not Run）。
