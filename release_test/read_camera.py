import cv2
import time

# 摄像头设备索引，通常为0，多个摄像头可以尝试1、2等
camera_index = 9

# 打开摄像头
cap = cv2.VideoCapture(camera_index)
if not cap.isOpened():
    print("无法打开摄像头")
    exit()

# 获取摄像头分辨率和帧率
width = int(cap.get(cv2.CAP_PROP_FRAME_WIDTH))
height = int(cap.get(cv2.CAP_PROP_FRAME_HEIGHT))
fps = cap.get(cv2.CAP_PROP_FPS)
if fps == 0:
    fps = 30  # 一些摄像头无法正确返回 fps，手动设置

# 设置输出视频的编码格式（使用mp4v），文件名为 output.mp4
fourcc = cv2.VideoWriter_fourcc(*'mp4v')
out = cv2.VideoWriter('output.mp4', fourcc, fps, (width, height))

# 开始录制时间
start_time = time.time()
record_duration = 45  # 录制时长（秒）

print("开始录制...")

while True:
    ret, frame = cap.read()
    if not ret:
        print("无法读取帧，结束录制")
        break

    # 写入视频
    out.write(frame)

    # 可选：显示实时画面
    # cv2.imshow('Recording', frame)
    # if cv2.waitKey(1) == 27:  # 按 ESC 键提前结束
    #     print("用户中止录制")
    #     break

    # 检查时间
    if time.time() - start_time > record_duration:
        print("录制完成")
        break

# 释放资源
cap.release()
out.release()
cv2.destroyAllWindows()
