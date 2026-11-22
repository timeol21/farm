
#include "cv_draw.h"
#include "utils/logging.h"

// 在img上画出检测结果
void DrawDetections(cv::Mat &img, const std::vector<Final_result>& final_results)
{
    static cv::Ptr<cv::freetype::FreeType2> ft2 = cv::freetype::createFreeType2();                            // 绘制中文的工具
    static bool font_loaded = false;
    if (!font_loaded) 
    {
        ft2->loadFontData("src/SourceHanSansSC-ExtraLight.otf", 0);
        font_loaded = true;
    }

    NN_LOG_DEBUG("draw %ld objects", final_results.size());
    for (const auto& result : final_results) 
    {
        // 1. 绘制检测框
        cv::rectangle(img, result.box, cv::Scalar(0, 255, 0), 5);

        std::stringstream ss;
        ss << result.crnn_result.plate_name << " " << result.crnn_result.plate_color;
        std::string text = ss.str();
        // 2. 绘制文字（红色主体）
        ft2->putText(
            img, text, cv::Point(result.box.x, result.box.y - 10),
            100, cv::Scalar(0, 0, 0), 3, cv::LINE_AA, true
        );
        ft2->putText(
            img, text, cv::Point(result.box.x, result.box.y - 10),
            100, cv::Scalar(0, 0, 255), 1, cv::LINE_AA, true
        );
    }
}


// void DrawDetections(cv::Mat &img, const std::vector<Final_result>& final_results)
// {
//     static cv::Ptr<cv::freetype::FreeType2> ft2 = cv::freetype::createFreeType2();  // 绘制中文的工具
//     static bool font_loaded = false;
//     if (!font_loaded) 
//     {
//         ft2->loadFontData("src/NotoSansCJK-Regular.otf", 0);
//         font_loaded = true;
//     }

//     // 保存上一帧的 {text -> box}
//     static std::map<std::string, cv::Rect> last_frame_boxes;

//     NN_LOG_DEBUG("draw %ld objects", final_results.size());

//     // 用于保存当前帧的结果，供下一帧复用
//     std::map<std::string, cv::Rect> current_frame_boxes;

//     for (const auto& result : final_results) 
//     {
//         std::stringstream ss;
//         ss << result.crnn_result.plate_name << " " << result.crnn_result.plate_color;
//         std::string text = ss.str();

//         cv::Rect draw_box;
//         auto it = last_frame_boxes.find(result.crnn_result.plate_name);
//         if (it != last_frame_boxes.end()) 
//         {
//             draw_box = it->second;  // 复用上一帧的框
//         } 
//         else 
//         {
//             draw_box = result.box;  // 使用当前帧的框
//         }

//         // 更新当前帧的记录
//         current_frame_boxes[result.crnn_result.plate_name] = draw_box;

//         // 1. 绘制检测框
//         cv::rectangle(img, draw_box, cv::Scalar(0, 255, 0), 2);
//         std::cout << "======= draw_box.x, draw_box.y" << result.crnn_result.plate_name << "_" << draw_box.x << "_" << draw_box.y << std::endl;
//         // 2. 绘制文字（黑色描边 + 红色主体）
//         ft2->putText(
//             img, text, cv::Point(draw_box.x, draw_box.y - 10),
//             25, cv::Scalar(0, 0, 0), 3, cv::LINE_AA, true
//         );
//         ft2->putText(
//             img, text, cv::Point(draw_box.x, draw_box.y - 10),
//             25, cv::Scalar(0, 0, 255), 1, cv::LINE_AA, true
//         );
//     }

//     // 更新上一帧记录
//     last_frame_boxes = std::move(current_frame_boxes);
// }

