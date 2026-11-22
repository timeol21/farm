# -*- coding: utf-8 -*-
"""
plate_pipeline_v2.py — 三识别模型融合版（原版 plate_pipeline.py 保持不动）
检测: models/detect_rk3568.rknn (原版, 384x384 RGB, 输出角点)
识别候选:
  R1 models/plate_rec_color_rk3568.rknn      原版车牌识别 (48x168 BGR int8, 含颜色)
  R2 models_new/ppocrv4_ft_rk3568.rknn       微调 PP-OCRv4 (48x320 BGR float /255)
  R3 models_new/lprnet_ft_rk3568.rknn        LPRNet 微调 (94x24 RGB float (x/255-0.5)/0.5)
融合: 候选池(格式合法性 > 长度 > 置信度), 颜色取 R1
用法: python3 plate_pipeline_v2.py <图片> | --watch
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
NEWMODEL_DIR = os.path.join(BASE, 'models_new')
INPUT_DIR = os.path.join(BASE, 'input')
OUTPUT_DIR = os.path.join(BASE, 'output')
DONE_DIR = os.path.join(BASE, 'done')
DET_MODEL = os.path.join(MODEL_DIR, 'detect_rk3568.rknn')
R1_MODEL = os.path.join(MODEL_DIR, 'plate_rec_color_rk3568.rknn')
R2_MODEL = os.path.join(NEWMODEL_DIR, 'ppocrv4_ft_rk3568.rknn')
R3_MODEL = os.path.join(NEWMODEL_DIR, 'lprnet_ft_rk3568.rknn')
USE_DETECT2 = '--detect2' in sys.argv
DET2_MODEL = os.path.join(NEWMODEL_DIR, 'detect_v2_fp_rk3568.rknn')
PP_DICT = os.path.join(NEWMODEL_DIR, 'ppocr_keys_v1.txt')
LPR_CHARSET = os.path.join(NEWMODEL_DIR, 'charset.txt')

BOX_THRESH, NMS_THRESH = 0.3, 0.5

# ---- 原版车牌识别字符表 (idx0=blank) ----
PLATE_CHARS = (
    ["#"]
    + list("京沪津渝冀晋蒙辽吉黑苏浙皖闽赣鲁豫鄂湘粤桂琼川贵云藏陕甘青宁新")
    + list("学警港澳挂使领民航危")
    + list("0123456789")
    + list("ABCDEFGHJKLMNPQRSTUVWXYZ")
    + list("险品")
)
PLATE_COLORS_CN = ["黑色", "蓝色", "绿色", "白色", "黄色"]
CLASS_NAMES = ["single_plate", "double_plate", "car"]

# ---- PP-OCR 字典: idx0=blank, 1..6623=字典, 最后=空格 ----
with open(PP_DICT, 'r', encoding='utf-8') as f:
    PP_CHARS = ['<blank>'] + [line.rstrip('\n') for line in f.readlines()] + [' ']

# ---- LPRNet 字符表: idx0=blank, 1..74=charset ----
with open(LPR_CHARSET, 'r', encoding='utf-8') as f:
    LPR_CHARS = ['<blank>'] + [line.rstrip('\n') for line in f.readlines()]

PROVINCE_SET = set("京沪津渝冀晋蒙辽吉黑苏浙皖闽赣鲁豫鄂湘粤桂琼川贵云藏陕甘青宁新")
LETTER_SET = set("ABCDEFGHJKLMNPQRSTUVWXYZ")
ALNUM_SET = set("0123456789") | LETTER_SET


def plate_format_valid(plate):
    L = len(plate)
    if L not in (7, 8):
        return False
    if plate[0] not in PROVINCE_SET:
        return False
    if plate[1] not in LETTER_SET:
        return False
    return all(c in ALNUM_SET for c in plate[2:])


def sigmoid(x):
    return 1.0 / (1.0 + math.exp(-x))


# ---------------- 检测 (与原版一致) ----------------
def letterbox(img, new_shape=384, color=(114, 114, 114)):
    h, w = img.shape[:2]
    r = new_shape / max(h, w)
    nh, nw = int(h * r), int(w * r)
    resized = cv2.resize(img, (nw, nh), interpolation=cv2.INTER_AREA if r < 1 else cv2.INTER_LINEAR)
    dw, dh = new_shape - nw, new_shape - nh
    top, left = dh // 2, dw // 2
    return (cv2.copyMakeBorder(resized, top, dh - top, left, dw - left, cv2.BORDER_CONSTANT, value=color),
            r, left, top)


def nms(boxes, scores, iou_thr):
    idxs = scores.argsort()[::-1]
    keep = []
    while idxs.size > 0:
        i = idxs[0]
        keep.append(i)
        if idxs.size == 1:
            break
        rest = idxs[1:]
        x1 = np.maximum(boxes[i, 0], boxes[rest, 0]); y1 = np.maximum(boxes[i, 1], boxes[rest, 1])
        x2 = np.minimum(boxes[i, 2], boxes[rest, 2]); y2 = np.minimum(boxes[i, 3], boxes[rest, 3])
        inter = np.maximum(0, x2 - x1) * np.maximum(0, y2 - y1)
        a1 = (boxes[i, 2] - boxes[i, 0]) * (boxes[i, 3] - boxes[i, 1])
        a2 = (boxes[rest, 2] - boxes[rest, 0]) * (boxes[rest, 3] - boxes[rest, 1])
        idxs = rest[inter / (a1 + a2 - inter + 1e-12) <= iou_thr]
    return keep


def decode_det(out, gain, pad_w, pad_h, img_w, img_h):
    data = np.asarray(out[0], dtype=np.float32).reshape(-1, 16)
    n_cls = data.shape[1] - 13  # 16维=3类(旧,logit需sigmoid), 15维=2类(新,已是概率)
    if n_cls == 2:
        obj = data[:, 4].clip(0, 1)          # 新导出: obj/cls 已解码为概率
        cls = data[:, 13:13 + n_cls].clip(0, 1)
    else:
        obj = 1 / (1 + np.exp(-data[:, 4]))  # 旧导出: logit
        cls = 1 / (1 + np.exp(-data[:, 13:13 + n_cls]))
    confs = obj * cls.max(axis=1)
    cls_ids = cls.argmax(axis=1)
    keep_idx = np.where(confs >= BOX_THRESH)[0]
    boxes, scores, cids, lm_all = [], [], [], []
    for i in keep_idx:
        cx, cy, w, h = data[i, :4]
        x1 = max(0, min((cx - w / 2 - pad_w) / gain, img_w)); y1 = max(0, min((cy - h / 2 - pad_h) / gain, img_h))
        x2 = max(0, min((cx + w / 2 - pad_w) / gain, img_w)); y2 = max(0, min((cy + h / 2 - pad_h) / gain, img_h))
        lm = [(max(0, min((data[i, 5 + j * 2] - pad_w) / gain, img_w)),
               max(0, min((data[i, 5 + j * 2 + 1] - pad_h) / gain, img_h))) for j in range(4)]
        lma = np.array(lm, dtype=np.float32)
        # 用关键点外接框替代模型 box 输出(新模型 box h 异常, 关键点精准)
        bx = [float(lma[:, 0].min()), float(lma[:, 1].min()),
              float(lma[:, 0].max()), float(lma[:, 1].max())]
        boxes.append(bx); scores.append(float(confs[i])); cids.append(int(cls_ids[i]))
        lm_all.append(lma)
    if not boxes:
        return []
    return [(boxes[i], scores[i], cids[i], lm_all[i]) for i in nms(np.array(boxes), np.array(scores), NMS_THRESH)]


def iou(b1, b2):
    x1, y1 = max(b1[0], b2[0]), max(b1[1], b2[1])
    x2, y2 = min(b1[2], b2[2]), min(b1[3], b2[3])
    inter = max(0, x2 - x1) * max(0, y2 - y1)
    a1 = (b1[2] - b1[0]) * (b1[3] - b1[1]); a2 = (b2[2] - b2[0]) * (b2[3] - b2[1])
    return inter / (a1 + a2 - inter + 1e-12)


def merge_plates(dets, iou_thr=0.25):
    plates = sorted([d for d in dets if d[2] in (0, 1)], key=lambda d: -d[1])
    kept = []
    for d in plates:
        if all(iou(d[0], k[0]) < iou_thr for k in kept):
            kept.append(d)
    return kept


def order_points(pts):
    s = pts.sum(axis=1); d = pts[:, 1] - pts[:, 0]
    rect = np.zeros((4, 2), dtype=np.float32)
    rect[0] = pts[np.argmin(s)]; rect[1] = pts[np.argmin(d)]
    rect[2] = pts[np.argmax(s)]; rect[3] = pts[np.argmax(d)]
    return rect


def four_point_transform(img, pts):
    rect = order_points(pts)
    tl, tr, br, bl = rect
    max_w = int(max(np.linalg.norm(tr - tl), np.linalg.norm(br - bl)))
    max_h = int(max(np.linalg.norm(bl - tl), np.linalg.norm(br - tr)))
    if max_w < 2 or max_h < 2:
        return None
    dst = np.array([[0, 0], [max_w - 1, 0], [max_w - 1, max_h - 1], [0, max_h - 1]], dtype=np.float32)
    return cv2.warpPerspective(img, cv2.getPerspectiveTransform(rect, dst), (max_w, max_h),
                               flags=cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)


def add_plate_padding(plate_img):
    pad_x = max(2, int(round(plate_img.shape[1] * 0.08)))
    pad_y = max(2, int(round(plate_img.shape[0] * 0.18)))
    return cv2.copyMakeBorder(plate_img, pad_y, pad_y, pad_x, pad_x, cv2.BORDER_REPLICATE)


def split_double_plate(plate_img):
    if plate_img is None or plate_img.size == 0 or plate_img.shape[0] < 6 or plate_img.shape[1] < 6:
        return plate_img
    h, w = plate_img.shape[:2]
    upper = plate_img[0:int(5.0 / 12 * h), :]
    lower = plate_img[int(1.0 / 3 * h):, :]
    return cv2.vconcat([cv2.resize(upper, (lower.shape[1], lower.shape[0])), lower])


# ---------------- 三个识别模型 ----------------
def rec1_decode(out):
    """原版车牌识别: 48x168 BGR int8 -> (plate, color_id, conf)"""
    seq = np.asarray(out[0], dtype=np.float32).flatten().reshape(-1, len(PLATE_CHARS))
    e = np.exp(seq - seq.max(axis=1, keepdims=True)); prob = e / e.sum(axis=1, keepdims=True)
    idxs = prob.argmax(axis=1)
    chars, confs, prev = [], [], -1
    for i, idx in enumerate(idxs):
        if idx != 0 and idx != prev:
            chars.append(PLATE_CHARS[idx]); confs.append(float(prob[i, idx]))
        prev = idx
    color_id = int(np.asarray(out[1]).flatten().argmax())
    return ''.join(chars), color_id, (float(np.mean(confs)) if confs else 0.0)


def _rec1_once(rk, crop, cubic):
    inp = cv2.resize(crop, (168, 48), interpolation=cv2.INTER_CUBIC if cubic else cv2.INTER_LINEAR)
    o = rk.inference(inputs=[np.expand_dims(inp, 0)], data_format='nhwc')
    return rec1_decode(o)


def rec1_multi(rk, crop):
    """原版模型多候选(与原版一致): 线性/立方 + 加边重试"""
    cands = [_rec1_once(rk, crop, False), _rec1_once(rk, crop, True)]
    best = max(cands, key=lambda c: len(c[0]))
    if len(best[0]) < 7:
        p = add_plate_padding(crop)
        cands += [_rec1_once(rk, p, False), _rec1_once(rk, p, True)]
    return cands


def rec2_ppocr(rk, crop):
    """微调 PP-OCR: 48x320 等比+补边, BGR, /255 float"""
    h, w = crop.shape[:2]
    nw = min(320, max(8, int(round(48 * w / h))))
    im = cv2.resize(crop, (nw, 48))
    x = np.pad(im.astype(np.float32) / 255.0, ((0, 0), (0, 320 - nw), (0, 0)))
    x = x.transpose(2, 0, 1)[None]
    o = rk.inference(inputs=[np.ascontiguousarray(x.transpose(0, 2, 3, 1))], data_format='nhwc')
    seq = np.asarray(o[0], dtype=np.float32)
    if seq.ndim == 3:
        seq = seq.reshape(-1, seq.shape[-1])
    else:
        seq = seq.flatten().reshape(-1, len(PP_CHARS))
    e = np.exp(seq - seq.max(axis=1, keepdims=True)); prob = e / e.sum(axis=1, keepdims=True)
    idxs = prob.argmax(axis=1)
    chars, confs, prev = [], [], -1
    for i, idx in enumerate(idxs):
        if idx != 0 and idx != prev and PP_CHARS[idx] != '<blank>':
            chars.append(PP_CHARS[idx]); confs.append(float(prob[i, idx]))
        prev = idx
    plate = ''.join(c for c in chars if c != ' ')
    return plate, (float(np.mean(confs)) if confs else 0.0)


def rec3_lprnet(rk, crop):
    """LPRNet: 94x24 RGB, (x/255-0.5)/0.5 float"""
    rgb = cv2.cvtColor(crop, cv2.COLOR_BGR2RGB)
    inp = cv2.resize(rgb, (94, 24)).astype(np.float32)
    inp = (inp / 255.0 - 0.5) / 0.5
    x = inp.transpose(2, 0, 1)[None]
    o = rk.inference(inputs=[np.ascontiguousarray(x.transpose(0, 2, 3, 1))], data_format='nhwc')
    seq = np.asarray(o[0], dtype=np.float32).reshape(-1, len(LPR_CHARS))
    e = np.exp(seq - seq.max(axis=1, keepdims=True)); prob = e / e.sum(axis=1, keepdims=True)
    idxs = prob.argmax(axis=1)
    chars, confs, prev = [], [], -1
    for i, idx in enumerate(idxs):
        if idx != 0 and idx != prev and LPR_CHARS[idx] != '<blank>':
            chars.append(LPR_CHARS[idx]); confs.append(float(prob[i, idx]))
        prev = idx
    return ''.join(chars), (float(np.mean(confs)) if confs else 0.0)


def _cand_key(c):
    return (1 if plate_format_valid(c[0]) else 0, 1 if len(c[0]) in (7, 8) else 0, c[2])


def recognize_fusion(r1, r2, r3, crop):
    """三模型融合: 返回 (plate, color_id, conf, n_candidates)"""
    cands = []
    r1c = rec1_multi(r1, crop)
    cands += r1c
    try:
        p, c = rec2_ppocr(r2, crop)
        if p:
            cands.append((p, 1, c))
    except Exception as e:
        print('  R2 error:', e, flush=True)
    try:
        p, c = rec3_lprnet(r3, crop)
        if p:
            cands.append((p, 1, c))
        if len(p) < 7:
            p2, c2 = rec3_lprnet(r3, add_plate_padding(crop))
            if p2:
                cands.append((p2, 1, c2))
    except Exception as e:
        print('  R3 error:', e, flush=True)
    best = max(cands, key=_cand_key) if cands else ('', 0, 0.0)
    if os.environ.get('PP_DEBUG'):
        for c in cands:
            print('  cand key=%s val=%s' % (_cand_key(c), str(c)[:70]), flush=True)
    color_id = r1c[0][1] if r1c else 1
    return best[0], color_id, best[2], len(cands)


# ---------------- 模型加载 ----------------
def load_models():
    det_model = DET2_MODEL if USE_DETECT2 else DET_MODEL
    det = RKNNLite(); det.load_rknn(det_model); det.init_runtime()
    r1 = RKNNLite(); r1.load_rknn(R1_MODEL); r1.init_runtime()
    r2 = RKNNLite(); r2.load_rknn(R2_MODEL); r2.init_runtime()
    r3 = RKNNLite(); r3.load_rknn(R3_MODEL); r3.init_runtime()
    return det, r1, r2, r3


# ---------------- 单图处理 ----------------
def process_image(det, r1, r2, r3, img_path):
    img = cv2.imread(img_path)
    if img is None:
        return None, '无法读取图片: ' + img_path
    ih, iw = img.shape[:2]
    lb, gain, pw, ph = letterbox(img)
    lb_rgb = cv2.cvtColor(lb, cv2.COLOR_BGR2RGB)
    out = det.inference(inputs=[np.expand_dims(lb_rgb, 0)], data_format='nhwc')
    dets = merge_plates(decode_det(out, gain, pw, ph, iw, ih))
    vis = img.copy()
    lines = []
    plates = sorted([d for d in dets if d[2] in (0, 1)], key=lambda d: -d[1])
    for n, (box, score, cid, lm) in enumerate(plates, 1):
        crop = four_point_transform(img, lm)
        if cid == 1 and crop is not None:
            crop = split_double_plate(crop)
        if crop is None or crop.size == 0:
            continue
        plate, color_id, conf, nc = recognize_fusion(r1, r2, r3, crop)
        line = '车牌%d: %s | 颜色: %s | 置信度: %.3f | 候选数: %d | 框: (%d,%d,%d,%d)' % (
            n, plate, PLATE_COLORS_CN[color_id], conf, nc, box[0], box[1], box[2], box[3])
        print(line, flush=True)
        lines.append(line)
        color = (0, 255, 0) if cid == 0 else (0, 255, 255)
        cv2.rectangle(vis, (int(box[0]), int(box[1])), (int(box[2]), int(box[3])), color, 2)
    if not plates:
        line = '未检出车牌 (目标总数 %d)' % len(dets)
        lines.append(line); print(line, flush=True)
    return vis, '\n'.join(lines)


# ---------------- 监控模式 ----------------
IMG_EXTS = ('.jpg', '.jpeg', '.png', '.bmp')


def stable_size(path, wait=1.0):
    s1 = os.path.getsize(path)
    time.sleep(wait)
    return s1 == os.path.getsize(path)


def watch_loop():
    for d in (INPUT_DIR, OUTPUT_DIR, DONE_DIR):
        os.makedirs(d, exist_ok=True)
    print('v2 融合版监控启动: input/ 放图 → output/ 出结果', flush=True)
    det, r1, r2, r3 = load_models()
    print('4 模型加载完成(检测+原版识别+LPRNet), 开始监控...', flush=True)
    while True:
        try:
            for name in sorted(os.listdir(INPUT_DIR)):
                path = os.path.join(INPUT_DIR, name)
                if not os.path.isfile(path) or not name.lower().endswith(IMG_EXTS):
                    continue
                if not stable_size(path):
                    continue
                stem = os.path.splitext(name)[0]
                print('---- v2 处理: %s (%s) ----' % (name, time.strftime('%H:%M:%S')), flush=True)
                try:
                    vis, text = process_image(det, r1, r2, r3, path)
                    if vis is not None:
                        cv2.imwrite(os.path.join(OUTPUT_DIR, stem + '_result.jpg'), vis)
                    with open(os.path.join(OUTPUT_DIR, stem + '.txt'), 'w', encoding='utf-8') as f:
                        f.write(text + '\n')
                    shutil.move(path, os.path.join(DONE_DIR, name))
                except Exception as e:
                    print('处理出错 %s: %s' % (name, e), flush=True)
        except Exception as e:
            print('监控循环异常: %s' % e, flush=True)
        time.sleep(1.0)


def resolve_image_path(arg_path):
    if os.path.exists(arg_path):
        return arg_path
    base = os.path.basename(arg_path)
    for d in (INPUT_DIR, DONE_DIR):
        alt = os.path.join(d, base)
        if os.path.exists(alt):
            print('(图片在 %s, 自动使用)' % alt, flush=True)
            return alt
    return None


def main():
    args = [a for a in sys.argv[1:] if a != '--detect2']
    if args and args[0] == '--watch':
        watch_loop()
        return
    if args:
        path = resolve_image_path(args[0])
        if path is None:
            print('找不到图片: %s (input/ done/ 都找过)' % args[0])
            return
        det, r1, r2, r3 = load_models()
        t0 = time.time()
        vis, text = process_image(det, r1, r2, r3, path)
        print('总耗时: %.2f 秒' % (time.time() - t0), flush=True)
        if vis is not None:
            stem = os.path.splitext(os.path.basename(path))[0]
            out = os.path.join(BASE, 'v2_' + stem + '_result.jpg')
            cv2.imwrite(out, vis)
            print('结果图:', out, flush=True)
    else:
        print(__doc__)


if __name__ == '__main__':
    main()
