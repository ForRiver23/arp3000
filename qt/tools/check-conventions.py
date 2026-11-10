#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""只读检查 qt/ 的代码结构、命名和编码规范（CLAUDE.md 的相关章节）。

结构与命名：
  cmake-target  CMake 目标名不以 arp_ 开头（跳过 ALIAS 与含 ${} 的动态名）
  cmake-min     cmake_minimum_required 低于 3.10
  guard         头文件守卫不以 ARP_ 开头
  pragma-once   头文件使用了 #pragma once
  global-class  全局命名空间里定义了类或结构体（namespace 内与匿名命名空间不算）
  filename      代码文件名不是小写下划线（snake_case）
  qss           存在 .qss 样式表文件
  stylesheet    调用了 setStyleSheet

命名（CLAUDE.md「不重复 arp 前缀」）：
  arp-type      qt/src 下 class、struct、enum、union、typedef、using 的名字以 Arp 开头。
                命名空间 arp:: 已表明归属。C ABI 头、extern "C" 块和 EXEMPT_TYPE_NAMES 里的名字豁免。
  arp-file      qt/src 下文件名以 arp_ 开头。C ABI 头（EXEMPT_C_ABI_HEADERS）豁免。
  以上两类在 WARN_ONLY 里：只告警，不计入失败。L3、L4 改完后从 WARN_ONLY 删掉，就会让检查失败。

字符编码与换行：
  bom           文本文件带 UTF-8 BOM
  utf8          文本文件不是合法 UTF-8
  eol           换行不对：仓库内非 .bat 文本应为 LF
  bat-crlf      .bat 文件里有单独的 LF 行：.bat 必须整个是 CRLF（cmd 读 LF 的中文 rem 行会出错）
  codec-api     使用 fromLocal8Bit / toLocal8Bit / QTextCodec / MultiByteToWideChar
                （只允许 qt/src/core/ 里的公共工具用）
  qtextstream   构造了 QTextStream，但文件里没有 setCodec（同样豁免 qt/src/core/）

换行的判断以 git 索引为准（git ls-files --eol），这样 Windows 上 core.autocrlf 检出的 CRLF
不会被当成问题。不在索引里的新文件，以工作区内容为准。

用法：
  python qt/tools/check-conventions.py              扫描 qt/src、qt/cmake、qt/tools、qt/tests（存在的）以及 qt/CMakeLists.txt
  python qt/tools/check-conventions.py DIR [DIR...] 只扫描指定目录（相对当前目录或绝对路径）
  python qt/tools/check-conventions.py --strict-new [--base REF] [DIR...]
      只检查相对 REF（缺省 product/integration）有改动的文件，包括未跟踪的新文件。
      供 CI 使用：只要求本次改动的文件合规，旧代码的问题留给规范化整理。

只读：不修改任何文件，只调用 git 读取索引和差异。有问题返回 1，没有返回 0，参数错误返回 2。
另外检查 cmake_minimum_required 是否低于 3.10（类别 cmake-min）。
输出按模块分组，末尾是每模块各类项数的汇总。
"""

import os
import re
import subprocess
import sys
from collections import namedtuple

PROG = os.path.basename(sys.argv[0]) if sys.argv else "check-conventions.py"

CATEGORIES = [
    ("cmake-target", "CMake目标"),
    ("cmake-min", "cmake最低版本"),
    ("guard", "守卫"),
    ("pragma-once", "pragma"),
    ("global-class", "全局类"),
    ("filename", "文件名"),
    ("qss", "qss"),
    ("stylesheet", "setStyleSheet"),
    ("bom", "BOM"),
    ("utf8", "非UTF-8"),
    ("eol", "换行"),
    ("bat-crlf", "bat换行"),
    ("codec-api", "编码API"),
    ("qtextstream", "QTextStream"),
    ("arp-type", "Arp前缀类型"),
    ("arp-file", "arp_文件名"),
]
LABELS = dict(CATEGORIES)

CODE_EXT = (".h", ".hpp", ".hh", ".cpp", ".cc", ".cxx", ".c", ".inl")
HEADER_EXT = (".h", ".hpp", ".hh")
TEXT_EXT = CODE_EXT + (".cmake", ".txt", ".md", ".sql", ".ts", ".qss", ".ini", ".example",
                       ".py", ".sh", ".bat", ".yml", ".yaml", ".json", ".xml", ".qrc", ".ui",
                       ".map")
DEFAULT_DIRS = ("qt/src", "qt/cmake", "qt/tools", "qt/tests")
DEFAULT_BASE = "product/integration"
CORE_PREFIX = "qt/src/core/"
SKIP_DIR = re.compile(r"^(build.*|CMakeFiles|\.git.*|__pycache__)$")
SNAKE_RE = re.compile(r"[a-z0-9_]+")
BOM = b"\xef\xbb\xbf"

CMAKE_MIN_RE = re.compile(
    r"\bcmake_minimum_required\s*\(\s*VERSION\s+(\d+)\.(\d+)", re.IGNORECASE)
CMAKE_TARGET_RE = re.compile(
    r"\badd_(?:executable|library|custom_target)\s*\(([^)]*)\)", re.IGNORECASE)
GUARD_RE = re.compile(
    r"^[ \t]*#[ \t]*ifndef[ \t]+(\w+)[ \t]*\n(?:[ \t]*\n)*[ \t]*#[ \t]*define[ \t]+\1\b",
    re.MULTILINE)
PRAGMA_RE = re.compile(r"^[ \t]*#[ \t]*pragma[ \t]+once\b", re.MULTILINE)
STYLESHEET_RE = re.compile(r"\bsetStyleSheet\s*\(")
DELIM_RE = re.compile(r"[{};]")
TYPE_KW_RE = re.compile(r"\b(class|struct)\s+(\w+)")
INCLUDE_LINE_RE = re.compile(r"^[ \t]*#[ \t]*include[^\n]*", re.MULTILINE)
CODEC_API_RE = re.compile(
    r"\b(fromLocal8Bit|toLocal8Bit|QTextCodec|MultiByteToWideChar|WideCharToMultiByte)\b")
QTEXTSTREAM_NEW_RE = re.compile(r"(?<!class )\bQTextStream\s*(?:\w+\s*)?[({;=]")
SETCODEC_RE = re.compile(r"\bsetCodec\s*\(")
# 输出形如：i/lf    w/crlf  attr/text eol=lf\t路径。attr 段在有 .gitattributes 时不是空的。
EOL_LINE_RE = re.compile(r"^i/(\S+)\s+w/\S+\s+attr/[^\t]*\t(.+)$")
TAG_TYPE_RE = re.compile(r"\b(?:class|struct|union|enum)\s+(?:(?:class|struct)\s+)?(\w+)")
TYPEDEF_KW_RE = re.compile(r"\btypedef\b")
TYPEDEF_FN_RE = re.compile(r"\(\s*\*\s*(\w+)\s*\)")
ARRAY_RE = re.compile(r"\[[^\]]*\]")
USING_ALIAS_RE = re.compile(r"\busing\s+(\w+)\s*=")
USING_DECL_RE = re.compile(r"\busing\s+(?:\w+::)+(\w+)\s*;")
# strip_cpp 之后字符串内容变成空格，所以 extern "C" 写成 extern " "{。
EXTERN_C_RE = re.compile(r'\bextern\s+"\s*"\s*\{')

# 命名检查的豁免：C ABI 的头文件和类型保留 Arp / arp_ 前缀（CLAUDE.md「不重复 arp 前缀」）。
# arp_db_api.h 是 C ABI 头，studio_link_api.h 是声明 ArpStudioSink 的 C 头。
EXEMPT_C_ABI_HEADERS = frozenset(["arp_db_api.h", "studio_link_api.h"])
# 表名行结构：表名 ARPSET 本身带 ARP，行结构跟着表名走。
EXEMPT_TYPE_NAMES = frozenset(["ArpSetRow"])
# 只告警、不计入失败的类别。L3、L4 改完后从这里删掉，它们就会让检查失败。
WARN_ONLY = frozenset(["arp-type", "arp-file"])

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

Issue = namedtuple("Issue", "module cat rel line msg")


def read_bytes(path):
    with open(path, "rb") as fh:
        return fh.read()


def read_text(path):
    with open(path, encoding="utf-8", errors="replace") as fh:
        return fh.read()


def strip_cpp(text):
    """把注释和字符串内容换成空格，保留换行，所以行号不变。"""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if c == "/" and nxt == "/":
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif c == "/" and nxt == "*":
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("".join("\n" if ch == "\n" else " " for ch in text[i:j]))
            i = j
        elif c in ('"', "'"):
            j = i + 1
            while j < n and text[j] not in (c, "\n"):
                j = min(j + (2 if text[j] == "\\" else 1), n)
            out.append(c)
            out.append(" " * (j - i - 1))
            if j < n and text[j] == c:
                out.append(c)
                i = j + 1
            else:
                i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def strip_cmake(text):
    """去掉 # 注释，保留行数。"""
    return "\n".join(re.sub(r"#.*$", "", line) for line in text.split("\n"))


def classify(seg):
    if re.search(r"\bnamespace\b", seg):
        return "ns"
    if re.search(r"\b(class|struct|union|enum)\b", seg):
        return "type"
    return "other"


def last_type_name(seg):
    """seg 是一个 { 之前的片段。若它是类或结构体的定义头，返回 (偏移, 名字)。"""
    found = None
    for m in TYPE_KW_RE.finditer(seg):
        found = m
    if found is None:
        return None
    if re.search(r"\benum\s*$", seg[:found.start()]):
        return None
    rest = seg[found.end():]
    if not re.fullmatch(r"\s*(final\s*)?(:[^;{}]*)?", rest):
        return None
    return found.start(), found.group(2)


def global_types(stripped):
    """返回全局命名空间里定义的类型：[(偏移, 名字)]。"""
    hits = []
    stack = []
    last = 0
    for m in DELIM_RE.finditer(stripped):
        ch = m.group()
        if ch == ";":
            last = m.end()
        elif ch == "}":
            if stack:
                stack.pop()
            last = m.end()
        else:
            seg = stripped[last:m.start()]
            if not stack:
                hit = last_type_name(seg)
                if hit is not None:
                    hits.append((last + hit[0], hit[1]))
            stack.append(classify(seg))
            last = m.end()
    return hits


def line_of(text, offset):
    return text.count("\n", 0, offset) + 1


def module_of(rel):
    parts = rel.split("/")
    if rel == "qt/CMakeLists.txt":
        return "(qt 顶层)"
    if len(parts) >= 4 and parts[0] == "qt" and parts[1] == "src":
        return parts[2]
    if len(parts) == 3 and parts[0] == "qt" and parts[1] == "src":
        return "(qt/src)"
    return "/".join(parts[:-1]) or "(根)"


def rel_of(path):
    """仓库内的路径用相对仓库根的写法；仓库外（或跨盘符）用绝对路径。"""
    try:
        rel = os.path.relpath(path, REPO)
    except ValueError:
        rel = os.path.abspath(path)
    if os.path.isabs(rel) or rel.startswith(".."):
        return os.path.abspath(path).replace(os.sep, "/")
    return rel.replace(os.sep, "/")


def index_eol_map():
    """git 索引里每个文件的换行类型：lf / crlf / mixed / none / -text。读不到时返回空表。"""
    try:
        proc = subprocess.run(["git", "-C", REPO, "ls-files", "--eol"],
                              stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, check=False)
    except OSError:
        return {}
    result = {}
    for line in proc.stdout.decode("utf-8", "replace").splitlines():
        m = EOL_LINE_RE.match(line)
        if m:
            result[m.group(2)] = m.group(1)
    return result


def iter_files(roots, include_top):
    for root in roots:
        for dirpath, dirnames, filenames in os.walk(root):
            dirnames[:] = [d for d in dirnames if not SKIP_DIR.match(d)]
            for name in filenames:
                yield os.path.join(dirpath, name)
    if include_top:
        yield os.path.join(REPO, "qt", "CMakeLists.txt")


def check_cmake(path, rel, mod, issues):
    text = strip_cmake(read_text(path))
    for m in CMAKE_TARGET_RE.finditer(text):
        tokens = m.group(1).split()
        if not tokens or "ALIAS" in tokens:
            continue
        name = tokens[0]
        if "${" in name or name.startswith("arp_"):
            continue
        issues.append(Issue(mod, "cmake-target", rel, line_of(text, m.start()),
                            "目标名 '%s' 不以 arp_ 开头" % name))
    for m in CMAKE_MIN_RE.finditer(text):
        major, minor = int(m.group(1)), int(m.group(2))
        if (major, minor) < (3, 10):
            issues.append(Issue(mod, "cmake-min", rel, line_of(text, m.start()),
                                "cmake_minimum_required 是 %d.%d，应为 3.10 或更高"
                                % (major, minor)))


def check_encoding(data, rel, mod, ext, eol_index, issues):
    """字节层面：BOM、UTF-8、换行。data 是文件原始字节。"""
    if data.startswith(BOM):
        issues.append(Issue(mod, "bom", rel, 1, "文件带 UTF-8 BOM，应为无 BOM"))
        data = data[len(BOM):]
    try:
        data.decode("utf-8")
    except UnicodeDecodeError as err:
        line = data.count(b"\n", 0, err.start) + 1
        issues.append(Issue(mod, "utf8", rel, line, "不是合法 UTF-8（字节偏移 %d）" % err.start))

    crlf = data.count(b"\r\n")
    lf_only = data.count(b"\n") - crlf
    if ext == ".bat":
        # cmd 读 LF 换行的中文 rem 行会出错（「'xxx' is not recognized」），所以 bat 必须整个是 CRLF。
        if lf_only:
            issues.append(Issue(mod, "bat-crlf", rel, 1,
                                "bat 必须是 CRLF，工作区有 %d 行是单独的 LF（cmd 会把中文 rem 行解析坏）"
                                % lf_only))
        return
    eol = eol_index.get(rel)
    if eol in ("crlf", "mixed") or (eol is None and crlf):
        issues.append(Issue(mod, "eol", rel, 1, "换行是 CRLF，仓库内非 .bat 文本应为 LF"))


def check_code(text, rel, mod, ext, issues):
    """C++ 与代码相关的检查。text 是 strip_cpp 之后的文本。"""
    stem = os.path.splitext(os.path.basename(rel))[0]
    if not SNAKE_RE.fullmatch(stem):
        issues.append(Issue(mod, "filename", rel, 1,
                            "文件名 '%s' 不是小写下划线" % os.path.basename(rel)))

    if ext in HEADER_EXT:
        for m in PRAGMA_RE.finditer(text):
            issues.append(Issue(mod, "pragma-once", rel, line_of(text, m.start()),
                                "用了 #pragma once，应改为 ARP_<模块>_<文件名>_H 守卫"))
        guard = GUARD_RE.search(text)
        if guard and not guard.group(1).startswith("ARP_"):
            issues.append(Issue(mod, "guard", rel, line_of(text, guard.start()),
                                "头文件守卫 '%s' 不以 ARP_ 开头" % guard.group(1)))

    for offset, name in global_types(text):
        issues.append(Issue(mod, "global-class", rel, line_of(text, offset),
                            "全局命名空间里的类型 '%s'，应放进 arp::<模块>" % name))

    for m in STYLESHEET_RE.finditer(text):
        issues.append(Issue(mod, "stylesheet", rel, line_of(text, m.start()),
                            "调用了 setStyleSheet，界面样式应走 arp_ui 的 QPalette"))


def check_codec(text, rel, mod, issues):
    """text 已经 strip_cpp，这里去掉 #include 行再查，避免只 include 不用也报。"""
    body = INCLUDE_LINE_RE.sub("", text)
    if rel.startswith(CORE_PREFIX):
        return
    for m in CODEC_API_RE.finditer(body):
        issues.append(Issue(mod, "codec-api", rel, line_of(body, m.start()),
                            "用了 %s：跨编码转换只走 arp/core/text.h，Qt 字符串用 fromUtf8/toUtf8"
                            % m.group(1)))
    if SETCODEC_RE.search(body):
        return
    m = QTEXTSTREAM_NEW_RE.search(body)
    if m:
        issues.append(Issue(mod, "qtextstream", rel, line_of(body, m.start()),
                            "构造了 QTextStream，但文件里没有 setCodec(\"UTF-8\")"))


def extern_c_ranges(text):
    """extern "C" { ... } 块的字符区间 [(起, 止)]。text 是 strip_cpp 之后的文本。"""
    ranges = []
    for m in EXTERN_C_RE.finditer(text):
        depth = 0
        end = len(text)
        for j in range(m.end() - 1, len(text)):
            if text[j] == "{":
                depth += 1
            elif text[j] == "}":
                depth -= 1
                if depth == 0:
                    end = j
                    break
        ranges.append((m.start(), end))
    return ranges


def typedef_statements(text):
    """每条 typedef 语句：[(偏移, 正文)]。正文是 typedef 之后到顶层分号之前的部分（可含花括号）。"""
    out = []
    for m in TYPEDEF_KW_RE.finditer(text):
        depth = 0
        for j in range(m.end(), len(text)):
            ch = text[j]
            if ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
            elif ch == ";" and depth == 0:
                out.append((m.start(), text[m.end():j]))
                break
    return out


def declared_names(text):
    """C++ 类型声明的名字：[(偏移, 名字, 种类)]。种类是 type、typedef 或 using。"""
    names = []
    for m in TAG_TYPE_RE.finditer(text):
        names.append((m.start(1), m.group(1), "type"))
    for offset, seg in typedef_statements(text):
        if "{" in seg:
            # typedef struct { ... } 名字;：名字在最后一个 } 之后。
            words = re.findall(r"\w+", seg[seg.rfind("}") + 1:])
        else:
            fn = TYPEDEF_FN_RE.search(seg)
            if fn:
                names.append((offset, fn.group(1), "typedef"))
                continue
            words = re.findall(r"\w+", ARRAY_RE.sub("", seg))
        if words:
            names.append((offset, words[-1], "typedef"))
    for m in USING_ALIAS_RE.finditer(text):
        names.append((m.start(1), m.group(1), "using"))
    for m in USING_DECL_RE.finditer(text):
        names.append((m.start(1), m.group(1), "using"))
    return names


KIND_LABELS = {"type": "类型", "typedef": "typedef", "using": "using"}


def check_arp_names(text, rel, mod, issues):
    """qt/src 下类型名不以 Arp 开头。C ABI 头、extern "C" 块和 EXEMPT_TYPE_NAMES 豁免。"""
    if not rel.startswith("qt/src/") or os.path.basename(rel) in EXEMPT_C_ABI_HEADERS:
        return
    c_ranges = extern_c_ranges(text)
    seen = set()
    for offset, name, kind in declared_names(text):
        if not name.startswith("Arp") or name in EXEMPT_TYPE_NAMES:
            continue
        if any(lo <= offset <= hi for lo, hi in c_ranges):
            continue
        if (offset, name) in seen:
            continue
        seen.add((offset, name))
        issues.append(Issue(mod, "arp-type", rel, line_of(text, offset),
                            "%s '%s' 以 Arp 开头：命名空间 arp:: 已表明归属，去掉前缀"
                            % (KIND_LABELS[kind], name)))


def check_arp_file(rel, mod, issues):
    """qt/src 下文件名不以 arp_ 开头。C ABI 头豁免。"""
    base = os.path.basename(rel)
    if not rel.startswith("qt/src/") or base in EXEMPT_C_ABI_HEADERS:
        return
    if base.startswith("arp_"):
        issues.append(Issue(mod, "arp-file", rel, 1,
                            "文件名 '%s' 以 arp_ 开头：目录已表明模块，去掉前缀" % base))


def changed_files(base):
    """相对基线有改动的文件：工作区相对基线的改动，加上未跟踪的新文件。返回仓库相对路径集合。
    拿不到（没有 git，或基线不存在）时返回 None。"""
    names = set()
    commands = [["diff", "--name-only", "--diff-filter=ACMR", base, "--"],
                ["ls-files", "--others", "--exclude-standard"]]
    for args in commands:
        try:
            proc = subprocess.run(["git", "-C", REPO] + args, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, check=False)
        except OSError:
            return None
        if proc.returncode != 0:
            return None
        for line in proc.stdout.decode("utf-8", "replace").splitlines():
            if line.strip():
                names.add(line.strip().replace("\\", "/"))
    return names


def main(argv):
    strict = False
    base = DEFAULT_BASE
    paths = []
    i = 0
    while i < len(argv):
        arg = argv[i]
        if arg in ("-h", "--help"):
            print(__doc__)
            return 0
        if arg == "--strict-new":
            strict = True
        elif arg == "--base":
            if i + 1 >= len(argv):
                print("%s: --base 需要一个参数" % PROG, file=sys.stderr)
                return 2
            base = argv[i + 1]
            i += 1
        elif arg.startswith("--base="):
            base = arg.split("=", 1)[1]
        elif arg.startswith("-"):
            print("%s: 无法识别的选项 '%s'" % (PROG, arg), file=sys.stderr)
            print("用 '%s --help' 查看用法。" % PROG, file=sys.stderr)
            return 2
        else:
            paths.append(arg)
        i += 1

    if paths:
        roots = []
        for arg in paths:
            path = os.path.abspath(arg)
            if not os.path.isdir(path):
                print("%s: 不是目录：%s" % (PROG, arg), file=sys.stderr)
                return 2
            roots.append(path)
        include_top = False
    else:
        roots = [os.path.join(REPO, *d.split("/")) for d in DEFAULT_DIRS]
        roots = [r for r in roots if os.path.isdir(r)]
        include_top = True

    changed = None
    if strict:
        changed = changed_files(base)
        if changed is None:
            print("%s: 无法取得相对 %s 的改动（需要 git，且该基线存在）" % (PROG, base),
                  file=sys.stderr)
            return 2

    eol_index = index_eol_map()
    issues = []
    scanned = 0
    for path in iter_files(roots, include_top):
        if not os.path.isfile(path):
            continue
        rel = rel_of(path)
        if changed is not None and rel not in changed:
            continue
        base = os.path.basename(path)
        ext = os.path.splitext(base)[1].lower()
        mod = module_of(rel)

        if ext == ".qss":
            scanned += 1
            issues.append(Issue(mod, "qss", rel, 1,
                                "样式表文件，界面不再用 QSS，改用 arp_ui 的 QPalette"))
            continue
        if base == "CMakeLists.txt":
            scanned += 1
            check_cmake(path, rel, mod, issues)
        elif ext not in TEXT_EXT:
            continue
        else:
            scanned += 1

        data = read_bytes(path)
        check_encoding(data, rel, mod, ext, eol_index, issues)
        if ext in CODE_EXT:
            text = strip_cpp(data.decode("utf-8", errors="replace").lstrip("﻿"))
            check_code(text, rel, mod, ext, issues)
            check_codec(text, rel, mod, issues)
            check_arp_names(text, rel, mod, issues)
            check_arp_file(rel, mod, issues)

    if not issues:
        print("规范检查：扫描 %d 个文件，未发现问题。" % scanned)
        return 0
    fatal = [it for it in issues if it.cat not in WARN_ONLY]

    by_mod = {}
    for item in issues:
        by_mod.setdefault(item.module, []).append(item)

    for mod in sorted(by_mod):
        items = sorted(by_mod[mod], key=lambda it: (it.rel, it.line))
        print("[%s] %d 项" % (mod, len(items)))
        for it in items:
            print("  %-12s %s:%d  %s" % (LABELS[it.cat], it.rel, it.line, it.msg))
        print("")

    print("汇总（每模块各类项数）")
    for mod in sorted(by_mod):
        counts = dict((cat, 0) for cat, _ in CATEGORIES)
        for it in by_mod[mod]:
            counts[it.cat] += 1
        cells = ["%s=%d" % (LABELS[cat], counts[cat]) for cat, _ in CATEGORIES if counts[cat]]
        print("  %-16s 合计 %3d   %s" % (mod, len(by_mod[mod]), "  ".join(cells)))

    print("")
    if fatal:
        print("共扫描 %d 个文件，%d 个问题（其中 %d 个计入失败），涉及 %d 个模块。"
              % (scanned, len(issues), len(fatal), len(by_mod)))
        return 1
    print("共扫描 %d 个文件，%d 项告警，没有计入失败的问题（WARN_ONLY：%s）。"
          % (scanned, len(issues), "、".join(sorted(WARN_ONLY))))
    return 0


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main(sys.argv[1:]))
