-- GHLXAGC 历史数据（ClickHouse）
-- 来源：source/oracle_structure.sql 的 HTDAYSTORE_DATA，导出 GHLXAGC_202312292141。只做类型和语法翻译，
-- 表名、列名、列顺序与导出一致。ClickHouse 只存历史数据，配置表仍在 Oracle、达梦或 MySQL 的配置库里。
-- 本脚本不写口令、不含行数据。在现场给定的数据库下执行（HTTP 接口的 database 参数或 USE）。
-- 类型：NUMBER（ID、LINKID）→Int64，其余 NUMBER→Nullable(Float64)，DATE→DateTime（统计时刻可空），
-- BLOB→Nullable(String)。
-- 导出的主键 (LINKID, YMD) 写成排序键。ReplacingMergeTree 按排序键去重，同一段再写一次是覆盖：
-- 合并时留最后写入的一行，读的时候加 FINAL 立即按这个规则去重。按月分区，清理按月份裁剪。
-- 脚本编码 UTF-8。

CREATE TABLE IF NOT EXISTS `HTDAYSTORE_DATA` (
  `ID` Int64 DEFAULT 0,
  `LINKID` Int64,
  `YMD` DateTime,
  `MAXVALUE` Nullable(Float64),
  `MINVALUE` Nullable(Float64),
  `MAXTIME` Nullable(DateTime),
  `MINTIME` Nullable(DateTime),
  `AVGVALUE` Nullable(Float64),
  `SUMVALUE` Nullable(Float64),
  `PEAKVALUE` Nullable(Float64),
  `VALLEYVALUE` Nullable(Float64),
  `CLOCKVALUE` Nullable(String),
  `CLOCKMETER` Nullable(String),
  `CURVEVALUE` Nullable(String)
) ENGINE = ReplacingMergeTree()
PARTITION BY toYYYYMM(`YMD`)
ORDER BY (`LINKID`, `YMD`);
