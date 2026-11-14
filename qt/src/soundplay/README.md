# arp_soundplay（告警声音进程）

对应 NS3000 的 soundplay。`arp_client` 经本地套接字 `arp_soundplay_<实例名>` 发命令，本进程按级别放声音（docs/ui/alarm-window.md 第 6 节「闪烁与声音」）。只用 Qt Core、Network；声卡在运行时接：Windows 链 winmm 用 `PlaySound` 放内存里的 WAV，Linux 运行时加载 `libasound.so.2`（不需要编译期 ALSA 头文件）在线程里写 PCM。没有声卡或 ALSA 打不开时只记一条日志（`arp_soundplay: …`），进程照常运行。

## 对应的表

不读写任何表。设置在 arp_client 一侧存本机 `conf/alarm_sound.ini`。

## 命令（一行一条，UTF-8，LF 结尾）

- `play <accident|forecast|notice> <次数> [<声音文件>]`：次数 0 为一直响到 `stop`；没给文件或文件读不了时放内置提示音（事故高低交替两声一组 1 s，预告两声短促高音 0.5 s）。
- `stop`、`mute on|off`（静音时停下并忽略之后的 play）、`ping`（回 `pong`）。

## 目标清单

- `arp_soundplay_core`：静态库（命令编解码 `SoundCommand`、WAV 与内置提示音 `SoundClip`、后端 `SoundBackend`（系统、无声、记录）、放音排程 `SoundPlayer`、服务端 `SoundServer`、客户端通道 `SoundChannel`）。
- `arp_soundplay`：产品程序，`--instance`、`--backend auto|none|record:<文件>`、`--gap-ms`、`--clip-ms`、`--help`、`--version`；起来后打印 `ARP_READY`。
- `arp_soundplay_check`（ctest `soundplay_command`）：命令往返、WAV、假后端上的放音次数（事故一直响到停、预告 3 遍、静音不响、文件读不了改内置音），并起 `arp_soundplay --backend record:<临时文件>` 经套接字核对事件序列。实例名带进程号和随机数。
