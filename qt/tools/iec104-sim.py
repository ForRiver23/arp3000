#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""多端口、多装置 IEC 60870-5-104 子站模拟器（纯 Python 3 标准库 asyncio）。

直接读取配置库（SQLite）中的 CFGCOMMPORT、RTUNITINFO、RTANALOG、RTDIGITAL、RTCONTROL、RTPOWER，
为每个开放的 IEC 104 采集端口启动独立 TCP 监听，并按挂载装置的公共地址（COMMADDR）分别响应：
  - APCI：STARTDT/STOPDT/TESTFR、S 帧确认、I 帧 N(S)/N(R) 序号与 k=12/w=8 滑动窗口流控、t2/t3 定时；
  - ASDU：总召唤（C_IC_NA_1 -> M_SP_NA_1 + M_ME_NC_1，连续地址自动 SQ=1 压缩）、
    电能召唤（C_CI_NA_1 -> M_IT_NA_1）、对时确认（C_CS_NA_1）、
    遥控选择/执行/撤销与设点/步调节（C_SC_NA_1/C_DC_NA_1/C_RC_NA_1/C_SE_*），
    执行后联动更新对应位置遥信或档位遥测并主动推送带 CP56Time2a 时标的 SOE（M_SP_TB_1）；
  - 实时仿真：按光伏电站日照与负荷曲线周期刷新全站遥测（COT=3 合并上送）、累计推进遥脉电量、
    并按可配周期在辅助测试点产生真实 SOE 变位，不干扰主接线一次开关位置。

用法：
  python3 qt/tools/iec104-sim.py --db ~/.local/share/arp3000/sample.sqlite
  python3 qt/tools/iec104-sim.py --db sample.sqlite --bind 127.0.0.1 --tick-ms 1000 --soe-interval 60
  python3 qt/tools/iec104-sim.py --self-test --db sample.sqlite
"""

import argparse
import asyncio
import datetime
import math
import os
import random
import signal
import sqlite3
import struct
import sys
import time

__version__ = "1.0.0"

# IEC 60870-5-104 常量
START_BYTE = 0x68
U_STARTDT_ACT = 0x07
U_STARTDT_CON = 0x0B
U_STOPDT_ACT = 0x13
U_STOPDT_CON = 0x23
U_TESTFR_ACT = 0x43
U_TESTFR_CON = 0x83

M_SP_NA_1 = 1
M_ME_NC_1 = 13
M_IT_NA_1 = 15
M_SP_TB_1 = 30
C_SC_NA_1 = 45
C_DC_NA_1 = 46
C_RC_NA_1 = 47
C_SE_NA_1 = 48
C_SE_NB_1 = 49
C_SE_NC_1 = 50
C_IC_NA_1 = 100
C_CI_NA_1 = 101
C_RD_NA_1 = 102
C_CS_NA_1 = 103
C_TS_TA_1 = 107

COT_SPONT = 3
COT_REQUEST = 5
COT_ACT = 6
COT_ACTCON = 7
COT_DEACT = 8
COT_DEACTCON = 9
COT_ACTTERM = 10
COT_INTROGEN = 20
COT_REQCOGEN = 37
COT_UNKNOWN_TYPE = 44
COT_UNKNOWN_COT = 45
COT_UNKNOWN_CA = 46
COT_UNKNOWN_IOA = 47
COT_NEGATIVE = 0x40

BROADCAST_CA = 0xFFFF
MAX_ASDU_LEN = 240
DEFAULT_K = 12
DEFAULT_W = 8
T2_SEC = 3.0
T3_SEC = 20.0


def encode_cp56_local(dt=None):
    """按本机时间编码 CP56Time2a（与 arp::protocol::encodeCp56 Qt::LocalTime 逐字节一致）。"""
    if dt is None:
        dt = datetime.datetime.now()
    ms = dt.second * 1000 + dt.microsecond // 1000
    dow = dt.isoweekday()  # Monday=1..Sunday=7，与 QDate::dayOfWeek() 一致
    return struct.pack(
        "<HBBBBB",
        ms & 0xFFFF,
        dt.minute & 0x3F,
        dt.hour & 0x1F,
        (dt.day & 0x1F) | ((dow & 0x07) << 5),
        dt.month & 0x0F,
        (dt.year % 100) & 0x7F,
    )


def build_u_frame(control):
    return bytes((START_BYTE, 0x04, control, 0x00, 0x00, 0x00))


def build_s_frame(vr):
    nr_word = (vr & 0x7FFF) << 1
    return struct.pack("<BBBBH", START_BYTE, 0x04, 0x01, 0x00, nr_word)


def build_i_frame(vs, vr, asdu):
    ns_word = (vs & 0x7FFF) << 1
    nr_word = (vr & 0x7FFF) << 1
    return struct.pack("<BBHH", START_BYTE, 4 + len(asdu), ns_word, nr_word) + asdu


def encode_ioa(ioa):
    return bytes((ioa & 0xFF, (ioa >> 8) & 0xFF, (ioa >> 16) & 0xFF))


def pack_asdu_items(type_id, cot, ca, items, elem_size, allow_sq1=True, originator=0):
    """把 [(ioa, payload_bytes), ...] 打包成一条或多条 ASDU（连续地址自动 SQ=1 压缩）。"""
    if not items:
        return []
    ordered = sorted(items, key=lambda x: x[0]) if allow_sq1 else list(items)
    asdus = []
    singles = []

    def flush_singles():
        if not singles:
            return
        max_n = min(127, (MAX_ASDU_LEN - 6) // (3 + elem_size))
        for start in range(0, len(singles), max_n):
            chunk = singles[start : start + max_n]
            hdr = struct.pack("<BBBBH", type_id, len(chunk), cot, originator, ca)
            body = b"".join(encode_ioa(ioa) + payload for ioa, payload in chunk)
            asdus.append(hdr + body)
        singles.clear()

    idx = 0
    total = len(ordered)
    while idx < total:
        run_end = idx + 1
        if allow_sq1:
            while run_end < total and ordered[run_end][0] == ordered[run_end - 1][0] + 1:
                run_end += 1
        pos = idx
        if allow_sq1 and (run_end - pos) >= 2:
            flush_singles()
            max_seq = min(127, (MAX_ASDU_LEN - 9) // elem_size)
            while (run_end - pos) >= 2:
                take = min(max_seq, run_end - pos)
                chunk = ordered[pos : pos + take]
                hdr = struct.pack(
                    "<BBBBH", type_id, 0x80 | len(chunk), cot, originator, ca
                )
                body = encode_ioa(chunk[0][0]) + b"".join(p for _, p in chunk)
                asdus.append(hdr + body)
                pos += take
        while pos < run_end:
            singles.append(ordered[pos])
            pos += 1
        idx = run_end
    flush_singles()
    return asdus


class AnalogPoint:
    __slots__ = (
        "signal_id",
        "ioa",
        "name",
        "base_value",
        "value",
        "alarm_top",
        "alarm_bottom",
        "kind_tag",
        "phase",
    )

    def __init__(self, signal_id, ioa, name, base_value, alarm_top, alarm_bottom):
        self.signal_id = signal_id
        self.ioa = ioa
        self.name = name
        self.base_value = float(base_value)
        self.value = float(base_value)
        self.alarm_top = alarm_top
        self.alarm_bottom = alarm_bottom
        self.phase = (signal_id * 0.37) % (2.0 * math.pi)
        self.kind_tag = self._classify(name)

    @staticmethod
    def _classify(name):
        if "档位" in name or "累计次数" in name:
            return "step"
        if "SOC" in name:
            return "soc"
        if "充放电功率" in name:
            return "bess_p"
        if "COS" in name or "功率因数" in name:
            return "cos"
        if "Fr" in name or "频率" in name:
            return "freq"
        if any(k in name for k in ("Ua", "Ub", "Uc", "电压")):
            return "volt"
        if any(k in name for k in ("温度", "油温", "绕温")):
            return "temp"
        if any(k in name for k in ("辐射", "辐照")):
            return "irrad"
        if "风向" in name:
            return "wind_dir"
        if "风速" in name:
            return "wind"
        if any(k in name for k in ("有功", " P", "Ia", "Ib", "Ic", "电流", "视在功率", "负载率")):
            return "power"
        return "other"


class DigitalPoint:
    __slots__ = ("signal_id", "ioa", "name", "value", "link_ctrl_id", "is_aux_test")

    def __init__(self, signal_id, ioa, name, value, link_ctrl_id):
        self.signal_id = signal_id
        self.ioa = ioa
        self.name = name
        self.value = 1 if int(round(value)) != 0 else 0
        self.link_ctrl_id = int(link_ctrl_id or 0)
        self.is_aux_test = (
            signal_id > 45
            and self.link_ctrl_id == 0
            and ("测试变位" in name or "限功率运行状态" in name or "空调运行状态" in name)
        )


class PowerPoint:
    __slots__ = ("signal_id", "ioa", "name", "value_eng", "times_para", "seq_num")

    def __init__(self, signal_id, ioa, name, value_eng, times_para):
        self.signal_id = signal_id
        self.ioa = ioa
        self.name = name
        self.value_eng = float(value_eng)
        self.times_para = float(times_para) if times_para and times_para != 0.0 else 1.0
        self.seq_num = 0

    def raw_counter(self):
        return int(round(self.value_eng / self.times_para))


class ControlPoint:
    __slots__ = ("ctrl_id", "ioa", "name", "ctrl_type", "linked_yx")

    def __init__(self, ctrl_id, ioa, name, ctrl_type):
        self.ctrl_id = ctrl_id
        self.ioa = ioa
        self.name = name
        self.ctrl_type = int(ctrl_type or 1)
        self.linked_yx = None


class DeviceModel:
    def __init__(self, unit_id, name, comm_addr):
        self.unit_id = unit_id
        self.name = name
        self.comm_addr = comm_addr
        self.ycs = {}  # ioa -> AnalogPoint
        self.yxs = {}  # ioa -> DigitalPoint
        self.yms = {}  # ioa -> PowerPoint
        self.yks = {}  # ioa -> ControlPoint
        self.yc_by_signal = {}
        self.yx_by_ctrl = {}


class PortModel:
    def __init__(self, port_id, name, tcp_port):
        self.port_id = port_id
        self.name = name
        self.tcp_port = tcp_port
        self.devices = {}  # comm_addr -> DeviceModel
        self.connections = set()


def load_station_from_sqlite(db_path):
    """按 arp_config::comm_mount 相同规则装载所有开放 IEC 104 采集口、装置和四遥点。"""
    conn = sqlite3.connect("file:%s?mode=ro" % db_path, uri=True)
    cur = conn.cursor()

    cur.execute(
        'SELECT "PORTID", "PORTLOGICID", "NODEALIAID", "SECTID", "PORTINSECTID", '
        '"PORTNAME", "PARANETPORT" '
        'FROM "CFGCOMMPORT" '
        'WHERE "PORTPROTOCOLID"=104 AND "PORTTYPE"=6 AND "PORTUSAGE"=1 '
        'AND ("IFOPENED" IS NULL OR "IFOPENED"!=0) '
        'ORDER BY "PORTID"'
    )
    port_rows = cur.fetchall()
    ports_by_id = {}
    ports_by_logic = {}
    ports_by_slot = {}
    for pid, plogic, nalia, sect, slot, pname, net_port in port_rows:
        pm = PortModel(int(pid), str(pname or ("PORT%d" % pid)), int(net_port or 2404))
        ports_by_id[int(pid)] = pm
        if plogic is not None and int(plogic) > 0:
            ports_by_logic[int(plogic)] = pm
        if nalia is not None and sect is not None and slot is not None:
            ports_by_slot[(int(nalia), int(sect), int(slot))] = pm

    cur.execute(
        'SELECT "UNITID", "UNITNAME", "NODEALIAID", "SECTID", "PORTLOGICID", '
        '"MAINPORTINSECTID", "COMMADDR", "PORTA" '
        'FROM "RTUNITINFO" ORDER BY "UNITID"'
    )
    units_by_id = {}
    for uid, uname, nalia, sect, plogic, mslot, caddr, porta in cur.fetchall():
        pm = None
        if plogic is not None and int(plogic) in ports_by_logic:
            pm = ports_by_logic[int(plogic)]
        elif nalia is not None and sect is not None and mslot is not None:
            pm = ports_by_slot.get((int(nalia), int(sect), int(mslot)))
        if pm is None:
            continue
        if porta is not None and int(porta) > 0 and len(pm.devices) == 0:
            pm.tcp_port = int(porta)
        ca = int(caddr or uid)
        dev = DeviceModel(int(uid), str(uname or ("UNIT%d" % uid)), ca)
        pm.devices[ca] = dev
        units_by_id[int(uid)] = (pm, dev)

    # 装载遥测（排除 CALCID > 0 的纯计算点）
    cur.execute(
        'SELECT "YCSIGNALID", "UNITID", "POINTID", "YCSIGNALNAME", "REALVALUE", '
        '"ALARMTOP", "ALARMBOTTOM", "CALCID" '
        'FROM "RTANALOG" ORDER BY "YCSIGNALID"'
    )
    for sid, uid, ioa, name, rval, top, bot, calc_id in cur.fetchall():
        if (calc_id or 0) > 0 or int(uid or 0) not in units_by_id:
            continue
        _, dev = units_by_id[int(uid)]
        pt = AnalogPoint(
            int(sid),
            int(ioa or sid),
            str(name or ""),
            0.0 if rval is None else float(rval),
            None if top is None else float(top),
            None if bot is None else float(bot),
        )
        dev.ycs[pt.ioa] = pt
        dev.yc_by_signal[pt.signal_id] = pt

    # 装载遥信（排除 CALCID > 0 的纯计算点）
    cur.execute(
        'SELECT "YXSIGNALID", "UNITID", "POINTID", "YXSIGNALNAME", "REALVALUE", '
        '"LINKCTRLID", "CALCID" '
        'FROM "RTDIGITAL" ORDER BY "YXSIGNALID"'
    )
    for sid, uid, ioa, name, rval, lctrl, calc_id in cur.fetchall():
        if (calc_id or 0) > 0 or int(uid or 0) not in units_by_id:
            continue
        _, dev = units_by_id[int(uid)]
        pt = DigitalPoint(
            int(sid),
            int(ioa or sid),
            str(name or ""),
            0 if rval is None else float(rval),
            lctrl,
        )
        dev.yxs[pt.ioa] = pt
        if pt.link_ctrl_id > 0:
            dev.yx_by_ctrl[pt.link_ctrl_id] = pt

    # 装载遥脉
    cur.execute(
        'SELECT "YMSIGNALID", "UNITID", "POINTID", "YMSIGNALNAME", "REALVALUE", "TIMESPARA" '
        'FROM "RTPOWER" ORDER BY "YMSIGNALID"'
    )
    for sid, uid, ioa, name, rval, tpara in cur.fetchall():
        if int(uid or 0) not in units_by_id:
            continue
        _, dev = units_by_id[int(uid)]
        pt = PowerPoint(
            int(sid),
            int(ioa or sid),
            str(name or ""),
            0.0 if rval is None else float(rval),
            tpara,
        )
        dev.yms[pt.ioa] = pt

    # 装载遥控并关联对应位置遥信
    cur.execute(
        'SELECT "CTRLSIGNALID", "UNITID", "CLOSEPOINTID", "CTRLSIGNALNAME", "CONTROLTYPE" '
        'FROM "RTCONTROL" ORDER BY "CTRLSIGNALID"'
    )
    for cid, uid, ioa, name, ctype in cur.fetchall():
        if int(uid or 0) not in units_by_id:
            continue
        _, dev = units_by_id[int(uid)]
        ctrl = ControlPoint(int(cid), int(ioa or cid), str(name or ""), ctype)
        ctrl.linked_yx = dev.yx_by_ctrl.get(ctrl.ctrl_id)
        dev.yks[ctrl.ioa] = ctrl

    conn.close()
    return [pm for pm in ports_by_id.values() if pm.devices]


class Iec104Connection:
    """单条 TCP 连接上的 IEC 60870-5-104 子站会话（支持一端口多 COMMADDR 与 k/w 窗口流控）。"""

    def __init__(self, port_model, reader, writer, stats):
        self.port_model = port_model
        self.reader = reader
        self.writer = writer
        self.stats = stats
        self.peer = writer.get_extra_info("peername")
        self.started = False
        self.closed = False
        self.vs = 0
        self.vr = 0
        self.peer_nr = 0
        self.recv_since_ack = 0
        self.last_rx_time = time.monotonic()
        self.t2_deadline = None
        self.high_queue = []
        self.low_queue = []
        self.selected = {}  # (ca, ioa) -> (type_id, deadline)
        self.rx_buf = bytearray()

    def unacked_count(self):
        return (self.vs - self.peer_nr) & 0x7FFF

    def write_raw(self, frame):
        if self.closed:
            return
        try:
            self.writer.write(frame)
            self.stats["tx_frames"] += 1
        except Exception:
            self.closed = True

    def send_s_ack(self):
        self.write_raw(build_s_frame(self.vr))
        self.recv_since_ack = 0
        self.t2_deadline = None

    def enqueue_asdu(self, asdu, high=False):
        if not self.started and not high:
            return
        target = self.high_queue if high else self.low_queue
        if len(target) >= 4096:
            # 防止对端长期暂停时低优先级队列无限膨胀
            if not high:
                del target[: len(target) - 2048]
        target.append(asdu)
        self.flush_queues()

    def flush_queues(self):
        if self.closed or not self.started:
            return
        while self.unacked_count() < DEFAULT_K:
            if self.high_queue:
                asdu = self.high_queue.pop(0)
            elif self.low_queue:
                asdu = self.low_queue.pop(0)
            else:
                break
            frame = build_i_frame(self.vs, self.vr, asdu)
            self.vs = (self.vs + 1) & 0x7FFF
            self.recv_since_ack = 0
            self.t2_deadline = None
            self.write_raw(frame)

    def handle_u(self, ctrl):
        if ctrl == U_STARTDT_ACT:
            self.started = True
            self.write_raw(build_u_frame(U_STARTDT_CON))
            self.flush_queues()
        elif ctrl == U_STOPDT_ACT:
            if self.recv_since_ack > 0:
                self.send_s_ack()
            self.started = False
            self.write_raw(build_u_frame(U_STOPDT_CON))
        elif ctrl == U_TESTFR_ACT:
            self.write_raw(build_u_frame(U_TESTFR_CON))

    def handle_s(self, nr):
        self.peer_nr = nr
        self.flush_queues()

    def mirror_asdu(self, asdu, cot, negative=False):
        buf = bytearray(asdu)
        if len(buf) >= 3:
            buf[2] = (cot & 0x3F) | (COT_NEGATIVE if negative else 0x00)
        self.enqueue_asdu(bytes(buf), high=True)

    def answer_gi(self, ca, qoi, originator):
        targets = (
            list(self.port_model.devices.values())
            if ca == BROADCAST_CA
            else ([self.port_model.devices[ca]] if ca in self.port_model.devices else [])
        )
        if not targets:
            asdu = struct.pack("<BBBBH", C_IC_NA_1, 1, COT_UNKNOWN_CA | COT_NEGATIVE, originator, ca)
            asdu += encode_ioa(0) + bytes((qoi,))
            self.enqueue_asdu(asdu, high=True)
            return

        self.stats["gi_count"] += 1
        for dev in targets:
            dca = dev.comm_addr
            actcon = (
                struct.pack("<BBBBH", C_IC_NA_1, 1, COT_ACTCON, originator, dca)
                + encode_ioa(0)
                + bytes((qoi,))
            )
            self.enqueue_asdu(actcon, high=True)

            yx_items = [(pt.ioa, bytes((1 if pt.value else 0,))) for pt in dev.yxs.values()]
            for asdu in pack_asdu_items(
                M_SP_NA_1, COT_INTROGEN, dca, yx_items, 1, allow_sq1=True, originator=originator
            ):
                self.enqueue_asdu(asdu, high=False)

            yc_items = [
                (pt.ioa, struct.pack("<fB", pt.value, 0x00)) for pt in dev.ycs.values()
            ]
            for asdu in pack_asdu_items(
                M_ME_NC_1, COT_INTROGEN, dca, yc_items, 5, allow_sq1=True, originator=originator
            ):
                self.enqueue_asdu(asdu, high=False)

            actterm = (
                struct.pack("<BBBBH", C_IC_NA_1, 1, COT_ACTTERM, originator, dca)
                + encode_ioa(0)
                + bytes((qoi,))
            )
            self.enqueue_asdu(actterm, high=False)

    def answer_ci(self, ca, qcc, originator):
        targets = (
            list(self.port_model.devices.values())
            if ca == BROADCAST_CA
            else ([self.port_model.devices[ca]] if ca in self.port_model.devices else [])
        )
        if not targets:
            asdu = struct.pack("<BBBBH", C_CI_NA_1, 1, COT_UNKNOWN_CA | COT_NEGATIVE, originator, ca)
            asdu += encode_ioa(0) + bytes((qcc,))
            self.enqueue_asdu(asdu, high=True)
            return

        self.stats["ci_count"] += 1
        for dev in targets:
            dca = dev.comm_addr
            actcon = (
                struct.pack("<BBBBH", C_CI_NA_1, 1, COT_ACTCON, originator, dca)
                + encode_ioa(0)
                + bytes((qcc,))
            )
            self.enqueue_asdu(actcon, high=True)

            ym_items = []
            for pt in dev.yms.values():
                pt.seq_num = (pt.seq_num + 1) & 0x1F
                ym_items.append((pt.ioa, struct.pack("<iB", pt.raw_counter(), pt.seq_num)))
            for asdu in pack_asdu_items(
                M_IT_NA_1, COT_REQCOGEN, dca, ym_items, 5, allow_sq1=True, originator=originator
            ):
                self.enqueue_asdu(asdu, high=False)

            actterm = (
                struct.pack("<BBBBH", C_CI_NA_1, 1, COT_ACTTERM, originator, dca)
                + encode_ioa(0)
                + bytes((qcc,))
            )
            self.enqueue_asdu(actterm, high=False)

    def handle_command(self, type_id, cot, ca, asdu):
        if ca not in self.port_model.devices:
            self.mirror_asdu(asdu, COT_UNKNOWN_CA, negative=True)
            return
        if len(asdu) < 10:
            self.mirror_asdu(asdu, COT_UNKNOWN_COT, negative=True)
            return
        dev = self.port_model.devices[ca]
        ioa = asdu[6] | (asdu[7] << 8) | (asdu[8] << 16)
        ctrl = dev.yks.get(ioa)
        if ctrl is None:
            self.mirror_asdu(asdu, COT_UNKNOWN_IOA, negative=True)
            return

        if cot == COT_DEACT:
            self.selected.pop((ca, ioa), None)
            self.mirror_asdu(asdu, COT_DEACTCON, negative=False)
            return
        if cot != COT_ACT:
            self.mirror_asdu(asdu, COT_UNKNOWN_COT, negative=True)
            return

        if type_id in (C_SC_NA_1, C_DC_NA_1, C_RC_NA_1):
            info_byte = asdu[9]
            is_select = (info_byte & 0x80) != 0
        elif type_id in (C_SE_NA_1, C_SE_NB_1) and len(asdu) >= 12:
            info_byte = asdu[11]
            is_select = (info_byte & 0x80) != 0
        elif type_id == C_SE_NC_1 and len(asdu) >= 14:
            info_byte = asdu[13]
            is_select = (info_byte & 0x80) != 0
        else:
            self.mirror_asdu(asdu, COT_UNKNOWN_TYPE, negative=True)
            return

        self.stats["yk_count"] += 1
        if is_select:
            self.selected[(ca, ioa)] = (type_id, time.monotonic() + 60.0)
            self.mirror_asdu(asdu, COT_ACTCON, negative=False)
            return

        # 执行阶段：先回 ACTCON，更新仿真状态，再回 ACTTERM 并主动上送 SOE / YC 变化
        self.selected.pop((ca, ioa), None)
        self.mirror_asdu(asdu, COT_ACTCON, negative=False)
        self.mirror_asdu(asdu, COT_ACTTERM, negative=False)

        if type_id == C_SC_NA_1 and ctrl.linked_yx is not None:
            new_val = 1 if (info_byte & 0x01) != 0 else 0
            self._apply_yx_change(dev, ctrl.linked_yx, new_val)
        elif type_id == C_DC_NA_1 and ctrl.linked_yx is not None:
            dcs = info_byte & 0x03
            if dcs in (1, 2):
                self._apply_yx_change(dev, ctrl.linked_yx, 1 if dcs == 2 else 0)
        elif type_id == C_RC_NA_1:
            rcs = info_byte & 0x03
            # 主变档位步调节（YCSIGNALID=4）
            tap = dev.yc_by_signal.get(4)
            if tap is not None and rcs in (1, 2):
                delta = 1.0 if rcs == 2 else -1.0
                tap.value = max(1.0, min(17.0, tap.value + delta))
                tap.base_value = tap.value
                self._broadcast_yc(dev, [tap])
        elif type_id == C_SE_NC_1 and len(asdu) >= 14:
            target_val = struct.unpack_from("<f", asdu, 9)[0]
            # SVG 无功设定（YCSIGNALID=44）
            svg_q = dev.yc_by_signal.get(44)
            if svg_q is not None and math.isfinite(target_val):
                svg_q.base_value = max(-10.0, min(10.0, float(target_val)))
                svg_q.value = svg_q.base_value
                self._broadcast_yc(dev, [svg_q])

    def _apply_yx_change(self, dev, yx_pt, new_val):
        yx_pt.value = 1 if new_val else 0
        payload = bytes((yx_pt.value,)) + encode_cp56_local()
        asdu = (
            struct.pack("<BBBBH", M_SP_TB_1, 1, COT_SPONT, 0, dev.comm_addr)
            + encode_ioa(yx_pt.ioa)
            + payload
        )
        for conn in list(self.port_model.connections):
            conn.enqueue_asdu(asdu, high=True)

    def _broadcast_yc(self, dev, pts):
        items = [(pt.ioa, struct.pack("<fB", pt.value, 0x00)) for pt in pts]
        asdus = pack_asdu_items(M_ME_NC_1, COT_SPONT, dev.comm_addr, items, 5, allow_sq1=True)
        for conn in list(self.port_model.connections):
            for asdu in asdus:
                conn.enqueue_asdu(asdu, high=False)

    def handle_i(self, ns, nr, asdu):
        self.peer_nr = nr
        self.vr = (ns + 1) & 0x7FFF
        self.recv_since_ack += 1
        if self.t2_deadline is None:
            self.t2_deadline = time.monotonic() + T2_SEC

        if len(asdu) >= 6:
            type_id = asdu[0]
            cot = asdu[2] & 0x3F
            originator = asdu[3]
            ca = struct.unpack_from("<H", asdu, 4)[0]
            if type_id == C_IC_NA_1 and cot == COT_ACT and len(asdu) >= 10:
                self.answer_gi(ca, asdu[9], originator)
            elif type_id == C_CI_NA_1 and cot == COT_ACT and len(asdu) >= 10:
                self.answer_ci(ca, asdu[9], originator)
            elif type_id == C_CS_NA_1 and cot == COT_ACT:
                self.mirror_asdu(asdu, COT_ACTCON, negative=False)
            elif type_id == C_TS_TA_1 and cot == COT_ACT:
                self.mirror_asdu(asdu, COT_ACTCON, negative=False)
            elif type_id in (C_SC_NA_1, C_DC_NA_1, C_RC_NA_1, C_SE_NA_1, C_SE_NB_1, C_SE_NC_1):
                self.handle_command(type_id, cot, ca, asdu)
            else:
                self.mirror_asdu(asdu, COT_UNKNOWN_TYPE, negative=True)

        self.flush_queues()
        if self.recv_since_ack >= DEFAULT_W:
            self.send_s_ack()

    def process_bytes(self, data):
        self.last_rx_time = time.monotonic()
        self.rx_buf.extend(data)
        pos = 0
        size = len(self.rx_buf)
        while pos < size:
            if self.rx_buf[pos] != START_BYTE:
                pos += 1
                continue
            if size - pos < 2:
                break
            length = self.rx_buf[pos + 1]
            if length < 4 or length > 253:
                pos += 1
                continue
            if size - pos < 2 + length:
                break
            frame = bytes(self.rx_buf[pos : pos + 2 + length])
            pos += 2 + length
            self.stats["rx_frames"] += 1
            c0, c1, c2, c3 = frame[2], frame[3], frame[4], frame[5]
            if (c0 & 0x01) == 0:
                ns = ((c0 | (c1 << 8)) >> 1) & 0x7FFF
                nr = ((c2 | (c3 << 8)) >> 1) & 0x7FFF
                self.handle_i(ns, nr, frame[6:])
            elif (c0 & 0x03) == 0x01:
                nr = ((c2 | (c3 << 8)) >> 1) & 0x7FFF
                self.handle_s(nr)
            else:
                self.handle_u(c0)
        if pos > 0:
            del self.rx_buf[:pos]

    async def tick_timers(self):
        now = time.monotonic()
        if self.t2_deadline is not None and now >= self.t2_deadline and self.recv_since_ack > 0:
            self.send_s_ack()
        if now - self.last_rx_time >= T3_SEC:
            self.last_rx_time = now
            self.write_raw(build_u_frame(U_TESTFR_ACT))
        self.flush_queues()
        if not self.closed:
            try:
                await self.writer.drain()
            except Exception:
                self.closed = True

    async def serve(self):
        self.port_model.connections.add(self)
        try:
            while not self.closed:
                try:
                    data = await asyncio.wait_for(self.reader.read(4096), timeout=0.5)
                except asyncio.TimeoutError:
                    await self.tick_timers()
                    continue
                if not data:
                    break
                self.process_bytes(data)
                try:
                    await self.writer.drain()
                except Exception:
                    break
        finally:
            self.closed = True
            self.port_model.connections.discard(self)
            try:
                self.writer.close()
                await self.writer.wait_closed()
            except Exception:
                pass


class Iec104Simulator:
    def __init__(self, ports, bind_host, tick_ms, soe_interval_sec, seed=42):
        self.ports = ports
        self.bind_host = bind_host
        self.tick_sec = max(0.2, tick_ms / 1000.0)
        self.soe_interval_sec = max(0.0, float(soe_interval_sec))
        self.rng = random.Random(seed)
        self.servers = []
        self.stop_event = asyncio.Event()
        self.stats = {"rx_frames": 0, "tx_frames": 0, "gi_count": 0, "ci_count": 0, "yk_count": 0}
        self._aux_yx_pool = []
        for pm in self.ports:
            for dev in pm.devices.values():
                for yx in dev.yxs.values():
                    if yx.is_aux_test:
                        self._aux_yx_pool.append((pm, dev, yx))

    def _safe_clamp(self, pt, candidate):
        if pt.alarm_top is not None and pt.alarm_bottom is not None:
            margin = max(0.02, (pt.alarm_top - pt.alarm_bottom) * 0.08)
            lo = pt.alarm_bottom + margin
            hi = pt.alarm_top - margin
            if lo < hi:
                return max(lo, min(hi, candidate))
        return candidate

    def step_simulation(self, elapsed_sec, dt_sec, update_energy):
        """平滑演化全站约 480 个遥测与 40 个遥脉值，使光伏主接线图、曲线与报表真实流动。"""
        # 缓慢日光/负荷包络（约 6 分钟一个平滑波动周期，幅度 ±8%）
        solar_wave = 1.0 + 0.08 * math.sin(elapsed_sec * 2.0 * math.pi / 360.0)
        # 先计算 5 条光伏集电线有功，供 844/501/关口表保持物理一致
        feeder_p_sum = 0.0
        feeder_ids = {19, 23, 27, 31, 35}
        changed_by_port = []

        for pm in self.ports:
            port_yc_batches = []
            port_ym_batches = []
            for dev in pm.devices.values():
                dev_yc = []
                for pt in dev.ycs.values():
                    if pt.kind_tag == "step":
                        continue
                    jitter = self.rng.uniform(-1.0, 1.0)
                    if pt.kind_tag == "freq":
                        cand = 50.0 + 0.025 * math.sin(elapsed_sec * 0.15 + pt.phase) + jitter * 0.008
                    elif pt.kind_tag == "soc":
                        cand = pt.base_value + 2.5 * math.sin(elapsed_sec * 0.03 + pt.phase) + jitter * 0.15
                    elif pt.kind_tag == "bess_p":
                        cand = pt.base_value + 0.18 * math.sin(elapsed_sec * 0.05 + pt.phase) + jitter * 0.03
                    elif pt.kind_tag == "cos":
                        cand = pt.base_value + 0.003 * math.sin(elapsed_sec * 0.1 + pt.phase) + jitter * 0.001
                        cand = max(0.95, min(0.999, cand))
                    elif pt.kind_tag == "volt":
                        cand = pt.base_value * (1.0 + 0.003 * math.sin(elapsed_sec * 0.08 + pt.phase) + jitter * 0.0015)
                    elif pt.kind_tag == "temp":
                        cand = pt.base_value + 1.2 * math.sin(elapsed_sec * 0.02 + pt.phase) + jitter * 0.15
                    elif pt.kind_tag == "irrad":
                        cand = pt.base_value * solar_wave + jitter * 4.0
                    elif pt.kind_tag == "wind_dir":
                        cand = (pt.base_value + 12.0 * math.sin(elapsed_sec * 0.06 + pt.phase) + jitter * 1.5) % 360.0
                    elif pt.kind_tag == "wind":
                        cand = max(0.2, pt.base_value + 0.8 * math.sin(elapsed_sec * 0.12 + pt.phase) + jitter * 0.25)
                    elif pt.kind_tag == "power":
                        cand = pt.base_value * solar_wave * (1.0 + jitter * 0.012)
                    else:
                        cand = pt.base_value * (1.0 + jitter * 0.008)

                    new_val = round(self._safe_clamp(pt, cand), 3)
                    if pt.signal_id in feeder_ids:
                        feeder_p_sum += new_val
                    if abs(new_val - pt.value) >= 1e-4:
                        pt.value = new_val
                        dev_yc.append((pt.ioa, struct.pack("<fB", pt.value, 0x00)))
                if dev_yc:
                    port_yc_batches.append((dev, dev_yc))

                if update_energy and dev.yms:
                    dev_ym = []
                    for ym in dev.yms.values():
                        # 典型增长速率（约 0.001..0.015 MWh/秒，保证长期递增且不过快）
                        inc_mw = 35.0 if "844" in ym.name or "关口" in ym.name else 8.0
                        ym.value_eng += inc_mw * dt_sec / 3600.0
                        ym.seq_num = (ym.seq_num + 1) & 0x1F
                        dev_ym.append((ym.ioa, struct.pack("<iB", ym.raw_counter(), ym.seq_num)))
                    if dev_ym:
                        port_ym_batches.append((dev, dev_ym))

            changed_by_port.append((pm, port_yc_batches, port_ym_batches))

        # 同步 844 P (YCSIGNALID=10) 与 501 P (YCSIGNALID=39) 到 5 条集电线之和（减轻微损耗），保证站级潮流平衡
        if feeder_p_sum > 1.0:
            for pm, yc_batches, _ in changed_by_port:
                for dev, items in yc_batches:
                    for sig_id, loss in ((10, 0.45), (39, 0.15)):
                        pt = dev.yc_by_signal.get(sig_id)
                        if pt is not None:
                            pt.value = round(max(0.5, feeder_p_sum - loss), 3)
                            for idx, (ioa, _) in enumerate(items):
                                if ioa == pt.ioa:
                                    items[idx] = (ioa, struct.pack("<fB", pt.value, 0x00))
                                    break

        # 发送给所有已建立 STARTDT 的主站连接
        for pm, yc_batches, ym_batches in changed_by_port:
            if not pm.connections:
                continue
            for dev, yc_items in yc_batches:
                asdus = pack_asdu_items(M_ME_NC_1, COT_SPONT, dev.comm_addr, yc_items, 5, allow_sq1=True)
                for conn in list(pm.connections):
                    if conn.started:
                        for asdu in asdus:
                            conn.enqueue_asdu(asdu, high=False)
            for dev, ym_items in ym_batches:
                asdus = pack_asdu_items(M_IT_NA_1, COT_SPONT, dev.comm_addr, ym_items, 5, allow_sq1=True)
                for conn in list(pm.connections):
                    if conn.started:
                        for asdu in asdus:
                            conn.enqueue_asdu(asdu, high=False)

    def emit_periodic_soe(self):
        if not self._aux_yx_pool:
            return
        pm, dev, yx = self.rng.choice(self._aux_yx_pool)
        if not pm.connections:
            return
        yx.value = 0 if yx.value else 1
        payload = bytes((yx.value,)) + encode_cp56_local()
        asdu = (
            struct.pack("<BBBBH", M_SP_TB_1, 1, COT_SPONT, 0, dev.comm_addr)
            + encode_ioa(yx.ioa)
            + payload
        )
        for conn in list(pm.connections):
            if conn.started:
                conn.enqueue_asdu(asdu, high=True)

    async def start_servers(self):
        for pm in self.ports:
            async def _on_connect(reader, writer, model=pm):
                conn = Iec104Connection(model, reader, writer, self.stats)
                await conn.serve()

            server = await asyncio.start_server(_on_connect, self.bind_host, pm.tcp_port)
            self.servers.append(server)

    async def stop_servers(self):
        for pm in self.ports:
            for conn in list(pm.connections):
                conn.closed = True
                try:
                    conn.writer.close()
                except Exception:
                    pass
        for srv in self.servers:
            srv.close()
            await srv.wait_closed()
        self.servers.clear()

    def print_banner(self):
        total_dev = 0
        total_yc = total_yx = total_yk = total_ym = 0
        print(
            "iec104-sim: 启动监听 bind=%s tick=%dms soe=%.0fs 端口=%d"
            % (self.bind_host, int(self.tick_sec * 1000), self.soe_interval_sec, len(self.ports)),
            flush=True,
        )
        for pm in self.ports:
            p_yc = sum(len(d.ycs) for d in pm.devices.values())
            p_yx = sum(len(d.yxs) for d in pm.devices.values())
            p_yk = sum(len(d.yks) for d in pm.devices.values())
            p_ym = sum(len(d.yms) for d in pm.devices.values())
            total_dev += len(pm.devices)
            total_yc += p_yc
            total_yx += p_yx
            total_yk += p_yk
            total_ym += p_ym
            cas = ",".join(str(ca) for ca in sorted(pm.devices.keys()))
            print(
                "  [%s] tcp://%s:%d | 装置=%d (CA=%s) | YC=%d YX=%d YK=%d YM=%d"
                % (pm.name, self.bind_host, pm.tcp_port, len(pm.devices), cas, p_yc, p_yx, p_yk, p_ym),
                flush=True,
            )
        print(
            "iec104-sim: 合计 装置=%d | YC=%d YX=%d YK=%d YM=%d (四遥=%d)"
            % (total_dev, total_yc, total_yx, total_yk, total_ym, total_yc + total_yx + total_yk + total_ym),
            flush=True,
        )

    async def run(self, status_interval_sec=30.0):
        await self.start_servers()
        self.print_banner()
        start_mono = time.monotonic()
        last_energy = start_mono
        last_soe = start_mono
        last_status = start_mono
        try:
            while not self.stop_event.is_set():
                try:
                    await asyncio.wait_for(self.stop_event.wait(), timeout=self.tick_sec)
                    break
                except asyncio.TimeoutError:
                    pass
                now = time.monotonic()
                upd_energy = (now - last_energy) >= 5.0
                dt_e = now - last_energy
                if upd_energy:
                    last_energy = now
                self.step_simulation(now - start_mono, dt_e, upd_energy)
                if self.soe_interval_sec > 0.0 and (now - last_soe) >= self.soe_interval_sec:
                    last_soe = now
                    self.emit_periodic_soe()
                if status_interval_sec > 0.0 and (now - last_status) >= status_interval_sec:
                    last_status = now
                    active_links = sum(len(pm.connections) for pm in self.ports)
                    print(
                        "iec104-sim: 运行 %.0fs | 活动连接=%d | RX=%d TX=%d GI=%d CI=%d YK=%d"
                        % (
                            now - start_mono,
                            active_links,
                            self.stats["rx_frames"],
                            self.stats["tx_frames"],
                            self.stats["gi_count"],
                            self.stats["ci_count"],
                            self.stats["yk_count"],
                        ),
                        flush=True,
                    )
        finally:
            await self.stop_servers()


async def run_self_test(db_path):
    """内置回环自检：对每个端口执行 STARTDT -> 多 CA 总召唤/电度召唤 -> 遥控 SBO 闭环校验。"""
    ports = load_station_from_sqlite(db_path)
    if not ports:
        print("iec104-sim: SELF_TEST_FAIL 库中没有可用的 IEC 104 采集端口", file=sys.stderr)
        return 1
    # 自检使用临时端口避免冲突
    for idx, pm in enumerate(ports):
        pm.tcp_port = 0
    sim = Iec104Simulator(ports, "127.0.0.1", 500, 0.0)
    await sim.start_servers()
    try:
        actual_ports = [srv.sockets[0].getsockname()[1] for srv in sim.servers]
        total_yc_rx = 0
        total_yx_rx = 0
        total_ym_rx = 0
        yk_verified = False

        for pm, tcp_port in zip(ports, actual_ports):
            reader, writer = await asyncio.open_connection("127.0.0.1", tcp_port)
            try:
                writer.write(build_u_frame(U_STARTDT_ACT))
                await writer.drain()
                resp = await asyncio.wait_for(reader.readexactly(6), timeout=3.0)
                if resp != build_u_frame(U_STARTDT_CON):
                    raise RuntimeError("STARTDT CON 异常: %r" % (resp,))

                vs = 0
                vr = 0
                rx_since_ack = 0

                async def read_apdu():
                    nonlocal vr, rx_since_ack
                    head = await asyncio.wait_for(reader.readexactly(2), timeout=5.0)
                    if head[0] != START_BYTE:
                        raise RuntimeError("非法帧头")
                    body = await asyncio.wait_for(reader.readexactly(head[1]), timeout=5.0)
                    if (body[0] & 0x01) == 0:
                        vr = (vr + 1) & 0x7FFF
                        rx_since_ack += 1
                        if rx_since_ack >= 6:
                            writer.write(build_s_frame(vr))
                            await writer.drain()
                            rx_since_ack = 0
                    return head + body

                for ca in sorted(pm.devices.keys()):
                    gi = struct.pack("<BBBBH", C_IC_NA_1, 1, COT_ACT, 0, ca) + encode_ioa(0) + b"\x14"
                    writer.write(build_i_frame(vs, vr, gi))
                    vs = (vs + 1) & 0x7FFF
                    await writer.drain()
                    got_term = False
                    while not got_term:
                        apdu = await read_apdu()
                        if (apdu[2] & 0x01) != 0:
                            continue
                        asdu = apdu[6:]
                        tid = asdu[0]
                        cnt = asdu[1] & 0x7F
                        cot = asdu[2] & 0x3F
                        if tid == M_SP_NA_1:
                            total_yx_rx += cnt
                        elif tid == M_ME_NC_1:
                            total_yc_rx += cnt
                        elif tid == C_IC_NA_1 and cot == COT_ACTTERM:
                            got_term = True

                    ci = struct.pack("<BBBBH", C_CI_NA_1, 1, COT_ACT, 0, ca) + encode_ioa(0) + b"\x05"
                    writer.write(build_i_frame(vs, vr, ci))
                    vs = (vs + 1) & 0x7FFF
                    await writer.drain()
                    got_ci_term = False
                    while not got_ci_term:
                        apdu = await read_apdu()
                        if (apdu[2] & 0x01) != 0:
                            continue
                        asdu = apdu[6:]
                        tid = asdu[0]
                        cnt = asdu[1] & 0x7F
                        cot = asdu[2] & 0x3F
                        if tid == M_IT_NA_1:
                            total_ym_rx += cnt
                        elif tid == C_CI_NA_1 and cot == COT_ACTTERM:
                            got_ci_term = True

                # 测一条真实遥控 SBO 选择 -> 执行 -> 收到带时标 SOE 返校
                if not yk_verified:
                    for dev in pm.devices.values():
                        for ctrl in dev.yks.values():
                            if ctrl.ctrl_type == 1 and ctrl.linked_yx is not None:
                                target_bit = 0 if ctrl.linked_yx.value else 1
                                sel = (
                                    struct.pack("<BBBBH", C_SC_NA_1, 1, COT_ACT, 0, dev.comm_addr)
                                    + encode_ioa(ctrl.ioa)
                                    + bytes((0x80 | target_bit,))
                                )
                                writer.write(build_i_frame(vs, vr, sel))
                                vs = (vs + 1) & 0x7FFF
                                await writer.drain()
                                apdu = await read_apdu()
                                if apdu[6] != C_SC_NA_1 or (apdu[8] & 0x3F) != COT_ACTCON:
                                    raise RuntimeError("遥控选择确认异常")
                                exe = (
                                    struct.pack("<BBBBH", C_SC_NA_1, 1, COT_ACT, 0, dev.comm_addr)
                                    + encode_ioa(ctrl.ioa)
                                    + bytes((target_bit,))
                                )
                                writer.write(build_i_frame(vs, vr, exe))
                                vs = (vs + 1) & 0x7FFF
                                await writer.drain()
                                got_soe = False
                                for _ in range(4):
                                    apdu = await read_apdu()
                                    if (apdu[2] & 0x01) == 0 and apdu[6] == M_SP_TB_1:
                                        got_soe = True
                                        break
                                if not got_soe:
                                    raise RuntimeError("遥控执行后未收到联动 SOE")
                                yk_verified = True
                                break
                        if yk_verified:
                            break
            finally:
                writer.close()
                await writer.wait_closed()

        print(
            "iec104-sim: SELF_TEST_OK 端口=%d 收到总召 YC=%d YX=%d 电度 YM=%d 遥控SBO+SOE=%s"
            % (len(ports), total_yc_rx, total_yx_rx, total_ym_rx, "PASS" if yk_verified else "SKIP")
        )
        return 0
    finally:
        await sim.stop_servers()


def parse_args(argv):
    parser = argparse.ArgumentParser(
        prog="iec104-sim.py",
        description="多端口、多装置 IEC 60870-5-104 子站模拟器（从 SQLite 配置库装载点表）。",
    )
    parser.add_argument("--version", action="version", version="%(prog)s " + __version__)
    parser.add_argument("--db", required=True, help="SQLite 配置库路径。")
    parser.add_argument("--bind", default="127.0.0.1", help="TCP 监听地址（缺省 127.0.0.1）。")
    parser.add_argument("--tick-ms", type=int, default=1000, help="遥测仿真刷新周期毫秒（缺省 1000）。")
    parser.add_argument(
        "--soe-interval",
        type=float,
        default=60.0,
        help="周期产生辅助点 SOE 变位的间隔秒数，0 为关闭（缺省 60）。",
    )
    parser.add_argument(
        "--status-interval",
        type=float,
        default=30.0,
        help="周期打印统计日志的间隔秒数，0 为关闭（缺省 30）。",
    )
    parser.add_argument("--self-test", action="store_true", help="运行回环协议自检后退出。")
    return parser.parse_args(argv)


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    db_path = os.path.abspath(os.path.expanduser(args.db))
    if not os.path.isfile(db_path):
        print("iec104-sim.py: 数据库文件不存在: %s" % db_path, file=sys.stderr)
        return 1

    if args.self_test:
        return asyncio.run(run_self_test(db_path))

    ports = load_station_from_sqlite(db_path)
    if not ports:
        print("iec104-sim.py: 库中没有已启用且挂载装置的 IEC 104 采集端口", file=sys.stderr)
        return 1

    sim = Iec104Simulator(ports, args.bind, args.tick_ms, args.soe_interval)

    async def _runner():
        loop = asyncio.get_running_loop()
        for sig in (signal.SIGINT, signal.SIGTERM):
            try:
                loop.add_signal_handler(sig, sim.stop_event.set)
            except NotImplementedError:
                pass
        await sim.run(status_interval_sec=args.status_interval)

    try:
        asyncio.run(_runner())
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
