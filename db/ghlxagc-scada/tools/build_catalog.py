#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""从 source/oracle_structure.sql 生成数据库维护用的表目录（C++ 片段）。

表目录列出 139 张业务表的列名、列序、类型、长度、可空、有没有缺省值和主键，以及每张表属于「配置」
还是「历史与日志」。备份、恢复、导入、导出都按它工作，不新建表、不新建列。去掉 Data Pump 表
ISA300BAK（与建库脚本一致）。结构版本是目录规范文本的 SHA-256，写进备份文件，恢复时核对。

用法（在仓库根目录执行，需要 Python 3，只用标准库）：
    python db/ghlxagc-scada/tools/build_catalog.py          生成 qt/src/dbmaint/archive/src/table_catalog.inc
    python db/ghlxagc-scada/tools/build_catalog.py --check  不写文件，核对现有文件与源一致
"""

import argparse
import hashlib
import re
import sys
from pathlib import Path

sys.dont_write_bytecode = True  # 引入同目录的生成器时不在仓库里留 __pycache__
import build_sqlite_schema as schema  # noqa: E402

REPO = Path(__file__).resolve().parents[3]
OUTPUT = REPO / "qt" / "src" / "dbmaint" / "archive" / "src" / "table_catalog.inc"

PROGRAM_NAME = "build_catalog.py"
PROGRAM_VERSION = "build_catalog.py 1.0"

# 历史与日志表（docs/data/backup-design.md 附录 A，用户 2026-11-14 确认）。其余都是配置表。
HISTORY_TABLES = (
    "HTAGVCFILE", "HTBREAKLIMITLOG", "HTCOSLOG", "HTDAYSTORE_DATA", "HTEQUIPCHECKLOG",
    "HTFAULTCURVELOG", "HTFAULTREMLOG", "HTMODIFYINFO", "HTOPERATIONLOG", "HTRLYSELFCHECKLOG",
    "HTRLYSETTINGCONSISTLOG", "HTRLYSETTINGLOG", "HTRLYSOELOG", "HTRLYWAVEANDLOGICLOG",
    "HTSOELOG", "HTUSERLOG", "HTVQCLOG", "HTLOCALID", "HISSIGNDATA", "SYSERRORINFO",
    "SERVEREXITLOG", "USERLOGINFO", "CFGMODIFYINDEXLOG", "CFGMODIFYLOG", "RTMODIFYONLINE",
    "WFHISTORYTICKET", "WEBREPORT", "WEBDATA",
)

TYPE_RE = re.compile(r"^([A-Z0-9_]+)(?:\(([^)]*)\))?$")


def fail(message):
    sys.stderr.write(PROGRAM_NAME + ": " + message + "\n")
    raise SystemExit(1)


def column_type(oracle_type):
    """返回 (类型名, 长度, 精度, 小数位)。长度只对文本，精度和小数位只对 NUMBER(p,s)，没有的写 -1。"""
    m = TYPE_RE.match(oracle_type)
    if not m:
        fail("无法解析类型: " + oracle_type)
    base = m.group(1)
    args = re.sub(r"\s+", "", m.group(2)) if m.group(2) is not None else None
    if base in ("VARCHAR2", "CHAR") and args is not None and args.isdigit():
        return ("ColumnTypeText", int(args), -1, -1)
    if base == "NVARCHAR2" and args is not None and args.isdigit():
        return ("ColumnTypeNText", int(args), -1, -1)
    if base == "NUMBER":
        if args is None:
            return ("ColumnTypeNumber", -1, -1, -1)
        if args == "*,0":
            return ("ColumnTypeNumber", -1, 38, 0)
        p, s = args.split(",")
        return ("ColumnTypeNumber", -1, int(p), int(s))
    if base == "FLOAT" and args == "126":
        return ("ColumnTypeFloat", -1, -1, -1)
    if base == "DATE" and args is None:
        return ("ColumnTypeDate", -1, -1, -1)
    if base == "BLOB" and args is None:
        return ("ColumnTypeBlob", -1, -1, -1)
    fail("没有映射规则的类型: " + oracle_type)
    return None


def canonical_text(tables):
    """结构版本的规范文本：表名、组、主键，每列的名称、类型、长度、精度、小数位、非空。"""
    lines = []
    for table in tables.values():
        group = "history" if table.name in HISTORY_TABLES else "config"
        lines.append("T|%s|%s|%s" % (table.name, group, ",".join(table.pk)))
        for name, oracle_type, not_null in table.columns:
            kind, size, precision, scale = column_type(oracle_type)
            lines.append("C|%s|%s|%d|%d|%d|%d" % (name, kind, size, precision, scale, 1 if not_null else 0))
    return "\n".join(lines) + "\n"


def c_string(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def render(tables):
    for name in HISTORY_TABLES:
        if name not in tables:
            fail("历史与日志分组里的表不在源文件中: " + name)
    version = hashlib.sha256(canonical_text(tables).encode("utf-8")).hexdigest()
    out = []
    out.append("// 由 db/ghlxagc-scada/tools/build_catalog.py 从 db/ghlxagc-scada/source/oracle_structure.sql 生成，")
    out.append("// 不要手改。改源或分组后重新生成，并用 --check 核对。")
    out.append("// 表 %d 张，列 %d 个，历史与日志表 %d 张。" % (
        len(tables), sum(len(t.columns) for t in tables.values()), len(HISTORY_TABLES)))
    out.append("")
    for index, table in enumerate(tables.values()):
        out.append("// %s" % table.name)
        out.append("const CatalogColumn kColumns%d[] = {" % index)
        for name, oracle_type, not_null in table.columns:
            kind, size, precision, scale = column_type(oracle_type)
            # 有没有缺省值不进结构版本（不影响备份里的数据），只给导入判断「不可空又没有缺省值」的列。
            out.append("    {%s, %s, %d, %d, %d, %s, %s}," % (
                c_string(name), kind, size, precision, scale, "true" if not_null else "false",
                "true" if name in table.defaults else "false"))
        out.append("};")
        out.append("")
    out.append("const CatalogTable kCatalogTables[] = {")
    for index, table in enumerate(tables.values()):
        group = "TableGroupHistory" if table.name in HISTORY_TABLES else "TableGroupConfig"
        out.append("    {%s, %s, kColumns%d, %d, %s}," % (
            c_string(table.name), group, index, len(table.columns), c_string(",".join(table.pk))))
    out.append("};")
    out.append("")
    out.append("const int kCatalogTableCount = %d;" % len(tables))
    out.append("const char kCatalogSchemaVersion[] = %s;" % c_string(version))
    return "\n".join(out) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(
        prog=PROGRAM_NAME,
        description="从 oracle_structure.sql 生成数据库维护用的表目录（C++ 片段）。")
    parser.add_argument("--check", action="store_true", help="不写文件，核对现有文件与源一致")
    parser.add_argument("--version", action="version", version=PROGRAM_VERSION)
    args = parser.parse_args(argv)

    text = schema.SOURCE.read_text(encoding="utf-8")
    _, tables, _ = schema.parse_source(text)
    rendered = render(tables)
    if args.check:
        if not OUTPUT.exists():
            fail("找不到 %s，先生成" % OUTPUT)
        current = OUTPUT.read_text(encoding="utf-8")
        if current != rendered:
            fail("%s 与源不一致，重新生成" % OUTPUT)
        print("%s: 表目录与源一致（%d 张表）" % (PROGRAM_NAME, len(tables)))
        return 0
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    with open(OUTPUT, "w", encoding="utf-8", newline="\n") as handle:
        handle.write(rendered)
    print("%s: 已写 %s（%d 张表）" % (PROGRAM_NAME, OUTPUT.relative_to(REPO), len(tables)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
