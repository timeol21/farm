#ifndef CAR_PLATE_DETECT_DATATYPE_H_
#define CAR_PLATE_DETECT_DATATYPE_H_

#include <stdio.h>
#include <opencv2/opencv.hpp>
#include "rknn_api.h"

typedef struct
{ 
    rknn_tensor_attr attr;
    void *data;
} rknn_tensor_data_c;                       // custom struct

typedef struct _nn_object_s 
{
    float x;
    float y;
    float w;
    float h;
    float score;
    int class_id;
} nn_object_s;

struct Detection
{
    int class_id{0};
    std::string className{};
    float confidence{0.0};
    cv::Scalar color{};
    cv::Rect box{};
};

typedef struct
{
    float x;
    float y;
    float score;
    int id;
} KeyPoint;

typedef struct
{
    float xmin;
    float ymin;
    float xmax;
    float ymax;
    float score;
    int classId;
    float mask[32];
    std::vector<KeyPoint> keyPoints;
} DetectRect;

typedef struct
{
    std::string plate_name;
    std::string plate_color;
} crnnnet_result;

typedef struct
{
    cv::Rect box{};
    crnnnet_result crnn_result;
}Final_result;

// const std::vector<std::string> plate_color_list = {"黑色", "蓝色", "绿色", "白色", "黄色"};
const std::vector<std::string> plate_color_list = {"", "蓝色", "绿色", "", ""};

const std::string plate_chr[78] = {
    "#","京","沪","津","渝","冀","晋","蒙","辽","吉","黑","苏","浙","皖","闽","赣","鲁","豫","鄂","湘",
    "粤","桂","琼","川","贵","云","藏","陕","甘","青","宁","新","学","警","港","澳","挂","使","领","民","航","危","0","1","2","3","4","5",
    "6","7","8","9","A","B","C","D","E","F","G","H","J","K","L","M","N","P","Q","R","S","T","U","V","W","X","Y","Z","险","品"
};
        
#endif // CAR_PLATE_DETECT_DATATYPE_H_