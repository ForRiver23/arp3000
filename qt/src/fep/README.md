# fep（分离式前置机框架）

`arp::fep` 实现中心服务器与独立前置机之间的分离部署、双网 A/B 实时数据与控制桥接、防篡改加密二进制配置包（`.arpfep`）显式下发/回滚，以及前置机无数据库本地轻量实时监视界面。

## 对应数据库表（中心打包侧只读，前置机零数据库）

- `RTNODEINFO`：读取节点清单（`NODEID`、`NODEALIAID`、`NODENAME`、`NODEIP1`/`NODEIP2`、`BDOUBLENET`、`ABFLAG`）。
- `CFGSECTION`、`CFGCOMMPORT`、`RTUNITINFO`、`CFGUNITMODEL`、`CFGHOST`、`CFGDIAODUSIG`、`RTANALOG`、`RTDIGITAL`、`RTPOWER`、`RTCONTROL`、`ARPSET`、`CFGMODIFYINDEXLOG`、`PROTOCOLS`、`CFGSITE`、`CFGBAY`、`STDVALUNIT`：由中心侧 `FepBundle::exportFromDatabase` 按 `NODEALIAID` 过滤打包为受保护二进制文件 `.arpfep`（`ARPFEP2\0` + 随机盐/Nonce + HKDF-SHA256 + RFC 8439 ChaCha20 加密压缩二进制载荷 + Encrypt-then-MAC HMAC-SHA256，彻底无 JSON/INI 明文，支持 `ARP_FEP_KEY`/`ARP_NETBUS_SECRET` 与 `ARP_FEP_REQUIRE_KEY=1` 防降级策略），前置机上无 SQLite、无关系数据库驱动。

## 目标清单

| 目标 | 类型 | 说明 |
| --- | --- | --- |
| `arp_fep_core` | 静态库 | 线协议（`wire_protocol`）、本机管理 IPC（`hub_control`）、前置只读链路状态通道（`link_status`）、中心汇聚（`HubService`）、前置桥接（`LinkService`） |
| `arp_mod_fep_hub` | 后台服务插件 | 中心服务器侧多前置双网 A/B 汇聚服务 |
| `arp_mod_fep_link` | 后台服务插件 | 前置机侧无库双网 A/B 桥接与远程配置包热重载服务（提供本机只读状态通道 `arp3000.<实例名>.fep_link`） |
| `arp_fep_deploy` | 产品命令行 | 离线打包、SHA-256 校验、在线状态查询、显式人工下发与一键回滚 |
| `arp_fep_view` | 产品界面 | 前置机本地无数据库轻量监视窗口（实时数据 / 报文监视 / 前置状态·中心双网链路·控制审计） |
| `arp_fep_bundle_check` | 自检（`fep_bundle`） | 多节点隔离打包、篡改拒绝、原子回滚、无库 `arp_mod_rtdbmng --fep-bundle` 启动 |
| `arp_fep_bridge_check` | 自检（`fep_bridge`） | 多进程双网 A/B 遥测/遥信/Lane M/Lane A/调度溯源/显式下发与回滚/断网容灾/本机状态通道端到端自检 |

## 独立前置机精简安装（零数据库、零数据存储）

```bash
cmake --install <构建目录> --component fep --prefix <前置机发布目录>
```

该安装组件只交付 `arp_launcher`、`arp_service`、`arp_fep_view`、`arp_mod_rtdbmng`、`arp_mod_front`、`arp_mod_fep_link`、必要运行库与 `conf/launcher-fep.ini.example`、`conf/front.ini.example`，不包含任何数据库驱动（`arp_db_*`）、建库脚本、`arp_mod_scada` 或 `arp_mod_hisstore`。
