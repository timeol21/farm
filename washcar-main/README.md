# Framework

## 配置nlohmann-json

```json
sudo apt install -y nlohmann-json3-dev
```



## 盒子本机构建与部署（现场）

项目根 = 同时含 `include/` 与 `src/` 的那一级目录，现场为 `/home/ztl/program/washcar-main/`。
编译产物落 `<项目根>/build/`，运行产物落 `<项目根>/bin/`（程序 + 配置 + 静态页 + 运行库 + 数据库）。

```bash
cd /home/ztl/program/washcar-main

bash deploy/check-env.sh        # 环境体检（新盒子只在首次部署前跑一次）
bash deploy/deploy.sh           # 配置 + 编译 + 落地 + 自检（默认 3 核，不再自动跑体检）
bash deploy/deploy.sh JOBS=4    # 指定编译并行度 4 核（等价 -j4 / --jobs=4；超过本机核数自动降）

cd bin && ./main                # 前台试跑（首次会生成 config.json，改完再起）
bash deploy/deploy.sh --install-service   # 装 systemd 开机自启
```

细节见 `docs/盒子部署与运维手册.md`。

## 交叉编译开发流程

项目在 RK3568 盒子上跑，在 Windows 电脑上用 WSL2 + gcc-9 + 独立 sysroot 交叉编译。

### WSL 交叉编译

完整说明看 `wsl-cross/README.md`。下面是最短可用路径。

一次性准备（WSL Ubuntu 22.04，root 执行一次），装完做一次体检：

```bash
sudo bash wsl-cross/setup-env.sh
bash wsl-cross/check-wsl-env.sh     # 首次编译后再跑，它查的是 ~/washcar-wsl 那份源码副本
```

日常：编译 → 验证 → 部署。

```bash
# 编译（增量，默认 target=main）
bash wsl-cross/build-fast.sh

# 逻辑验证（约 12s，不碰盒子）
bash wsl-cross/verify.sh --fast

# 部署到盒子（必须带凭据）
BOX_SSH_KEY=~/.ssh/id_ed25519 bash wsl-cross/deploy-wsl.sh run
```

- 源码不用手工搬：`build-fast.sh` 会自己 rsync 到 `~/washcar-wsl` 再编，并校验源码指纹，不一致直接拒编。
- 产物在 WSL 里：`~/washcar-build/main`（strip 过，推盒子用）、`~/washcar-build/src/main`（带符号，gdb 用）。
- `deploy-wsl.sh` **必须给 `BOX_SSH_KEY` 或 `BOX_PASS`**，两个都没有会直接退出；没有 key 时才用密码。默认推到 `ztl@192.168.31.248:~/washcar/deployed`。
- 改过 `CMakeLists.txt` 要重新 configure：`bash wsl-cross/build-fast.sh configure`；全量重编用 `rebuild`。

常用变体：

| 想干什么          | 命令                                                         |
| ------------- | ---------------------------------------------------------- |
| 只编某个 target   | `BUILD_TARGETS="config_test" bash wsl-cross/build-fast.sh` |
| 出带符号产物        | `BUILD_TYPE=Debug bash wsl-cross/build-fast.sh`            |
| 全量逻辑验证（约 40s） | `bash wsl-cross/verify.sh`                                 |
| 确认盒子产物没编坏     | `bash wsl-cross/verify.sh --cross`                         |
| 只同步源码不编译      | `bash wsl-cross/build-fast.sh --sync-only`                 |
| Windows 双击编译  | `wsl-cross\一键编译.cmd`（产物回传 `wsl-cross\dist\`）               |

> 两条路的产物落点不同：命令行在 WSL 的 `~/washcar-build/`（`deploy-wsl.sh` 只认这里）；一键编译在 `wsl-cross\dist\`，是给手工拷贝用的，别混。



## 其他常用工具

参考 \tools 目录下工具


