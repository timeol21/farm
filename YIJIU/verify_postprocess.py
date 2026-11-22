# -*- coding: utf-8 -*-
"""板端完整后处理验证：检测框 vs 关键点坐标对比"""
import numpy as np
import cv2
from rknnlite.api import RKNNLite

MODEL = "/home/ztl/program/YIJIU/models_new/license_only_int.rknn"
IMG = "/home/ztl/program/YIJIU/single_blue.jpg"

def sigmoid(x):
    return 1.0/(1.0+np.exp(-x))

def main():
    rknn = RKNNLite()
    rknn.load_rknn(MODEL)
    rknn.init_runtime()

    img = cv2.imread(IMG)
    h0, w0 = img.shape[:2]
    print(f"原图: {w0}x{h0}")

    img640 = cv2.resize(img, (640, 640), interpolation=cv2.INTER_LINEAR)
    img_rgb = cv2.cvtColor(img640, cv2.COLOR_BGR2RGB)
    inp = np.expand_dims(img_rgb, 0).astype(np.uint8)

    outputs = rknn.inference(inputs=[inp])
    # outputs 已经是 float32 (rknnlite want_float)

    # 9 输出: 0,2,4=reg ; 1,3,5=cls ; 6,7,8=pose
    mapSize = [(80,80),(40,40),(20,20)]
    strides = [8,16,32]
    obj_thresh = 0.75

    for head in range(3):
        reg = outputs[head*2]    # (1,4,H,W)
        cls = outputs[head*2+1]  # (1,1,H,W)
        pose = outputs[6+head]   # (1,8,H,W)
        H, W = mapSize[head]
        stride = strides[head]

        reg = reg.reshape(4, H, W)
        cls = cls.reshape(H, W)
        pose = pose.reshape(8, H, W)

        cls_prob = sigmoid(cls)
        idx = np.where(cls_prob > obj_thresh)
        if len(idx[0]) == 0:
            continue
        for h, w in zip(idx[0], idx[1]):
            cx = w + 0.5
            cy = h + 0.5
            # reg: ltrb 距离
            lt = reg[0, h, w]  # left
            tp = reg[1, h, w]  # top
            rt = reg[2, h, w]  # right
            bt = reg[3, h, w]  # bottom
            xmin = (cx - lt) * stride
            ymin = (cy - tp) * stride
            xmax = (cx + rt) * stride
            ymax = (cy + bt) * stride
            box_w = xmax - xmin
            box_h = ymax - ymin
            print(f"[head{head}] cls={cls_prob[h,w]:.3f} box=({xmin:.1f},{ymin:.1f},{xmax:.1f},{ymax:.1f}) w={box_w:.1f} h={box_h:.1f}")
            # 关键点
            kps = []
            for kc in range(4):
                px = (pose[kc*2, h, w] * 2 + (cx - 0.5)) * stride
                py = (pose[kc*2+1, h, w] * 2 + (cy - 0.5)) * stride
                kps.append((px, py))
            print(f"  关键点: {[(round(x,1),round(y,1)) for x,y in kps]}")
            # 关键点组成的四边形尺寸
            kps_arr = np.array(kps)
            kp_w = max(kps_arr[:,0]) - min(kps_arr[:,0])
            kp_h = max(kps_arr[:,1]) - min(kps_arr[:,1])
            print(f"  关键点四边形: w={kp_w:.1f} h={kp_h:.1f}")

    rknn.release()

if __name__ == "__main__":
    main()
