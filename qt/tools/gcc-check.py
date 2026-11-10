#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""本机 g++ 语法检查：对各模块的 .cpp 做 -std=c++11 -fsyntax-only -Wall -Wextra。

MSVC 本机查不出的问题（例如 -Wreorder、-Wunused 之类 GCC 才报的警告）在这里查。开了 -Werror 的模块
（它的 CMakeLists.txt 里写了 -Werror）会加上 -Werror。

用法：
  python qt/tools/gcc-check.py [--build 构建目录] [模块 ...]
  缺省构建目录 qt/build-msvc，缺省检查全部模块。模块名是 qt/src 下的目录名，还可以是 tests。

环境变量（都不写进仓库）：
  ARP_GCC     本机 g++.exe 的完整路径（WinLibs 或 LLVM-MinGW 都可以，见 qt/BUILD.md）。必须设置。
  ARP_QT_DIR  Qt 5 msvc2019_64 前缀。其下 include 目录作为 -isystem 加入。可选，设了才加。

前提：构建目录里有 compile_commands.json（顶层 CMake 打开了 CMAKE_EXPORT_COMPILE_COMMANDS）。
每个源文件的 -I、-D 从它自己的编译命令里取（MSVC 的 /I、/D 也认），所以模块的包含目录与构建时一致。

限制：需要 moc、uic、rcc 生成文件的源文件（缺 moc_*.cpp、ui_*.h、qrc_*.cpp）会被跳过并标出，不算问题。
只看得到 Windows 一侧：本机 g++ 是 MinGW，定义 _WIN32，所以 `#if defined(_WIN32)` 之外的分支
（以及 Q_OS_WIN 为假的那一侧）不会被编译。平台条件编译的两侧都要自己读一遍，Linux 一侧由 CI 的 Linux 作业查。
只读：不修改任何源文件，诊断全文写进构建目录下的 gcc-check.log。

输出按模块汇总：文件数、跳过数、警告数、错误数。有警告或错误返回 1，全部干净返回 0，
参数或环境错误返回 2。
"""

import concurrent.futures
import json
import os
import re
import shlex
import subprocess
import sys
from collections import OrderedDict

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
QT_ROOT = os.path.join(REPO, "qt")
SKIP_MARKERS = ("moc_", "ui_", "qrc_")
WORKERS = max(2, (os.cpu_count() or 4))


def module_of(path):
    """源文件所属模块：qt/src/<模块>/... 是模块名；qt/tests/... 是 tests；其余是 (qt/src)。"""
    rel = os.path.relpath(path, QT_ROOT).replace(os.sep, "/")
    parts = rel.split("/")
    if parts[0] == "src" and len(parts) >= 3:
        return parts[1]
    if parts[0] == "src":
        return "(qt/src)"
    if parts[0] == "tests":
        return "tests"
    return "(其他)"


def module_cmake(module):
    if module == "tests":
        return os.path.join(QT_ROOT, "tests", "CMakeLists.txt")
    if module == "(qt/src)":
        return os.path.join(QT_ROOT, "CMakeLists.txt")
    return os.path.join(QT_ROOT, "src", module, "CMakeLists.txt")


def wants_werror(module):
    try:
        with open(module_cmake(module), encoding="utf-8", errors="replace") as fh:
            return "-Werror" in fh.read()
    except OSError:
        return False


def tokens_of(entry):
    if "arguments" in entry:
        return [str(t) for t in entry["arguments"]]
    command = entry.get("command", "")
    try:
        raw = shlex.split(command, posix=False)
    except ValueError:
        raw = command.split()
    return [t[1:-1] if len(t) >= 2 and t[0] == t[-1] == '"' else t for t in raw]


def include_and_define_flags(tokens):
    """从编译命令里取出 -I/-D（以及 MSVC 的 /I、/D）。返回 (包含目录列表, 宏列表)。"""
    includes = []
    defines = []
    i = 0
    while i < len(tokens):
        tok = tokens[i]
        # MSVC 把 Qt 等外部包含目录写成 -external:I<路径>，这里当作普通 -I 用。
        for prefix in ("-external:I", "/external:I"):
            if tok.startswith(prefix) and len(tok) > len(prefix):
                includes.append(tok[len(prefix):])
                break
        else:
            pass
        if tok.startswith(("-external:I", "/external:I")):
            i += 1
            continue
        for prefix in ("-I", "/I"):
            if tok == prefix and i + 1 < len(tokens):
                includes.append(tokens[i + 1])
                i += 1
                break
            if tok.startswith(prefix) and len(tok) > 2 and not tok.startswith("/external"):
                includes.append(tok[2:])
                break
        else:
            for prefix in ("-D", "/D"):
                if tok == prefix and i + 1 < len(tokens):
                    defines.append(tokens[i + 1])
                    i += 1
                    break
                if tok.startswith(prefix) and len(tok) > 2:
                    defines.append(tok[2:])
                    break
        i += 1
    return includes, defines


def check_one(gcc, qt_include, werror, entry):
    path = entry["file"]
    tokens = tokens_of(entry)
    includes, defines = include_and_define_flags(tokens)
    cmd = [gcc, "-std=c++11", "-fsyntax-only", "-Wall", "-Wextra"]
    if werror:
        cmd.append("-Werror")
    if qt_include and os.path.isdir(qt_include):
        cmd += ["-isystem", qt_include]
    for inc in includes:
        if os.path.isdir(inc):
            cmd += ["-I", inc]
    for define in defines:
        # 编译数据库里带引号的宏值写成 \"...\"，这里去掉转义；参数是列表传给 g++，不经过 shell。
        cmd.append("-D" + define.replace('\\"', '"'))
    cmd.append(path)
    try:
        proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              timeout=300, check=False)
        output = proc.stdout.decode("utf-8", errors="replace")
    except subprocess.TimeoutExpired:
        output = "error: g++ 超时（300 秒）"
    except OSError as err:
        output = "error: 无法运行 g++：%s" % err
    warnings = len(re.findall(r"warning:", output))
    errors = len(re.findall(r"\berror:", output))
    skipped = False
    if errors and re.search(r"No such file or directory", output) and any(
            m in output for m in SKIP_MARKERS):
        skipped = True
        warnings = 0
        errors = 0
    return {"file": path, "output": output, "warnings": warnings, "errors": errors,
            "skipped": skipped}


def main(argv):
    build = os.path.join(QT_ROOT, "build-msvc")
    wanted = []
    i = 0
    while i < len(argv):
        arg = argv[i]
        if arg in ("-h", "--help"):
            print(__doc__)
            return 0
        if arg == "--build":
            if i + 1 >= len(argv):
                print("gcc-check.py: --build 需要一个目录", file=sys.stderr)
                return 2
            build = os.path.abspath(argv[i + 1])
            i += 1
        elif arg.startswith("-"):
            print("gcc-check.py: 无法识别的选项 '%s'" % arg, file=sys.stderr)
            return 2
        else:
            wanted.append(arg)
        i += 1

    gcc = os.environ.get("ARP_GCC", "")
    if not gcc or not os.path.isfile(gcc):
        if not gcc:
            print("gcc-check.py: 没有设置 ARP_GCC。", file=sys.stderr)
        else:
            print("gcc-check.py: ARP_GCC 指向的不是文件：%s" % gcc, file=sys.stderr)
        print("  把它设成本机 g++.exe 的完整路径（路径不写进仓库）。例如 PowerShell：", file=sys.stderr)
        print("    $env:ARP_GCC = '<某处>\\bin\\g++.exe'", file=sys.stderr)
        print("  g++.exe 可以是 WinLibs（mingw64\\bin）或 LLVM-MinGW（bin）里的，见 qt/BUILD.md。",
              file=sys.stderr)
        return 2
    qt_dir = os.environ.get("ARP_QT_DIR", "")
    qt_include = os.path.join(qt_dir, "include") if qt_dir else ""

    db_path = os.path.join(build, "compile_commands.json")
    if not os.path.isfile(db_path):
        print("gcc-check.py: 没有 %s；先用 build-msvc.bat 配置整树" % db_path, file=sys.stderr)
        return 2
    with open(db_path, encoding="utf-8") as fh:
        entries = json.load(fh)

    selected = OrderedDict()
    for entry in entries:
        path = os.path.normpath(entry["file"])
        if not path.endswith(".cpp") or not path.startswith(QT_ROOT):
            continue
        # 构建目录里的源文件是自动生成的（moc 等），不是树里的代码。
        if os.path.relpath(path, QT_ROOT).split(os.sep)[0].startswith("build"):
            continue
        module = module_of(path)
        if wanted and module not in wanted:
            continue
        selected.setdefault(module, []).append(dict(entry, file=path))
    if not selected:
        print("gcc-check.py: 没有找到要检查的源文件（模块：%s）" % (", ".join(wanted) or "全部"),
              file=sys.stderr)
        return 2

    results = OrderedDict()
    with concurrent.futures.ThreadPoolExecutor(max_workers=WORKERS) as pool:
        for module, module_entries in selected.items():
            werror = wants_werror(module)
            futures = [pool.submit(check_one, gcc, qt_include, werror, e) for e in module_entries]
            results[module] = {"werror": werror, "items": [f.result() for f in futures]}

    log_path = os.path.join(build, "gcc-check.log")
    with open(log_path, "w", encoding="utf-8") as log:
        for module, data in results.items():
            for item in data["items"]:
                if item["output"].strip():
                    log.write("== %s\n%s\n" % (item["file"], item["output"]))

    total_bad = 0
    print("g++ 语法检查（-std=c++11 -fsyntax-only -Wall -Wextra，开 -Werror 的模块加 -Werror）")
    print("%-18s %6s %6s %8s %8s  %s" % ("模块", "文件", "跳过", "警告", "错误", "Werror"))
    for module, data in results.items():
        items = data["items"]
        skipped = sum(1 for it in items if it["skipped"])
        warnings = sum(it["warnings"] for it in items)
        errors = sum(it["errors"] for it in items)
        total_bad += warnings + errors
        print("%-18s %6d %6d %8d %8d  %s" % (module, len(items), skipped, warnings, errors,
                                            "是" if data["werror"] else "否"))
    print("")
    print("注意：本机 g++ 是 MinGW，定义 _WIN32，只编译 Windows 一侧；平台条件编译的 Linux 分支不在本检查范围内，"
          "要自己读一遍。")
    print("完整诊断：%s" % log_path)
    shown = 0
    for module, data in results.items():
        for item in data["items"]:
            if (item["warnings"] or item["errors"]) and shown < 40:
                first = [ln for ln in item["output"].splitlines() if re.search(r"(warning|error):", ln)]
                for ln in first[:2]:
                    print(ln)
                shown += 1
    return 1 if total_bad else 0


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main(sys.argv[1:]))
