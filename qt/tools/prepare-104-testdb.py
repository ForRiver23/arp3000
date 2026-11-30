#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""优化并扩展本地 SQLite 测试库，生成约 1,060 个四遥点、21 台装置、5 个 IEC 104 采集口的测试工程。

保留合成示例站原有主接线图（画面 #1）、全站运行监视总览（画面 #2）与新能源与站控监视（画面 #3）的全部点号绑定
（RTANALOG 1..55、RTDIGITAL 1..45、RTCONTROL 1..10、RTPOWER 1、ARPSET 1），
在此基础上：
  1. 启用 SQLite WAL 模式并修正既有遥测的工程换算系数（SCALE=0），保证 104 短浮点原值入库；
  2. 将全部采集端口切为 IEC 60870-5-104 网口（2 块通讯板、5 个采集口、1 个调度转发监控口），
     每端口挂载 3..6 台不同公共地址（COMMADDR）的装置（每口 <=6 台，单次链上总召+电度召不超 k=12）；
  3. 扩展至 21 台装置、486 遥测 + 477 遥信 + 60 遥控 + 40 遥脉（+ 8 遥设），覆盖一次间隔扩展、
     5 个光伏区逆变器通管机、2 组箱变测控通管机、关口/集电线电能表采集器、气象监测仪、站用交直流公用测控，
     并将画面 #3 的储能/风机/气象/站控双网/压板/光字牌点挂载到对应实采 104 装置上；
  4. 补齐实时计算目标点（含全站光伏总有功/无功、损耗及全站事故总计算遥信），补齐历史存储登记与调度转发表，
     保证通讯组态校验 0 错误 0 警告。

用法：
  python3 qt/tools/prepare-104-testdb.py --db ~/.local/share/arp3000/sample.sqlite
  python3 qt/tools/prepare-104-testdb.py --db sample.sqlite --host 127.0.0.1 --base-port 2404
"""

import argparse
import os
import sqlite3
import sys

__version__ = "1.0.0"

SITE_ID = 1
SITE_NAME = "测试站"
FRONT_NODE_ALIAS = 10

BAY_NAMES = {
    1: "110kV 出线",
    2: "#1 主变",
    3: "501 进线",
    4: "#1 光伏集电线",
    5: "#2 光伏集电线",
    6: "#3 光伏集电线",
    7: "#4 光伏集电线",
    8: "#5 光伏集电线",
    9: "#1 SVG",
    10: "35kV 母线 PT",
    11: "#1 接地站用变",
}

# 扩展量纲（1..11 已由 synthetic_fixture 写入：kV, A, MW, Mvar, Hz, ℃, MWh, W/m², m/s, %, °）
EXTRA_UNITS = [
    (12, "V"),
    (13, "kW"),
    (14, "kvar"),
    (15, "kVA"),
    (16, "kWh"),
    (17, "hPa"),
]

# 每个采集口最多挂载 6 台装置（总召 + 电度召 = 12 帧 <= k=12）
PORT_SPECS = [
    # (port_id, sect_id, port_in_sect, name, usage, port_offset, desc)
    (1, 1, 1, "ETH1", 1, 0, "一次保护测控群 104 采集口"),
    (2, 1, 2, "ETH2", 1, 2, "35kV 光伏集电线测控群 104 采集口"),
    (3, 1, 3, "ETH3", 0, 1, "调度主站 104 转发监控口"),
    (4, 1, 4, "ETH4", 1, 3, "光伏逆变器通管机群 A 104 采集口"),
    (5, 1, 5, "ETH5", 1, 4, "逆变器与箱变通管机群 B 104 采集口"),
    (6, 2, 1, "ETH6", 1, 5, "电能表气象及站用公用 104 采集口"),
]

# 既有 11 台一次测控装置重新分配到 ETH1（6 台）与 ETH2（5 台）
EXISTING_UNIT_MOUNTS = [
    # (unit_id, port_id, sect_id, port_in_sect, comm_addr)
    (1, 1, 1, 1, 1),
    (2, 1, 1, 1, 2),
    (3, 1, 1, 1, 3),
    (9, 1, 1, 1, 4),
    (10, 1, 1, 1, 5),
    (11, 1, 1, 1, 6),
    (4, 2, 1, 2, 1),
    (5, 2, 1, 2, 2),
    (6, 2, 1, 2, 3),
    (7, 2, 1, 2, 4),
    (8, 2, 1, 2, 5),
]

# 新增 10 台装置（UNITID 12..21）
NEW_UNITS = [
    # (unit_id, name, bay_id, model_id, port_id, sect_id, port_in_sect, comm_addr)
    (12, "#1 光伏区逆变器通管机", 4, 2, 4, 1, 4, 1),
    (13, "#2 光伏区逆变器通管机", 5, 2, 4, 1, 4, 2),
    (14, "#3 光伏区逆变器通管机", 6, 2, 4, 1, 4, 3),
    (15, "#4 光伏区逆变器通管机", 7, 2, 4, 1, 4, 4),
    (16, "#5 光伏区逆变器通管机", 8, 2, 5, 1, 5, 1),
    (17, "#1～#3 箱变测控通管机", 4, 1, 5, 1, 5, 2),
    (18, "#4～#5 箱变测控通管机", 7, 1, 5, 1, 5, 3),
    (19, "关口与集电线电能表采集器", 1, 3, 6, 2, 1, 1),
    (20, "光伏环境气象监测仪", 10, 1, 6, 2, 1, 2),
    (21, "站用交直流及公用测控", 11, 1, 6, 2, 1, 3),
]

# 新增设备（EQUIPID 38..47，一一对应新增装置与监控对象）
NEW_EQUIPS = [
    # (equip_id, name, bay_id, seq_in_bay, equip_type, label, volt_id, link_unit_id)
    (38, "#1 光伏方阵逆变器群", 4, 4, 7, "#1逆变群", 2, 12),
    (39, "#2 光伏方阵逆变器群", 5, 4, 7, "#2逆变群", 2, 13),
    (40, "#3 光伏方阵逆变器群", 6, 4, 7, "#3逆变群", 2, 14),
    (41, "#4 光伏方阵逆变器群", 7, 4, 7, "#4逆变群", 2, 15),
    (42, "#5 光伏方阵逆变器群", 8, 3, 7, "#5逆变群", 2, 16),
    (43, "#1～#3 光伏升压箱变群", 4, 5, 8, "#1-3箱变", 2, 17),
    (44, "#4～#5 光伏升压箱变群", 7, 5, 8, "#4-5箱变", 2, 18),
    (45, "关口及集电线电能表屏", 1, 10, 5, "电度表屏", 1, 19),
    (46, "全站环境气象监测站", 10, 4, 5, "气象站", 4, 20),
    (47, "站用交直流电源及公用屏", 11, 4, 8, "交直流屏", 4, 21),
]

# 原有 11 个间隔的主设备 EQUIPID（给扩展测点归属设备）
PRIMARY_BAY_EQUIP = {
    1: 5,    # 844 断路器
    2: 10,   # #1 主变
    3: 11,   # 501 断路器
    4: 12,   # 503 断路器
    5: 15,   # 505 断路器
    6: 18,   # 507 断路器
    7: 21,   # 509 断路器
    8: 24,   # 511 断路器
    9: 31,   # #1 SVG
    10: 33,  # 35kV 母线 PT
    11: 37,  # #1 接地站用变
}

# 每个原有间隔的扩展遥测模板（共 111 个点，使总 YC 精准达到 480）
# 字段：(name_suffix, value, unit_id, hi_top, top, bottom, low_bottom, deadband, max_scale)
BAY_EXTRA_YC = {
    1: [
        ("Ib", 181.8, 2, 420.0, 360.0, 0.0, -5.0, 2.0, 500.0),
        ("Ic", 183.1, 2, 420.0, 360.0, 0.0, -5.0, 2.0, 500.0),
        ("3I0", 0.42, 2, 20.0, 12.0, -1.0, -2.0, 0.2, 30.0),
        ("Ubc", 111.2, 1, 121.0, 117.0, 103.0, 99.0, 1.0, 130.0),
        ("Uca", 110.8, 1, 121.0, 117.0, 103.0, 99.0, 1.0, 130.0),
        ("3U0", 0.35, 1, 15.0, 8.0, -1.0, -2.0, 0.2, 20.0),
        ("S 视在功率", 34.88, 15, 58.0, 50.0, -2.0, -5.0, 0.5, 65.0),
        ("Fr 线路频率", 50.01, 5, 50.5, 50.2, 49.8, 49.5, 0.02, 55.0),
        ("844 SF6 气压", 0.62, 0, 0.72, 0.68, 0.52, 0.48, 0.01, 0.8),
        ("844 储能电机电流", 0.05, 2, 12.0, 8.0, -1.0, -2.0, 0.1, 15.0),
        ("110kV 谐波畸变率", 1.15, 10, 4.0, 3.0, -0.5, -1.0, 0.1, 10.0),
        ("线路保护装置温度", 36.5, 6, 70.0, 60.0, -10.0, -20.0, 1.0, 85.0),
    ],
    2: [
        ("高压侧 Ia", 182.0, 2, 420.0, 360.0, 0.0, -5.0, 2.0, 500.0),
        ("高压侧 Ib", 181.4, 2, 420.0, 360.0, 0.0, -5.0, 2.0, 500.0),
        ("高压侧 Ic", 182.6, 2, 420.0, 360.0, 0.0, -5.0, 2.0, 500.0),
        ("低压侧 Ia", 572.0, 2, 1100.0, 960.0, 0.0, -10.0, 5.0, 1200.0),
        ("低压侧 Ib", 570.5, 2, 1100.0, 960.0, 0.0, -10.0, 5.0, 1200.0),
        ("低压侧 Ic", 573.2, 2, 1100.0, 960.0, 0.0, -10.0, 5.0, 1200.0),
        ("主变有功损耗", 0.48, 3, 2.5, 1.8, -0.2, -0.5, 0.05, 3.0),
        ("主变负载率", 69.6, 10, 105.0, 95.0, -1.0, -5.0, 1.0, 120.0),
        ("中性点零序电流", 0.25, 2, 15.0, 10.0, -1.0, -2.0, 0.2, 20.0),
        ("油枕油位", 62.0, 10, 92.0, 85.0, 20.0, 12.0, 1.0, 100.0),
        ("铁芯接地电流", 0.018, 2, 0.2, 0.1, -0.02, -0.05, 0.005, 0.5),
        ("冷却器 1 电流", 4.6, 2, 12.0, 9.5, -0.5, -1.0, 0.2, 15.0),
        ("冷却器 2 电流", 4.5, 2, 12.0, 9.5, -0.5, -1.0, 0.2, 15.0),
        ("有载调压累计次数", 142.0, 0, 9999.0, 8000.0, -1.0, -2.0, 1.0, 10000.0),
    ],
    3: [
        ("Ib", 571.2, 2, 1100.0, 960.0, 0.0, -10.0, 5.0, 1200.0),
        ("Ic", 572.8, 2, 1100.0, 960.0, 0.0, -10.0, 5.0, 1200.0),
        ("3I0", 0.31, 2, 20.0, 12.0, -1.0, -2.0, 0.2, 30.0),
        ("Uab", 35.3, 1, 38.5, 37.2, 32.8, 31.5, 0.3, 45.0),
        ("Ubc", 35.4, 1, 38.5, 37.2, 32.8, 31.5, 0.3, 45.0),
        ("Uca", 35.2, 1, 38.5, 37.2, 32.8, 31.5, 0.3, 45.0),
        ("S 视在功率", 34.4, 15, 58.0, 50.0, -2.0, -5.0, 0.5, 65.0),
        ("开关柜母排温度", 41.2, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("测控装置温度", 35.8, 6, 70.0, 60.0, -10.0, -20.0, 1.0, 85.0),
    ],
    4: [
        ("Ib", 117.6, 2, 240.0, 200.0, 0.0, -5.0, 1.0, 300.0),
        ("Ic", 118.4, 2, 240.0, 200.0, 0.0, -5.0, 1.0, 300.0),
        ("3I0", 0.18, 2, 15.0, 10.0, -1.0, -2.0, 0.1, 20.0),
        ("Uab", 35.35, 1, 38.5, 37.2, 32.8, 31.5, 0.3, 45.0),
        ("S 视在功率", 7.42, 15, 14.5, 12.5, -1.0, -2.0, 0.2, 16.0),
        ("开关柜电缆头温度 A", 39.2, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("开关柜电缆头温度 B", 39.6, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("开关柜电缆头温度 C", 39.1, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("保护装置温度", 34.5, 6, 70.0, 60.0, -10.0, -20.0, 1.0, 85.0),
    ],
    5: [
        ("Ib", 124.1, 2, 240.0, 200.0, 0.0, -5.0, 1.0, 300.0),
        ("Ic", 124.8, 2, 240.0, 200.0, 0.0, -5.0, 1.0, 300.0),
        ("3I0", 0.19, 2, 15.0, 10.0, -1.0, -2.0, 0.1, 20.0),
        ("Uab", 35.34, 1, 38.5, 37.2, 32.8, 31.5, 0.3, 45.0),
        ("S 视在功率", 7.86, 15, 14.5, 12.5, -1.0, -2.0, 0.2, 16.0),
        ("开关柜电缆头温度 A", 40.1, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("开关柜电缆头温度 B", 40.5, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("开关柜电缆头温度 C", 39.9, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("保护装置温度", 35.0, 6, 70.0, 60.0, -10.0, -20.0, 1.0, 85.0),
    ],
    6: [
        ("Ib", 130.6, 2, 240.0, 200.0, 0.0, -5.0, 1.0, 300.0),
        ("Ic", 131.3, 2, 240.0, 200.0, 0.0, -5.0, 1.0, 300.0),
        ("3I0", 0.20, 2, 15.0, 10.0, -1.0, -2.0, 0.1, 20.0),
        ("Uab", 35.33, 1, 38.5, 37.2, 32.8, 31.5, 0.3, 45.0),
        ("S 视在功率", 8.31, 15, 14.5, 12.5, -1.0, -2.0, 0.2, 16.0),
        ("开关柜电缆头温度 A", 41.0, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("开关柜电缆头温度 B", 41.3, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("开关柜电缆头温度 C", 40.8, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("保护装置温度", 35.2, 6, 70.0, 60.0, -10.0, -20.0, 1.0, 85.0),
    ],
    7: [
        ("Ib", 137.1, 2, 240.0, 200.0, 0.0, -5.0, 1.0, 300.0),
        ("Ic", 137.8, 2, 240.0, 200.0, 0.0, -5.0, 1.0, 300.0),
        ("3I0", 0.21, 2, 15.0, 10.0, -1.0, -2.0, 0.1, 20.0),
        ("Uab", 35.32, 1, 38.5, 37.2, 32.8, 31.5, 0.3, 45.0),
        ("S 视在功率", 8.76, 15, 14.5, 12.5, -1.0, -2.0, 0.2, 16.0),
        ("开关柜电缆头温度 A", 41.8, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("开关柜电缆头温度 B", 42.1, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("开关柜电缆头温度 C", 41.6, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("保护装置温度", 35.4, 6, 70.0, 60.0, -10.0, -20.0, 1.0, 85.0),
    ],
    8: [
        ("Ib", 143.6, 2, 240.0, 200.0, 0.0, -5.0, 1.0, 300.0),
        ("Ic", 144.3, 2, 240.0, 200.0, 0.0, -5.0, 1.0, 300.0),
        ("3I0", 0.22, 2, 15.0, 10.0, -1.0, -2.0, 0.1, 20.0),
        ("Uab", 35.31, 1, 38.5, 37.2, 32.8, 31.5, 0.3, 45.0),
        ("S 视在功率", 9.21, 15, 14.5, 12.5, -1.0, -2.0, 0.2, 16.0),
        ("开关柜电缆头温度 A", 42.4, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("开关柜电缆头温度 B", 42.7, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("开关柜电缆头温度 C", 42.2, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
        ("保护装置温度", 35.6, 6, 70.0, 60.0, -10.0, -20.0, 1.0, 85.0),
    ],
    9: [
        ("Ib", 74.0, 2, 220.0, 180.0, 0.0, -5.0, 1.0, 250.0),
        ("Ic", 74.4, 2, 220.0, 180.0, 0.0, -5.0, 1.0, 250.0),
        ("直流母线电压", 1045.0, 12, 1200.0, 1150.0, 920.0, 880.0, 5.0, 1300.0),
        ("功率模块 A 相温度", 44.5, 6, 80.0, 70.0, -10.0, -20.0, 1.0, 100.0),
        ("功率模块 B 相温度", 45.1, 6, 80.0, 70.0, -10.0, -20.0, 1.0, 100.0),
        ("功率模块 C 相温度", 44.8, 6, 80.0, 70.0, -10.0, -20.0, 1.0, 100.0),
        ("SVG 室内环境温度", 26.4, 6, 50.0, 42.0, 0.0, -5.0, 0.5, 60.0),
        ("无功输出百分比", 45.0, 10, 105.0, 98.0, -98.0, -105.0, 1.0, 110.0),
        ("水冷进水温度", 28.5, 6, 48.0, 42.0, 5.0, 0.0, 0.5, 60.0),
        ("水冷出水温度", 34.2, 6, 55.0, 48.0, 5.0, 0.0, 0.5, 65.0),
    ],
    10: [
        ("Ubc", 35.35, 1, 38.5, 37.2, 32.8, 31.5, 0.3, 45.0),
        ("Uca", 35.28, 1, 38.5, 37.2, 32.8, 31.5, 0.3, 45.0),
        ("3U0 开口三角电压", 0.42, 12, 40.0, 25.0, -1.0, -2.0, 0.5, 100.0),
        ("母线谐波电压总畸变率", 1.38, 10, 4.0, 3.0, -0.5, -1.0, 0.1, 10.0),
        ("3 次谐波电压含有率", 0.55, 10, 3.0, 2.0, -0.5, -1.0, 0.1, 10.0),
        ("5 次谐波电压含有率", 0.82, 10, 3.0, 2.0, -0.5, -1.0, 0.1, 10.0),
        ("7 次谐波电压含有率", 0.48, 10, 3.0, 2.0, -0.5, -1.0, 0.1, 10.0),
        ("母线电压不平衡度", 0.24, 10, 2.5, 1.8, -0.2, -0.5, 0.05, 5.0),
        ("消谐装置温度", 33.0, 6, 70.0, 60.0, -10.0, -20.0, 1.0, 85.0),
    ],
    11: [
        ("Ib", 18.1, 2, 60.0, 48.0, 0.0, -2.0, 0.5, 80.0),
        ("Ic", 18.3, 2, 60.0, 48.0, 0.0, -2.0, 0.5, 80.0),
        ("低压侧 Uab", 401.2, 12, 435.0, 425.0, 375.0, 365.0, 2.0, 450.0),
        ("低压侧 Ubc", 400.8, 12, 435.0, 425.0, 375.0, 365.0, 2.0, 450.0),
        ("低压侧 Uca", 401.5, 12, 435.0, 425.0, 375.0, 365.0, 2.0, 450.0),
        ("低压侧 Ia", 448.0, 2, 1200.0, 1000.0, 0.0, -10.0, 5.0, 1500.0),
        ("低压侧 Ib", 445.0, 2, 1200.0, 1000.0, 0.0, -10.0, 5.0, 1500.0),
        ("低压侧 Ic", 451.0, 2, 1200.0, 1000.0, 0.0, -10.0, 5.0, 1500.0),
        ("接地变绕组温度", 46.5, 6, 110.0, 95.0, 0.0, -10.0, 1.0, 130.0),
        ("小电阻接地电流", 0.12, 2, 30.0, 15.0, -1.0, -2.0, 0.2, 50.0),
        # 3 个站级计算遥测点（仅由 arp_rtcalc 写入，CALCID=1..3，不走 104 上送）
    ],
}

BAY_EXTRA_YX_TEMPLATES = [
    ("控制回路断线", 0, 0),
    ("弹簧未储能", 0, 1),
    ("远方/就地位置", 1, 1),
    ("保护装置告警", 0, 1),
    ("保护装置动作", 0, 0),
    ("保护装置闭锁", 0, 1),
    ("过流一段动作", 0, 0),
    ("过流二段动作", 0, 0),
    ("零序过流动作", 0, 0),
    ("测控装置通讯正常", 1, 1),
    ("装置对时异常", 0, 1),
    ("开关柜门打开", 0, 1),
]


def parse_args(argv):
    parser = argparse.ArgumentParser(
        prog="prepare-104-testdb.py",
        description="优化并扩展 SQLite 测试库至约 1,040 个四遥点、21 台多端口 IEC 104 装置。",
    )
    parser.add_argument(
        "--version",
        action="version",
        version="%(prog)s " + __version__,
    )
    parser.add_argument(
        "--db",
        required=True,
        help="目标 SQLite 数据库文件路径（需先由 arp_studio 初始化基础示例库）。",
    )
    parser.add_argument(
        "--host",
        default="127.0.0.1",
        help="采集端口连接的 104 模拟器 IPv4 地址（缺省 127.0.0.1）。",
    )
    parser.add_argument(
        "--base-port",
        type=int,
        default=2404,
        help="起始 TCP 端口号（缺省 2404；调度转发用 base+1，采集口用 base 及 base+2..5）。",
    )
    parser.add_argument(
        "--gi-period",
        type=int,
        default=300,
        help="IEC 104 周期总召唤秒数（写入 CFGCOMMPORT.RESINFO，缺省 300）。",
    )
    parser.add_argument(
        "--ci-period",
        type=int,
        default=300,
        help="IEC 104 周期电能召唤秒数（写入 CFGCOMMPORT.RESINFO，缺省 300）。",
    )
    return parser.parse_args(argv)


_TABLE_INFO_CACHE = {}


def _table_schema(cur, table):
    cached = _TABLE_INFO_CACHE.get(table)
    if cached is not None:
        return cached
    cur.execute('PRAGMA table_info("%s")' % table)
    cols = {}
    not_null_defaults = {}
    for _, name, col_type, notnull, dflt_val, _ in cur.fetchall():
        cols[name] = col_type.upper()
        if notnull and dflt_val is None:
            upper = col_type.upper()
            if "CHAR" in upper or "TEXT" in upper or "CLOB" in upper:
                not_null_defaults[name] = ""
            elif "BLOB" in upper:
                not_null_defaults[name] = b""
            else:
                not_null_defaults[name] = 0
    info = (cols, not_null_defaults)
    _TABLE_INFO_CACHE[table] = info
    return info


def insert_row(cur, table, values):
    cols_meta, nn_defaults = _table_schema(cur, table)
    row = dict(nn_defaults)
    for key, val in values.items():
        if key not in cols_meta:
            raise RuntimeError("表 %s 不存在列 %s" % (table, key))
        row[key] = val
    cols = ", ".join('"%s"' % k for k in row.keys())
    qs = ", ".join("?" for _ in row)
    cur.execute(
        'INSERT INTO "%s" (%s) VALUES (%s)' % (table, cols, qs),
        list(row.values()),
    )


def verify_base_db(cur):
    cur.execute('SELECT COUNT(*) FROM "CFGSITE"')
    if cur.fetchone()[0] < 1:
        raise RuntimeError("数据库缺少基础示例厂站，请先运行 arp_studio 生成初始 sample.sqlite")
    cur.execute('SELECT COUNT(*) FROM "RTANALOG" WHERE "YCSIGNALID" <= 55')
    if cur.fetchone()[0] < 55:
        raise RuntimeError("数据库缺少基础 55 条示例遥测点")
    cur.execute('SELECT COUNT(*) FROM "RTDIGITAL" WHERE "YXSIGNALID" <= 45')
    if cur.fetchone()[0] < 45:
        raise RuntimeError("数据库缺少基础 45 条示例遥信点")


def reset_previous_expansion(cur):
    """保持幂等：清除上次扩展写入的记录，保留原始示例数据（1..55 YC / 1..45 YX / 1..10 YK / 1 YM / 1 YS）。"""
    cur.execute('DELETE FROM "RTANALOG" WHERE "YCSIGNALID" > 55')
    cur.execute('DELETE FROM "RTDIGITAL" WHERE "YXSIGNALID" > 45')
    cur.execute('DELETE FROM "RTCONTROL" WHERE "CTRLSIGNALID" > 10')
    cur.execute('DELETE FROM "RTPOWER" WHERE "YMSIGNALID" > 1')
    cur.execute('DELETE FROM "ARPSET" WHERE "YSSIGNALID" > 1')
    cur.execute('DELETE FROM "RTUNITINFO" WHERE "UNITID" > 11')
    cur.execute('DELETE FROM "CFGEQUIP" WHERE "EQUIPID" > 37')
    cur.execute('DELETE FROM "CFGCOMMPORT" WHERE "PORTID" > 3')
    cur.execute('DELETE FROM "CFGSECTION" WHERE "SECTID" > 1')
    cur.execute('DELETE FROM "STDVALUNIT" WHERE "VALUNITID" > 11')
    cur.execute('DELETE FROM "HTDAYSTORE" WHERE "ID" > 50')
    cur.execute('DELETE FROM "HTDAYSTORE_DATA" WHERE "LINKID" > 50')
    cur.execute('DELETE FROM "RTCALCULATION" WHERE "CALCID" > 1')
    cur.execute('DELETE FROM "CFGDIAODUSIG" WHERE "ID" > 10')


def configure_units_and_ports(cur, host, base_port, gi_period, ci_period):
    res_info = "GIPERIOD=%d;CIPERIOD=%d;CP56TIMEBASE=LOCAL" % (gi_period, ci_period)

    for unit_id, unit_name in EXTRA_UNITS:
        insert_row(cur, "STDVALUNIT", {"VALUNITID": unit_id, "VALUNITNAME": unit_name})

    # 第 2 块网口板卡（每个逻辑通讯节点最多 2 块板卡，符合 comm_validator）
    insert_row(
        cur,
        "CFGSECTION",
        {
            "SECTID": 2,
            "SECTALIAID": 2,
            "SECTMODELID": 2,
            "SECTNAME": "示例网口板 2",
            "SITEID": SITE_ID,
            "NODEALIAID": FRONT_NODE_ALIAS,
            "SEQINNODE": 2,
            "SECTTYPE": 2,
            "SECTPARA": 0,
        },
    )

    port_num_map = {}
    for port_id, sect_id, slot, name, usage, offset, desc in PORT_SPECS:
        net_port = base_port + offset
        port_num_map[port_id] = net_port
        net_addr = host if usage == 1 else ""
        if port_id <= 3:
            cur.execute(
                'UPDATE "CFGCOMMPORT" SET '
                '"PORTNAME"=?, "PORTTYPE"=6, "PORTUSAGE"=?, "PORTPROTOCOLID"=104, '
                '"IFOPENED"=1, "SECTID"=?, "PORTINSECTID"=?, "PORTLOGICID"=?, '
                '"SLAVEPORTINSECTID"=0, "PARANETPORT"=?, "PARANETADDR"=?, "PARANETADDRB"="", '
                '"PARAASYNBAUD"=NULL, "PARAASYNDATABIT"=NULL, "PARAASYNSTOPBIT"=NULL, '
                '"POLLINGINTV"=1000, "PORTDESCRIPTION"=?, "RESINFO"=? '
                'WHERE "PORTID"=?',
                (
                    name,
                    usage,
                    sect_id,
                    slot,
                    port_id,
                    net_port,
                    net_addr,
                    desc,
                    res_info if usage == 1 else "",
                    port_id,
                ),
            )
        else:
            insert_row(
                cur,
                "CFGCOMMPORT",
                {
                    "PORTID": port_id,
                    "PORTLOGICID": port_id,
                    "IFOPENED": 1,
                    "PORTUSAGE": usage,
                    "NODEALIAID": FRONT_NODE_ALIAS,
                    "SITEID": SITE_ID,
                    "PORTINSECTID": slot,
                    "SLAVEPORTINSECTID": 0,
                    "PORTNAME": name,
                    "PORTTYPE": 6,
                    "PORTPROTOCOLID": 104,
                    "PARANETPORT": net_port,
                    "PARANETADDR": net_addr,
                    "PARANETADDRB": "",
                    "SECTID": sect_id,
                    "PORTDESCRIPTION": desc,
                    "POLLINGINTV": 1000,
                    "RESINFO": res_info,
                },
            )

    # 重挂既有 11 台一次装置到 ETH1 / ETH2，并全员在线、单网直连本地 104 模拟器
    for unit_id, port_id, sect_id, slot, comm_addr in EXISTING_UNIT_MOUNTS:
        cur.execute(
            'UPDATE "RTUNITINFO" SET '
            '"NODEALIAID"=?, "SECTID"=?, "PORTLOGICID"=?, "MAINPORTINSECTID"=?, '
            '"SLAVEPORTINSECTID"=0, "PROTOCOL"=104, "COMMADDR"=?, "UNITLOGICID"=?, '
            '"DOUBLENET"=0, "IPA"=?, "PORTA"=?, "PORTB"=0, "ONLINESTATUS"=1, "POWERON"=1 '
            'WHERE "UNITID"=?',
            (
                FRONT_NODE_ALIAS,
                sect_id,
                port_id,
                slot,
                comm_addr,
                unit_id,
                host,
                port_num_map[port_id],
                unit_id,
            ),
        )

    # 新增 10 台装置与对应设备
    for unit_id, name, bay_id, model_id, port_id, sect_id, slot, comm_addr in NEW_UNITS:
        insert_row(
            cur,
            "RTUNITINFO",
            {
                "UNITID": unit_id,
                "UNITNAME": name,
                "SITEID": SITE_ID,
                "BAYID": bay_id,
                "NODEALIAID": FRONT_NODE_ALIAS,
                "PORTLOGICID": port_id,
                "MAINPORTINSECTID": slot,
                "SLAVEPORTINSECTID": 0,
                "COMMADDR": comm_addr,
                "UNITMODELID": model_id,
                "ONLINESTATUS": 1,
                "POWERON": 1,
                "DOUBLENET": 0,
                "IPA": host,
                "PORTA": port_num_map[port_id],
                "PORTB": 0,
                "PROTOCOL": 104,
                "SECTID": sect_id,
                "UNITLOGICID": unit_id,
            },
        )

    for eq_id, name, bay_id, seq_in_bay, eq_type, label, volt_id, link_unit in NEW_EQUIPS:
        insert_row(
            cur,
            "CFGEQUIP",
            {
                "EQUIPID": eq_id,
                "EQUIPNAME": name,
                "BAYID": bay_id,
                "SEQINBAY": seq_in_bay,
                "EQUIPTYPE": eq_type,
                "EQUIPMONLABEL": label,
                "EQUIPDISPLABEL": label,
                "ABNORMALFLASHFLAG": 0,
                "VOLTID": volt_id,
                "WFEQUIPSN": "",
                "STATEYXID": -1,
                "LINKUNITID": link_unit,
            },
        )

    return port_num_map


def optimize_base_points(cur):
    """修正既有基础点：SCALE=0 防止短浮点被 SCOPE 缩小；5# 集电线恢复在线初值；画面 #3 站级点挂实采装置。"""
    cur.execute(
        'UPDATE "RTANALOG" SET "SCALE"=0, "TIMESPARA"=1, "ADDPARA"=0, "PTORCT"=1 '
        'WHERE "YCSIGNALID" <= 55'
    )
    # 5# 光伏集电线（Bay 8，YC 34..37，YX 16..17）恢复有效在线初始值
    cur.execute(
        'UPDATE "RTANALOG" SET "STATUS"=0, "REALVALUE"=CASE "YCSIGNALID" '
        'WHEN 34 THEN 144.0 WHEN 35 THEN 9.20 WHEN 36 THEN 0.35 WHEN 37 THEN 0.992 '
        'ELSE "REALVALUE" END WHERE "BAYID"=8 AND "YCSIGNALID" <= 49'
    )
    cur.execute('UPDATE "RTDIGITAL" SET "STATUS"=0 WHERE "BAYID"=8 AND "YXSIGNALID" <= 28')
    # 画面 #3 新能源与站控监视站级点（YC 50..55，YX 29..45）挂载到实采 104 装置，保持 POINTID=SIGNALID 不冲突
    cur.execute(
        'UPDATE "RTANALOG" SET "BAYID"=11, "EQUIPID"=47, "UNITID"=21, "UNITMODELID"=1, '
        '"NODEALIAID"=?, "STATUS"=0 WHERE "YCSIGNALID" BETWEEN 50 AND 52',
        (FRONT_NODE_ALIAS,),
    )
    cur.execute(
        'UPDATE "RTANALOG" SET "BAYID"=10, "EQUIPID"=46, "UNITID"=20, "UNITMODELID"=1, '
        '"NODEALIAID"=?, "STATUS"=0 WHERE "YCSIGNALID" BETWEEN 53 AND 55',
        (FRONT_NODE_ALIAS,),
    )
    cur.execute(
        'UPDATE "RTDIGITAL" SET "BAYID"=11, "EQUIPID"=47, "UNITID"=21, "UNITMODELID"=1, '
        '"NODEALIAID"=?, "STATUS"=0, "CALCID"=0 WHERE "YXSIGNALID" BETWEEN 29 AND 45',
        (FRONT_NODE_ALIAS,),
    )
    # 遥脉 1（844 上网电量）：1 脉冲 = 0.1 MWh，保留 0.1 MWh 精度
    cur.execute(
        'UPDATE "RTPOWER" SET "TIMESPARA"=0.1, "PTORCT"=1, "ADDPARA"=0, "SCALE"=0, "STATUS"=0 '
        'WHERE "YMSIGNALID"=1'
    )
    # 5133 隔离开关（YX 22）原为不定态，在 104 模拟器中保持有效单点合位（1）以便全站稳定运行
    cur.execute('UPDATE "RTDIGITAL" SET "REALVALUE"=1, "STATUS"=0 WHERE "YXSIGNALID"=22')
    # 全站事故总（YX 1）绑定实时计算 CALCID=4，让 arp_rtcalc 在实时库写入有效值 0
    cur.execute('UPDATE "RTDIGITAL" SET "CALCID"=4, "STATUS"=0, "REALVALUE"=0 WHERE "YXSIGNALID"=1')


def add_yc(
    cur,
    yc_id,
    name,
    bay_id,
    equip_id,
    unit_id,
    model_id,
    point_id,
    value,
    unit_name_id,
    hi_top,
    top,
    bottom,
    low_bottom,
    deadband,
    max_scale,
    calc_id=0,
    store_mode=0,
    store_period=0,
):
    insert_row(
        cur,
        "RTANALOG",
        {
            "YCSIGNALID": yc_id,
            "YCSIGNALNAME": name,
            "SITEID": SITE_ID,
            "BAYID": bay_id,
            "EQUIPID": equip_id,
            "PROPERTY": 0x11,
            "NODEALIAID": FRONT_NODE_ALIAS,
            "UNITID": unit_id,
            "UNITMODELID": model_id,
            "POINTID": point_id,
            "ALARMAVAILBLE": 0x0F,
            "ALARMHITOP": hi_top,
            "ALARMHITOPDEATH": deadband,
            "ALARMTOP": top,
            "ALARMTOPDEATH": deadband,
            "ALARMBOTTOM": bottom,
            "ALARMBOTTOMDEATH": deadband,
            "ALARMLOWBOTTOM": low_bottom,
            "ALARMLOWBOTTOMDEATH": deadband,
            "YCMAXVALUE": max_scale,
            "SCOPE": max_scale,
            "PTORCT": 1,
            "TIMESPARA": 1,
            "ADDPARA": 0,
            "SCALE": 0,
            "SIGUNITNAMEID": unit_name_id,
            "CALCID": calc_id,
            "STOREMODE": store_mode,
            "STOREPERIOD": store_period,
            "SEQINNODE": yc_id,
            "REALVALUE": value,
            "STATUS": 0,
        },
    )


def add_yx(
    cur,
    yx_id,
    name,
    bay_id,
    equip_id,
    unit_id,
    model_id,
    point_id,
    value,
    alarm_type=1,
    link_ctrl_id=0,
    open_msg="复归",
    close_msg="动作",
):
    insert_row(
        cur,
        "RTDIGITAL",
        {
            "YXSIGNALID": yx_id,
            "YXSIGNALNAME": name,
            "SITEID": SITE_ID,
            "BAYID": bay_id,
            "EQUIPID": equip_id,
            "PROPERTY": 0x03 if link_ctrl_id > 0 else 0x01,
            "NODEALIAID": FRONT_NODE_ALIAS,
            "UNITID": unit_id,
            "UNITMODELID": model_id,
            "POINTTYPE": 0,
            "POINTID": point_id,
            "ALARMFLAGOPEN": 0x04,
            "ALARMFLAGCLOSE": 0x06,
            "ALARMOPENMSG": open_msg,
            "ALARMCLOSEMSG": close_msg,
            "LINKCTRLID": link_ctrl_id,
            "CALCID": 0,
            "SEQINNODE": yx_id,
            "REALVALUE": value,
            "STATUS": 0,
            "ALARMSIGNALTYPE": alarm_type,
        },
    )


def add_yk(
    cur,
    yk_id,
    name,
    bay_id,
    equip_id,
    unit_id,
    model_id,
    point_id,
    ctrl_type=1,
    need_check_state=1,
    need_wf_check=0,
    close_desc="合闸",
    trip_desc="分闸",
):
    insert_row(
        cur,
        "RTCONTROL",
        {
            "CTRLSIGNALID": yk_id,
            "CTRLSIGNALNAME": name,
            "SITEID": SITE_ID,
            "BAYID": bay_id,
            "EQUIPID": equip_id,
            "NODEALIAID": FRONT_NODE_ALIAS,
            "UNITID": unit_id,
            "UNITMODELID": model_id,
            "CLOSEPOINTID": point_id,
            "TRIPPOINTID": point_id,
            "CONTROLTYPE": ctrl_type,
            "CLOSEDESCRIPTION": close_desc,
            "TRIPDESCRIPTION": trip_desc,
            "CLOSESEQINNODE": yk_id,
            "TRIPSEQINNODE": yk_id,
            "NEEDCHECKSTATE": need_check_state,
            "NEEDWFCHECK": need_wf_check,
            "CLOSERULEID": -1,
            "TRIPRULEID": -1,
        },
    )


def add_ym(cur, ym_id, name, bay_id, equip_id, unit_id, model_id, point_id, value, unit_name_id=7):
    insert_row(
        cur,
        "RTPOWER",
        {
            "YMSIGNALID": ym_id,
            "YMSIGNALNAME": name,
            "SITEID": SITE_ID,
            "BAYID": bay_id,
            "EQUIPID": equip_id,
            "NODEALIAID": FRONT_NODE_ALIAS,
            "UNITID": unit_id,
            "UNITMODELID": model_id,
            "POINTID": point_id,
            "PROPERTY": 0x11,
            "PTORCT": 1,
            "TIMESPARA": 0.1,
            "ADDPARA": 0,
            "SCALE": 0,
            "SIGUNITNAMEID": unit_name_id,
            "STOREMODE": 1,
            "STOREPERIOD": 5,
            "SEQINNODE": ym_id,
            "REALVALUE": value,
            "CUMULATEVALUE": value,
            "STATUS": 0,
        },
    )


def expand_four_remotes(cur):
    """生成扩展四遥点：总计 486 YC + 477 YX + 60 YK + 40 YM + 8 YS = 1,071 点。"""
    yc_id = 55
    yx_id = 45
    yk_id = 10
    ym_id = 1
    hist_candidates = []  # (sig_type, sig_id, name, bay_id, equip_name, store_mode, period)

    # ---------- 1. 原有 11 台一次测控装置扩展 YC（111 点，累计 160 YC） ----------
    for bay_id in range(1, 12):
        equip_id = PRIMARY_BAY_EQUIP[bay_id]
        bay_label = BAY_NAMES[bay_id]
        ioa = 16385
        for suffix, val, uid, hi_t, top, bot, lo_b, db, mscale in BAY_EXTRA_YC[bay_id]:
            yc_id += 1
            add_yc(
                cur,
                yc_id,
                "%s %s" % (bay_label, suffix),
                bay_id,
                equip_id,
                bay_id,
                1,
                ioa,
                val,
                uid,
                hi_t,
                top,
                bot,
                lo_b,
                db,
                mscale,
            )
            ioa += 1

    # 3 个站级实时计算点（UNITID=0，CALCID=1..3，由 arp_rtcalc 每秒计算回写）
    calc_yc_specs = [
        (1, "全站光伏总有功(计算)", 41.5, 3, 60.0, 52.0, -2.0, -5.0, 0.5, 65.0),
        (2, "全站光伏总无功(计算)", 1.75, 4, 20.0, 15.0, -15.0, -20.0, 0.2, 25.0),
        (3, "主变及站内有功损耗(计算)", 0.52, 3, 5.0, 3.0, -1.0, -2.0, 0.1, 6.0),
    ]
    for calc_id, cname, val, uid, hi_t, top, bot, lo_b, db, mscale in calc_yc_specs:
        yc_id += 1
        add_yc(
            cur,
            yc_id,
            cname,
            1,
            5,
            0,
            1,
            20000 + calc_id,
            val,
            uid,
            hi_t,
            top,
            bot,
            lo_b,
            db,
            mscale,
            calc_id=calc_id,
            store_mode=1,
            store_period=5,
        )
        hist_candidates.append((1, yc_id, cname, 1, "844 断路器", 1, 5))

    # ---------- 2. 5 台光伏区逆变器通管机（Units 12..16，每台 6 组逆变器 × 6 YC = 36 YC -> 180 YC） ----------
    inv_metrics = [
        # (suffix, base_val, unit_id, hi_top, top, bottom, low_bottom, deadband, max_scale)
        ("直流电压", 1085.0, 12, 1450.0, 1350.0, 500.0, 400.0, 5.0, 1500.0),
        ("直流电流", 1180.0, 2, 1800.0, 1600.0, 0.0, -10.0, 5.0, 2000.0),
        ("交流有功 P", 1250.0, 13, 1850.0, 1650.0, -10.0, -20.0, 10.0, 2000.0),
        ("交流无功 Q", 55.0, 14, 600.0, 450.0, -450.0, -600.0, 5.0, 800.0),
        ("转换效率", 98.6, 10, 100.0, 99.8, 92.0, 88.0, 0.2, 100.0),
        ("机内 IGBT 温度", 48.2, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 100.0),
    ]
    for zone in range(1, 6):
        unit_id = 11 + zone
        bay_id = 3 + zone
        equip_id = 37 + zone
        equip_name = "#%d 光伏方阵逆变器群" % zone
        ioa = 16385
        for inv_idx in range(1, 7):
            for m_idx, (msuf, bval, uid, hi_t, top, bot, lo_b, db, mscale) in enumerate(inv_metrics):
                yc_id += 1
                scaled = bval + (zone - 3) * (15.0 if m_idx == 2 else 0.5) + (inv_idx - 3) * (
                    12.0 if m_idx == 2 else 0.3
                )
                pname = "#%d区 %d#逆变器 %s" % (zone, inv_idx, msuf)
                sm = 1 if (inv_idx == 1 and m_idx == 2) else 0
                sp = 5 if sm else 0
                add_yc(
                    cur,
                    yc_id,
                    pname,
                    bay_id,
                    equip_id,
                    unit_id,
                    2,
                    ioa,
                    round(scaled, 2),
                    uid,
                    hi_t,
                    top,
                    bot,
                    lo_b,
                    db,
                    mscale,
                    store_mode=sm,
                    store_period=sp,
                )
                if sm:
                    hist_candidates.append((1, yc_id, pname, bay_id, equip_name, 1, 5))
                ioa += 1

    # ---------- 3. 2 台箱变测控通管机（Units 17..18，每台 5 台箱变 × 7 YC = 35 YC -> 70 YC） ----------
    box_metrics = [
        ("高压 Ia", 42.5, 2, 85.0, 72.0, 0.0, -2.0, 0.5, 100.0),
        ("低压 Uab", 802.0, 12, 880.0, 850.0, 750.0, 720.0, 2.0, 950.0),
        ("低压 Ia", 1810.0, 2, 2600.0, 2300.0, 0.0, -10.0, 10.0, 3000.0),
        ("有功功率 P", 2480.0, 13, 3400.0, 3150.0, -20.0, -50.0, 10.0, 3600.0),
        ("无功功率 Q", 110.0, 14, 800.0, 600.0, -600.0, -800.0, 5.0, 1000.0),
        ("箱变油温", 51.5, 6, 85.0, 75.0, -10.0, -20.0, 1.0, 110.0),
        ("箱变绕温", 59.2, 6, 95.0, 85.0, -10.0, -20.0, 1.0, 120.0),
    ]
    box_groups = [
        (17, 4, 43, "#1～#3 光伏升压箱变群", range(1, 6)),
        (18, 7, 44, "#4～#5 光伏升压箱变群", range(6, 11)),
    ]
    for unit_id, bay_id, equip_id, eq_name, box_nums in box_groups:
        ioa = 16385
        for box_no in box_nums:
            for m_idx, (msuf, bval, uid, hi_t, top, bot, lo_b, db, mscale) in enumerate(box_metrics):
                yc_id += 1
                val = bval + (box_no % 5) * (25.0 if m_idx == 3 else 0.4)
                pname = "#%02d箱变 %s" % (box_no, msuf)
                sm = 1 if m_idx in (3, 5) else 0
                sp = 5 if sm else 0
                add_yc(
                    cur,
                    yc_id,
                    pname,
                    bay_id,
                    equip_id,
                    unit_id,
                    1,
                    ioa,
                    round(val, 2),
                    uid,
                    hi_t,
                    top,
                    bot,
                    lo_b,
                    db,
                    mscale,
                    store_mode=sm,
                    store_period=sp,
                )
                if sm:
                    hist_candidates.append((1, yc_id, pname, bay_id, eq_name, 1, 5))
                ioa += 1

    # ---------- 4. Unit 19 电能表采集器 YC（23 点） ----------
    meter_yc_names = [
        ("主关口 A 相电压", 64.1, 1, 70.0, 67.5, 59.5, 57.0, 0.5, 80.0),
        ("主关口 B 相电压", 64.0, 1, 70.0, 67.5, 59.5, 57.0, 0.5, 80.0),
        ("主关口 C 相电压", 64.2, 1, 70.0, 67.5, 59.5, 57.0, 0.5, 80.0),
        ("主关口 A 相电流", 182.4, 2, 420.0, 360.0, 0.0, -5.0, 2.0, 500.0),
        ("主关口 B 相电流", 181.9, 2, 420.0, 360.0, 0.0, -5.0, 2.0, 500.0),
        ("主关口 C 相电流", 182.8, 2, 420.0, 360.0, 0.0, -5.0, 2.0, 500.0),
        ("主关口瞬时有功", 34.82, 3, 55.0, 48.0, -2.0, -5.0, 0.5, 60.0),
        ("主关口瞬时无功", 2.08, 4, 20.0, 15.0, -15.0, -20.0, 0.2, 25.0),
        ("主关口功率因数", 0.993, 0, 1.0, 0.999, 0.9, 0.85, 0.01, 1.0),
        ("副关口 A 相电流", 182.2, 2, 420.0, 360.0, 0.0, -5.0, 2.0, 500.0),
        ("副关口 B 相电流", 181.7, 2, 420.0, 360.0, 0.0, -5.0, 2.0, 500.0),
        ("副关口瞬时有功", 34.80, 3, 55.0, 48.0, -2.0, -5.0, 0.5, 60.0),
        ("副关口瞬时无功", 2.10, 4, 20.0, 15.0, -15.0, -20.0, 0.2, 25.0),
        ("副关口功率因数", 0.993, 0, 1.0, 0.999, 0.9, 0.85, 0.01, 1.0),
        ("#1集电线表瞬时有功", 7.40, 3, 14.0, 12.0, -1.0, -2.0, 0.2, 15.0),
        ("#2集电线表瞬时有功", 7.85, 3, 14.0, 12.0, -1.0, -2.0, 0.2, 15.0),
        ("#3集电线表瞬时有功", 8.30, 3, 14.0, 12.0, -1.0, -2.0, 0.2, 15.0),
        ("#4集电线表瞬时有功", 8.75, 3, 14.0, 12.0, -1.0, -2.0, 0.2, 15.0),
        ("#5集电线表瞬时有功", 9.20, 3, 14.0, 12.0, -1.0, -2.0, 0.2, 15.0),
        ("站用变电表瞬时有功", 0.32, 3, 1.2, 0.9, -0.2, -0.5, 0.05, 1.5),
        ("SVG 电表瞬时无功", 4.50, 4, 12.0, 10.0, -10.0, -12.0, 0.2, 15.0),
        ("主关口 15 分钟需量", 35.10, 3, 55.0, 48.0, -2.0, -5.0, 0.5, 60.0),
        ("主关口电网频率", 50.01, 5, 50.5, 50.2, 49.8, 49.5, 0.02, 55.0),
    ]
    ioa = 16385
    for mname, val, uid, hi_t, top, bot, lo_b, db, mscale in meter_yc_names:
        yc_id += 1
        add_yc(cur, yc_id, mname, 1, 45, 19, 3, ioa, val, uid, hi_t, top, bot, lo_b, db, mscale)
        ioa += 1

    # ---------- 5. Unit 20 光伏环境气象监测仪 YC（16 点） ----------
    weather_ycs = [
        ("水平总辐射强度", 785.0, 8, 1400.0, 1250.0, -5.0, -10.0, 5.0, 1500.0, True),
        ("方阵斜面辐射强度", 862.0, 8, 1450.0, 1300.0, -5.0, -10.0, 5.0, 1500.0, True),
        ("直接法向辐射 DNI", 640.0, 8, 1300.0, 1150.0, -5.0, -10.0, 5.0, 1400.0, False),
        ("散射辐射强度", 145.0, 8, 600.0, 500.0, -5.0, -10.0, 5.0, 800.0, False),
        ("组件背板温度 1", 43.2, 6, 80.0, 70.0, -25.0, -35.0, 0.5, 90.0, True),
        ("组件背板温度 2", 42.8, 6, 80.0, 70.0, -25.0, -35.0, 0.5, 90.0, False),
        ("组件背板温度 3", 43.5, 6, 80.0, 70.0, -25.0, -35.0, 0.5, 90.0, False),
        ("组件背板温度 4", 43.0, 6, 80.0, 70.0, -25.0, -35.0, 0.5, 90.0, False),
        ("站区环境温度", 24.6, 6, 50.0, 42.0, -20.0, -30.0, 0.5, 60.0, True),
        ("站区相对湿度", 46.5, 10, 98.0, 92.0, 5.0, 2.0, 1.0, 100.0, False),
        ("2 分钟平均风速", 3.8, 9, 25.0, 18.0, -0.5, -1.0, 0.2, 35.0, True),
        ("瞬时极大风速", 5.2, 9, 30.0, 22.0, -0.5, -1.0, 0.2, 40.0, False),
        ("瞬时风向角", 168.0, 11, 365.0, 361.0, -1.0, -5.0, 2.0, 360.0, False),
        ("大气压强", 1012.4, 17, 1060.0, 1045.0, 940.0, 920.0, 0.5, 1100.0, False),
        ("当日累计日照时数", 6.4, 0, 16.0, 14.0, -0.5, -1.0, 0.1, 24.0, False),
        ("当日累计斜面辐射量", 4.85, 0, 12.0, 10.0, -0.2, -0.5, 0.1, 15.0, False),
    ]
    ioa = 16385
    for wname, val, uid, hi_t, top, bot, lo_b, db, mscale, keep_hist in weather_ycs:
        yc_id += 1
        sm = 1 if keep_hist else 0
        sp = 5 if keep_hist else 0
        add_yc(
            cur,
            yc_id,
            "气象站 %s" % wname,
            10,
            46,
            20,
            1,
            ioa,
            val,
            uid,
            hi_t,
            top,
            bot,
            lo_b,
            db,
            mscale,
            store_mode=sm,
            store_period=sp,
        )
        if keep_hist:
            hist_candidates.append((1, yc_id, "气象站 %s" % wname, 10, "全站环境气象监测站", 1, 5))
        ioa += 1

    # ---------- 6. Unit 21 站用交直流及公用测控 YC（30 点，总计正好 486 YC） ----------
    aux_ycs = [
        ("直流 I 段控母电压", 224.2, 12, 248.0, 242.0, 205.0, 198.0, 1.0, 260.0, True),
        ("直流 I 段合母电压", 232.5, 12, 255.0, 248.0, 210.0, 202.0, 1.0, 265.0, False),
        ("直流 II 段控母电压", 224.0, 12, 248.0, 242.0, 205.0, 198.0, 1.0, 260.0, True),
        ("直流 II 段合母电压", 232.2, 12, 255.0, 248.0, 210.0, 202.0, 1.0, 265.0, False),
        ("直流正对地绝缘电阻", 999.0, 0, 2000.0, 1500.0, 50.0, 25.0, 5.0, 1000.0, False),
        ("直流负对地绝缘电阻", 998.0, 0, 2000.0, 1500.0, 50.0, 25.0, 5.0, 1000.0, False),
        ("直流母线交流窜入电压", 0.2, 12, 25.0, 15.0, -1.0, -2.0, 0.2, 50.0, False),
        ("#1 充电机输出电流", 8.4, 2, 40.0, 32.0, -1.0, -2.0, 0.5, 50.0, False),
        ("#2 充电机输出电流", 8.2, 2, 40.0, 32.0, -1.0, -2.0, 0.5, 50.0, False),
        ("#1 蓄电池组端电压", 232.4, 12, 255.0, 248.0, 208.0, 200.0, 1.0, 265.0, False),
        ("#1 蓄电池组浮充电流", 0.35, 2, 30.0, 20.0, -20.0, -30.0, 0.2, 40.0, False),
        ("#1 蓄电池单体最高电压", 2.24, 12, 2.45, 2.38, 2.05, 1.95, 0.02, 2.6, False),
        ("#1 蓄电池单体最低电压", 2.22, 12, 2.45, 2.38, 2.05, 1.95, 0.02, 2.6, False),
        ("#1 蓄电池室温度", 23.5, 6, 38.0, 32.0, 5.0, 0.0, 0.5, 50.0, False),
        ("#2 蓄电池组端电压", 232.1, 12, 255.0, 248.0, 208.0, 200.0, 1.0, 265.0, False),
        ("#2 蓄电池组浮充电流", 0.32, 2, 30.0, 20.0, -20.0, -30.0, 0.2, 40.0, False),
        ("#1 UPS 输出电压", 220.4, 12, 242.0, 235.0, 205.0, 198.0, 1.0, 260.0, True),
        ("#1 UPS 输出电流", 12.6, 2, 45.0, 36.0, -1.0, -2.0, 0.5, 50.0, False),
        ("#1 UPS 输出频率", 50.00, 5, 50.5, 50.2, 49.8, 49.5, 0.02, 55.0, False),
        ("#1 UPS 负载率", 28.4, 10, 90.0, 80.0, -1.0, -5.0, 1.0, 100.0, False),
        ("#2 UPS 输出电压", 220.2, 12, 242.0, 235.0, 205.0, 198.0, 1.0, 260.0, False),
        ("#2 UPS 输出电流", 11.8, 2, 45.0, 36.0, -1.0, -2.0, 0.5, 50.0, False),
        ("#2 UPS 负载率", 26.2, 10, 90.0, 80.0, -1.0, -5.0, 1.0, 100.0, False),
        ("站用 380V I 段 Uab", 400.6, 12, 435.0, 425.0, 375.0, 365.0, 2.0, 450.0, False),
        ("站用 380V II 段 Uab", 401.1, 12, 435.0, 425.0, 375.0, 365.0, 2.0, 450.0, False),
        ("主控室环境温度", 23.8, 6, 36.0, 30.0, 8.0, 4.0, 0.5, 50.0, False),
        ("主控室相对湿度", 45.0, 10, 85.0, 75.0, 15.0, 10.0, 1.0, 100.0, False),
        ("二次设备室温度", 22.9, 6, 35.0, 29.0, 8.0, 4.0, 0.5, 50.0, False),
        ("35kV 配电室温度", 25.4, 6, 42.0, 36.0, 0.0, -5.0, 0.5, 55.0, False),
        ("站用柴发蓄电池电压", 26.8, 12, 30.0, 28.8, 22.5, 21.0, 0.2, 32.0, False),
    ]
    ioa = 16385
    for aname, val, uid, hi_t, top, bot, lo_b, db, mscale, keep_hist in aux_ycs:
        yc_id += 1
        sm = 1 if keep_hist else 0
        sp = 5 if keep_hist else 0
        add_yc(
            cur,
            yc_id,
            aname,
            11,
            47,
            21,
            1,
            ioa,
            val,
            uid,
            hi_t,
            top,
            bot,
            lo_b,
            db,
            mscale,
            store_mode=sm,
            store_period=sp,
        )
        if keep_hist:
            hist_candidates.append((1, yc_id, aname, 11, "站用交直流电源及公用屏", 1, 5))
        ioa += 1

    # ---------- 7. 扩展遥控 YK（50 点，累计 60 YK）及配对位置遥信 ----------
    # 先记录新增遥控，同时记录与遥信的联动关系
    # 7.1 主变控制（Unit 2：有载调压步调节 + 4 组冷却器/中性点控制）
    yk_id += 1
    add_yk(cur, yk_id, "#1 主变 有载调压升降档", 2, 10, 2, 1, 24577, ctrl_type=7,
           need_check_state=0, need_wf_check=0, close_desc="升档", trip_desc="降档")
    yk_linked_yx_specs = []  # (unit_id, bay_id, equip_id, model_id, yx_name, init_val, yk_id)
    for k_idx, kname in enumerate(["#1 主变 冷却器 1 投退", "#1 主变 冷却器 2 投退",
                                   "#1 主变 冷却器 3 投退", "#1 主变 信号复归"], start=1):
        yk_id += 1
        add_yk(cur, yk_id, kname, 2, 10, 2, 1, 24577 + k_idx, ctrl_type=1, need_check_state=0)
        yk_linked_yx_specs.append((2, 2, 10, 1, kname.replace("投退", "运行状态"), 1 if k_idx <= 2 else 0, yk_id))

    # 7.2 #1 SVG 控制（Unit 9：启停 + 3 个控制/复归 + 1 个无功短浮点设点）
    svg_yks = [
        ("#1 SVG 并网启停", 1, 1, "启动", "停机"),
        ("#1 SVG 恒电压模式投入", 1, 1, "投入", "退出"),
        ("#1 SVG 恒无功模式投入", 1, 0, "投入", "退出"),
        ("#1 SVG 故障复归", 1, 0, "复归", "复归"),
        ("#1 SVG 无功目标设定", 6, 0, "设定", "设定"),
    ]
    for idx, (sname, ctype, init_v, cd, td) in enumerate(svg_yks):
        yk_id += 1
        add_yk(cur, yk_id, sname, 9, 31, 9, 1, 24577 + idx, ctrl_type=ctype,
               need_check_state=0, close_desc=cd, trip_desc=td)
        if ctype == 1:
            yk_linked_yx_specs.append((9, 9, 31, 1, sname + "状态", init_v, yk_id))

    # 7.3 5 个光伏区逆变器通管机（Units 12..16，每台 6 个逆变器启停遥控 = 30 YK）
    for zone in range(1, 6):
        unit_id = 11 + zone
        bay_id = 3 + zone
        equip_id = 37 + zone
        for inv_idx in range(1, 7):
            yk_id += 1
            kname = "#%d区 %d#逆变器 启停遥控" % (zone, inv_idx)
            add_yk(cur, yk_id, kname, bay_id, equip_id, unit_id, 2, 24576 + inv_idx,
                   ctrl_type=1, need_check_state=1, close_desc="开机并网", trip_desc="停机")
            yk_linked_yx_specs.append(
                (unit_id, bay_id, equip_id, 2, "#%d区 %d#逆变器 并网运行" % (zone, inv_idx), 1, yk_id)
            )

    # 7.4 箱变低压开关遥控（Units 17..18，每台 3 个 = 6 YK）
    for unit_id, bay_id, equip_id, start_box in [(17, 4, 43, 1), (18, 7, 44, 6)]:
        for offset in range(3):
            box_no = start_box + offset
            yk_id += 1
            kname = "#%02d箱变 低压总开关遥控" % box_no
            add_yk(cur, yk_id, kname, bay_id, equip_id, unit_id, 1, 24577 + offset,
                   ctrl_type=1, need_check_state=1)
            yk_linked_yx_specs.append(
                (unit_id, bay_id, equip_id, 1, "#%02d箱变 低压总开关位置" % box_no, 1, yk_id)
            )

    # 7.5 站用公用遥控（Unit 21，4 个 = 4 YK -> 累计 60 YK）
    aux_yks = [
        ("站用 380V I 段进线开关遥控", 1),
        ("站用 380V II 段进线开关遥控", 1),
        ("站用 380V 母联开关遥控", 0),
        ("主控室事故照明投入遥控", 0),
    ]
    for idx, (aname, init_v) in enumerate(aux_yks):
        yk_id += 1
        add_yk(cur, yk_id, aname, 11, 47, 21, 1, 24577 + idx, ctrl_type=1, need_check_state=1)
        yk_linked_yx_specs.append((21, 11, 47, 1, aname.replace("遥控", "位置"), init_v, yk_id))

    # 按 unit_id 汇总联动遥信
    linked_yx_by_unit = {}
    for item in yk_linked_yx_specs:
        linked_yx_by_unit.setdefault(item[0], []).append(item)

    # ---------- 8. 扩展遥信 YX（432 点，累计 460 YX） ----------
    # 8.1 原有 11 台一次装置扩展遥信（每台 12 点 = 132 点，累计 160 YX）
    for bay_id in range(1, 12):
        equip_id = PRIMARY_BAY_EQUIP[bay_id]
        bay_label = BAY_NAMES[bay_id]
        ioa = 101
        linked = linked_yx_by_unit.get(bay_id, [])
        for _, _, _, _, lname, lval, lctrl in linked:
            yx_id += 1
            add_yx(cur, yx_id, lname, bay_id, equip_id, bay_id, 1, ioa, lval,
                   alarm_type=1, link_ctrl_id=lctrl, open_msg="分闸", close_msg="合闸")
            ioa += 1
        need_more = 12 - len(linked)
        for t_idx in range(need_more):
            tsuf, init_v, atype = BAY_EXTRA_YX_TEMPLATES[t_idx]
            yx_id += 1
            add_yx(cur, yx_id, "%s %s" % (bay_label, tsuf), bay_id, equip_id, bay_id, 1, ioa,
                   init_v, alarm_type=atype)
            ioa += 1

    # 8.2 5 台逆变器通管机 YX（Units 12..16，每台 36 点 = 180 点 -> 累计 340 YX）
    inv_yx_extra = [
        ("直流侧开关合位", 1, 1, "分闸", "合闸"),
        ("交流侧开关合位", 1, 1, "分闸", "合闸"),
        ("限功率运行状态", 0, 1, "退出", "投入"),
        ("逆变器故障告警", 0, 0, "复归", "动作"),
        ("通讯正常状态", 1, 1, "中断", "正常"),
    ]
    for zone in range(1, 6):
        unit_id = 11 + zone
        bay_id = 3 + zone
        equip_id = 37 + zone
        ioa = 1
        # 先放 6 个配对的并网运行位置 YX
        for _, _, _, _, lname, lval, lctrl in linked_yx_by_unit.get(unit_id, []):
            yx_id += 1
            add_yx(cur, yx_id, lname, bay_id, equip_id, unit_id, 2, ioa, lval,
                   alarm_type=1, link_ctrl_id=lctrl, open_msg="停机", close_msg="并网")
            ioa += 1
        # 每台逆变器补 5 个状态 YX -> 6*5 = 30，共 36 YX / 通管机
        for inv_idx in range(1, 7):
            for ysuf, init_v, atype, omsg, cmsg in inv_yx_extra:
                yx_id += 1
                add_yx(cur, yx_id, "#%d区 %d#逆变器 %s" % (zone, inv_idx, ysuf),
                       bay_id, equip_id, unit_id, 2, ioa, init_v,
                       alarm_type=atype, open_msg=omsg, close_msg=cmsg)
                ioa += 1

    # 8.3 2 台箱变测控通管机 YX（Units 17..18，每台 30 点 = 60 点 -> 累计 400 YX）
    box_yx_templates = [
        ("高压负荷开关合位", 1, 1, "分闸", "合闸"),
        ("高压接地刀合位", 0, 1, "分闸", "合闸"),
        ("轻瓦斯告警", 0, 1, "复归", "动作"),
        ("重瓦斯跳闸", 0, 0, "复归", "动作"),
        ("油温高告警", 0, 1, "复归", "动作"),
        ("门禁烟感告警", 0, 1, "复归", "动作"),
    ]
    for unit_id, bay_id, equip_id, _, box_nums in box_groups:
        ioa = 1
        linked = linked_yx_by_unit.get(unit_id, [])
        for _, _, _, _, lname, lval, lctrl in linked:
            yx_id += 1
            add_yx(cur, yx_id, lname, bay_id, equip_id, unit_id, 1, ioa, lval,
                   alarm_type=1, link_ctrl_id=lctrl, open_msg="分闸", close_msg="合闸")
            ioa += 1
        # 5 台箱变补齐 27 个遥信（总计 30 点 / 通管机）
        added = len(linked)
        for box_no in box_nums:
            for ysuf, init_v, atype, omsg, cmsg in box_yx_templates:
                if added >= 30:
                    break
                yx_id += 1
                add_yx(cur, yx_id, "#%02d箱变 %s" % (box_no, ysuf),
                       bay_id, equip_id, unit_id, 1, ioa, init_v,
                       alarm_type=atype, open_msg=omsg, close_msg=cmsg)
                ioa += 1
                added += 1

    # 8.4 Unit 19 电能表采集器 YX（12 点 -> 累计 412 YX）
    meter_yxs = [
        ("主关口表通讯正常", 1), ("副关口表通讯正常", 1), ("#1集电线表通讯正常", 1),
        ("#2集电线表通讯正常", 1), ("#3集电线表通讯正常", 1), ("#4集电线表通讯正常", 1),
        ("#5集电线表通讯正常", 1), ("站用变电表通讯正常", 1), ("主关口表失压告警", 0),
        ("主关口表失流告警", 0), ("电能量采集终端对时异常", 0), ("电表屏电源失电告警", 0),
    ]
    ioa = 1
    for mname, init_v in meter_yxs:
        yx_id += 1
        add_yx(cur, yx_id, mname, 1, 45, 19, 3, ioa, init_v, alarm_type=1)
        ioa += 1

    # 8.5 Unit 20 光伏环境气象监测仪 YX（8 点 -> 累计 420 YX）
    weather_yxs = [
        ("总辐射传感器运行正常", 1), ("斜面辐射传感器运行正常", 1),
        ("风速风向仪运行正常", 1), ("温湿度传感器运行正常", 1),
        ("组件温度采集正常", 1), ("大风预警信号", 0),
        ("沙尘暴预警信号", 0), ("气象站电源告警", 0),
    ]
    ioa = 1
    for wname, init_v in weather_yxs:
        yx_id += 1
        add_yx(cur, yx_id, "气象站 %s" % wname, 10, 46, 20, 1, ioa, init_v, alarm_type=1)
        ioa += 1

    # 8.6 Unit 21 站用交直流及公用测控 YX（40 点，IOA 从 101 起避开画面 #3 挂载的 YX 29..45 -> 累计 477 YX）
    ioa = 101
    for _, _, _, _, lname, lval, lctrl in linked_yx_by_unit.get(21, []):
        yx_id += 1
        add_yx(cur, yx_id, lname, 11, 47, 21, 1, ioa, lval,
               alarm_type=1, link_ctrl_id=lctrl, open_msg="分闸", close_msg="合闸")
        ioa += 1
    aux_yxs = [
        ("直流 I 段母线接地告警", 0), ("直流 II 段母线接地告警", 0),
        ("直流 I 段绝缘降低告警", 0), ("直流 II 段绝缘降低告警", 0),
        ("直流母线电压越限告警", 0), ("直流母线交流窜入告警", 0),
        ("#1 充电机运行正常", 1), ("#1 充电机模块故障", 0),
        ("#2 充电机运行正常", 1), ("#2 充电机模块故障", 0),
        ("#1 蓄电池巡检仪告警", 0), ("#2 蓄电池巡检仪告警", 0),
        ("#1 蓄电池熔断器熔断", 0), ("#2 蓄电池熔断器熔断", 0),
        ("#1 UPS 逆变运行", 1), ("#1 UPS 旁路运行", 0),
        ("#1 UPS 市电输入异常", 0), ("#1 UPS 综合故障", 0),
        ("#2 UPS 逆变运行", 1), ("#2 UPS 旁路运行", 0),
        ("#2 UPS 市电输入异常", 0), ("#2 UPS 综合故障", 0),
        ("站用 380V 备自投已充电", 1), ("站用 380V 备自投动作", 0),
        ("北斗/GPS 对时主钟锁定", 1), ("北斗/GPS 对时备钟锁定", 1),
        ("主控室消防烟感告警", 0), ("35kV 配电室消防烟感告警", 0),
        ("SVG 室消防告警", 0), ("蓄电池室氢浓度告警", 0),
        ("主控室门禁打开", 0), ("电缆沟水浸告警", 0),
        ("全站安防周界入侵告警", 0), ("主控室空调运行状态", 1),
        ("二次室空调运行状态", 1), ("公用测控测试变位点", 0),
    ]
    for aname, init_v in aux_yxs:
        yx_id += 1
        add_yx(cur, yx_id, aname, 11, 47, 21, 1, ioa, init_v, alarm_type=1)
        ioa += 1

    # ---------- 9. 扩展遥脉 YM（39 点，累计 40 YM） ----------
    # Unit 19 集中采集 24 点 + Units 12..16 每台 3 点（15 点）= 39 点
    meter_yms = [
        ("主关口反向有功电度", 142.3), ("主关口正向无功电度", 618.4), ("主关口反向无功电度", 95.2),
        ("副关口正向有功电度", 12478.9), ("副关口反向有功电度", 142.1),
        ("副关口正向无功电度", 617.8), ("副关口反向无功电度", 94.9),
        ("#1集电线正向有功电度", 2215.6), ("#1集电线反向有功电度", 18.4),
        ("#1集电线正向无功电度", 104.2),
        ("#2集电线正向有功电度", 2368.4), ("#2集电线反向有功电度", 17.9),
        ("#2集电线正向无功电度", 110.5),
        ("#3集电线正向有功电度", 2512.8), ("#3集电线反向有功电度", 19.2),
        ("#3集电线正向无功电度", 116.8),
        ("#4集电线正向有功电度", 2645.2), ("#4集电线反向有功电度", 20.1),
        ("#4集电线正向无功电度", 122.4),
        ("#5集电线正向有功电度", 2780.5), ("#5集电线反向有功电度", 21.0),
        ("#5集电线正向无功电度", 128.1),
        ("站用变累计用电量", 412.6), ("#1 SVG 累计无功电量", 845.0),
    ]
    ioa = 25601
    for mname, mval in meter_yms:
        ym_id += 1
        add_ym(cur, ym_id, mname, 1, 45, 19, 3, ioa, mval)
        if "正向有功" in mname or "用电量" in mname:
            hist_candidates.append((3, ym_id, mname, 1, "关口及集电线电能表屏", 1, 5))
        ioa += 1

    for zone in range(1, 6):
        unit_id = 11 + zone
        bay_id = 3 + zone
        equip_id = 37 + zone
        for idx, label in enumerate(["日累计发电量", "月累计发电量", "总累计发电量"]):
            ym_id += 1
            base_e = [68.5, 1920.0, 24500.0][idx] + zone * [4.2, 115.0, 1480.0][idx]
            add_ym(cur, ym_id, "#%d区逆变器群 %s" % (zone, label),
                   bay_id, equip_id, unit_id, 2, 25601 + idx, round(base_e, 1))

    # ---------- 10. 扩展遥设 YS（7 点，累计 8 YS） ----------
    extra_ys = [
        (2, "全站 AGC 有功目标设定", 1, 5, 1, 1, 25001),
        (3, "全站 AVC 电压目标设定", 10, 33, 10, 1, 25002),
        (4, "#1 光伏区限功率设定", 4, 38, 12, 2, 25001),
        (5, "#2 光伏区限功率设定", 5, 39, 13, 2, 25001),
        (6, "#3 光伏区限功率设定", 6, 40, 14, 2, 25001),
        (7, "#4 光伏区限功率设定", 7, 41, 15, 2, 25001),
        (8, "#5 光伏区限功率设定", 8, 42, 16, 2, 25001),
    ]
    for ys_id, yname, bay_id, eq_id, unit_id, model_id, pt_id in extra_ys:
        insert_row(
            cur,
            "ARPSET",
            {
                "YSSIGNALID": ys_id,
                "YSSIGNALNAME": yname,
                "SITEID": SITE_ID,
                "BAYID": bay_id,
                "EQUIPID": eq_id,
                "NODEALIAID": FRONT_NODE_ALIAS,
                "UNITLOGICID": unit_id,
                "UNITID": unit_id,
                "UNITMODELID": model_id,
                "SEQINNODE": ys_id,
                "POINTID": pt_id,
            },
        )

    return hist_candidates


def update_calc_history_and_dispatch(cur, hist_candidates):
    # 1. 更新并补充实时计算 RTCALCULATION（按 CALCID 动态回填目标点 SIGNALID）
    cur.execute('SELECT "CALCID", "YCSIGNALID" FROM "RTANALOG" WHERE "CALCID" > 0')
    calc_yc_targets = dict(cur.fetchall())
    cur.execute(
        'UPDATE "RTCALCULATION" SET "SIGNALID"=?, "EXPRESSION"=? WHERE "CALCID"=1',
        (calc_yc_targets.get(1, 10), b"yc(19) + yc(23) + yc(27) + yc(31) + yc(35)"),
    )
    extra_calcs = [
        (2, 5, 1, calc_yc_targets[2], b"yc(20) + yc(24) + yc(28) + yc(32) + yc(36)"),
        (3, 5, 1, calc_yc_targets[3], b"yc(19) + yc(23) + yc(27) + yc(31) + yc(35) - yc(10)"),
        (4, 5, 2, 1, b"return (yx(4) == 0 and yx(10) == 0 and yx(12) == 0) and 1 or 0"),
    ]
    for calc_id, eq_id, sig_type, sig_id, expr in extra_calcs:
        insert_row(
            cur,
            "RTCALCULATION",
            {
                "CALCID": calc_id,
                "SITEID": SITE_ID,
                "EQUIPID": eq_id,
                "SIGNALTYPE": sig_type,
                "SIGNALID": sig_id,
                "EXPRESSION": expr,
            },
        )

    # 2. 补充历史存储登记 HTDAYSTORE（既有 1..50 + 扩展关键点 + 4 个秒级重点点）
    reg_id = 50
    for sig_type, sig_id, sig_name, bay_id, eq_name, smode, speriod in hist_candidates:
        reg_id += 1
        insert_row(
            cur,
            "HTDAYSTORE",
            {
                "ID": reg_id,
                "SIGTYPE": sig_type,
                "SIGID": sig_id,
                "SIGNAME": sig_name,
                "STOREMODE": smode,
                "STOREPERIOD": speriod,
                "SITENAME": SITE_NAME,
                "BAYNAME": BAY_NAMES[bay_id],
                "EQUIPNAME": eq_name,
            },
        )
    # 4 个 5 秒级重点监测点（844 P、35kV Uab、35kV Fr、#1 主变油温1）
    sec_points = [
        (10, "844 P", 1, "844 断路器"),
        (16, "35kV 母线 PT Uab", 10, "35kV 母线 PT"),
        (17, "35kV 母线 PT Fr", 10, "35kV 母线 PT"),
        (1, "#1 主变 油面温度 1", 2, "#1 主变"),
    ]
    for sig_id, sig_name, bay_id, eq_name in sec_points:
        reg_id += 1
        insert_row(
            cur,
            "HTDAYSTORE",
            {
                "ID": reg_id,
                "SIGTYPE": 1,
                "SIGID": sig_id,
                "SIGNAME": sig_name,
                "STOREMODE": 2,
                "STOREPERIOD": 5,
                "SITENAME": SITE_NAME,
                "BAYNAME": BAY_NAMES[bay_id],
                "EQUIPNAME": eq_name,
            },
        )

    # 3. 保持调度转发表 CFGDIAODU / CFGDIAODUSIG 严格与点表 (UNITID, SEQINNODE) 对齐
    cur.execute('SELECT "UNITID", "UNITNAME" FROM "RTUNITINFO"')
    unit_names = dict(cur.fetchall())

    def lookup_point(sig_type, name):
        table, name_col, seq_col = {
            1: ("RTANALOG", "YCSIGNALNAME", "SEQINNODE"),
            2: ("RTDIGITAL", "YXSIGNALNAME", "SEQINNODE"),
            3: ("RTPOWER", "YMSIGNALNAME", "SEQINNODE"),
            4: ("RTCONTROL", "CTRLSIGNALNAME", "CLOSESEQINNODE"),
        }[sig_type]
        cur.execute(
            'SELECT "UNITID", "%s", "%s" FROM "%s" WHERE "%s"=? LIMIT 1'
            % (seq_col, name_col, table, name_col),
            (name,),
        )
        row = cur.fetchone()
        if row is None:
            raise RuntimeError("转发表引用点不存在: type=%d name=%s" % (sig_type, name))
        return int(row[0]), int(row[1]), str(row[2])

    extra_forward_specs = [
        (11, 1, "507 P", 0),
        (12, 1, "509 P", 0),
        (13, 1, "511 P", 0),
        (14, 1, "#1 SVG Q", 0),
        (15, 1, "气象站 水平总辐射强度", 0),
        (16, 2, "501 位置", 1),
        (17, 2, "503 位置", 1),
        (18, 2, "505 位置", 1),
        (19, 3, "主关口反向有功电度", 0),
        (20, 4, "844 遥控", 0),
    ]
    for fid, stype, target_name, soe in extra_forward_specs:
        uid, chid, chname = lookup_point(stype, target_name)
        insert_row(
            cur,
            "CFGDIAODUSIG",
            {
                "ID": fid,
                "SITEID": SITE_ID,
                "NODEALIAID": FRONT_NODE_ALIAS,
                "DDSEQID": fid,
                "HTSEQID": fid,
                "SIGTYPE": stype,
                "DDNO": 1,
                "UNITID": uid,
                "UNITNAME": unit_names.get(uid, ""),
                "CHANNELID": chid,
                "CHANNELNAME": chname,
                "VALIDFLAG": 1,
                "SIGSUBTYPE": 0,
                "YXSOETRANSFER": soe,
            },
        )
    cur.execute(
        'SELECT "SIGTYPE", COUNT(*) FROM "CFGDIAODUSIG" '
        'WHERE "DDNO"=1 AND ("VALIDFLAG" IS NULL OR "VALIDFLAG"!=0) GROUP BY "SIGTYPE"'
    )
    counts = dict(cur.fetchall())
    cur.execute(
        'UPDATE "CFGDIAODU" SET "NUMYC_A"=?, "NUMYX_SP"=?, "NUMYX_DP"=0, "SLAVESTATIONID"=1 '
        'WHERE "DIAODUID"=1',
        (counts.get(1, 0), counts.get(2, 0)),
    )


def summarize(cur):
    tables = [
        "CFGSECTION",
        "CFGCOMMPORT",
        "RTUNITINFO",
        "CFGEQUIP",
        "RTANALOG",
        "RTDIGITAL",
        "RTCONTROL",
        "RTPOWER",
        "ARPSET",
        "HTDAYSTORE",
        "RTCALCULATION",
        "CFGDIAODUSIG",
    ]
    counts = {}
    for t in tables:
        cur.execute('SELECT COUNT(*) FROM "%s"' % t)
        counts[t] = cur.fetchone()[0]
    four_remote = (
        counts["RTANALOG"]
        + counts["RTDIGITAL"]
        + counts["RTCONTROL"]
        + counts["RTPOWER"]
    )
    print(
        "prepare-104-testdb: 完成 | 板卡=%d 端口=%d 装置=%d 设备=%d | "
        "YC=%d YX=%d YK=%d YM=%d (四遥合计=%d) YS=%d | 历史登记=%d 计算量=%d 调度转发=%d"
        % (
            counts["CFGSECTION"],
            counts["CFGCOMMPORT"],
            counts["RTUNITINFO"],
            counts["CFGEQUIP"],
            counts["RTANALOG"],
            counts["RTDIGITAL"],
            counts["RTCONTROL"],
            counts["RTPOWER"],
            four_remote,
            counts["ARPSET"],
            counts["HTDAYSTORE"],
            counts["RTCALCULATION"],
            counts["CFGDIAODUSIG"],
        )
    )
    cur.execute(
        'SELECT p."PORTID", p."PORTNAME", p."PORTUSAGE", p."PARANETADDR", p."PARANETPORT", '
        'COUNT(u."UNITID") '
        'FROM "CFGCOMMPORT" p '
        'LEFT JOIN "RTUNITINFO" u ON u."PORTLOGICID" = p."PORTLOGICID" '
        'GROUP BY p."PORTID" ORDER BY p."PORTID"'
    )
    for pid, pname, usage, addr, port, ucnt in cur.fetchall():
        role = "采集" if usage == 1 else "监控转发"
        print(
            "  端口 %d (%s, %s): %s:%s | 挂载装置=%d"
            % (pid, pname, role, addr or "*", port, ucnt)
        )


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    db_path = os.path.abspath(os.path.expanduser(args.db))
    if not os.path.isfile(db_path):
        print("prepare-104-testdb.py: 数据库文件不存在: %s" % db_path, file=sys.stderr)
        return 1

    conn = sqlite3.connect(db_path)
    try:
        conn.execute("PRAGMA journal_mode=WAL")
        conn.execute("PRAGMA synchronous=NORMAL")
        cur = conn.cursor()
        verify_base_db(cur)
        conn.execute("BEGIN")
        reset_previous_expansion(cur)
        configure_units_and_ports(cur, args.host, args.base_port, args.gi_period, args.ci_period)
        optimize_base_points(cur)
        hist_candidates = expand_four_remotes(cur)
        update_calc_history_and_dispatch(cur, hist_candidates)
        conn.commit()
        summarize(cur)
    except Exception as exc:
        conn.rollback()
        print("prepare-104-testdb.py: 失败: %s" % exc, file=sys.stderr)
        return 1
    finally:
        conn.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
