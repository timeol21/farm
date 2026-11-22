#!/bin/bash
# 打包 frames/scene 数据集并传输到识别服务器, 服务器端解包
cd /home/ztl/program/YSY
KEY=~/.ssh/id_ed25519_lprnet
SRV=root@49.7.211.55
DEST=/app/program_washcar/LPRNet

echo "[1/3] 打包 (tar 不压缩, jpg 已压缩)"
tar cf /tmp/frames_scene.tar -C frames scene
ls -lh /tmp/frames_scene.tar

echo "[2/3] scp 传输到 $SRV:$DEST/"
scp -i "$KEY" /tmp/frames_scene.tar "$SRV:$DEST/dataset_frames_scene.tar"

echo "[3/3] 服务器解包"
ssh -i "$KEY" "$SRV" "mkdir -p $DEST/dataset && cd $DEST/dataset && tar xf dataset_frames_scene.tar && mv scene/* . 2>/dev/null; rmdir scene; rm -f dataset_frames_scene.tar; echo 解包完成:; ls -la $DEST/dataset/"

rm -f /tmp/frames_scene.tar
echo TRANSFER_DONE
