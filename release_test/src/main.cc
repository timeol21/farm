#include <iostream>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <cstdlib>              // for setenv
#include <atomic>
#include <filesystem>
#include <opencv2/freetype.hpp>
#include "utils/datatype.h"
#include "draw/cv_draw.h"
#include "utils/engine_helper.h"
#include "threadpool/license_plate_det_rec_thread_pool.h"

#define IMG_TEST  // 选择测试模式: IMG_TEST, VIDEO_TEST, USB_CAMERA_TEST

namespace fs = std::filesystem;
static DetRecThreadPool* detect_rec_thread_pool = nullptr;
std::shared_ptr<CRNNRec> crnn_instance = std::make_shared<CRNNRec>();
std::atomic<bool> stop_flag(false); 
static int infer_frame_id = 1;
static int skip_interval = 1;

using FrameCallback = std::function<void(cv::Mat)>;


void OnFrameReceived(cv::Mat frame)
{
#ifdef VIDEO_TEST
    static int frame_width = static_cast<int>(cap.get(cv::CAP_PROP_FRAME_WIDTH));
    static int frame_height = static_cast<int>(cap.get(cv::CAP_PROP_FRAME_HEIGHT));
    static cv::VideoWriter writer("output.mp4", cv::VideoWriter::fourcc('m', 'p', '4', 'v'),
                                    25, cv::Size(frame_width, frame_height));    

    if (!writer.isOpened()) 
    {
        std::cerr << "无法打开视频写入器" << std::endl;
        return;
    }
#endif    

    static int infer_count = 0;
    static int infer_frame_id = 0;
    infer_count++;
    if (infer_count == 1 || infer_count % skip_interval == 0)
    {
        detect_rec_thread_pool->submitTask(++infer_frame_id, frame);
        std::vector<Detection> detect_objects;
        std::vector<std::map<int, KeyPoint>> kps;
        std::vector<Final_result> final_results;
        static int result_frame_id = 1;
        int ret = detect_rec_thread_pool->getResult(result_frame_id, detect_objects, kps);
        if (ret == 0)
        {
            result_frame_id += 1;
            for (size_t i = 0; i < detect_objects.size(); ++i)
            {
                auto& detection = detect_objects[i];
                auto& keypoints = kps[i];
                cv::Mat corrected_plate;     
                
                // 透视变换
                WarpPlate(frame, corrected_plate, keypoints);
    
                crnnnet_result lp_result;
                crnn_instance->Run(corrected_plate, lp_result);
                final_results.push_back({detection.box, lp_result});
                for (const auto& kp : keypoints)
                {
                    cv::Point point(static_cast<int>(kp.second.x), static_cast<int>(kp.second.y));
                    // 绘制红色小圆点
                    cv::circle(frame, point, 5, cv::Scalar(0, 0, 255), -1);
            
                    // 显示关键点 ID
                    std::string text = std::to_string(kp.second.id);
                    cv::putText(frame, text, point + cv::Point(5, -5), cv::FONT_HERSHEY_SIMPLEX, 0.5, cv::Scalar(255, 255, 255), 1, cv::LINE_AA);
                }                
            }        
            DrawDetections(frame, final_results);  
        }        
    }

#ifdef VIDEO_TEST
    writer.write(frame);                   // 保存帧到视频文件
    if(stop_flag)
    {
        writer.release(); // 释放视频写入器
    }    
#endif

#ifdef USB_CAMERA_TEST
    cv::imshow("显示窗口", frame);
    cv::waitKey(33);
    // std::stringstream ss;
    // ss << "./output/ " <<  "frame_" << infer_frame_id << ".jpg";
    // std::string text = ss.str();    
    
    // cv::imwrite(text, frame);
    // writer.write(frame);                    // 保存帧到视频文件
    // if(stop_flag)
    // {
    //     writer.release(); // 释放视频写入器
    // }        
#endif
}


void Infer(FrameCallback callback)
{
    int fail_count = 0;
    const int max_fail_count = 5;    
    while(!stop_flag)
    {
        cv::Mat frame;
        cap >> frame;
        if(frame.empty())
        {
            std::cerr << "读取摄像头图像失败，可能已经掉线。" << std::endl;
            fail_count++;
            if (fail_count >= max_fail_count)
            {
                std::cerr << "连续读取失败 " << max_fail_count << " 次，程序准备退出。" << std::endl;
                stop_flag = true;
                break;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(200)); // 等待一会再试
            continue;
        }
        fail_count = 0;  // 成功读取一帧则重置失败次数
        // detect_rec_thread_pool->submitTask(infer_frame_id++, frame);       
        callback(frame.clone());    
    }
    cap.release();
    std::exit(1);  // 明确退出程序，触发你的自启动策略
}

int main(int argc, char** argv) 
{
    setenv("DISPLAY", ":0.0", 1);
    std::string model_path = "./weights/license_only_int.rknn";
    std::string crnn_model_path = "./weights/plate_recognition_color_test3.rknn";
    
    // ft2->loadFontData("src/NotoSansCJK-Regular.otf", 0);                        // Load a Chinese font
    crnn_instance->LoadModel(crnn_model_path.c_str());
    
#ifdef IMG_TEST
    std::string input_path = argv[1];
    std::string output_dir = "outputs";
    fs::create_directories(output_dir);

    // 加载中文字体（解决 cv::putText 中文显示为 ??? 的问题）
    cv::Ptr<cv::freetype::FreeType2> ft2 = cv::freetype::createFreeType2();
    ft2->loadFontData("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", 0);

    Yolov8Detect yolov8_detect;
    yolov8_detect.LoadModel(model_path.c_str());
    CRNNRec crnn_rec;
    crnn_rec.LoadModel(crnn_model_path.c_str());

    for (const auto& entry : fs::directory_iterator(input_path))
     {
        if (entry.is_regular_file()) 
        {
            std::string file_ext = entry.path().extension().string();
            if (file_ext == ".jpg" || file_ext == ".jpeg" || file_ext == ".png") 
            {
                cv::Mat img = cv::imread(entry.path().string());
                if (img.empty()) continue;

                std::vector<Detection> objects;
                std::vector<std::map<int, KeyPoint>> kps;
                yolov8_detect.Run(img, objects, kps);
                
                for (size_t i = 0; i < objects.size(); ++i) 
                {
                    auto& detection = objects[i];
                    auto& keypoints = kps[i];
                    cv::Mat corrected_plate;
                    WarpPlate(img, corrected_plate, keypoints);
                    {
                        static int plate_idx = 0;
                        cv::imwrite("outputs/plate_" + std::to_string(plate_idx++) + ".jpg", corrected_plate);
                    }
                    
                    crnnnet_result lp_result;
                    crnn_rec.Run(corrected_plate, lp_result);

                    cv::rectangle(img, detection.box, cv::Scalar(0, 255, 0), 2);
                    std::stringstream ss;
                    ss << lp_result.plate_name << " " << lp_result.plate_color;
                    std::string text = ss.str();
                    
                    for (const auto& kp : keypoints) 
                    {
                        cv::circle(img, cv::Point(kp.second.x, kp.second.y), 5, cv::Scalar(0, 0, 255), -1);
                    }
                    
                    ft2->putText(img, text, cv::Point(detection.box.x, detection.box.y - 10),
                                 20, cv::Scalar(0, 0, 255), 2, cv::LINE_AA, true);
                    std::cout << "  识别结果: " << text << std::endl;
                }
                
                std::string output_path = output_dir + "/" + entry.path().filename().string();
                cv::imwrite(output_path, img);
                std::cout << "Processed: " << entry.path().filename() << " -> " << output_path << std::endl;
            }
        }
    }
    return 0;
#endif

#ifdef VIDEO_TEST
    std::string input_path = argv[1];
    detect_rec_thread_pool = new DetRecThreadPool();
    detect_rec_thread_pool->init(model_path.c_str(), crnn_model_path.c_str(), 1);
    cap.open(input_path);
#endif

#ifdef USB_CAMERA_TEST
    int max_retry_count = 5;
    int retry_count = 0;
RET:
    std::string video_device = get_first_available_video_device();
    if (video_device.empty() && retry_count <= max_retry_count) {
        std::this_thread::sleep_for(std::chrono::seconds(3));
        retry_count++;
        goto RET;
    } 
    else if (retry_count > max_retry_count) 
    {
        std::cerr << "Still no available device detected within 15 seconds." << std::endl;
        return -1;
    } 
    else 
    {
        detect_rec_thread_pool = new DetRecThreadPool();
        detect_rec_thread_pool->init(model_path.c_str(), crnn_model_path.c_str(), 1);
        cap.open(video_device);
        // 设置分辨率为 1280 x 720
        cap.set(cv::CAP_PROP_FRAME_WIDTH, 1920);
        cap.set(cv::CAP_PROP_FRAME_HEIGHT, 1080);         
    }
#endif

    // std::thread input_thread([](){
    //     std::cout << "按任意键并回车退出..." << std::endl;
    //     std::cin.get();
    //     stop_flag = true;
    // });      
    std::thread inferThread(Infer, OnFrameReceived);

    // input_thread.join();    
    inferThread.join();

    std::cout << "wait for clean source" << std::endl;
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    return 0;
}