#ifndef LICENSE_PLATE_DET_REC_THREAD_POOL_H_
#define LICENSE_PLATE_DET_REC_THREAD_POOL_H_

#include <stdint.h>
#include <stdio.h>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <opencv2/opencv.hpp>
// #include <opencv2/freetype.hpp>
#include "yolov8_detect_keypoint.h"
#include "crnn_rec.h"
#include "utils/engine_helper.h"

class DetRecThreadPool
{
public:    
    DetRecThreadPool();
    ~DetRecThreadPool();                                                    

    int init(const char* detect_model_path, const char* recognize_model_path, int num_threads=1);           // 加载模型
    int submitTask(int fram_id, const cv::Mat &img);                                                        // 提交任务
    // int getResult(int frame_id, cv::Mat &img);                                                              // 获取图片推理结果
    int getResult(int frame_id, std::vector<Detection> &license_detections, 
        std::vector<std::map<int, KeyPoint>> &license_keypoints);                                            // 获取图片推理结果          
    void stopAll();                                                                                         // 停止所有工作线程


private:

    std::queue<std::pair<int, cv::Mat>> tasks;                                  // 任务队列, 格式为<int, cv::Mat>
    // std::map<int, cv::Mat> img_results;                                         // 结果队列, 格式为{int : cv::Mat}
    std::map<int, std::vector<Detection>> detection_results;                    // 检测框结果队列
    std::map<int, std::vector<std::map<int, KeyPoint>>> keypoint_results;       // 关键点检测结果队列
    std::vector<std::shared_ptr<Yolov8Detect>> yolov8_detect_instances;         // yolov8 detect 模型实例
    std::vector<std::shared_ptr<CRNNRec>> crnn_rec_instances;                   // crnn recognize 模型实例
    std::vector<std::thread> threads;                                           // 线程池
    std::mutex task_mutex;                                                      // 任务队列的锁
    std::mutex result_mutex;                                                    // 结果队列的锁
    std::condition_variable cv_task;                                            // 任务队列的条件变量
    
    bool stop;                                                                  // 停止标志
    void worker(int id);                                                        // 工作函数
};

#endif //LICENSE_PLATE_DET_REC_THREAD_POOL_H_