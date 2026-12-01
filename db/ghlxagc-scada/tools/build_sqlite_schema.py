#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""从 source/oracle_structure.sql 生成 SQLite 方言脚本，并核对结构。

只做类型和语法翻译：表名、列名、列顺序、空值属性、缺省值、主键与导出一致。
不建外键。去掉 Data Pump 表 ISA300BAK。

用法（在仓库根目录执行，需要 Python 3，只用标准库）：
    python db/ghlxagc-scada/tools/build_sqlite_schema.py          生成 sqlite/01_schema.sql
    python db/ghlxagc-scada/tools/build_sqlite_schema.py --check  不写文件；核对源与现有脚本一致，
                                                                  并在内存 sqlite3 里建库逐表核对
"""

import argparse
import re
import sqlite3
import sys
from collections import OrderedDict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "source" / "oracle_structure.sql"
OUTPUT = ROOT / "sqlite" / "01_schema.sql"

DROPPED_TABLES = ("ISA300BAK",)

HEADER_RE = re.compile(r"tables=(\d+) primary_keys=(\d+) defaults=(\d+) views=(\d+)")
CREATE_TABLE_RE = re.compile(r'^CREATE TABLE "([^"]+)" \((.*)\)$')
CREATE_VIEW_RE = re.compile(r'^CREATE VIEW "([^"]+)" \(([^)]*)\) AS (SELECT .*) WITH READ ONLY$')
PK_RE = re.compile(r'^ALTER TABLE "([^"]+)" ADD (?:CONSTRAINT "([^"]+)" )?PRIMARY KEY \(([^)]*)\)$')
DEFAULT_RE = re.compile(r'^ALTER TABLE "([^"]+)" MODIFY \("([^"]+)" DEFAULT (-?\d+)\s*\)$')
COLUMN_RE = re.compile(r'^"([^"]+)" ([A-Z0-9_]+(?:\([^)]*\))?)( NOT NULL)?$')
TYPE_RE = re.compile(r"^([A-Z0-9_]+)(?:\(([^)]*)\))?$")

# Oracle 类型 -> SQLite 声明类型。SQLite 按声明类型名决定亲和性，长度和精度不校验。
SIZED_CHAR_MAP = {"VARCHAR2": "VARCHAR", "NVARCHAR2": "NVARCHAR", "CHAR": "CHAR"}


PROGRAM_NAME = "build_sqlite_schema.py"
PROGRAM_VERSION = "build_sqlite_schema.py 1.0"


def fail(message):
    sys.stderr.write(PROGRAM_NAME + ": " + message + "\n")
    raise SystemExit(1)


def map_type(oracle_type):
    m = TYPE_RE.match(oracle_type)
    if not m:
        fail("无法解析类型: " + oracle_type)
    base = m.group(1)
    args = m.group(2)
    if args is not None:
        args = re.sub(r"\s+", "", args)
    if base in SIZED_CHAR_MAP and args is not None and args.isdigit():
        return "%s(%s)" % (SIZED_CHAR_MAP[base], args)
    if base == "NUMBER":
        if args is None:
            return "NUMERIC"
        if args == "*,0":
            return "NUMERIC(38,0)"
        p, s = args.split(",")
        return "NUMERIC(%d,%d)" % (int(p), int(s))
    if base == "FLOAT" and args == "126":
        return "REAL"
    if base == "DATE" and args is None:
        return "DATETIME"
    if base == "BLOB" and args is None:
        return "BLOB"
    fail("没有映射规则的类型: " + oracle_type)


class Table(object):
    def __init__(self, name):
        self.name = name
        self.columns = []  # (列名, Oracle 类型, 是否 NOT NULL)
        self.defaults = OrderedDict()  # 列名 -> 缺省值文本
        self.pk_name = None
        self.pk = []  # 主键列名，按导出顺序

    def column_names(self):
        return [c[0] for c in self.columns]


class View(object):
    def __init__(self, name, columns, select):
        self.name = name
        self.columns = columns
        self.select = select


def split_top_level(body):
    parts = []
    depth = 0
    cur = []
    for ch in body:
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
            if depth < 0:
                fail("括号不配对: " + body[:80])
        if ch == "," and depth == 0:
            parts.append("".join(cur).strip())
            cur = []
        else:
            cur.append(ch)
    if depth != 0:
        fail("括号不配对: " + body[:80])
    parts.append("".join(cur).strip())
    return parts


def parse_source(text):
    header = HEADER_RE.search(text)
    if not header:
        fail("源文件缺少 tables= primary_keys= defaults= views= 头部计数")
    claimed = tuple(int(x) for x in header.groups())

    tables = OrderedDict()
    views = OrderedDict()
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith("--"):
            continue
        if line.startswith("CREATE TABLE"):
            m = CREATE_TABLE_RE.match(line)
            if not m:
                fail("CREATE TABLE 格式不认识: " + line[:120])
            name = m.group(1)
            if name in tables:
                fail("重复的表: " + name)
            table = Table(name)
            for part in split_top_level(m.group(2)):
                cm = COLUMN_RE.match(part)
                if not cm:
                    fail("列定义格式不认识: %s: %s" % (name, part[:120]))
                cname = cm.group(1)
                if cname in table.column_names():
                    fail("重复的列: %s.%s" % (name, cname))
                table.columns.append((cname, cm.group(2), cm.group(3) is not None))
            tables[name] = table
        elif line.startswith("CREATE VIEW"):
            m = CREATE_VIEW_RE.match(line)
            if not m:
                fail("CREATE VIEW 格式不认识: " + line[:120])
            cols = [c.strip().strip('"') for c in m.group(2).split(",")]
            views[m.group(1)] = View(m.group(1), cols, m.group(3))
        elif line.startswith("ALTER TABLE"):
            pm = PK_RE.match(line)
            dm = DEFAULT_RE.match(line)
            if pm:
                tname = pm.group(1)
                if tname not in tables:
                    fail("主键指向未知表: " + tname)
                table = tables[tname]
                if table.pk:
                    fail("同一张表有两个主键: " + tname)
                table.pk_name = pm.group(2)
                table.pk = [c.strip().strip('"') for c in pm.group(3).split(",")]
            elif dm:
                tname = dm.group(1)
                if tname not in tables:
                    fail("缺省值指向未知表: " + tname)
                table = tables[tname]
                if dm.group(2) not in table.column_names():
                    fail("缺省值指向未知列: %s.%s" % (tname, dm.group(2)))
                table.defaults[dm.group(2)] = dm.group(3)
            else:
                fail("ALTER TABLE 格式不认识: " + line[:120])
        else:
            fail("源文件出现无法识别的语句: " + line[:120])

    for table in tables.values():
        for col in table.pk:
            if col not in table.column_names():
                fail("主键列不在表中: %s.%s" % (table.name, col))

    total_tables = len(tables)
    total_pk = sum(1 for t in tables.values() if t.pk)
    total_defaults = sum(len(t.defaults) for t in tables.values())
    actual = (total_tables, total_pk, total_defaults, len(views))
    if actual != claimed:
        fail("源文件计数与头部声明不符: 实际 tables/pk/defaults/views=%s 头部=%s" % (actual, claimed))

    for name in DROPPED_TABLES:
        if name not in tables:
            fail("源文件里找不到要去掉的表: " + name)
        del tables[name]
    # 去掉的表不能被视图引用，否则视图建不起来。
    for view in views.values():
        if "ISA300BAK" in view.select:
            fail("视图引用了被去掉的表: " + view.name)

    return claimed, tables, views


def render_sql(tables, views, claimed):
    business = [t for t in tables.values()]
    business_pk = sum(1 for t in business if t.pk)
    business_defaults = sum(len(t.defaults) for t in business)
    business_columns = sum(len(t.columns) for t in business)
    pk_nullable = 0
    for t in business:
        nn = dict((c[0], c[2]) for c in t.columns)
        pk_nullable += sum(1 for c in t.pk if not nn[c])

    lines = [
        "-- GHLXAGC SQLite 业务库结构",
        "-- 由 tools/build_sqlite_schema.py 从 source/oracle_structure.sql 生成，请勿手改。",
        "-- 导出 GHLXAGC_202312292141，纯结构，没有行数据。",
        "-- 业务表 %d 张，视图 %d 个。已去掉 Data Pump 表 ISA300BAK。主键沿用导出，不建外键。"
        % (len(business), len(views)),
        "-- 只做类型翻译，SQLite 不校验长度和精度。视图没有 WITH READ ONLY，SQLite 视图本身只读。",
        "-- 驱动里 exec 一次只跑一条语句，逐条执行。sqlite3 命令行可用 .read 整文件执行。",
        "",
        "-- TABLES",
    ]
    for t in business:
        items = []
        for name, otype, nn in t.columns:
            parts = ['"%s"' % name, map_type(otype)]
            if name in t.defaults:
                parts.append("DEFAULT %s" % t.defaults[name])
            if nn:
                parts.append("NOT NULL")
            items.append("  " + " ".join(parts))
        if t.pk:
            cols = ", ".join('"%s"' % c for c in t.pk)
            if t.pk_name:
                items.append('  CONSTRAINT "%s" PRIMARY KEY (%s)' % (t.pk_name, cols))
            else:
                items.append("  PRIMARY KEY (%s)" % cols)
        lines.append("-- %s" % t.name)
        lines.append('CREATE TABLE "%s" (' % t.name)
        lines.append(",\n".join(items))
        lines.append(");")
        lines.append("")

    lines.append("-- VIEWS")
    for v in views.values():
        cols = ", ".join('"%s"' % c for c in v.columns)
        lines.append("-- %s" % v.name)
        lines.append('CREATE VIEW "%s" (%s) AS %s;' % (v.name, cols, v.select))
        lines.append("")

    # HTCOSLOG 二级索引：仅针对业务热查询（按点确认与未确认告警扫描），不改表结构与列定义。
    # FLAGACK 列声明 NOT NULL，部分索引 WHERE "FLAGACK" = 0 仅收录未确认行，
    # 已确认历史行不占索引空间，告警风暴写入开销可控。
    lines.append("-- INDEXES")
    lines.append("-- HTCOSLOG")
    lines.append(
        'CREATE INDEX "IDX_HTCOSLOG_UNACK_YX" ON "HTCOSLOG" ("YXID", "REMOTEID") '
        'WHERE "FLAGACK" = 0;'
    )
    lines.append(
        'CREATE INDEX "IDX_HTCOSLOG_UNACK_LOCAL" ON "HTCOSLOG" ("LOCALID", "REMOTEID") '
        'WHERE "FLAGACK" = 0;'
    )
    lines.append("")

    text = "\n".join(lines).rstrip("\n") + "\n"
    for raw in text.splitlines():
        if raw.lstrip().startswith("--") and ";" in raw:
            fail("注释里不能有分号，执行时会被当成语句结束: " + raw)

    summary = {
        "tables": len(business),
        "views": len(views),
        "indexes": 2,
        "primary_keys": business_pk,
        "defaults": business_defaults,
        "columns": business_columns,
        "pk_columns_nullable": pk_nullable,
    }
    return text, summary


def expected_pragma(tables, views):
    """从源模型算出 SQLite 应当呈现的结构，用于和 sqlite3 建出的库对比。"""
    result = {}
    for t in tables.values():
        nn = dict((c[0], c[2]) for c in t.columns)
        result[t.name] = {
            "columns": t.column_names(),
            "notnull": [1 if nn[c] else 0 for c in t.column_names()],
            "defaults": [t.defaults.get(c) for c in t.column_names()],
            "pk": list(t.pk),
        }
    view_cols = dict((v.name, v.columns) for v in views.values())
    return result, view_cols


def verify_with_sqlite(text, tables, views, summary):
    conn = sqlite3.connect(":memory:")
    try:
        conn.executescript(text)
    except sqlite3.Error as exc:
        fail("SQLite 执行脚本失败: %s" % exc)

    table_names = sorted(r[0] for r in conn.execute(
        "SELECT name FROM sqlite_master WHERE type = 'table' ORDER BY name"))
    view_names = sorted(r[0] for r in conn.execute(
        "SELECT name FROM sqlite_master WHERE type = 'view' ORDER BY name"))
    want_tables, want_views = expected_pragma(tables, views)
    if table_names != sorted(want_tables):
        extra = sorted(set(table_names) - set(want_tables))
        missing = sorted(set(want_tables) - set(table_names))
        fail("表集合不一致: 多出 %s，缺少 %s" % (extra, missing))
    if view_names != sorted(want_views):
        fail("视图集合不一致: %s" % view_names)
    if "ISA300BAK" in table_names:
        fail("SQLite 库里不应有 ISA300BAK")

    pk_tables = 0
    defaults = 0
    columns = 0
    for name in table_names:
        want = want_tables[name]
        rows = list(conn.execute('PRAGMA table_info("%s")' % name))
        got_cols = [r[1] for r in rows]
        if got_cols != want["columns"]:
            fail("列名或列顺序不一致: %s" % name)
        got_nn = [r[3] for r in rows]
        if got_nn != want["notnull"]:
            fail("NOT NULL 不一致: %s" % name)
        got_default = [r[4] for r in rows]
        if got_default != want["defaults"]:
            fail("缺省值不一致: %s got=%s want=%s" % (name, got_default, want["defaults"]))
        pk_cols = [r[1] for r in sorted((r for r in rows if r[5] > 0), key=lambda r: r[5])]
        if pk_cols != want["pk"]:
            fail("主键不一致: %s got=%s want=%s" % (name, pk_cols, want["pk"]))
        if want["pk"]:
            pk_tables += 1
        defaults += sum(1 for d in got_default if d is not None)
        columns += len(rows)
        fk = list(conn.execute('PRAGMA foreign_key_list("%s")' % name))
        if fk:
            fail("不应有外键: " + name)

    for name in view_names:
        got = [r[1] for r in conn.execute('PRAGMA table_info("%s")' % name)]
        if got != want_views[name]:
            fail("视图列不一致: %s got=%s want=%s" % (name, got, want_views[name]))
        conn.execute('SELECT * FROM "%s" LIMIT 0' % name).fetchall()

    idx_names = sorted(r[0] for r in conn.execute(
        "SELECT name FROM sqlite_master WHERE type = 'index' AND tbl_name = 'HTCOSLOG' "
        "AND name NOT LIKE 'sqlite_autoindex_%' ORDER BY name"))
    want_indexes = ["IDX_HTCOSLOG_UNACK_LOCAL", "IDX_HTCOSLOG_UNACK_YX"]
    if idx_names != want_indexes:
        fail("HTCOSLOG 二级索引不一致: got=%s want=%s" % (idx_names, want_indexes))

    plan_checks = [
        ("IDX_HTCOSLOG_UNACK_YX",
         'EXPLAIN QUERY PLAN UPDATE "HTCOSLOG" SET "FLAGACK" = 1, "ACKPERSON" = \'op\' '
         'WHERE "YXID" = 1 AND "REMOTEID" = 0 AND "FLAGACK" = 0'),
        ("IDX_HTCOSLOG_UNACK_YX",
         'EXPLAIN QUERY PLAN UPDATE "HTCOSLOG" SET "FLAGACK" = 1, "ACKPERSON" = \'op\' '
         'WHERE "YXID" IN (1, 2, 3) AND "REMOTEID" = 0 AND "FLAGACK" = 0'),
        ("IDX_HTCOSLOG_UNACK_LOCAL",
         'EXPLAIN QUERY PLAN SELECT "LOCALID" FROM "HTCOSLOG" '
         'WHERE "REMOTEID" = 0 AND "FLAGACK" = 0 ORDER BY "LOCALID" DESC LIMIT 1000'),
        ("IDX_HTCOSLOG_UNACK_LOCAL",
         'EXPLAIN QUERY PLAN SELECT "LOCALID", "YXID" FROM "HTCOSLOG" '
         'WHERE "FLAGACK" = 0 AND "LOCALID" < 99999 ORDER BY "LOCALID" DESC LIMIT 5000'),
    ]
    for expected_idx, plan_sql in plan_checks:
        details = " ".join(r[3] for r in conn.execute(plan_sql))
        if expected_idx not in details:
            fail("HTCOSLOG 查询计划未命中 %s: %s" % (expected_idx, details))

    if len(table_names) != summary["tables"]:
        fail("表数不对")
    if pk_tables != summary["primary_keys"]:
        fail("主键表数不对: %d" % pk_tables)
    if defaults != summary["defaults"]:
        fail("缺省值数不对: %d" % defaults)
    if columns != summary["columns"]:
        fail("列数不对: %d" % columns)
    conn.close()
    return {"sqlite_version": sqlite3.sqlite_version, "pk_tables": pk_tables,
            "defaults": defaults, "columns": columns}


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(prog=PROGRAM_NAME, description="生成 SQLite 方言脚本并核对")
    parser.add_argument("--check", action="store_true", help="只核对，不写文件")
    parser.add_argument("--version", action="version", version=PROGRAM_VERSION)
    args = parser.parse_args(argv)

    if not SOURCE.exists():
        fail("找不到源文件: " + str(SOURCE))
    source_text = SOURCE.read_text(encoding="utf-8")
    claimed, tables, views = parse_source(source_text)
    text, summary = render_sql(tables, views, claimed)

    if args.check:
        if not OUTPUT.exists():
            fail("找不到 " + str(OUTPUT) + "，先不带 --check 运行生成")
        existing = OUTPUT.read_text(encoding="utf-8")
        if existing != text:
            fail("sqlite/01_schema.sql 与源结构生成结果不一致，请重新运行本脚本生成")
        check = verify_with_sqlite(text, tables, views, summary)
        print("源文件头部计数 tables=%d primary_keys=%d defaults=%d views=%d（含 ISA300BAK 的导出）"
              % claimed)
        print("生成脚本与现有文件一致: %s" % OUTPUT.name)
        print("sqlite3 %s 建库核对通过: 表 %d 张，视图 %d 个，主键表 %d 张，列 %d 个，缺省值 %d 个"
              % (check["sqlite_version"], summary["tables"], summary["views"],
                 check["pk_tables"], check["columns"], check["defaults"]))
        print("主键列未声明 NOT NULL: %d 个（与导出一致，SQLite 非整数主键允许 NULL）"
              % summary["pk_columns_nullable"])
        return 0

    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    with open(str(OUTPUT), "w", encoding="utf-8", newline="\n") as fh:
        fh.write(text)
    check = verify_with_sqlite(text, tables, views, summary)
    print("已写入 %s：表 %d 张，视图 %d 个，主键 %d，缺省值 %d，列 %d"
          % (OUTPUT.name, summary["tables"], summary["views"], summary["primary_keys"],
             summary["defaults"], summary["columns"]))
    print("sqlite3 %s 建库核对通过" % check["sqlite_version"])
    return 0


if __name__ == "__main__":
    sys.exit(main())
