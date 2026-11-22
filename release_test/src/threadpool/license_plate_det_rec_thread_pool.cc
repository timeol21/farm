#include "license_plate_det_rec_thread_pool.h"
#include "draw/cv_draw.h"
#include <sstream>

DetRecThreadPool::DetRecThreadPool()
{
    stop = false;

}

DetRecThreadPool::~DetRecThreadPool()
{
    stop = true;
    cv_task.notify_all();
    for (auto &thread : threads)
    {
        if (thread.joinable())
        {
            thread.join();
        }
    }
}

int DetRecThreadPool::init(const char* detect_model_path, const char* recognize_model_path, int num_threads)
{
    // 创建模型实例
    for (int32_t i = 0; i < num_threads; i++)
    {
        std::shared_ptr<Yolov8Detect> Yolov8 = std::make_shared<Yolov8Detect>();
        // std::shared_ptr<CRNNRec> Rec = std::make_shared<CRNNRec>();
        Yolov8->LoadModel(detect_model_path);
        // Rec->LoadModel(recognize_model_path);

        yolov8_detect_instances.push_back(Yolov8);
        // crnn_rec_instances.push_back(Rec);
    }

    // 创建线程
    for (int32_t i = 0; i < num_threads; i++)
    {
        threads.emplace_back(&DetRecThreadPool::worker, this, i);
    }

    return 0;
}

void DetRecThreadPool::worker(int id)
{
    while(!stop)
    {
        std::pair<int, cv::Mat> task;
        std::shared_ptr<Yolov8Detect> yolov8_instance = yolov8_detect_instances[id];
        // std::shared_ptr<CRNNRec> crnn_instance = crnn_rec_instances[id];

        // 获取任务
        {
            std::unique_lock<std::mutex> lock(task_mutex);
            cv_task.wait(lock, [&]
                { return !tasks.empty() || stop; });

            if (stop)
            {
                return;
            }

            task = tasks.front();
            tasks.pop();
        }

        std::vector<Detection> detect_objects;
        std::vector<std::map<int, KeyPoint>> kps;

        // 车牌检测
        yolov8_instance->Run(task.second, detect_objects, kps);

        // // 车牌识别
        // for (size_t i = 0; i < detect_objects.size(); ++i)
        // {
        //     auto& detection = detect_objects[i];
        //     auto& keypoints = kps[i];
        //     cv::Mat corrected_plate;     
            
        //     // 透视变换
        //     WarpPlate(task.second, corrected_plate, keypoints);
        //     // cv::imwrite("./corrected_plate.jpg", corrected_plate);

        //     crnnnet_result lp_result;
        //     crnn_instance->Run(corrected_plate, lp_result);

        //     // for (const auto& kp : keypoints)
        //     // {
        //     //     cv::Point point(static_cast<int>(kp.second.x), static_cast<int>(kp.second.y));
        //     //     // 绘制红色小圆点
        //     //     cv::circle(task.second, point, 5, cv::Scalar(0, 0, 255), -1);
        
        //     //     // 显示关键点 ID
        //     //     std::string text = std::to_string(kp.second.id);
        //     //     cv::putText(task.second, text, point + cv::Point(5, -5), cv::FONT_HERSHEY_SIMPLEX, 0.5, cv::Scalar(255, 255, 255), 1, cv::LINE_AA);
        //     // }


        //     // 显示车牌号
        //     std::stringstream ss;
        //     ss << lp_result.plate_name << " " << lp_result.plate_color;
        //     std::string text = ss.str();
        //     // std::cout << "检测到车牌信息：" << text << std::endl;
            
        //     // 画出车牌框
        //     cv::rectangle(task.second, detection.box, cv::Scalar(0, 255, 0), 2);

        //     // 先用黑色绘制粗边框
        //     ft2->putText(task.second, text, cv::Point(detection.box.x, detection.box.y - 10),
        //                 25, cv::Scalar(0, 0, 0), 3, cv::LINE_AA, true);

        //     // 再用红色绘制主要文字
        //     ft2->putText(task.second, text, cv::Point(detection.box.x, detection.box.y - 10),
        //                 25, cv::Scalar(0, 0, 255), 1, cv::LINE_AA, true);

        
        // }

        // DrawDetections(task.second, detect_objects);  

        {
            std::lock_guard<std::mutex> lock(result_mutex);
            detection_results.insert({task.first, detect_objects});                        // 写入结果队列
            keypoint_results.insert({task.first, kps});                                  
        }
    }
}

int DetRecThreadPool::submitTask(int fram_id, const cv::Mat &img)
{
    while (tasks.size() > 15)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    {
        std::lock_guard<std::mutex> lock(task_mutex);
        tasks.push({fram_id, img});
    }

    cv_task.notify_one();
    return 0;
}


int DetRecThreadPool::getResult(int frame_id, std::vector<Detection> &license_detections, 
                                std::vector<std::map<int, KeyPoint>> &license_keypoints)
{
    // if(detection_results.find(frame_id) == detection_results.end())
    // {
    //     return -1;
    // }
    while (detection_results.find(frame_id) == detection_results.end())
    {
        // sleep 1ms
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::lock_guard<std::mutex> lock(result_mutex);
    license_detections = detection_results[frame_id];
    license_keypoints = keypoint_results[frame_id];
    detection_results.erase(frame_id);
    keypoint_results.erase(frame_id);

    return 0;
}

// int DetRecThreadPool::getResult(int frame_id, cv::Mat &img)
// {
//     if(img_results.find(frame_id) == img_results.end())
//     {
//         return -1;
//     }
//     // while (img_results.find(frame_id) == img_results.end())
//     // {
//     //     // sleep 1ms
//     //     std::this_thread::sleep_for(std::chrono::milliseconds(1));
//     // }
//     std::lock_guard<std::mutex> lock(result_mutex);
//     img = img_results[frame_id];
//     img_results.erase(frame_id);

//     return 0;
// }

void DetRecThreadPool::stopAll()
{
    stop = true;
    cv_task.notify_all();
}