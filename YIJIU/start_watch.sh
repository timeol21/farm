#!/bin/bash
# 启动/重启车牌识别监控服务
cd /home/ztl/program/YIJIU
pkill -f plate_pipeline.py 2>/dev/null
sleep 1
nohup python3 plate_pipeline.py --watch >> watch.log 2>&1 &
echo "监控服务已启动, PID=$!"
echo "把图片放入 /home/ztl/program/YIJIU/input/ 即可自动识别"
echo "结果: output/ 下同名 .txt + _result.jpg ; 原图移到 done/"
