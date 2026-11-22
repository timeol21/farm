#ifndef CAR_PLATE_DETECT_PREPROCESS_H
#define CAR_PLATE_DETECT_PREPROCESS_H

#include <opencv2/opencv.hpp>
#include "utils/datatype.h"

struct LetterBoxInfo
{
    bool hor;
    int pad;
};

LetterBoxInfo letterbox(const cv::Mat &img, cv::Mat &img_letterbox, float wh_ratio);
void cvimg2tensor(const cv::Mat &img, uint32_t width, uint32_t height, rknn_tensor_data_c &tensor);

#endif // CAR_PLATE_DETECT_PREPROCESS_H
