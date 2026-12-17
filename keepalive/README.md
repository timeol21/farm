# keepalive — 板端网络/SSH 连接保活

**用途**: 解决"板子放着不动，过一会儿 SSH / VSCode 就断开"的问题。

---

## 一、为什么老是断开（2026-11-30 实测诊断）

不是猜的，是在板子上量出来的：

| 证据 | 实测值 |
|---|---|
| 两块网卡同网段 | `eth0 = 192.168.3.105/24`,`wlan0 = 192.168.3.126/24` |
| 默认路由 | `default via 192.168.3.1 dev eth0 metric 100`;`wlan0` 是 `metric 600` |
| 你连的是哪块 | SSH 会话在 `192.168.3.126`（**wlan0**） |
| 回包走哪块 | `ip route get 192.168.3.200` → `dev eth0 src 192.168.3.105`（**eth0**） |
| ARP 状态 | `192.168.3.200 dev wlan0 lladdr ... STALE`（已老化） |
| sshd 保活 | `ClientAliveInterval` 被注释，等于**没有应用层保活** |

**三个原因叠加**：

1. **往返路径不对称**：包从 wlan0 进来，回包默认从 eth0 出去。链路一旦有变化（eth0 抖动、ARP 重学），已建立的连接就会卡死。
2. **空闲老化**：wlan0 那一侧没有流量，ARP 表变 `STALE`，路由器（HUAWEI_B311，4G CPE）的 Wi-Fi 客户端表也会过期。你下次连的时候解析不到 `.126`，就表现为"连不上/超时"。
3. **无保活**：sshd 默认不发心跳，客户端也不发，中间设备（CPE 的 NAT）把空闲会话回收。

---

## 二、本程序做什么

| 动作 | 作用 |
|---|---|
| 每 `INTERVAL` 秒从 wlan0 向 **网关 + 你的 PC** 各发 1 个 ping | 维持 ARP 与 CPE 的 NAT/客户端表不过期——这是"保活"的核心 |
| 给每个 `PEERS` 加 `/32` 主机路由走 wlan0（`ip route replace`） | 强制**往返同一条路径**，消除不对称 |
| 检测 `operstate` / 连续 ping 失败 | 自动执行 `nmcli device connect wlan0` 重连 |
| 日志按大小轮转 + 每 30 分钟心跳一行 | 事后能回看"哪一段时间不稳" |

程序是纯 POSIX shell，无第三方依赖（只用 `ip`、`ping`、`nmcli`）。

---

## 二·补、当前拓扑与分工（2026-11-30 定稿）

```
                     华为 CPE (192.168.3.1)
                    /                      \
        网线        /                        \   网线
   PC .200 ────────┘                          └──────── 板端 eth0 .105 (DHCP)
                                                       板端 wlan0 .126 (DHCP)

   PC 无线 ── 校园网/其它网络（10.65.x，用于上网）
```

| 链路 | 板端网卡 | 对端 | 回程规则 |
|---|---|---|---|
| 有线传文件 | `eth0` `.105`（DHCP，**无网关**） | PC `.200` | 走 `eth0`（同网段天然对称） |
| 无线调试 | `wlan0` `.126`（DHCP，**有网关**） | PC `.101` | 由 `/32` 主机路由钉在 `wlan0` |
| 板端上网 | `wlan0` | `192.168.3.1` | 唯一默认路由 |

**为什么有线不设网关**：默认路由只要出现两条，内核就会按 metric 选，回包可能从错误的网卡出去（源地址变成 `.105`，TCP 被判非法而重置）。有线不设网关，它只负责 `192.168.3.0/24` 这一段的直连，回程自然从 `eth0` 出去，**天然对称**。

**为什么无线必须设网关**：板子要上网、要解析 DNS，只能靠 `wlan0`。

**为什么还要 `/32` 主机路由**：两块网卡仍在同一个 `192.168.3.0/24`。从无线进来的连接，回包按 `/24` 会命中 metric 更低的 `eth0`。用 `/32`（比 `/24` 更具体）把特定对端钉到 `wlan0` 即可，不动任何全局路由。

**对端写法**：`PEERS="192.168.3.200:eth0 192.168.3.101:wlan0"` —— 冒号后指定该对端该走哪块网卡。不写冒号则走 `IFACE`（默认 `wlan0`）。

---

## 三、怎么用

```bash
cd /home/ztl/program/keepalive

# 1) 先自检一次，确认网卡/网关/对端都通（不常驻）
./keepalive.sh --once

# 2) 后台运行（写 pid 文件，日志在 keepalive.log）
./keepalive.sh --daemon

# 3) 看状态与最近日志
./keepalive.sh --status

# 4) 停止
./keepalive.sh --stop
```

**开机自启（推荐）**：

```bash
sudo ./install-service.sh      # 装成 systemd 服务，以 root 运行，能改路由
systemctl status keepalive
journalctl -u keepalive -f
```

不装服务也能跑，但**改路由那一步需要 root**，普通用户运行时会自动跳过（只保活，不改路由），日志里会有一次提示。

---

## 四、建议同时做的两件事（从根上解决）

程序是"补丁"，下面两条是"根治"，都是改配置、不写代码：

**1. 板端 sshd 开启应用层保活**

```bash
sudo sed -i 's/^#*ClientAliveInterval.*/ClientAliveInterval 30/; s/^#*ClientAliveCountMax.*/ClientAliveCountMax 6/' /etc/ssh/sshd_config
sudo systemctl restart ssh     # 只影响新连接，当前会话不会断
```

**2. Windows 侧加客户端保活**（`C:\Users\lqh15\.ssh\config`）

```
Host 192.168.3.126
    ServerAliveInterval 30
    ServerAliveCountMax 4
```

**3. 可选，彻底消除双网卡冲突**

如果这台板子平时只用 Wi-Fi，最干净的做法是让 eth0 别再抢默认路由：

```bash
sudo nmcli con mod eth0 ipv4.never-default yes
sudo nmcli con mod eth0 ipv4.route-metric 900
sudo nmcli con up eth0
```

或者直接把网线拔了——只要 `eth0` 和 `wlan0` 在同一个 `192.168.3.0/24`，这种"进来走 A、出去走 B"的隐患就一直存在。

---

## 五、参数（`keepalive.conf`）

| 参数 | 默认 | 说明 |
|---|---|---|
| `IFACE` | `wlan0` | 要保活的网卡 |
| `GATEWAY` | `192.168.3.1` | 网关 |
| `PEERS` | `192.168.3.200:eth0` | 保活对端，空格分隔；写法 `IP:网卡`，不写网卡则走 `IFACE`。当前配置为 `192.168.3.200:eth0 192.168.3.101:wlan0` |
| `INTERVAL` | `15` | 保活间隔（秒） |
| `FAIL_THRESHOLD` | `3` | 连续失败多少次触发重连 |
| `FIX_ROUTE` | `1` | 是否固定回程路由（需 root） |
| `RECONNECT_CMD` | `nmcli device connect wlan0` | 断线重连命令 |
| `LOG` / `LOG_MAX_KB` | `./keepalive.log` / 1024 | 日志路径与轮转阈值 |
| `HEARTBEAT_MIN` | `30` | 心跳日志间隔（分钟） |

---

## 六、局限（如实说明）

- **物理层决定的事它救不了**：如果 Wi-Fi 信号本身掉了（离路由器太远、CPE 重启），程序只能尽快重连，不能避免中断。
- **改路由需要 root**：不装服务时该功能自动跳过。
- **对端 IP 变了要改配置**：`PEERS` 里写的是固定 IP；如果你的 PC 走 DHCP 换地址，需要同步修改（或改用主机名/MAC 绑定）。
