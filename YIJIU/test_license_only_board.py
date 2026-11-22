# -*- coding: utf-8 -*-
"""板端测试 license_only_int.rknn：验证 9 输出 NPU 推理是否正常"""
import numpy as np
import cv2
from rknnlite.api import RKNNLite

MODEL = "/home/ztl/program/YIJIU/models_new/license_only_int.rknn"
IMG = "/home/ztl/program/YIJIU/single_blue.jpg"

def sigmoid(x):
    return 1.0 / (1.0 + np.exp(-x))

def main():
    rknn = RKNNLite()
    ret = rknn.load_rknn(MODEL)
    print("load_rknn ret =", ret)
    ret = rknn.init_runtime()
    print("init_runtime ret =", ret)

    # 查输入输出属性
    img = cv2.imread(IMG)
    h0, w0 = img.shape[:2]
    # letterbox 到 640x640
    img = cv2.resize(img, (640, 640), interpolation=cv2.INTER_LINEAR)
    img_rgb = cv2.cvtColor(img, cv2.COLOR_BGR2RGB)
    inp = np.expand_dims(img_rgb, 0).astype(np.uint8)
    print("input shape:", inp.shape, inp.dtype)

    outputs = rknn.inference(inputs=[inp])
    print("输出数量:", len(outputs))
    for i, o in enumerate(outputs):
        print(f"  output[{i}] shape={o.shape} dtype={o.dtype} min={o.min():.3f} max={o.max():.3f}")

    # 反量化：output 是 int8，需要 scale/zp（rknnlite 返回的可能已是 float 或 int8）
    # 检查 reg (output0) 和 cls (output1) 的数值是否合理
    reg0 = outputs[0]
    cls0 = outputs[1]
    pose0 = outputs[6]
    print("--- 数值合理性检查 ---")
    print("reg0 shape", reg0.shape, "范围", reg0.min(), reg0.max())
    print("cls0 shape", cls0.shape, "范围", cls0.min(), cls0.max())
    print("pose0 shape", pose0.shape, "范围", pose0.min(), pose0.max())

    # 如果是 int8，打印前几个值
    if reg0.dtype == np.int8:
        print("reg0 是 int8，前12个值:", reg0.flatten()[:12])
        print("cls0 是 int8，前8个值:", cls0.flatten()[:8])
    else:
        # float 输出，找 cls 最大值位置
        flat_cls = cls0.flatten()
        top_idx = np.argsort(flat_cls)[-10:][::-1]
        print("cls0 top10 值:", [(int(i), float(flat_cls[i])) for i in top_idx])

    rknn.release()
    print("TEST_DONE")

if __name__ == "__main__":
    main()
