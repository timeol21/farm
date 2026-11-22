#ifndef RK3588_DEMO_CV_DRAW_H
#define RK3588_DEMO_CV_DRAW_H

#include <opencv2/opencv.hpp>
#include <opencv2/freetype.hpp>
#include "utils/datatype.h"
#include "utils/engine_helper.h"

// draw detections on img
void DrawDetections(cv::Mat& img, const std::vector<Final_result>& final_results);

#endif //RK3588_DEMO_CV_DRAW_H
