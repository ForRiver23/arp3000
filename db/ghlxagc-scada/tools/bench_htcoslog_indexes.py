#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""HTCOSLOG 二级索引风暴写入与热查询实测对比脚本。

在临时目录里用 sqlite/01_schema.sql 建立三份独立 SQLite 库：
  1. 无二级索引（仅原主键 LOCALID, REMOTEID）；
  2. 部分索引（SQLite 方案：WHERE FLAGACK = 0）；
  3. 复合索引（对应 MySQL/Oracle/达梦的 B-tree 复合索引形态）。

分别实测：
  - 历史底表写入 + 告警风暴批量写入（256 行/事务）耗时、吞吐与库体积；
  - 单点确认 UPDATE、100 点批量 IN 确认 UPDATE、备机未确认扫描、客户端未确认回溯耗时与执行计划。

用法（在仓库根目录执行，只用 Python 3 标准库）：
    python db/ghlxagc-scada/tools/bench_htcoslog_indexes.py
    python db/ghlxagc-scada/tools/bench_htcoslog_indexes.py --history 100000 --storm 20000
"""

import argparse
import os
import sqlite3
import sys
import tempfile
import time
from pathlib import Path

PROGRAM_NAME = "bench_htcoslog_indexes.py"
PROGRAM_VERSION = "bench_htcoslog_indexes.py 1.0"

ROOT = Path(__file__).resolve().parents[1]
SQLITE_SCHEMA = ROOT / "sqlite" / "01_schema.sql"

INSERT_SQL = (
    'INSERT INTO "HTCOSLOG" ("LOCALID", "REMOTEID", "SITENAME", "BAYNAME", "EQUIPNAME", '
    '"YXID", "YXNAME", "OLDVALUE", "NEWVALUE", "STARTTIME", "BAYID", "EQUIPID", '
    '"MSEC", "SITEID", "FLAGACK", "ACKPERSON") '
    'VALUES (?, 0, ?, ?, ?, ?, ?, ?, ?, ?, 1, 1, ?, 1, ?, ?)'
)


def make_rows(start_id, count, flag_ack, yx_mod):
    ack_person = "op_hist" if flag_ack == 1 else ""
    rows = []
    for i in range(count):
        local_id = start_id + i
        yx_id = (local_id % yx_mod) + 1
        old_val = i & 1
        new_val = 1 - old_val
        rows.append((
            local_id,
            "测试站",
            "测试间隔1",
            "测试开关",
            yx_id,
            "测试遥信%d" % yx_id,
            old_val,
            new_val,
            "2026-12-01 12:00:00",
            i % 1000,
            flag_ack,
            ack_person,
        ))
    return rows


def insert_batches(conn, rows, batch_size):
    t0 = time.perf_counter()
    for offset in range(0, len(rows), batch_size):
        chunk = rows[offset:offset + batch_size]
        conn.execute("BEGIN")
        conn.executemany(INSERT_SQL, chunk)
        conn.execute("COMMIT")
    return (time.perf_counter() - t0) * 1000.0


def measure_ms(fn, rounds):
    samples = []
    for _ in range(rounds):
        t0 = time.perf_counter()
        fn()
        samples.append((time.perf_counter() - t0) * 1000.0)
    samples.sort()
    avg = sum(samples) / len(samples)
    p95 = samples[min(len(samples) - 1, int(len(samples) * 0.95))]
    return avg, p95


def bench_mode(mode, schema_sql, history_rows, storm_rows, unacked_tail, batch_size):
    with tempfile.TemporaryDirectory() as tmp:
        db_path = os.path.join(tmp, "%s.sqlite" % mode)
        conn = sqlite3.connect(db_path, isolation_level=None)
        conn.execute("PRAGMA journal_mode = WAL")
        conn.execute("PRAGMA synchronous = NORMAL")
        conn.executescript(schema_sql)

        if mode == "none":
            conn.execute('DROP INDEX "IDX_HTCOSLOG_UNACK_YX"')
            conn.execute('DROP INDEX "IDX_HTCOSLOG_UNACK_LOCAL"')
        elif mode == "composite":
            conn.execute('DROP INDEX "IDX_HTCOSLOG_UNACK_YX"')
            conn.execute('DROP INDEX "IDX_HTCOSLOG_UNACK_LOCAL"')
            conn.execute(
                'CREATE INDEX "IDX_HTCOSLOG_UNACK_YX" '
                'ON "HTCOSLOG" ("FLAGACK", "YXID", "REMOTEID")'
            )
            conn.execute(
                'CREATE INDEX "IDX_HTCOSLOG_UNACK_LOCAL" '
                'ON "HTCOSLOG" ("FLAGACK", "LOCALID", "REMOTEID")'
            )

        # 1. 已确认历史底表写入
        hist_data = make_rows(1, history_rows, 1, 5000)
        hist_ms = insert_batches(conn, hist_data, batch_size)

        # 2. 告警风暴批量写入（全部为未确认 FLAGACK = 0）
        storm_data = make_rows(history_rows + 1, storm_rows, 0, 2000)
        storm_ms = insert_batches(conn, storm_data, batch_size)

        # 确认掉风暴中大部分行，保留 unacked_tail 行未确认，模拟稳态运行（历史 12 万行，未确认数百行）
        cutoff = history_rows + storm_rows - unacked_tail
        conn.execute("BEGIN")
        conn.execute(
            'UPDATE "HTCOSLOG" SET "FLAGACK" = 1, "ACKPERSON" = ? '
            'WHERE "LOCALID" > ? AND "LOCALID" <= ? AND "REMOTEID" = 0',
            ("op_clear", history_rows, cutoff),
        )
        conn.execute("COMMIT")
        conn.execute("ANALYZE")

        plans = {
            "ack_1": [r[3] for r in conn.execute(
                'EXPLAIN QUERY PLAN UPDATE "HTCOSLOG" SET "FLAGACK" = 1, "ACKPERSON" = \'op\' '
                'WHERE "YXID" = 1 AND "REMOTEID" = 0 AND "FLAGACK" = 0'
            )],
            "ack_in": [r[3] for r in conn.execute(
                'EXPLAIN QUERY PLAN UPDATE "HTCOSLOG" SET "FLAGACK" = 1, "ACKPERSON" = \'op\' '
                'WHERE "YXID" IN (1, 2, 3) AND "REMOTEID" = 0 AND "FLAGACK" = 0'
            )],
            "sync_unack": [r[3] for r in conn.execute(
                'EXPLAIN QUERY PLAN SELECT "LOCALID" FROM "HTCOSLOG" '
                'WHERE "REMOTEID" = 0 AND "FLAGACK" = 0 ORDER BY "LOCALID" DESC LIMIT 1000'
            )],
            "feed_unack": [r[3] for r in conn.execute(
                'EXPLAIN QUERY PLAN SELECT "LOCALID", "YXID" FROM "HTCOSLOG" '
                'WHERE "FLAGACK" = 0 AND "LOCALID" < ? ORDER BY "LOCALID" DESC LIMIT 5000',
                (history_rows + storm_rows,),
            )],
        }

        # 3. 稳态热查询实测（UPDATE 用事务回滚，保证每轮扫描相同规模的未确认集合）
        def run_ack_single():
            conn.execute("BEGIN")
            conn.execute(
                'UPDATE "HTCOSLOG" SET "FLAGACK" = 1, "ACKPERSON" = ? '
                'WHERE "YXID" = ? AND "REMOTEID" = 0 AND "FLAGACK" = 0',
                ("op", (history_rows + storm_rows) % 2000 + 1),
            )
            conn.execute("ROLLBACK")

        in_ids = [((history_rows + storm_rows - k) % 2000) + 1 for k in range(100)]
        in_sql = (
            'UPDATE "HTCOSLOG" SET "FLAGACK" = 1, "ACKPERSON" = ? '
            'WHERE "YXID" IN (%s) AND "REMOTEID" = 0 AND "FLAGACK" = 0'
            % ", ".join("?" for _ in in_ids)
        )
        in_params = ["op"] + in_ids

        def run_ack_batch():
            conn.execute("BEGIN")
            conn.execute(in_sql, in_params)
            conn.execute("ROLLBACK")

        def run_sync_unack():
            conn.execute(
                'SELECT "LOCALID" FROM "HTCOSLOG" '
                'WHERE "REMOTEID" = 0 AND "FLAGACK" = 0 ORDER BY "LOCALID" DESC LIMIT 1000'
            ).fetchall()

        feed_cutoff = history_rows + storm_rows - 10

        def run_feed_unack():
            conn.execute(
                'SELECT "LOCALID", "YXID", "YXNAME", "OLDVALUE", "NEWVALUE", '
                '"STARTTIME", "MSEC", "SITENAME", "BAYNAME", "SITEID", "BAYID" '
                'FROM "HTCOSLOG" WHERE "FLAGACK" = 0 AND "LOCALID" < ? '
                'ORDER BY "LOCALID" DESC LIMIT 5000',
                (feed_cutoff,),
            ).fetchall()

        ack1_avg, ack1_p95 = measure_ms(run_ack_single, 30)
        ack100_avg, ack100_p95 = measure_ms(run_ack_batch, 20)
        sync_avg, sync_p95 = measure_ms(run_sync_unack, 30)
        feed_avg, feed_p95 = measure_ms(run_feed_unack, 20)

        conn.execute("PRAGMA wal_checkpoint(TRUNCATE)")
        conn.close()
        size_mb = os.path.getsize(db_path) / (1024.0 * 1024.0)

        return {
            "mode": mode,
            "hist_ms": hist_ms,
            "hist_rate": history_rows * 1000.0 / hist_ms,
            "storm_ms": storm_ms,
            "storm_rate": storm_rows * 1000.0 / storm_ms,
            "ack1_avg": ack1_avg,
            "ack1_p95": ack1_p95,
            "ack100_avg": ack100_avg,
            "ack100_p95": ack100_p95,
            "sync_avg": sync_avg,
            "sync_p95": sync_p95,
            "feed_avg": feed_avg,
            "feed_p95": feed_p95,
            "size_mb": size_mb,
            "plans": plans,
        }


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(
        prog=PROGRAM_NAME,
        description="HTCOSLOG 二级索引风暴写入与热查询实测对比",
    )
    parser.add_argument("--history", type=int, default=100000, help="已确认历史行数（默认 100000）")
    parser.add_argument("--storm", type=int, default=20000, help="未确认风暴写入行数（默认 20000）")
    parser.add_argument("--unacked", type=int, default=500, help="稳态残留未确认行数（默认 500）")
    parser.add_argument("--batch", type=int, default=256, help="每事务批量写入行数（默认 256）")
    parser.add_argument("--version", action="version", version=PROGRAM_VERSION)
    args = parser.parse_args(argv)

    schema_sql = SQLITE_SCHEMA.read_text(encoding="utf-8")
    results = []
    for mode in ("none", "partial", "composite"):
        results.append(
            bench_mode(mode, schema_sql, args.history, args.storm, args.unacked, args.batch)
        )

    print("SQLite %s | history=%d storm=%d unacked=%d batch=%d" % (
        sqlite3.sqlite_version, args.history, args.storm, args.unacked, args.batch))
    print("%-10s %10s %10s %10s %10s %10s %10s %8s" % (
        "mode", "hist_ms", "storm_ms", "ack1_ms", "ack100_ms", "sync_ms", "feed_ms", "size_MB"))
    for r in results:
        print("%-10s %10.2f %10.2f %10.3f %10.3f %10.3f %10.3f %8.2f" % (
            r["mode"], r["hist_ms"], r["storm_ms"],
            r["ack1_avg"], r["ack100_avg"], r["sync_avg"], r["feed_avg"], r["size_mb"]))
    for r in results:
        print("\n[%s] EXPLAIN QUERY PLAN:" % r["mode"])
        for k, v in r["plans"].items():
            print("  %-12s -> %s" % (k, " ; ".join(v)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
