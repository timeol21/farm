#include <opencv2/opencv.hpp>

void init_media_buffer();

void push_rgb_media(cv::Mat img, int id);
cv::Mat pop_rgb_media();
