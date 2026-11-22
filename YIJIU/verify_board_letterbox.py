# -*- coding: utf-8 -*-
"""完全复刻 C++ 发布版逻辑，验证检测框 + 关键点坐标是否正确"""
import numpy as np
import cv2
from rknnlite.api import RKNNLite

MODEL = "/home/ztl/program/YIJIU/models_new/license_only_int.rknn"
IMG = "/home/ztl/program/YIJIU/single_blue.jpg"

input_w = 640
input_h = 640
headNum = 3
strides = [8, 16, 32]
mapSize = [(80, 80), (40, 40), (20, 20)]
keypoint_num = 4
objectThreshold = 0.75

def sigmoid(x):
    return 1.0 / (1.0 + np.exp(-x))

def letterbox(img, wh_ratio=1.0):
    h, w = img.shape[:2]
    if w / h > wh_ratio:
        hor = False
        lb_w = w
        lb_h = int(w / wh_ratio)
        pad = (lb_h - h) / 2.0
        pad_hor, pad_ver = 0, pad
    else:
        hor = True
        lb_h = h
        lb_w = int(h * wh_ratio)
        pad = (lb_w - w) / 2.0
        pad_hor, pad_ver = pad, 0
    top = int(pad_ver)
    bottom = int(pad_ver + 0.5)
    left = int(pad_hor)
    right = int(pad_hor + 0.5)
    img_lb = cv2.copyMakeBorder(img, top, bottom, left, right, cv2.BORDER_CONSTANT, value=(0, 0, 0))
    return img_lb, hor, pad

def main():
    rknn = RKNNLite()
    rknn.load_rknn(MODEL)
    rknn.init_runtime()

    img = cv2.imread(IMG)
    print("原图:", img.shape[1], "x", img.shape[0])

    # C++ 预处理: letterbox + BGR2RGB + resize 640
    img_lb, hor, pad = letterbox(img)
    print("letterbox后:", img_lb.shape[1], "x", img_lb.shape[0], " hor=", hor, " pad=", pad)
    img_rgb = cv2.cvtColor(img_lb, cv2.COLOR_BGR2RGB)
    img640 = cv2.resize(img_rgb, (640, 640))
    inp = np.expand_dims(img640, 0).astype(np.uint8)

    outputs = rknn.inference(inputs=[inp])
    print("=== 输出形状 ===")
    for i, o in enumerate(outputs):
        print("output[%d] shape=" % i, o.shape)

    for head in range(headNum):
        reg = np.asarray(outputs[head * 2]).reshape(4, -1).reshape(4, mapSize[head][0], mapSize[head][1])
        cls = np.asarray(outputs[head * 2 + 1]).reshape(mapSize[head][0], mapSize[head][1])
        pose = np.asarray(outputs[6 + head]).reshape(8, mapSize[head][0], mapSize[head][1])
        H, W = mapSize[head]
        stride = strides[head]

        cls_prob = sigmoid(cls)
        idx = np.where(cls_prob > objectThreshold)
        if len(idx[0]) == 0:
            continue
        for h, w in zip(idx[0], idx[1]):
            cx = w + 0.5
            cy = h + 0.5
            lt = reg[0, h, w]; tp = reg[1, h, w]; rt = reg[2, h, w]; bt = reg[3, h, w]
            xmin = (cx - lt) * stride
            ymin = (cy - tp) * stride
            xmax = (cx + rt) * stride
            ymax = (cy + bt) * stride
            print("[head%d] cls=%.3f box=(%.1f,%.1f,%.1f,%.1f) w=%.1f h=%.1f" % (
                head, cls_prob[h, w], xmin, ymin, xmax, ymax, xmax - xmin, ymax - ymin))
            kps = []
            for kc in range(keypoint_num):
                px = (pose[kc * 2, h, w] * 2 + (cx - 0.5)) * stride
                py = (pose[kc * 2 + 1, h, w] * 2 + (cy - 0.5)) * stride
                kps.append((px, py))
            kps = np.array(kps)
            print("  关键点(640尺度):", [(round(x, 1), round(y, 1)) for x, y in kps])
            print("  关键点四边形: w=%.1f h=%.1f" % (kps[:, 0].max() - kps[:, 0].min(), kps[:, 1].max() - kps[:, 1].min()))

            # 映射回原图（复刻 C++: 先归一化再乘 letterbox 尺寸，再减 pad）
            print("  --- 映射回原图 ---")
            kp_orig = []
            for kc in range(keypoint_num):
                px = (pose[kc * 2, h, w] * 2 + (cx - 0.5)) * stride / input_w
                py = (pose[kc * 2 + 1, h, w] * 2 + (cy - 0.5)) * stride / input_h
                # * letterbox 尺寸
                px *= img_lb.shape[1]
                py *= img_lb.shape[0]
                # - pad
                if hor:
                    px -= pad
                else:
                    py -= pad
                kp_orig.append((px, py))
            kp_orig = np.array(kp_orig)
            print("  关键点(原图):", [(round(x, 1), round(y, 1)) for x, y in kp_orig])
            print("  关键点四边形(原图): w=%.1f h=%.1f" % (
                kp_orig[:, 0].max() - kp_orig[:, 0].min(), kp_orig[:, 1].max() - kp_orig[:, 1].min()))

    rknn.release()

if __name__ == "__main__":
    main()
