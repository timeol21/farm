# 新电脑 + 新板端 网络配置指南

> 适用：一台 Windows 电脑 + 一台 RK3568 板子（Debian/Ubuntu + NetworkManager），
> 要求「**上网走无线、传文件走有线、两条链路互不干扰、都不掉线**」。
>
> 本文档基于 2026-11-30 在实机上完成并验证的配置写成，所有命令均可直接照抄。
> 脚本全部在同目录 `pc/` 与 `board/` 下，板端脚本已在 `192.168.3.105` 上验证通过。

**急着开工？先看 [`快速开始.md`](快速开始.md)**（5 分钟，只有步骤不讲原理）。
本文是完整版：原理、三种场景取舍、排错、日常维护清单、回滚。

---

## 一、目标拓扑

```
                        华为/家用路由器 (192.168.3.1)
                       /                              \
            网线      /                                  \      网线
   PC .200 ──────────┘                                    └────────── 板端 eth0 .105
                                                                      板端 wlan0 .126
   PC 无线 ── 校园网/公司网/移动热点（10.65.x 等，**不是** 192.168.3.x）
```

| 链路 | 谁在用 | 走哪块网卡 | 有没有默认网关 |
|---|---|---|---|
| PC 上网 | 浏览器、git、pip | PC 无线 | **有**（唯一出口） |
| PC ↔ 板子 | ssh、scp、VSCode | PC 有线 | **无** |
| 板子上网 | apt、pip、校时 | 板端 wlan0 | **有**（唯一出口） |
| 板子 ↔ PC | 回包 | 板端 eth0 | **无** |

---

## 二、四条核心规则（理解了这四条，后面所有命令都能自己推）

### 规则 1：每条链路只允许有一条默认路由，且只能给"负责上网"的那块网卡

默认网关的作用是"不知道往哪发的包都丢给它"。一旦有线也有了默认网关，系统就会按 metric 二选一——选错了，从一个网卡进来的连接，回包从另一块网卡出去，**源地址变了，TCP 立刻被判非法重置**。

表现：`ping` 通，但 `ssh` 连不上 / 连上几秒就断。

### 规则 2：有线不设网关，它就只服务自己的网段，回程天然对称

`192.168.3.0/24` 是直连网段，两端都在这个网段里，通信根本不经过路由器。所以有线**不需要**网关。不给它网关，它就不会参与上网选路，也不会抢路由。

### 规则 3：板端两块网卡同处一个网段时，必须给对端加 `/32` 主机路由

板子的 `eth0`（`.105`）和 `wlan0`（`.126`）都在 `192.168.3.0/24`。内核路由表里就有两条 `/24`，metric 更低的那条（有线，100）永远赢。

于是：**从无线 `.126` 进来的连接，回包会从有线出去，源地址变成 `.105`** → 断线。

解决办法不是改全局路由，而是加一条更精确的 `/32`（比 `/24` 更具体，优先匹配），只针对"你 PC 的那个 IP"钉死走无线。`keepalive` 做的就是这件事。

### 规则 4：省电功能是隐形杀手

| 位置 | 功能 | 危害 |
|---|---|---|
| 板端网卡 | EEE（节能以太网） | 空闲 1 秒进低功耗，PHY 唤醒不及时 → 链路抖一下，表现为"网线自己断" |
| PC 网卡 | 允许计算机关闭此设备以节约电源 | 空闲后断开网卡 |
| PC USB 网卡 | USB 选择性挂起 | USB 口被挂起，网卡直接消失（设备管理器感叹号） |

全部关掉。

---

## 三、新板端配置

### 3.1 准备

板端需要：`NetworkManager`（`nmcli`）、`ethtool`、`iproute2`。

```bash
sudo apt install -y network-manager ethtool iproute2    # 一般已自带
```

把本目录 `board/` 下的文件传到板端，例如：

```bash
# 在 PC 上执行（pscp 是 PuTTY 自带）
pscp -r board ztl@192.168.3.105:/home/ztl/_netcfg/
```

### 3.2 一键配置（推荐）

```bash
cd /home/ztl/_netcfg/board
chmod +x *.sh
sudo ./setup_board_net.sh 192.168.3.200:eth0
```

参数是 **PC 的 IP:该走哪块网卡**。如果 PC 还会用无线接路由器，再补一个：

```bash
sudo ./setup_board_net.sh 192.168.3.200:eth0 192.168.3.101:wlan0
```

脚本做 6 件事：环境检查 → 有线保留 DHCP 但禁用默认网关 → 无线保留默认网关 → 关 EEE 并写持久化钩子 → 应用配置 → 安装 keepalive 服务 → 打印核对结果。

### 3.3 手工配置（想完全掌控时用）

```bash
# ① 有线：保留 DHCP，但不要默认网关（地址仍由路由器分配）
ETH_CON=$(nmcli -t -f NAME,DEVICE con show --active | awk -F: '$2=="eth0"{print $1;exit}')
sudo nmcli con mod "$ETH_CON" ipv4.never-default yes
sudo nmcli con mod "$ETH_CON" ipv4.route-metric -1
sudo nmcli con mod "$ETH_CON" connection.autoconnect-retries -1
sudo nmcli con up "$ETH_CON"

# ② 无线：确保有默认网关
sudo nmcli con mod "你的WiFi名字" ipv4.never-default no

# ③ 关 EEE（本次 + 持久化）
sudo ethtool --set-eee eth0 eee off
sudo tee /etc/NetworkManager/dispatcher.d/99-eee-off >/dev/null <<'EOF'
#!/bin/sh
if [ "$1" = "eth0" ] && [ "$2" = "up" ]; then
    /sbin/ethtool --set-eee eth0 eee off >/dev/null 2>&1 || true
fi
EOF
sudo chmod 755 /etc/NetworkManager/dispatcher.d/99-eee-off

# ④ 安装保活服务
sudo /home/ztl/program/keepalive/install-service.sh
```

### 3.4 板端验收（必须看到这些结果）

```bash
ip -4 -o addr show            # eth0 与 wlan0 都有 192.168.3.x 地址
ip route | grep default       # 只有一条，且 dev wlan0
ip route get 192.168.3.200    # 必须显示 dev eth0 src 192.168.3.105
systemctl is-active keepalive # active
```

---

## 四、新电脑配置（Windows 10/11）

### 4.1 一键配置（需要管理员）

目录 `pc/` 整个拷到新电脑，**右键 `setup_net_priority.bat` → 以管理员身份运行**。

默认是 **有线 DHCP 自动获取**（推荐，不占固定 IP、不会和路由器 DHCP 池撞车）。

它做 6 件事：

| # | 动作 | 目的 |
|---|---|---|
| 1 | WLAN 跃点数 = **10** | 无线永远是首选出口 |
| 2 | 有线跃点数 = **9000** | 有线排最后 |
| 3 | 有线 **DHCP 自动获取**（可选 `static` 改静态） | 由路由器分配地址 |
| 4 | 删除有线上的默认路由 `0.0.0.0/0` | PC 不会走有线上网 |
| 5 | 关"允许计算机关闭此设备以节约电源" | 防空闲断开 |
| 6 | 注册表 `PnPCapabilities=24` | 禁用 USB 选择性挂起 |

> **变体**：想用固定地址时，在管理员 CMD 里执行
> `setup_net_priority.bat static`（默认 `192.168.3.200`）
> 或 `setup_net_priority.bat static 192.168.3.240`。
> 静态模式不设网关、不设 DNS，效果与 DHCP 模式一致，只是地址固定。

> **DHCP 模式的一个注意点**：路由器续租或重新插拔网线后，可能会把默认路由
> 重新装回有线网卡。脚本已把它删掉，而且跃点数 9000 保证即使回来了也抢不过无线
> （无线是 10）。如果哪天发现上网莫名其妙走了有线，重跑一次脚本即可。

### 4.2 手工配置（等价命令，管理员 PowerShell）

```powershell
# 找出有线网卡名（下面用 "以太网" 代替）
Get-NetAdapter | Format-Table Name, InterfaceDescription, Status

# 无线优先级最高
netsh interface ipv4 set interface "WLAN" metric=10

# 有线：DHCP 自动获取（若之前设过静态，这条会切回自动）
netsh interface ip set address name="以太网" dhcp
netsh interface ipv4 set interface "以太网" metric=9000

# 删掉有线上的默认路由（DHCP 会装一条，删掉后上网才只走无线）
Get-NetRoute -InterfaceAlias "以太网" -DestinationPrefix 0.0.0.0/0 | Remove-NetRoute -Confirm:$false

# 关网卡节能
Set-NetAdapterPowerManagement -Name "以太网" -AllowComputerToTurnOffDevice Disabled

# 关 USB 选择性挂起
Set-ItemProperty -Path 'HKLM:\SYSTEM\CurrentControlSet\Services\USB' -Name DisableSelectiveSuspend -Value 1 -Type DWord
```

> 想改回静态：把上面第 3 行换成
> `netsh interface ip set address name="以太网" static 192.168.3.200 255.255.255.0 none`
> —— `none` 表示不设网关，这是"上网不走有线"的关键。

### 4.3 PC 验收

```powershell
Get-NetRoute -DestinationPrefix 0.0.0.0/0 | Select InterfaceAlias, NextHop, InterfaceMetric
# 期望：只有 WLAN 一条

Find-NetRoute -RemoteIPAddress 192.168.3.105 | Select -First 1 InterfaceAlias
# 期望：有线网卡名

Test-Connection 192.168.3.105 -Count 2
# 期望：1~3 ms
```

---

## 五、三种使用场景（重点）

### 场景 A：PC 无线接校园网/其它网（**推荐日常用这个**）

- 上网走无线，板子走有线，**两个网段完全不同**，零冲突
- 板端 `keepalive` 里 `PEERS` 只需要写 PC 的有线 IP（`:eth0`）
- 已验证：100M 全双工，`pscp` 传 50MB = **8 MB/s**

### 场景 B：PC 无线接华为/家用路由器（想无线连板子）

这时 **PC 无线 IP 也变成 `192.168.3.x`**，和板端两块网卡同网段。**最稳的做法是用第八·补章的 `net_mode.sh wifi` + `pc_net_mode.bat wifi`，两端各断一头**，让同一时刻只有一条链路在 `192.168.3.0/24` 里。

如果必须两条链路同时在线，就依赖 `keepalive` 的 `/32` 钉路由：

```bash
# 板端（把 IP 换成你 PC 当时实际的无线 IP）
sudo sed -i 's#^PEERS=.*#PEERS="192.168.3.200:eth0 192.168.3.101:wlan0"#' /home/ztl/program/keepalive/keepalive.conf
sudo systemctl restart keepalive
```

| 做法 | 稳定性 |
|---|---|
| 两端各断一头（推荐） | ★★★ 100%，无选路歧义 |
| 双链路 + `/32` 钉路由 | ★★☆ 稳定，但 PC 换 IP 后首次连接可能闪断一次 |
| 双链路不做任何处理 | ★☆☆ 必然出现"能 ping 不能 ssh" |

> 无线接路由器时，PC 的外网也走 4G（一块无线网卡不能同时连两个 Wi-Fi）。

### 场景 C：只想传大文件

保持场景 A 的配置，直接：

```bash
pscp -r 本地目录 ztl@192.168.3.105:/home/ztl/
```

8 MB/s ≈ 每分钟 480 MB。

---

## 六、故障排查

### 6.1 网卡在设备管理器里有感叹号

| 代码 | 含义 | 处理 |
|---|---|---|
| **45** | 设备未连接（系统没在 USB 上看到它） | 换口（优先 USB 2.0 黑色口）、换线、插紧；用 U 盘验证该口 |
| **10** | 已识别但驱动启动失败 | 右键 `fix_usb_nic_driver.bat` 管理员运行（会删掉 Windows Update 推的失败驱动包，逼系统用旧驱动） |
| **28** | 没装驱动 | 让 Windows 自动搜索，或装厂商驱动 |

**实测坑**：Realtek RTL8152B（`VID_0BDA&PID_8152`）在 Win11 25H2 上，Windows Update 推的
`rtucx21x64.sys`（11.4.211.2022，NetAdapterCx 新模型）会报代码 10；驱动仓库里另有旧版
`rtux64w10`（10.38.0117.2020）可用。点"更新驱动程序"永远回到新版，因为 Windows 按版本号择新，
**必须先删掉失败的那个包**。

### 6.2 能 ping 通，但 ssh 连不上 / 连上就断

**先排除一个陷阱**：部分家用/4G 路由器（本机实测的华为 CPE 就是）**会对网段内任意 IP 回 ICMP**。
所以在这个网络里 `ping 192.168.3.250` 也可能是通的——**ping 不能作为可达性判据**。

正确判定方式是用 TCP 端口：

```powershell
foreach ($ip in '192.168.3.105','192.168.3.126') {
    $c = New-Object System.Net.Sockets.TcpClient
    $ok = $false
    try { $ok = $c.ConnectAsync($ip, 22).Wait(2500) } catch {}
    finally { $c.Close() }
    "$ip:22 -> $ok"
}
```

确认是真不通之后，再按回程不对称排查。在板端查：

```bash
ip route get <你PC的IP>
```

- 你从有线 `.105` 进来的，应该显示 `dev eth0`
- 你从无线 `.126` 进来的，应该显示 `dev wlan0`

显示错了，就说明缺 `/32` 主机路由 → 把该 IP 加进 `keepalive.conf` 的 `PEERS`（带 `:网卡`），重启服务。
或者直接用 `net_mode.sh wifi` 只留一条链路，从根上消除选路歧义。

### 6.3 插上网线后电脑不能上网了

有线被装上了默认路由。检查：

```powershell
Get-NetRoute -DestinationPrefix 0.0.0.0/0
```

如果有两条（WLAN + 有线），说明有线还带网关 → 重跑 `setup_net_priority.bat`。

### 6.4 传文件很慢（1 MB/s 左右）

先确认是不是**测量方法的问题**。用 ssh 控制台重定向测速会严重失真：

```bash
# 错误测法（会得到 1 MB/s 的假数据，控制台开销）
plink ztl@192.168.3.105 "cat 大文件" > /dev/null

# 正确测法
pscp ztl@192.168.3.105:/tmp/50MB文件 ./
```

100M 全双工正常值 **8~11 MB/s**。如果确实只有 1~2 MB/s：

```bash
# 板端
ethtool eth0 | grep -E 'Speed|Duplex'   # 必须是 100Mb/s + Full
```

出现 `Half`（半双工）通常是网线只有 2 对线芯或接口氧化，换线。

### 6.5 板子重启后配置丢了

```bash
nmcli -t -f ipv4.never-default con show <有线连接名>   # 应为 yes
ls -l /etc/NetworkManager/dispatcher.d/99-eee-off       # 应存在且为 755
systemctl is-enabled keepalive                          # 应为 enabled
```

---

## 七、回滚（恢复到"两条链路都自动获取"的原始状态）

**板端**：

```bash
ETH_CON=$(nmcli -t -f NAME,DEVICE con show --active | awk -F: '$2=="eth0"{print $1;exit}')
sudo nmcli con mod "$ETH_CON" ipv4.never-default no ipv4.route-metric -1
sudo nmcli con up "$ETH_CON"
sudo systemctl disable --now keepalive
sudo rm -f /etc/NetworkManager/dispatcher.d/99-eee-off
sudo ethtool --set-eee eth0 eee on
```

**PC**（管理员）：

```powershell
netsh interface ip set address name="以太网" dhcp
netsh interface ipv4 set interface "以太网" metric=automatic
netsh interface ipv4 set interface "WLAN" metric=automatic
```

---

## 八、文件清单

```
G:\Check\网络配置\
├── README.md                        ← 本文件
├── pc\
│   ├── setup_net_priority.bat        ← 双击入口（自动提权）
│   ├── setup_net_priority.ps1        ← 无线优先 + 有线静态无网关 + 关节能
│   ├── fix_usb_nic_driver.bat        ← 双击入口（自动提权）
│   ├── fix_usb_nic_driver.ps1        ← 代码 45/10 修复（删失败驱动包）
│   ├── pc_net_mode.bat               ← 有线网卡开关（wifi / wire / status）
│   └── pc_net_mode.ps1
└── board\
    ├── setup_board_net.sh            ← 新板子一键配置
    ├── net_mode.sh                   ← 链路模式切换（wifi / wire / both / status）
    ├── keepalive.sh                  ← 保活 + /32 路由固定 + 无线重连
    ├── keepalive.conf                ← 配置（PEERS 支持 IP:网卡 写法）
    ├── keepalive.service             ← systemd 单元
    ├── install-service.sh            ← 安装/启用服务
    ├── 99-eee-off                    ← EEE 关闭钩子（放 dispatcher.d）
    └── README.md                     ← keepalive 自身的详细说明
```

---

## 八·补、双链路"一键切换"（推荐用法）

如果不想处理 `/32` 路由那套逻辑，最稳的做法是**同一时刻只让一条链路接入 `192.168.3.0/24`**。这样内核根本没有"选哪条路"的机会，100% 对称。

### 关键点：断开必须断开两端

| 你的动作 | 板端 eth0 | PC 有线 | 是否真的没冲突 |
|---|---|---|---|
| 只拔 PC 的网线 | 还插在路由器上、还有 `.105` | 无 | ❌ **仍有冲突**：板端回包还是会走 eth0 |
| 只 `nmcli con down eth0` | 无地址 | 还插着 | ✅ 但 PC 侧会空等 |
| 两端都断 | 无地址 | 禁用 | ✅ **最稳** |

### 板端切换

```bash
cd /home/ztl/program/keepalive

sudo ./net_mode.sh status           # 看当前状态 + 风险提示
sudo ./net_mode.sh wifi             # 切无线：关闭 eth0（请先确认能用 .126 连上）
sudo ./net_mode.sh wifi --safe 60   # 切无线，60 秒后自动恢复 eth0（测试用）
sudo ./net_mode.sh wire             # 切回有线可用（wlan0 保持，板子照样能上网）
sudo ./net_mode.sh both             # 两条都开（回到默认，需要 keepalive 的 /32 配合）
```

`wifi` 模式执行前会检查 wlan0 有没有 IP，没有就直接中止，避免把自己关在门外。

### PC 端切换

```bat
pc_net_mode.bat wifi      :: 禁用有线网卡（用无线连板子时）
pc_net_mode.bat wire      :: 启用有线网卡（用网线连板子时）
pc_net_mode.bat status    :: 查看两块网卡与默认路由
```

右键以管理员身份运行，或在管理员 CMD 里调用。

### 推荐的两套固定用法

**方案甲：日常用有线（推荐）**
- 板端：`net_mode.sh wire`（wlan0 保持，板子能上网）
- PC：`pc_net_mode.bat wire`，无线接校园网
- 访问：`ssh ztl@192.168.3.105`，8 MB/s

**方案乙：需要无线时**
- 板端：`net_mode.sh wifi`（关 eth0）
- PC：`pc_net_mode.bat wifi`（禁用有线），无线接华为路由器
- 访问：`ssh ztl@192.168.3.126`
- 注意：此时 PC 外网走 4G

切换回来时顺序反过来即可。两套都能保证"进来走哪条、回去就走哪条"。

---

## 九、实机验证记录（2026-11-30）

| 项目 | 结果 |
|---|---|
| 板端有线 | `192.168.3.105/24`，DHCP，100Mb/s 全双工，EEE off |
| 板端无线 | `192.168.3.126/24`，唯一默认路由 `via 192.168.3.1` |
| PC 有线 | 先静态 `192.168.3.200/24`、后改为 **DHCP 自动获取**；两种情况都无网关、metric 9000 |
| PC 无线 | 校园网 `10.65.4.135/16`，metric 10，唯一默认路由 |
| PC → 板端 | ping 1~2 ms，ssh 正常 |
| 板端 → PC | `dev eth0 src 192.168.3.105`（对称） |
| 传输速度 | `pscp` 50 MB / 5.8 s = **8.0 MB/s** |
| 板端外网 | `223.5.5.5` 通，走 wlan0 |
| PC 外网 | `223.5.5.5` 10~11 ms，出口 WLAN |
| keepalive | active，能自动记录对端上线/离线 |

### 9.1 双链路切换实测（2026-11-30 16:50，`net_mode.sh` 全流程）

| 步骤 | 命令 | 结果 |
|---|---|---|
| 初始双链路 | `net_mode.sh status` | eth0 `.105` + wlan0 `.126` 均在线，提示"风险" |
| 切无线 | `net_mode.sh wifi --safe 120` | eth0 地址与 `/24` 路由**全部消失**；`.105:22` 立即不可连 |
| 无线验证 | 从 PC 连 `.126:22` | 成功；板端 `ip route get 192.168.3.200` → **`dev wlan0 src .126`** |
| 切回有线 | `net_mode.sh wire` | DHCP 10 秒内重新拿到 `.105`，`.105:22` 恢复 |
| 空转稳定性 | 两条链路各连 20 秒后再执行命令 | `.105` 21s、`.126` 22s，**均未掉线** |
| 双链路同时可用 | 双链路状态下连 `.126:22` | **也能连**（Linux 用 socket 的本地地址选源，回程仍从 wlan0 出） |

**带宽实测（30 MB 单文件 `pscp`）**

| 链路 | 耗时 | 速率 |
|---|---|---|
| 有线 `.105`（100M 全双工） | 3.76 s | **7 MB/s** |
| 无线 `.126`（2.4G，经 CPE） | 6.67 s | **4 MB/s** |

**结论**：本机实测中，双链路同时在线时 `.105` 与 `.126` 都能稳定建立 TCP 连接，
`keepalive` 的 `/32` 钉路由 + 关闭 EEE 之后，早先那种"能 ping 不能 ssh"的现象未再复现。
但双链路依赖内核源地址选择行为，不同内核/网络环境下不保证一致；
**要求绝对确定性时，仍建议用 `net_mode.sh` 只保留一条链路。**

**踩到的坑（脚本已修）**：`nmcli con down eth0` 之后，该连接的 `DEVICE` 列会变空，
按 `NAME,DEVICE` 匹配会取不到连接名，导致 `con up` 失败、回切时只有链路没有 IP。
`net_mode.sh` 已改为"先按 DEVICE 匹配，取不到再按 NAME 匹配，最后兜底用网卡名"，并加了 10 秒等地址的循环。

---

## 十、日常维护清单

### 10.1 开工前 30 秒自检（推荐每天一次）

**板端**：

```bash
cd /home/ztl/program/keepalive
sudo ./net_mode.sh status          # 看地址、默认路由、两条链路是否在线
systemctl is-active keepalive      # 期望：active
```

**PC 端**（管理员 CMD）：

```bat
pc_net_mode.bat status
```

**期望看到的结果**：

| 位置 | 期望 |
|---|---|
| 板端 eth0 | `192.168.3.105/24`（DHCP） |
| 板端 wlan0 | `192.168.3.126/24`（DHCP） |
| 板端默认路由 | 只有一条，`dev wlan0` |
| 板端到 PC 回程 | `dev eth0 src 192.168.3.105` |
| PC 有线 | `192.168.3.x`（DHCP） |
| PC 默认路由 | 有无线时走 WLAN；无线断开时才落到有线（metric 9000） |

### 10.2 用哪个地址连

| 你的状态 | 连接地址 | 走哪条 |
|---|---|---|
| PC 插着网线（日常） | `ssh ztl@192.168.3.105` | 网线，7 MB/s |
| 只想用无线 | `ssh ztl@192.168.3.126` | Wi-Fi，4 MB/s |
| PC 无线接的是路由器（同网段） | 先用 `net_mode.sh wifi` 再连 `.126` | Wi-Fi |

**规则**：传大文件、跑长任务用 `.105`；临时看一眼用哪个都行。

### 10.3 连不上时的三步判断

**第 1 步：用 TCP 端口判断（不要用 ping）**

```powershell
$c = New-Object System.Net.Sockets.TcpClient
$c.ConnectAsync('192.168.3.105', 22).Wait(2500)
```

- `True` → 网络通，问题在账号/密钥/sshd
- `False` → 继续第 2 步

**第 2 步：看 PC 的网卡有没有感叹号**

设备管理器 → 网络适配器：

| 现象 | 结论 | 处理 |
|---|---|---|
| 有感叹号（45/10） | USB 网卡问题 | 右键 `pc\fix_usb_nic_driver.bat` 管理员运行 |
| 无感叹号、`Status=Up` | 网卡正常 | 继续第 3 步 |

**第 3 步：看板端**

```bash
ip -4 -o addr show        # 有没有 192.168.3.105
ip route | grep default   # 有没有默认路由
systemctl is-active keepalive
sudo ./net_mode.sh status
```

| 现象 | 结论 |
|---|---|
| 两个地址都没有 | 板端没连上网（网线松 / Wi-Fi 没连上） |
| 有 `.105` 但 PC 连不上 | PC 侧或中间链路问题 |
| 有 `.126` 没 `.105` | 当前是 `wifi` 模式，用 `.126` 连，或 `net_mode.sh wire` |

### 10.4 常见操作速查

| 我想…… | 命令 |
|---|---|
| 切到只用无线 | 板端 `sudo ./net_mode.sh wifi`，PC 端 `pc_net_mode.bat wifi` |
| 切回有线 | 板端 `sudo ./net_mode.sh wire`，PC 端 `pc_net_mode.bat wire` |
| 切换时怕锁死 | `sudo ./net_mode.sh wifi --safe 60`（60 秒后自动恢复有线） |
| 看保活是否在跑 | `systemctl status keepalive` / `tail -f keepalive.log` |
| 改保活对端 IP | 改 `keepalive.conf` 的 `PEERS` → `sudo systemctl restart keepalive` |
| 重启板端网络 | `sudo nmcli con up eth0` / `sudo systemctl restart NetworkManager` |
| 看板端磁盘 | `df -h /` |

### 10.5 定期维护（建议每月）

| 项目 | 命令 | 关注点 |
|---|---|---|
| 磁盘空间 | `df -h /` | 低于 15% 要清理 |
| 保活日志大小 | `ls -lh /home/ztl/program/keepalive/keepalive.log` | 超过 1 MB 会自动轮转，人工不用管 |
| 服务自启 | `systemctl is-enabled keepalive` | 应为 `enabled` |
| EEE 是否仍关闭 | `ethtool --show-eee eth0` | 应为 `disabled` |
| 网络配置是否被重置 | `nmcli -t -f ipv4.never-default con show eth0` | 应为 `yes` |
| 系统日志 | `journalctl --disk-usage` | 超过 200 MB 可 `journalctl --vacuum-size=50M` |

### 10.6 备份与回滚

板端每次改动前都有备份，位于：

| 文件 | 说明 |
|---|---|
| `/home/ztl/program/keepalive/keepalive.sh.bak_1130` | 保活脚本旧版 |
| `/home/ztl/program/keepalive/keepalive.conf.bak_1130` | 保活配置旧版 |
| `/home/ztl/_eth0_backup_1130.txt` | eth0 网络配置原始值 |
| `/home/ztl/_route_backup_1130.txt` | 原路由表 |
| `/home/ztl/_deleted_1130.txt` | 当天清理记录 |

完整回滚步骤见本文第七章。

### 10.7 文档在哪

| 内容 | 位置 |
|---|---|
| **本文（总指南 + 日常维护）** | `G:\Check\网络配置\README.md` |
| 同一份在板端可读 | `/home/ztl/program/keepalive/NETWORK_GUIDE.md` |
| 保活程序详解 | `G:\Check\网络配置\board\README.md`（板端同名文件） |
| 切换脚本用法 | 板端执行 `./net_mode.sh`（不带参数即打印帮助） |
| 项目整体交接 | `G:\Check\check_cam\UVC摄像头技术方案与交接文档.md` |

`G:\Check\_work\` 下的同名文件是**草稿/历史版本**，以 `G:\Check\网络配置\` 为准。
