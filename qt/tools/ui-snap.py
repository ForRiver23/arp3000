#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""多分辨率界面截图：校对字体、间距、控件宽高。只做工具，不改界面。

对矩阵 窗口尺寸 × QT_SCALE_FACTOR 逐个运行 arp_client：
    arp_client --snap <png> --snap-size WxH
环境变量 QT_SCALE_FACTOR 设为缩放倍数，QT_QPA_PLATFORM 缺省 windows。
输出到构建目录下的 snap/（缺省 qt/build-msvc/snap），文件名含尺寸和缩放，例如
snap-1920x1080-s1.25.png。最后生成 index.html（缩略图网格），用浏览器打开逐张看。

窗口尺寸是逻辑尺寸（--snap-size 的值）。缩放后实际渲染的像素是 WxH × 缩放倍数，
只跑这个像素尺寸放得下主屏的组合；放不下的跳过，并在索引页和输出里说明原因。
主屏尺寸：Windows 上自动取；其他平台或取不到时用 --screen WxH 指定，都没有就全部尝试。

用法：
  python qt/tools/ui-snap.py [--build 构建目录] [--client arp_client 路径] [--out 输出目录]
                             [--sizes 1280x720,1920x1080] [--scales 1,1.5] [--screen WxH]
                             [--timeout 秒] [--platform windows]

退出码：有截图失败返回 1；全部成功或跳过返回 0；参数或环境错误返回 2。
"""

import argparse
import html
import os
import subprocess
import sys

DEFAULT_SIZES = ["1280x720", "1366x768", "1920x1080", "2560x1440", "3840x2160"]
DEFAULT_SCALES = ["1", "1.25", "1.5", "2"]
REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def parse_size(text):
    """WxH → (宽, 高)。格式不对抛 ValueError。"""
    left, right = text.lower().split("x", 1)
    width, height = int(left), int(right)
    if width <= 0 or height <= 0:
        raise ValueError(text)
    return width, height


def primary_screen_size():
    """主屏的像素尺寸（Windows），取不到返回 None。"""
    if sys.platform != "win32":
        return None
    try:
        import ctypes

        user32 = ctypes.windll.user32
        # 不声明 DPI 感知时 GetSystemMetrics 返回缩放后的逻辑尺寸（例如 150% 下 2560x1600 变成 1707x1067），
        # 而渲染像素是按物理像素算的，必须取物理尺寸。
        try:
            user32.SetProcessDPIAware()
        except AttributeError:
            pass
        return user32.GetSystemMetrics(0), user32.GetSystemMetrics(1)
    except (OSError, AttributeError):
        return None


def physical_size(size, scale):
    width, height = size
    return round(width * float(scale)), round(height * float(scale))


def fits(size, scale, screen):
    if screen is None:
        return True, ""
    pw, ph = physical_size(size, scale)
    sw, sh = screen
    if pw <= sw and ph <= sh:
        return True, ""
    return False, "渲染像素 %dx%d 超过主屏 %dx%d" % (pw, ph, sw, sh)


def file_name(size_text, scale):
    return "snap-%s-s%s.png" % (size_text.lower(), scale)


def run_one(client, out_png, size_text, scale, platform, timeout):
    env = dict(os.environ)
    env["QT_SCALE_FACTOR"] = scale
    env.setdefault("QT_QPA_PLATFORM", platform)
    qt_dir = os.environ.get("ARP_QT_DIR", "")
    if qt_dir:
        # 与 run-msvc.bat 一样，把 Qt 的 bin 放进 PATH，arp_client 才能找到 Qt 的 DLL。
        env["PATH"] = os.path.join(qt_dir, "bin") + os.pathsep + env.get("PATH", "")
    cmd = [client, "--snap", out_png, "--snap-size", size_text]
    try:
        proc = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                              timeout=timeout, check=False)
    except subprocess.TimeoutExpired:
        return False, "超时（%d 秒）" % timeout
    except OSError as err:
        return False, "无法运行 arp_client：%s" % err
    if proc.returncode != 0 or not os.path.isfile(out_png):
        tail = proc.stderr.decode("utf-8", errors="replace").strip().splitlines()[-3:]
        reason = "退出码 %d" % proc.returncode
        if tail:
            reason += "：" + " / ".join(tail)
        return False, reason
    return True, ""


def write_index(out_dir, results, skipped, screen, platform):
    cards = []
    for item in results:
        cards.append(
            '<figure><a href="%s"><img src="%s" alt="%s"></a><figcaption>%s<br>'
            "缩放 %s · 渲染 %dx%d · %s</figcaption></figure>"
            % (
                html.escape(item["file"]),
                html.escape(item["file"]),
                html.escape(item["file"]),
                html.escape(item["size"]),
                html.escape(item["scale"]),
                item["physical"][0],
                item["physical"][1],
                "通过" if item["ok"] else "失败：" + html.escape(item["reason"]),
            )
        )
    skipped_items = "".join(
        "<li>%s · 缩放 %s：%s</li>" % (html.escape(s["size"]), html.escape(s["scale"]), html.escape(s["reason"]))
        for s in skipped
    )
    screen_text = "%dx%d" % screen if screen else "未知（全部尝试）"
    page = """<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8">
<title>arp_client 多分辨率截图</title>
<style>
body { font-family: "Microsoft YaHei", "WenQuanYi Micro Hei", sans-serif; margin: 16px; background: #f4f4f4; color: #222; }
h1 { font-size: 20px; }
.meta { color: #555; margin-bottom: 12px; }
.grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(360px, 1fr)); gap: 12px; }
figure { margin: 0; background: #fff; border: 1px solid #ddd; padding: 8px; }
figure img { width: 100%%; height: auto; border: 1px solid #ccc; }
figcaption { font-size: 13px; margin-top: 6px; }
ul { font-size: 13px; color: #7a4b00; }
</style></head><body>
<h1>arp_client 多分辨率截图</h1>
<div class="meta">平台 %s · 主屏 %s · 通过 %d 张，跳过 %d 个组合</div>
<div class="grid">%s</div>
<h2 style="font-size:16px">跳过的组合</h2>
<ul>%s</ul>
</body></html>
""" % (
        html.escape(platform),
        html.escape(screen_text),
        sum(1 for r in results if r["ok"]),
        len(skipped),
        "".join(cards),
        skipped_items or "<li>无</li>",
    )
    path = os.path.join(out_dir, "index.html")
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(page)
    return path


def main(argv):
    parser = argparse.ArgumentParser(description="多分辨率界面截图，见文件开头的说明。")
    parser.add_argument("--build", default=os.path.join(REPO, "qt", "build-msvc"),
                        help="构建目录，缺省 qt/build-msvc")
    parser.add_argument("--client", default=None, help="arp_client 可执行文件，缺省在构建目录里找")
    parser.add_argument("--out", default=None, help="输出目录，缺省构建目录下的 snap/")
    parser.add_argument("--sizes", default=",".join(DEFAULT_SIZES), help="逗号分隔的 WxH")
    parser.add_argument("--scales", default=",".join(DEFAULT_SCALES), help="逗号分隔的缩放倍数")
    parser.add_argument("--screen", default=None, help="主屏尺寸 WxH（非 Windows 或取不到时指定）")
    parser.add_argument("--timeout", type=int, default=120, help="每张截图的超时秒数")
    parser.add_argument("--platform", default="windows", help="QT_QPA_PLATFORM，缺省 windows")
    args = parser.parse_args(argv)

    client = args.client or os.path.join(args.build, "src", "client",
                                         "arp_client.exe" if sys.platform == "win32" else "arp_client")
    if not os.path.isfile(client):
        print("ui-snap.py: 找不到 arp_client：%s（先构建，或用 --client 指定）" % client, file=sys.stderr)
        return 2
    out_dir = args.out or os.path.join(args.build, "snap")
    try:
        sizes = [s.strip() for s in args.sizes.split(",") if s.strip()]
        for s in sizes:
            parse_size(s)  # 格式不对会抛 ValueError
        scales = [s.strip() for s in args.scales.split(",") if s.strip()]
        for s in scales:
            if float(s) <= 0:
                raise ValueError(s)
        screen = parse_size(args.screen) if args.screen else primary_screen_size()
    except ValueError as err:
        print("ui-snap.py: 参数格式不对：%s" % err, file=sys.stderr)
        return 2
    os.makedirs(out_dir, exist_ok=True)

    results = []
    skipped = []
    for size_text in sizes:
        size = parse_size(size_text)
        for scale in scales:
            ok_fit, why = fits(size, scale, screen)
            if not ok_fit:
                skipped.append({"size": size_text, "scale": scale, "reason": why})
                print("跳过 %s 缩放 %s：%s" % (size_text, scale, why))
                continue
            name = file_name(size_text, scale)
            ok, reason = run_one(client, os.path.join(out_dir, name), size_text, scale,
                                 args.platform, args.timeout)
            results.append({"file": name, "size": size_text, "scale": scale,
                            "physical": physical_size(size, scale), "ok": ok, "reason": reason})
            print("%s %s 缩放 %s%s" % ("通过" if ok else "失败", size_text, scale,
                                       "" if ok else "：" + reason))

    index = write_index(out_dir, results, skipped, screen, args.platform)
    failed = [r for r in results if not r["ok"]]
    print("")
    print("截图 %d 张，通过 %d，失败 %d，跳过 %d 个组合" % (len(results), len(results) - len(failed),
                                                    len(failed), len(skipped)))
    print("索引：%s" % index)
    return 1 if failed else 0


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main(sys.argv[1:]))
