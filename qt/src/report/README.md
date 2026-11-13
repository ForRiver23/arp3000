# arp_report

Qt 5 Widgets report editor and runner. Persistence uses existing `REPORTMODEL`, `REPORTINFO`, `REPORTINFOU`, `REPORTFILEINFO`, `REPORTFILEINFOU`, `CELLINFO`, `CELLINFOU`, `RPTTIMECELL`, `RPTTIMECELLU`, `WEBREPORT` only (no `para_*` tables). Database I/O is injected through `operate/db`; password is read only from environment variable `ARP_DB_PASSWORD`.

## Build

Standalone:

```bash
cd qt/src/report
cmake -S . -B build
cmake --build build
./build/arp_report_demo
```

Top-level `qt/CMakeLists.txt` may add this directory when present.

## Modes

| Mode | Purpose |
|------|---------|
| Edit | Daily / monthly / yearly design, time axis horizontal or vertical, signal area mapping, formula text |
| Run | Load history, evaluate formulas, show `*` for missing data, export and print |

## Mapping table (code constants → schema)

| Logical field | Table.column | Constant / note |
|---------------|--------------|-----------------|
| Report period | `REPORTINFOU.REPORTTYPE` | `kReportTypeDaily=1`, `kReportTypeMonthly=2`, `kReportTypeYearly=3` |
| Time axis horizontal | `REPORTINFOU.ROWQUERY=1` | `kTimeAxisHorizontal` |
| Time axis vertical | `REPORTINFOU.COLQUERY=1` | `kTimeAxisVertical` |
| Text cell | `CELLINFOU.CELLTYPE` | `kCellTypeText=0` |
| Formula cell | `CELLINFOU.CELLTYPE` + `COMMENT1` | `kCellTypeFormula=1`, text starts with `=` |
| Signal cell | `CELLINFOU.CELLTYPE`, `SIGNALID`, `SIGTYPE`, `VALUETYPE`, `LINKID` | `kCellTypeSignal=2` |
| Time label cell | `CELLINFOU.CELLTYPE` | `kCellTypeTimeLabel=3` |
| Analog history | `HTDAYSTORE.SIGTYPE=1`, `HTDAYSTORE.SIGID` | `kSigTypeAnalog` |
| Energy (kWh) history | `HTDAYSTORE.SIGTYPE=3` | `kSigTypePower` (view `POWERLINKVIEW`) |
| History stat column | `HTDAYSTORE_DATA.*` | `VALUETYPE` → `MAXVALUE`/`MINVALUE`/`AVGVALUE`/`SUMVALUE`/`CURVEVALUE` |
| Time offsets | `RPTTIMECELLU.OFFSETTIME` | paired with `CELLROW`/`CELLCOL` |
| Missing display | run-time only | `*` (`kMissingDisplay`) |

## Formula subset (batch 1)

Supported (Excel 97 style):

- Arithmetic: `+ - * /` and parentheses
- References: `A1`, ranges `A1:B3`
- `SUM`, `AVERAGE`, `MAX`, `MIN`, `COUNT`
- `IF`, `AND`, `OR`, `NOT`
- `ROUND`, `ABS`, `SQRT`, `POWER`, `MOD`

Not supported (Excel 2007+), with alternatives:

| Function | Alternative |
|----------|-------------|
| `IFERROR` | `IF(ISERROR(expr), fallback, expr)` — `ISERROR` not in batch 1; use `IF` on known branches |
| `SUMIFS` | multiple `SUM`/`IF` combinations on separate columns |
| `COUNTIFS` | `COUNT` with explicit `IF` conditions |
| `AVERAGEIFS` | helper column + `AVERAGE` |

This is **not** a full legacy 338-function pack.

## Library constraints

- Target: `arp_report`
- Links: `arp_ui`, `Qt5::Core`, `Qt5::Widgets`
- Strings: 用户可见文案的 `tr()` 源串为中文，公式函数名仍为英文
- 外观：零 QSS，用 `arp_ui` 的纸面调色板、`CommandButton` 角色、`StatusColors`、`TextRoles` 和 `Icons`
