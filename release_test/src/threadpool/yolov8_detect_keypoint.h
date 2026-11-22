#ifndef CAR_PLATE_YOLOV8_DETECT_KEYPOINT_H_
#define CAR_PLATE_YOLOV8_DETECT_KEYPOINT_H_

#include <stdint.h>
#include <stdio.h>
#include <memory>
#include <opencv2/opencv.hpp>
#include "engine/rknn_engine.h"
#include "process/preprocess.h"
#include "process/postprocess.h"
#include "utils/datatype.h"

class Yolov8Detect
{
public:
    Yolov8Detect();
    ~Yolov8Detect();

    int32_t LoadModel(const char* model_path);
    int32_t Run(const cv::Mat &img, std::vector<Detection> &objects, std::vector<std::map<int, KeyPoint>> &keypoints);

private:
    int32_t Preprocess(const cv::Mat &img, const std::string process_type, cv::Mat &image_letterbox);
    int32_t Inference();
    int32_t Postprocess(const cv::Mat &img, std::vector<Detection> &objects, std::vector<std::map<int, KeyPoint>> &keypoints);

    bool want_float_;
    LetterBoxInfo letter_box_info_;
    rknn_tensor_data_c input_tensor_;
    std::vector<rknn_tensor_data_c> output_tensors_;
    std::shared_ptr<RKNNEngine> rknn_engine_;
    std::vector<int32_t> out_zps_;
    std::vector<float> out_scales_;
};


#endif // CAR_PLATE_YOLOV8_DETECT_KEYPOINT_H_