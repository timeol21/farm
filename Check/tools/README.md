# Check 传输工具（SCP / HTTP）

位置：`/home/ztl/program/Check/tools/`

用于板端 `192.168.3.126/143` 与 PC `G:\Check` 之间传输文件/目录。包含两种方式的实现函数与命令行脚本：

| 文件 | 作用 |
|---|---|
| `transfer_lib.sh` | 两种传输方式的实现函数库（被脚本 source） |
| `scp_transfer.sh` | SCP 命令行脚本（PC 侧运行：`pscp`，无 pscp 时退回 `scp`） |
| `http_transfer.sh` | HTTP 命令行脚本（板端起服务 / PC 端下载） |

## 一、SCP 方式

原理：PC 侧用 PuTTY `pscp`（或 OpenSSH `scp`）经 SSH 22 端口直接拉取/推送，支持文件与目录。

### 实现函数（`transfer_lib.sh`）

| 函数 | 说明 |
|---|---|
| `scp_get <remote> <local>` | 板端 → 本地（文件或目录，自动 `-r`） |
| `scp_put <local> <remote>` | 本地 → 板端 |
| `transfer_scp_bin` | 探测 `pscp` 路径（`PSCP` 环境变量优先，其次 PATH，再依次查 `/g/Program Files/PuTTY/pscp(.exe)` 等，最后回退 `scp`） |

环境变量：`BOARD_HOST`（默认 `192.168.3.126`）、`BOARD_USER`（默认 `ztl`）、`BOARD_PORT`（默认 `22`）、`BOARD_PASS`（可选；不设则 pscp 交互输入）、`PSCP`（可选，显式指定 pscp 路径）。

### 脚本用法（PC 的 Git Bash 中执行）

```bash
cd <本机存放 tools 的目录，例如 G:/Check/tools>   # 首次可从板端拉取本目录到本机
export BOARD_HOST=192.168.3.126 BOARD_USER=ztl
read -s -p "board password: " BOARD_PASS; export BOARD_PASS; echo

# 板端 -> 本地
bash scp_transfer.sh pull /home/ztl/program/Check/check_test_1216/photo/raw /g/Check/check_test_1216/photo/raw

# 本地 -> 板端
bash scp_transfer.sh push "G:/Check/check_test_1216/config/ai.json" /home/ztl/program/Check/check_test_1216/config/ai.json
```

## 二、HTTP 方式

原理：板端用 Python 临时起一个静态文件 HTTP 服务（`/tmp` 等临时目录），PC 用 `curl --noproxy '*'` 直接下载；用完即停。

### 实现函数（`transfer_lib.sh`）

| 函数 | 运行端 | 说明 |
|---|---|---|
| `http_serve_fg <dir> [port] [bind]` | 板端 | 前台启动 `python3 -m http.server`，Ctrl-C 停止 |
| `http_serve_start <dir> [port] [bind]` | 板端 | 后台启动，pid/日志写入 `/tmp/check_http_serve_<port>.{pid,log}` |
| `http_serve_stop [port]` | 板端 | 按 pidfile 停止后台服务 |
| `http_pull <url> <local> [expected_bytes]` | PC/板端 | `curl --noproxy '*' -fL --retry 3` 下载；传了字节数会做大小校验 |
| `http_local_ip [bind]` | 板端 | 取本机第一个非回环 IPv4 用于打印 URL |

### 脚本用法

板端（新开一个终端）：

```bash
cd /home/ztl/program/Check/tools
bash http_transfer.sh serve /tmp 8899                # 前台；另开终端执行下载
# 或后台：
bash http_transfer.sh serve /tmp 8899 0.0.0.0 --daemon
bash http_transfer.sh stop 8899
```

PC（Git Bash，使用本机存放的 tools 副本）：

```bash
cd <本机存放 tools 的目录，例如 G:/Check/tools>
bash http_transfer.sh pull http://192.168.3.143:8899/pkg.tar G:/Check/pkg.tar
# 第 3 个可选参数为期望字节数，例如：bash http_transfer.sh pull URL G:/Check/pkg.tar 5082787840
```

结合 tar 打包传输的常用流程：

```bash
# 板端打包并启动服务
cd /home/ztl/program/Check
tar cf /tmp/pkg.tar <目录名>
cd tools && bash http_transfer.sh serve /tmp 8899

# PC 下载并解压
curl --noproxy '*' -fL -o /tmp/pkg.tar http://192.168.3.143:8899/pkg.tar
tar xf /tmp/pkg.tar -C G:/Check

# 板端收尾
bash /home/ztl/program/Check/tools/http_transfer.sh stop 8899
rm -f /tmp/pkg.tar
```

## 三、两种方式的选择与实测（2026-12-16，Check 目录同步）

| 项 | SCP（pscp） | HTTP（python http.server + curl） |
|---|---|---|
| 实测速度 | 约 0.87 MB/s | 约 2.2–2.5 MB/s |
| 板端 CPU | `sshd` 单核约 94%（加解密瓶颈） | 占用低 |
| 加密/认证 | SSH 加密、密码/密钥认证 | **无**加密/认证 |
| 适用场景 | 日常同步、公网/不可信网络、目录增量 | 同一可信局域网的临时大文件下载 |
| 完整性 | 建议大小/`md5sum` 校验 | 必须 `md5sum` 校验；`http_pull` 可校验字节数 |

说明：

- 两种方式走同一条物理链路，网络抖动无法靠协议避免；区别在于板端 SSH 加解密吞吐限制。实测 HTTP 更快，但仅建议在实验室内网临时使用并立即 `stop`。
- 大目录同步优先“先 md5 比对、只传差异”；重复文件可本地复用，能显著减少跨网络数据量。
- HTTP 服务不要指向 `/`、`/home/ztl` 等大目录，只指向 `/tmp` 下本次要传的打包文件，传完删除 tar、停服务。
- `BOARD_PASS` 只通过当前 shell 环境变量传入，不要写进脚本或提交到仓库；`pscp -pw` 会出现在进程命令行中，若介意可改用免密公钥或交互输入。
- 目录内脚本均为 UTF-8；Windows 端建议用 Git Bash 运行，避免中文注释被按 GBK 解析。
