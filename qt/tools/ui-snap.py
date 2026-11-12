#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""多分辨率界面截图：校对字体、间距、控件宽高。只做工具，不改界面。

对矩阵 窗口尺寸 × 缩放倍数 逐个运行程序（缺省 arp_client）：
    <程序> --snap <png> --snap-size WxH
--snap-size 是屏幕的物理像素，缩放只改界面比例，所以主截图尺寸是 W x H，允许每边差 1 像素
（例如 2560x1440 在 1.5 倍时得到 2561x1440）。
每次运行都把 Qt 的缩放设成确定的值，不继承本机环境：
    QT_ENABLE_HIGHDPI_SCALING=0、QT_AUTO_SCREEN_SCALE_FACTOR=0、QT_SCALE_FACTOR=<缩放倍数>
QT_QPA_PLATFORM 缺省 windows。

每个组合的输出（都在 out 目录下）：
    <png>                       主截图：arp_client 是主接线图和任务栏按屏幕位置拼成的一张图，
                                arp_studio 是组态工具外框整窗
    <png 去扩展名>-alarm.png    告警窗（arp_client；告警窗开着时才有，样例数据下总是开着）
    <png 去扩展名>-login.png    登录框（arp_client、arp_studio）
    <png 去扩展名>-realtime.png 实时数据窗口（arp_client）
文件名含程序名、尺寸和缩放，例如 snap-arp_client-1920x1080-s1.25.png。

校验：
- 主截图：PNG 尺寸与 W x H 每边相差不超过 1 像素。
- 附图（告警窗、登录框、实时数据，按程序见 EXTRA_SHOTS）：必须存在，是合法 PNG 且非空。
- 进程退出码非 0，或任何一张图不合格，都算失败。
矩阵全部运行，不按屏幕大小跳过任何组合。
失败的图在 index.html 里标红，并写出实际尺寸。index.html 每个程序占一栏。

用法：
  python qt/tools/ui-snap.py [--build 构建目录] [--apps arp_client] [--client arp_client 路径]
                             [--out 输出目录] [--sizes 1280x720,1920x1080] [--scales 1,1.5]
                             [--timeout 秒] [--platform windows]
  --apps 缺省 arp_client；程序路径是 <构建目录>/src/<模块目录>/<程序名>，模块目录见 APP_DIRS。

退出码：有图失败返回 1；全部通过返回 0；参数或环境错误返回 2。
"""

import argparse
import html
import os
import struct
import subprocess
import sys

DEFAULT_APPS = ["arp_client"]
# 程序名 → 构建目录下的模块目录。新程序在这里加一行。
APP_DIRS = {"arp_client": "client", "arp_studio": "studio"}
# 程序名 → 主截图之外还要有的附图（文件名后缀），说明见 EXTRA_TITLES。
EXTRA_SHOTS = {"arp_client": ["alarm", "login", "realtime"], "arp_studio": ["login"]}
EXTRA_TITLES = {"main": "主截图", "alarm": "告警窗", "login": "登录框", "realtime": "实时数据"}
DEFAULT_SIZES = ["1280x720", "1366x768", "1920x1080", "2560x1440", "3840x2160"]
DEFAULT_SCALES = ["1", "1.25", "1.5", "2"]
# 每次运行都显式设定，覆盖机器上的 Qt 环境变量。
FIXED_SCALE_ENV = {"QT_ENABLE_HIGHDPI_SCALING": "0", "QT_AUTO_SCREEN_SCALE_FACTOR": "0"}
SIZE_TOLERANCE = 1  # 主截图每边允许差的像素数（缩放取整的误差）。
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def parse_size(text):
    """WxH → (宽, 高)。格式不对抛 ValueError。"""
    left, right = text.lower().split("x", 1)
    width, height = int(left), int(right)
    if width <= 0 or height <= 0:
        raise ValueError(text)
    return width, height


def png_size(path):
    """读 PNG 文件头的宽高。不是 PNG 或读不到返回 None。"""
    try:
        with open(path, "rb") as fh:
            head = fh.read(24)
    except OSError:
        return None
    if len(head) < 24 or head[:8] != PNG_SIGNATURE or head[12:16] != b"IHDR":
        return None
    width, height = struct.unpack(">II", head[16:24])
    return width, height


def file_name(app, size_text, scale):
    return "snap-%s-%s-s%s.png" % (app, size_text.lower(), scale)


def extra_name(main_name, kind):
    return main_name[: -len(".png")] + "-%s.png" % kind


def shot(kind, file, ok, reason, want, actual):
    return {"kind": kind, "file": file, "ok": ok, "reason": reason,
            "want": want, "actual": actual}


def check_main(path, name, size, process_error):
    want = "应为 %dx%d（每边允许差 %d 像素）" % (size[0], size[1], SIZE_TOLERANCE)
    if process_error:
        return shot("main", name, False, process_error, want, None)
    actual = png_size(path) if os.path.isfile(path) else None
    if actual is None:
        return shot("main", name, False, "没有写出有效的 PNG", want, None)
    if abs(actual[0] - size[0]) > SIZE_TOLERANCE or abs(actual[1] - size[1]) > SIZE_TOLERANCE:
        return shot("main", name, False,
                    "尺寸 %dx%d，应为 %dx%d" % (actual + size), want, actual)
    return shot("main", name, True, "", want, actual)


def check_extra(kind, path, name, process_error):
    want = "必须存在，非空"
    title = EXTRA_TITLES.get(kind, kind)
    if process_error:
        return shot(kind, name, False, process_error, want, None)
    if not os.path.isfile(path):
        return shot(kind, name, False, "没有写出%s截图" % title, want, None)
    actual = png_size(path)
    if actual is None or actual[0] <= 0 or actual[1] <= 0 or os.path.getsize(path) == 0:
        return shot(kind, name, False, "%s截图为空或不是 PNG" % title, want, actual)
    return shot(kind, name, True, "", want, actual)


def run_one(exe, out_dir, app, size_text, scale, platform, timeout):
    """运行一个组合，返回 {app, size, scale, shots}：主截图加 EXTRA_SHOTS 里的附图。"""
    size = parse_size(size_text)
    name = file_name(app, size_text, scale)
    main_png = os.path.join(out_dir, name)
    extras = EXTRA_SHOTS.get(app, [])
    for stale in [main_png] + [os.path.join(out_dir, extra_name(name, kind)) for kind in extras]:
        if os.path.isfile(stale):
            os.remove(stale)  # 旧文件不能冒充这次的结果。

    env = dict(os.environ)
    env.update(FIXED_SCALE_ENV)
    env["QT_SCALE_FACTOR"] = scale
    env.setdefault("QT_QPA_PLATFORM", platform)
    qt_dir = os.environ.get("ARP_QT_DIR", "")
    if qt_dir:
        # 与 run-msvc.bat 一样，把 Qt 的 bin 放进 PATH，程序才能找到 Qt 的 DLL。
        env["PATH"] = os.path.join(qt_dir, "bin") + os.pathsep + env.get("PATH", "")
    cmd = [exe, "--snap", main_png, "--snap-size", size_text]
    process_error = None
    try:
        proc = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                              timeout=timeout, check=False)
        if proc.returncode != 0:
            tail = proc.stderr.decode("utf-8", errors="replace").strip().splitlines()[-3:]
            process_error = "退出码 %d" % proc.returncode
            if tail:
                process_error += "：" + " / ".join(tail)
    except subprocess.TimeoutExpired:
        process_error = "超时（%d 秒）" % timeout
    except OSError as err:
        process_error = "无法运行 %s：%s" % (app, err)

    shots = [check_main(main_png, name, size, process_error)]
    for kind in extras:
        extra = extra_name(name, kind)
        shots.append(check_extra(kind, os.path.join(out_dir, extra), extra, process_error))
    return {"app": app, "size": size_text, "scale": scale, "shots": shots}


def card(item, shot_item):
    cls = "" if shot_item["ok"] else ' class="bad"'
    status = "通过" if shot_item["ok"] else "失败：" + shot_item["reason"]
    if shot_item["actual"] is not None:
        got = "实际 %dx%d" % shot_item["actual"]
    else:
        got = "实际 无法读取"
    kind = EXTRA_TITLES.get(shot_item["kind"], shot_item["kind"])
    title = "%s · 缩放 %s · %s" % (item["size"], item["scale"], kind)
    return ('<figure%s><a href="%s"><img src="%s" alt="%s"></a>'
            "<figcaption>%s<br>%s · %s<br>%s</figcaption></figure>" % (
                cls,
                html.escape(shot_item["file"]),
                html.escape(shot_item["file"]),
                html.escape(shot_item["file"]),
                html.escape(title),
                html.escape(shot_item["want"]),
                html.escape(got),
                html.escape(status),
            ))


def write_index(out_dir, results, platform, scales, apps):
    columns = []
    for app in apps:
        items = [r for r in results if r["app"] == app]
        cards = "".join(card(r, s) for r in items for s in r["shots"])
        shots = [s for r in items for s in r["shots"]]
        passed = sum(1 for s in shots if s["ok"])
        columns.append(
            '<section class="col"><h2>%s · 通过 %d 张，失败 %d 张</h2><div class="grid">%s</div></section>'
            % (html.escape(app), passed, len(shots) - passed, cards or "<p>没有截图</p>"))
    shots = [s for r in results for s in r["shots"]]
    passed = sum(1 for s in shots if s["ok"])
    page = """<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8">
<title>多分辨率截图</title>
<style>
body { font-family: "Microsoft YaHei", "WenQuanYi Micro Hei", sans-serif; margin: 16px; background: #f4f4f4; color: #222; }
h1 { font-size: 20px; }
h2 { font-size: 15px; }
.meta { color: #555; margin-bottom: 12px; font-size: 13px; }
.cols { display: flex; gap: 16px; align-items: flex-start; }
.col { flex: 1 1 0; min-width: 0; }
.grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(300px, 1fr)); gap: 12px; }
figure { margin: 0; background: #fff; border: 1px solid #ddd; padding: 8px; }
figure.bad { border: 3px solid #c00; background: #fff5f5; }
figure img { width: 100%%; height: auto; border: 1px solid #ccc; }
figcaption { font-size: 13px; margin-top: 6px; }
figure.bad figcaption { color: #b00000; font-weight: bold; }
</style></head><body>
<h1>多分辨率截图</h1>
<div class="meta">平台 %s · 缩放 %s · QT_ENABLE_HIGHDPI_SCALING=0、QT_AUTO_SCREEN_SCALE_FACTOR=0 · 合计通过 %d 张，失败 %d 张</div>
<div class="cols">%s</div>
</body></html>
""" % (
        html.escape(platform),
        html.escape(", ".join(scales)),
        passed,
        len(shots) - passed,
        "".join(columns),
    )
    path = os.path.join(out_dir, "index.html")
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(page)
    return path


def app_path(build, app, override):
    if override:
        return override
    exe = app + (".exe" if sys.platform == "win32" else "")
    return os.path.join(build, "src", APP_DIRS.get(app, ""), exe)


def main(argv):
    parser = argparse.ArgumentParser(description="多分辨率界面截图，见文件开头的说明。")
    parser.add_argument("--build", default=os.path.join(REPO, "qt", "build-msvc"),
                        help="构建目录，缺省 qt/build-msvc")
    parser.add_argument("--apps", default=",".join(DEFAULT_APPS),
                        help="逗号分隔的程序名，缺省 arp_client")
    parser.add_argument("--client", default=None,
                        help="arp_client 可执行文件路径，缺省在构建目录里找（只作用于 arp_client）")
    parser.add_argument("--out", default=None, help="输出目录，缺省构建目录下的 snap/")
    parser.add_argument("--sizes", default=",".join(DEFAULT_SIZES), help="逗号分隔的 WxH")
    parser.add_argument("--scales", default=",".join(DEFAULT_SCALES), help="逗号分隔的缩放倍数")
    parser.add_argument("--timeout", type=int, default=120, help="每个组合的超时秒数")
    parser.add_argument("--platform", default="windows", help="QT_QPA_PLATFORM，缺省 windows")
    args = parser.parse_args(argv)

    apps = [a.strip() for a in args.apps.split(",") if a.strip()]
    if not apps:
        print("ui-snap.py: --apps 为空", file=sys.stderr)
        return 2
    exes = {}
    for app in apps:
        exe = app_path(args.build, app, args.client if app == "arp_client" else None)
        if not os.path.isfile(exe):
            print("ui-snap.py: 找不到 %s：%s（先构建，或用 --client 指定）" % (app, exe),
                  file=sys.stderr)
            return 2
        exes[app] = exe
    out_dir = args.out or os.path.join(args.build, "snap")
    try:
        sizes = [s.strip() for s in args.sizes.split(",") if s.strip()]
        for s in sizes:
            parse_size(s)  # 格式不对会抛 ValueError
        scales = [s.strip() for s in args.scales.split(",") if s.strip()]
        for s in scales:
            if float(s) <= 0:
                raise ValueError(s)
    except ValueError as err:
        print("ui-snap.py: 参数格式不对：%s" % err, file=sys.stderr)
        return 2
    os.makedirs(out_dir, exist_ok=True)

    results = []
    for app in apps:
        for size_text in sizes:
            for scale in scales:
                item = run_one(exes[app], out_dir, app, size_text, scale, args.platform,
                               args.timeout)
                results.append(item)
                for shot_item in item["shots"]:
                    if shot_item["ok"]:
                        print("通过 %s 缩放 %s %s" % (app, scale, shot_item["file"]))
                    else:
                        print("失败 %s 缩放 %s %s：%s" % (app, scale, shot_item["file"],
                                                     shot_item["reason"]))

    index = write_index(out_dir, results, args.platform, scales, apps)
    shots = [s for r in results for s in r["shots"]]
    failed = [s for s in shots if not s["ok"]]
    print("")
    print("截图 %d 张，通过 %d，失败 %d" % (len(shots), len(shots) - len(failed), len(failed)))
    print("索引：%s" % index)
    return 1 if failed else 0


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main(sys.argv[1:]))
