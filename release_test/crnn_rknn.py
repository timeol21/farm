import cv2
import numpy as np
from rknnlite.api import RKNNLite

rknn_model = "./weights/plate_recognition_color_test3.rknn"
img_path = "./ori_1.jpg"


plate_chr = ["#","京","沪","津","渝","冀","晋","蒙","辽","吉","黑","苏","浙","皖","闽","赣","鲁","豫","鄂","湘","粤","桂","琼","川","贵","云","藏","陕","甘","青","宁",
"新","学","警","港","澳","挂","使","领","民","航","危","0","1","2","3","4","5","6","7","8","9","A","B","C","D","E","F","G","H","J","K","L","M","N","P","Q","R","S","T","U","V","W","X","Y","Z","险","品"]

plate_color_list = ["黑色", "蓝色", "绿色", "白色", "黄色"]

def process_plate_text(output):
    """
    处理车牌字符识别结果
    :param output: CRNN模型的输出，形状为(1, 21, 78)
    :return: 识别出的车牌字符串
    """
    # 移除batch维度
    output = output[0]  # 形状变为(21, 78)
    
    # 获取每个时间步的最大概率索引
    max_index = np.argmax(output, axis=1)
    
    # 解码车牌
    plate_text = []
    prev_char = None
    for idx in max_index:
        char = plate_chr[idx]
        # 跳过空白字符和重复字符
        if char != '#' and char != prev_char:
            plate_text.append(char)
        prev_char = char
    
    return ''.join(plate_text)

def process_plate_color(output):
    """
    处理车牌颜色分类结果
    :param output: 颜色分类输出，形状为(1, 5)
    :return: 识别出的颜色字符串
    """
    # 获取概率最大的颜色索引
    color_idx = np.argmax(output[0])
    return plate_color_list[color_idx]

def postprocess(rknn_outputs):
    """
    完整的后处理流程
    :param rknn_outputs: RKNN模型的输出列表
    :return: (车牌文本, 车牌颜色)
    """
    # 假设rknn_outputs[0]是车牌字符输出(1,21,78)，rknn_outputs[1]是颜色输出(1,5)
    plate_text_output = rknn_outputs[0]
    plate_color_output = rknn_outputs[1]
    
    # 处理车牌文本
    plate_text = process_plate_text(plate_text_output)
    
    # 处理车牌颜色
    plate_color = process_plate_color(plate_color_output)
    
    return plate_text, plate_color

if __name__ == "__main__":
    rknn_lite = RKNNLite()

    # Load RKNN model
    print('--> Load RKNN model')
    ret = rknn_lite.load_rknn(rknn_model)
    if ret != 0:
        print('Load RKNN model failed')
        exit(ret)
    print('done')

    ori_img = cv2.imread(img_path)
    
    img = cv2.resize(ori_img, (168, 48))
    img = img.astype(np.float32)
    # img = (img / 255 - mean_value) / std_value
    # img  = img / 255
    # img = img.transpose(2, 0, 1) # hwc to chw
    img = img.reshape(1, *img.shape)    # 扩维 (1, 3, 48, 68)

    # Init runtime environment
    print('--> Init runtime environment')
    ret = rknn_lite.init_runtime()
    if ret != 0:
        print('Init runtime environment failed')
        exit(ret)
    print('done')

    # Inference
    print('--> Running model')
    outputs = rknn_lite.inference(inputs=[img])

    plate_text, plate_color = postprocess(outputs)
    print(f"车牌：{plate_text}")
    print(f"颜色：{plate_color}")
