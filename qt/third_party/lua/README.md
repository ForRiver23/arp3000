# Lua 5.4.6（第三方源码）

报表公式与计算量共用的计算引擎 `arp_calc`（`qt/src/calc`）的内核。

| 项 | 内容 |
|----|------|
| 版本 | Lua 5.4.6（2023-05-02 发布） |
| 来源 | Ubuntu 源的原始源码包 `http://archive.ubuntu.com/ubuntu/pool/main/l/lua5.4/lua5.4_5.4.6.orig.tar.gz`（lua.org 在本机网络里不通） |
| 校验 | 源码包 sha256 `7d5ea1b9cb6aa0b59ca3dde1c6adcb57ef83a1ba8e5432c0ecd06bf439b3ad88`，与 lua.org 公布的 `lua-5.4.6.tar.gz` 一致 |
| 取用 | 只取源码包 `src/` 下的库源码；不要独立解释器 `lua.c`、编译器 `luac.c` 和 `Makefile` |
| 修改 | 没有做任何修改。`SHA256SUMS` 是 `src/` 下每个文件的 sha256，可与源码包逐个核对（`cd src && sha256sum -c ../SHA256SUMS`） |
| 许可 | MIT，全文见 `LICENSE`（与 `lua.h` 末尾的版权声明一致） |

## 构建

CMake 目标 `arp_lua`：静态库，按 C 编译（C99），MSVC 与 g++ 都能编。第三方代码不开本项目的 `-Wall`/`-Wextra`（本目录清掉了上层的目录级编译选项），MSVC 上加 `_CRT_SECURE_NO_WARNINGS` 压掉 C 运行库的弃用提示。不加任何改变语言行为的宏，用 `luaconf.h` 的缺省配置。

`src/` 里的标准库（`liolib.c`、`loslib.c`、`loadlib.c`、`ldblib.c` 等）照原样编进库，但 `arp_calc` 的沙箱不打开它们，见 `qt/src/calc/README.md`。

## 升级

换版本时照同样的办法取源码包、核对 sha256，整个替换 `src/`，重新生成 `SHA256SUMS`，改本文件的版本和校验和。
