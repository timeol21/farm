# _history — 只放证据，不参与运行

本目录不提供任何可执行能力，只用于"以后还能复现当初的问题"。**不要往这里加代码。**

## 内容

| 文件 | 是什么 |
|---|---|
| `grab_uvc-20261129.sh` | 2026-11-29 那版 YUYV 抓拍脚本的原样快照 |

## 为什么留这一份

那版脚本的行为是：`capture -c 2` 抓 2 帧 → 取最后一帧 → ffmpeg 编码。
结果**经常拍出整幅发白的图**（实测 YAVG 236~254）。

2026-11-30 用 24 帧逐帧测亮度定位到真因：**相机自动曝光要 20+ 帧才收敛**

```
帧 1: 236.5   帧 8: 232.5   帧12: 213.4   帧16: 185.2   帧20: 156.6   帧24: 133.0
```

取第 2 帧 = 永远取到没收敛的那张。现行脚本已改为"抓 N 帧 + 测亮度 + 挑最接近 140 的帧"。

**保留它的唯一用途**：以后再有人报"照片怎么又白了"，拿这份旧脚本和现行脚本在同一台相机上各跑一次，
一次就能分清是"选帧逻辑退化"还是"相机/光照变了"。

## 怎么用（只在排查过曝时）

```bash
cd /home/ztl/program/Check/check_cam_uvc/_history
cp grab_uvc-20261129.sh /tmp/old_grab.sh
chmod +x /tmp/old_grab.sh
# 旧脚本假定 capture 在脚本同目录，所以先给个软链或用 --bin
/tmp/old_grab.sh --bin ../kernel-capture-yuyv/build/capture --out /tmp/old_2frame.jpg
```

然后和现行脚本对比：

```bash
../kernel-capture-yuyv/grab.sh --out /tmp/new_select.jpg
ffmpeg -hide_banner -i /tmp/old_2frame.jpg -vf signalstats,metadata=print -f null - 2>&1 | grep YAVG
ffmpeg -hide_banner -i /tmp/new_select.jpg -vf signalstats,metadata=print -f null - 2>&1 | grep YAVG
```

两个 YAVG 差距明显（旧的高、新的接近 140）就说明选帧逻辑是对的。

## 已经删掉的

同期的 `capture_uvc.old.1129/` 整个目录（56 K、11 个文件）里，除这一个脚本外
`README.md`、`PROVENANCE.md`、`src/`、`src_orig/`、`patches/`、编译好的 `capture`
**全部是当时正式目录的逐字节副本**，没有独立信息，2026-12-01 重构时已删除。
详见 `../docs/method-comparison-and-history.md` 第三节。
