# history：历史数据查询窗口

查过去的数据：一个或几个测点在一段时间里的采样值和统计（「采样值」页），以及各类事件记录（「事件」页）。版面与交互见 [docs/ui/history-query.md](../../../docs/ui/history-query.md)。客户端「开始 → 应用功能 → 历史查询」和告警窗「历史查询」打开它（`arp_client` 的工具窗）。

## 目标

| 目标 | 类型 | 说明 |
|------|------|------|
| `arp_history` | 库 | `HistoryWindow` 和两页、选点树、事件查询、分段聚合与统计。链 `arp_ui`、`arp_db`、`arp_hisstore_query`、Qt PrintSupport |
| `arp_history_check` | 自检 | ctest `history`（`--check`，临时 SQLite 库）、`history_layout_*`（`--layout-check`，不接库）；`--snap <目录>` 存两页截图 |

## 对应的表

- 历史登记 `HTDAYSTORE`（选点树；`ID` 是 hisstore 的 LINKID，`SIGTYPE` 1 遥测、3 遥脉，`STOREMODE` 1 分钟级、2 秒级），读法和厂站 → 间隔 → 设备 → 点的分组用 hisstore 的 `RegistrationList`，与曲线查询、报表共用一份；历史数据经 hisstore 的 `HistoryQuery` 读 `HTDAYSTORE_DATA`。
- 越限 `HTBREAKLIMITLOG`：采样值页的越限次数与时长、事件页的「越限」。`BREAKLIMITTYPE` 按 scada 的定义（`arp/scada/records.h` 的 `break_limit`）：1、3 上限类，2、4 下限类，5 突变不计。
- 事件 14 类：`HTCOSLOG`、`HTSOELOG`、`HTBREAKLIMITLOG`、`HTRLYSOELOG`、`HTRLYSELFCHECKLOG`、`HTOPERATIONLOG`、`SYSERRORINFO`、`HTUSERLOG`、`USERLOGINFO`、`WFHISTORYTICKET`、`HTVQCLOG`、`SERVEREXITLOG`、`HISSIGNDATA`、`CFGMODIFYLOG` 连 `CFGMODIFYINDEXLOG`（按 `INDEXID`）。每类的时间列、筛选列、内容列在 `src/event_query.cpp` 的类别表里。
- 名称 `CFGSITE`、`CFGBAY`、`CFGEQUIP`（筛选下拉框；五防操作票、挂牌记录只带编号，按编号写名称）。
- 级别 `RTDIGITAL.ALARMSIGNALTYPE`（经 `YXID`），取值同告警窗：0 事故、1 预告、2 告知。
- 确认 `FLAGACK`：1 已确认，0 或空未确认。

## 约定

- **缺省值集中在 `history_limits.h`**：一页 500 条、导出上限 10 万条、采样值最多 8 个点，区间上限（事件一年；分钟、小时、日粒度在后台逐段算，分钟级登记 3 年、有秒级登记 31 天；原始粒度分钟级 31 天、有秒级 7 天；曲线查询一年、有秒级 7 天），表格最多 10 万行、打印最多 5000 行。区间上限按 hisstore 的 `arp_hisstore_query_perf_check` 实测定（数字写在头文件注释里）。
- **取值含义不明的数值列照原值写**：遥信变位前后值、SOE 取值类型、操作类型和结果、登录状态、操作票执行结果、挂牌牌型都写原值；越限类型按 scada 的定义写文字。
- **分段聚合用 hisstore 的按桶聚合**（`HistoryQuery::buckets`）：分钟、小时、日粒度按本机时间对齐的分钟、整点、零点分桶，勾选的点同一组桶一次读、逐段一遍算，不把原始点读进内存；表格只留前 10 万行，表尾统计按整个区间（同一遍算出）。原始粒度用 hisstore 的多登记一次读（`rawRanges`）。取值：平均是时间加权平均，最大、最小、末值；累计——遥测是对时间的积分（值 × 小时），遥脉是表底增量（hisstore 的 `energyDelta`，与曲线、报表同一套），读数变小的那段（回零、换表）不计入并记次数。实现在 `sample_data.h` 的 `querySamples`。
- **查询在后台跑**：采样值页的查询（连同越限记录）交给 hisstore 的 `QueryWorker`，工作线程按宿主那条连接的配置自己开连接读，界面不卡；「查询」键和从曲线打开都是后台查，查完表格和统计自己更新，期间状态行写「正在查询……」；再点查询时没回来的旧查询作废。`runQuery` 是等它查完（自检、脚本用）。登记清单在宿主的连接上读（一次、很快）。
- **各库写法**（`sql_dialect.h`，适配层）：日期参数 oracle、dameng 用 `TO_DATE`，分页 sqlite、mysql 用 `LIMIT … OFFSET`、oracle、dameng 用 `ROWNUM`。
- **多类事件**：各类按时间排好取前 offset+count 条，界面归并（时间相同按毫秒，再按类别次序）后取当前页；排序只按时间。
- **双击定位**：发 `locateRequested(点类, 点号)`；客户端在已打开的主接线图里找绑这个遥信或遥测的第一个图元框出来，找不到时在事件页底说明。

## 自检

| 目标 | ctest 名 | 内容 |
|------|----------|------|
| `arp_history_check` | `history` | 临时 SQLite 库（建库脚本 + `tests/history_fixture.sql` + 关系库后端写的已知曲线 + 520 条遥信变位）：选点树（类型、搜索、最多几个点）、原始粒度的并集与沿用值、小时和日的分段取值与缺数、遥脉每小时增量（回零那段为 0）、统计（最大最小及时刻、有效占比）、越限次数与时长（跨区间开头计交集、没恢复的计到区间末、突变不计、别的点不算）、秒级区间上限、导出 CSV；事件 14 类各自条数和内容、按编号写名称、组态修改连表、多类按毫秒归并、正序倒序、详情、间隔、未确认、关键字、级别（越限不参与）、没有确认列的类别不参与、双击定位信号、导出、分页边界（第 500、501 条，单类和多类）；从告警窗、曲线打开时切到对应页 |
| `arp_history_check` | `history_layout_*` | 不接库，两页在 1920x1080、2560x1440 各缩放下的版面检查 |
