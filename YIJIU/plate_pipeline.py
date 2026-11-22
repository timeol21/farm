# -*- coding: utf-8 -*-
"""
RK3568 车牌检测+识别 板端程序 (rknn-toolkit-lite2)
用法:
  单次识别:   python3 plate_pipeline.py <图片路径> [--fp]
  监控模式:   python3 plate_pipeline.py --watch [--fp]   (图片放入 input/ 自动识别)
  --fp: 用 fp16 识别模型(更稳, 略慢); 默认 int8(更快)
"""
import os
import sys
import time
import shutil
import math
import numpy as np
import cv2
from rknnlite.api import RKNNLite

BASE = os.path.dirname(os.path.abspath(__file__))
MODEL_DIR = os.path.join(BASE, 'models')
INPUT_DIR = os.path.join(BASE, 'input')
OUTPUT_DIR = os.path.join(BASE, 'output')
DONE_DIR = os.path.join(BASE, 'done')
DET_MODEL = os.path.join(MODEL_DIR, 'detect_rk3568.rknn')

FP_MODE = '--fp' in sys.argv
REC_MODEL = os.path.join(MODEL_DIR, 'plate_rec_color_rk3568_fp.rknn' if FP_MODE
                         else 'plate_rec_color_rk3568.rknn')

BOX_THRESH, NMS_THRESH = 0.3, 0.5
MODEL_SIZE = 384

PLATE_CHARS = (
    ["#"]
    + list("京沪津渝冀晋蒙辽吉黑苏浙皖闽赣鲁豫鄂湘粤桂琼川贵云藏陕甘青宁新")
    + list("学警港澳挂使领民航危")
    + list("0123456789")
    + list("ABCDEFGHJKLMNPQRSTUVWXYZ")
    + list("险品")
)
PLATE_COLORS = ["Black", "Blue", "Green", "White", "Yellow"]
PLATE_COLORS_CN = ["黑色", "蓝色", "绿色", "白色", "黄色"]
CLASS_NAMES = ["single_plate", "double_plate", "car"]


def sigmoid(x):
    return 1.0 / (1.0 + math.exp(-x))


# ---------------- 模型加载 ----------------
def load_models():
    det = RKNNLite()
    if det.load_rknn(DET_MODEL) != 0:
        raise RuntimeError('load detect model failed: ' + DET_MODEL)
    if det.init_runtime() != 0:
        raise RuntimeError('init detect runtime failed')
    rec = RKNNLite()
    if rec.load_rknn(REC_MODEL) != 0:
        raise RuntimeError('load rec model failed: ' + REC_MODEL)
    if rec.init_runtime() != 0:
        raise RuntimeError('init rec runtime failed')
    return det, rec


# ---------------- 检测 ----------------
def letterbox(img, new_shape=MODEL_SIZE, color=(114, 114, 114)):
    h, w = img.shape[:2]
    r = new_shape / max(h, w)
    nh, nw = int(h * r), int(w * r)
    interp = cv2.INTER_AREA if r < 1 else cv2.INTER_LINEAR
    resized = cv2.resize(img, (nw, nh), interpolation=interp)
    dw, dh = new_shape - nw, new_shape - nh
    top, left = dh // 2, dw // 2
    padded = cv2.copyMakeBorder(resized, top, dh - top, left, dw - left,
                                cv2.BORDER_CONSTANT, value=color)
    return padded, r, left, top


def nms(boxes, scores, iou_thr):
    idxs = scores.argsort()[::-1]
    keep = []
    while idxs.size > 0:
        i = idxs[0]
        keep.append(i)
        if idxs.size == 1:
            break
        rest = idxs[1:]
        x1 = np.maximum(boxes[i, 0], boxes[rest, 0])
        y1 = np.maximum(boxes[i, 1], boxes[rest, 1])
        x2 = np.minimum(boxes[i, 2], boxes[rest, 2])
        y2 = np.minimum(boxes[i, 3], boxes[rest, 3])
        inter = np.maximum(0, x2 - x1) * np.maximum(0, y2 - y1)
        a1 = (boxes[i, 2] - boxes[i, 0]) * (boxes[i, 3] - boxes[i, 1])
        a2 = (boxes[rest, 2] - boxes[rest, 0]) * (boxes[rest, 3] - boxes[rest, 1])
        iou = inter / (a1 + a2 - inter + 1e-12)
        idxs = rest[iou <= iou_thr]
    return keep


def decode_det(out, gain, pad_w, pad_h, img_w, img_h):
    data = np.asarray(out[0], dtype=np.float32).reshape(-1, 16)
    obj = 1 / (1 + np.exp(-data[:, 4]))
    cls = 1 / (1 + np.exp(-data[:, 13:16]))
    confs = obj * cls.max(axis=1)
    cls_ids = cls.argmax(axis=1)
    keep_idx = np.where(confs >= BOX_THRESH)[0]

    boxes, scores, cids, lm_all = [], [], [], []
    for i in keep_idx:
        cx, cy, w, h = data[i, :4]
        x1 = max(0, min((cx - w / 2 - pad_w) / gain, img_w))
        y1 = max(0, min((cy - h / 2 - pad_h) / gain, img_h))
        x2 = max(0, min((cx + w / 2 - pad_w) / gain, img_w))
        y2 = max(0, min((cy + h / 2 - pad_h) / gain, img_h))
        lm = []
        for j in range(4):
            lx = max(0, min((data[i, 5 + j * 2] - pad_w) / gain, img_w))
            ly = max(0, min((data[i, 5 + j * 2 + 1] - pad_h) / gain, img_h))
            lm.append((lx, ly))
        boxes.append([x1, y1, x2, y2])
        scores.append(float(confs[i]))
        cids.append(int(cls_ids[i]))
        lm_all.append(np.array(lm, dtype=np.float32))
    if not boxes:
        return []
    keep = nms(np.array(boxes), np.array(scores), NMS_THRESH)
    return [(boxes[i], scores[i], cids[i], lm_all[i]) for i in keep]


# ---------------- 车牌裁剪 ----------------
def order_points(pts):
    s = pts.sum(axis=1)
    d = pts[:, 1] - pts[:, 0]
    rect = np.zeros((4, 2), dtype=np.float32)
    rect[0] = pts[np.argmin(s)]          # 左上
    rect[1] = pts[np.argmin(d)]          # 右上
    rect[2] = pts[np.argmax(s)]          # 右下
    rect[3] = pts[np.argmax(d)]          # 左下
    return rect


def four_point_transform(img, pts):
    rect = order_points(pts)
    (tl, tr, br, bl) = rect
    max_w = int(max(np.linalg.norm(tr - tl), np.linalg.norm(br - bl)))
    max_h = int(max(np.linalg.norm(bl - tl), np.linalg.norm(br - tr)))
    if max_w < 2 or max_h < 2:
        return None
    dst = np.array([[0, 0], [max_w - 1, 0], [max_w - 1, max_h - 1], [0, max_h - 1]],
                   dtype=np.float32)
    M = cv2.getPerspectiveTransform(rect, dst)
    return cv2.warpPerspective(img, M, (max_w, max_h),
                               flags=cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)


def rect_crop(img, box):
    """矩形框裁剪(带边距): 角点不准/大角度时的备选几何"""
    h, w = img.shape[:2]
    x1, y1, x2, y2 = box
    mx = max(1, int((x2 - x1) * 0.05))
    my = max(1, int((y2 - y1) * 0.12))
    x1, y1 = max(0, int(x1 - mx)), max(0, int(y1 - my))
    x2, y2 = min(w, int(x2 + mx)), min(h, int(y2 + my))
    if x2 - x1 < 4 or y2 - y1 < 4:
        return None
    return img[y1:y2, x1:x2]


def add_plate_padding(plate_img):
    pad_x = max(2, int(round(plate_img.shape[1] * 0.08)))
    pad_y = max(2, int(round(plate_img.shape[0] * 0.18)))
    return cv2.copyMakeBorder(plate_img, pad_y, pad_y, pad_x, pad_x, cv2.BORDER_REPLICATE)


def split_double_plate(plate_img):
    h, w = plate_img.shape[:2]
    upper = plate_img[0:int(5.0 / 12 * h), :]
    lower = plate_img[int(1.0 / 3 * h):, :]
    upper = cv2.resize(upper, (lower.shape[1], lower.shape[0]))
    return cv2.vconcat([upper, lower])


# ---------------- 识别 ----------------
def rec_decode(out):
    """与板端 C++ 一致的 CTC 解码"""
    seq = np.asarray(out[0], dtype=np.float32).flatten().reshape(-1, len(PLATE_CHARS))
    e = np.exp(seq - seq.max(axis=1, keepdims=True))
    prob = e / e.sum(axis=1, keepdims=True)
    idxs = prob.argmax(axis=1)
    chars, confs, prev = [], [], -1
    for i, idx in enumerate(idxs):
        if idx != 0 and idx != prev:
            chars.append(PLATE_CHARS[idx])
            confs.append(float(prob[i, idx]))
        prev = idx
    color_id = int(np.asarray(out[1]).flatten().argmax())
    return ''.join(chars), color_id, (float(np.mean(confs)) if confs else 0.0)


def _rec_once(rec_model, crop, cubic):
    inp = cv2.resize(crop, (168, 48),
                     interpolation=cv2.INTER_CUBIC if cubic else cv2.INTER_LINEAR)
    o = rec_model.inference(inputs=[np.expand_dims(inp, 0)], data_format='nhwc')
    return rec_decode(o)


PROVINCE_SET = set("京沪津渝冀晋蒙辽吉黑苏浙皖闽赣鲁豫鄂湘粤桂琼川贵云藏陕甘青宁新")
LETTER_SET = set("ABCDEFGHJKLMNPQRSTUVWXYZ")
ALNUM_SET = set("0123456789") | LETTER_SET


def plate_format_valid(plate):
    """中国车牌格式: 省份简称开头, 第二位字母, 其余为数字/字母, 总长7位或8位(新能源)"""
    L = len(plate)
    if L not in (7, 8):
        return False
    if plate[0] not in PROVINCE_SET:
        return False
    if plate[1] not in LETTER_SET:
        return False
    return all(c in ALNUM_SET for c in plate[2:])


def _cand_key(cand):
    """候选排序: 格式合法 > 长度规范(7/8位) > 置信度高"""
    plate, _color_id, conf = cand
    return (1 if plate_format_valid(plate) else 0,
            1 if len(plate) in (7, 8) else 0,
            conf)


def recognize_plate(rec_model, plate_crop, box=None, img=None):
    """多候选识别: 透视矫正(线性/立方) + 矩形框裁剪, 按格式合法性+置信度择优;
    颜色取透视候选的多数票(矩形框易混入车身像素, 颜色不可靠)"""
    if plate_crop is None or not plate_crop.size:
        return '#', 0, 0.0
    persp_cands, all_cands = [], []
    persp_cands.append(_rec_once(rec_model, plate_crop, cubic=False))
    persp_cands.append(_rec_once(rec_model, plate_crop, cubic=True))
    all_cands.extend(persp_cands)
    if box is not None and img is not None:
        rc = rect_crop(img, box)
        if rc is not None:
            all_cands.append(_rec_once(rec_model, rc, cubic=False))
    best = max(all_cands, key=_cand_key)
    if len(best[0]) < 7:
        padded = add_plate_padding(plate_crop)
        persp_cands.append(_rec_once(rec_model, padded, cubic=False))
        persp_cands.append(_rec_once(rec_model, padded, cubic=True))
        all_cands.extend(persp_cands[2:])
        best = max(all_cands, key=_cand_key)
    # 颜色以"透视+线性插值"候选为准(最贴近训练预处理, 三轮实测颜色全部正确)
    color_id = persp_cands[0][1]
    return best[0], color_id, best[2]


# ---------------- 检测框合并 ----------------
def iou(b1, b2):
    x1, y1 = max(b1[0], b2[0]), max(b1[1], b2[1])
    x2, y2 = min(b1[2], b2[2]), min(b1[3], b2[3])
    inter = max(0, x2 - x1) * max(0, y2 - y1)
    a1 = (b1[2] - b1[0]) * (b1[3] - b1[1])
    a2 = (b2[2] - b2[0]) * (b2[3] - b2[1])
    return inter / (a1 + a2 - inter + 1e-12)


def merge_plates(dets, iou_thr=0.25):
    """同一块牌可能出多个边缘框(NMS 0.5 合并不掉), 按置信度贪心合并"""
    plates = sorted([d for d in dets if d[2] in (0, 1)], key=lambda d: -d[1])
    kept = []
    for d in plates:
        if all(iou(d[0], k[0]) < iou_thr for k in kept):
            kept.append(d)
    cars = [d for d in dets if d[2] == 2]
    return kept + cars


# ---------------- 单图处理 ----------------
def process_image(det_model, rec_model, img_path):
    img = cv2.imread(img_path)
    if img is None:
        return None, '无法读取图片: ' + img_path
    ih, iw = img.shape[:2]
    lb, gain, pad_w, pad_h = letterbox(img)
    lb_rgb = cv2.cvtColor(lb, cv2.COLOR_BGR2RGB)
    out = det_model.inference(inputs=[np.expand_dims(lb_rgb, 0)], data_format='nhwc')
    dets = merge_plates(decode_det(out, gain, pad_w, pad_h, iw, ih))

    vis = img.copy()
    lines = []
    plates = [d for d in dets if d[2] in (0, 1)]
    plates.sort(key=lambda d: -d[1])
    for n, (box, score, cid, lm) in enumerate(plates, 1):
        crop = four_point_transform(img, lm)
        if cid == 1 and crop is not None:
            crop = split_double_plate(crop)
        plate, color_id, conf = recognize_plate(rec_model, crop, box, img)
        if crop is not None and crop.size:
            stem0 = os.path.splitext(os.path.basename(img_path))[0]
            cv2.imwrite(os.path.join(OUTPUT_DIR, stem0 + '_plate%d.jpg' % n), crop)
        line = '车牌%d: %s | 颜色: %s | 置信度: %.3f | 框: (%d,%d,%d,%d)' % (
            n, plate, PLATE_COLORS_CN[color_id], conf,
            box[0], box[1], box[2], box[3])
        print(line, flush=True)
        lines.append(line)
        color = (0, 255, 0) if cid == 0 else (0, 255, 255)
        cv2.rectangle(vis, (int(box[0]), int(box[1])), (int(box[2]), int(box[3])), color, 2)
    if not plates:
        line = '未检出车牌 (检出目标总数: %d)' % len(dets)
        print(line, flush=True)
        lines.append(line)
        for box, score, cid, lm in dets:
            cv2.rectangle(vis, (int(box[0]), int(box[1])), (int(box[2]), int(box[3])), (255, 0, 0), 2)
    return vis, '\n'.join(lines)


# ---------------- 监控模式 ----------------
IMG_EXTS = ('.jpg', '.jpeg', '.png', '.bmp')


def stable_size(path, wait=1.0):
    s1 = os.path.getsize(path)
    time.sleep(wait)
    return s1 == os.path.getsize(path)


def watch_loop():
    os.makedirs(INPUT_DIR, exist_ok=True)
    os.makedirs(OUTPUT_DIR, exist_ok=True)
    os.makedirs(DONE_DIR, exist_ok=True)
    print('监控模式启动(rec=%s): 把图片放入 %s , 结果出现在 %s' % (
        'fp16' if FP_MODE else 'int8', INPUT_DIR, OUTPUT_DIR), flush=True)
    det, rec = load_models()
    print('模型加载完成, 开始监控...', flush=True)
    while True:
        try:
            for name in sorted(os.listdir(INPUT_DIR)):
                path = os.path.join(INPUT_DIR, name)
                if not os.path.isfile(path) or not name.lower().endswith(IMG_EXTS):
                    continue
                if not stable_size(path):
                    continue  # 文件还在传输中, 下轮再处理
                stem = os.path.splitext(name)[0]
                print('---- 处理: %s (%s) ----' % (name, time.strftime('%H:%M:%S')), flush=True)
                try:
                    vis, text = process_image(det, rec, path)
                    if vis is not None:
                        cv2.imwrite(os.path.join(OUTPUT_DIR, stem + '_result.jpg'), vis)
                    with open(os.path.join(OUTPUT_DIR, stem + '.txt'), 'w', encoding='utf-8') as f:
                        f.write(text + '\n')
                    shutil.move(path, os.path.join(DONE_DIR, name))
                except Exception as e:
                    print('处理出错 %s: %s' % (name, e), flush=True)
                    try:
                        shutil.move(path, os.path.join(DONE_DIR, 'error_' + name))
                    except Exception:
                        pass
        except Exception as e:
            print('监控循环异常: %s' % e, flush=True)
        time.sleep(1.0)


def resolve_image_path(arg_path):
    """手动模式: 当前目录找不到时, 自动到 input/ 和 done/ 里找"""
    if os.path.exists(arg_path):
        return arg_path
    base = os.path.basename(arg_path)
    for d in (INPUT_DIR, DONE_DIR):
        alt = os.path.join(d, base)
        if os.path.exists(alt):
            print('(提示: 图片不在当前目录, 已自动使用 %s)' % alt, flush=True)
            return alt
    return None


def main():
    args = [a for a in sys.argv[1:] if a != '--fp']
    if len(args) > 0 and args[0] == '--watch':
        watch_loop()
        return
    if len(args) > 0:
        path = resolve_image_path(args[0])
        if path is None:
            print('找不到图片: %s' % args[0])
            print('(若之前放进过 input/, 原图已被移到 done/ 目录, 请用 done/ 里的路径)')
            return
        det, rec = load_models()
        t0 = time.time()
        vis, text = process_image(det, rec, path)
        dt = time.time() - t0
        if vis is not None:
            stem = os.path.splitext(os.path.basename(path))[0]
            out_path = os.path.join(BASE, stem + '_result.jpg')
            cv2.imwrite(out_path, vis)
            print('结果图: %s' % out_path, flush=True)
        print('总耗时: %.2f 秒' % dt, flush=True)
    else:
        print(__doc__)


if __name__ == '__main__':
    main()
