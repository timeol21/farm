#ifndef CAR_PLATE_DETECT_ENGINE_HELPER_H
#define CAR_PLATE_DETECT_ENGINE_HELPER_H

#include <algorithm>
#include <fstream>
#include <string.h>
#include <vector>
#include <rknn_api.h>
#include <cctype>
#include <utility>
#include <libudev.h> 
#include <opencv2/opencv.hpp>

#include "utils/logging.h"
#include "utils/datatype.h"

static cv::VideoCapture cap; 


static unsigned char *load_model(const char *filename, uint32_t *model_size)
{

    FILE *fp = fopen(filename, "rb");
    if (fp == nullptr)
    {
        NN_LOG_ERROR("fopen %s fail!", filename);
        return nullptr;
    }
    fseek(fp, 0, SEEK_END);
    uint32_t model_len = ftell(fp);
    unsigned char *model = (unsigned char *)malloc(model_len);
    fseek(fp, 0, SEEK_SET);
    if (model_len != fread(model, 1, model_len, fp))
    {
        NN_LOG_ERROR("fread %s fail!", filename);
        free(model);
        return nullptr;
    }
    *model_size = model_len;
    if (fp)
    {
        fclose(fp);
    }
    return model;
}

static void print_tensor_attr(rknn_tensor_attr *attr)
{
    NN_LOG_INFO("  index=%d, name=%s, n_dims=%d, dims=[%d, %d, %d, %d], n_elems=%d, size=%d, fmt=%s, type=%s, qnt_type=%s, "
                "zp=%d, scale=%f",
                attr->index, attr->name, attr->n_dims, attr->dims[0], attr->dims[1], attr->dims[2], attr->dims[3],
                attr->n_elems, attr->size, get_format_string(attr->fmt), get_type_string(attr->type),
                get_qnt_type_string(attr->qnt_type), attr->zp, attr->scale);
}

static std::string get_first_available_video_device()
{ 
    struct udev *udev = udev_new();                                                 // 创建一个 udev 对象，用于与系统设备子系统进行交互
    if (!udev)
    {
        std::cerr << "Can't create udev" << std::endl;
        return "";
    }

    
    struct udev_enumerate *enumerate = udev_enumerate_new(udev);                    // 创建一个用于枚举设备的对象  
    udev_enumerate_add_match_subsystem(enumerate, "video4linux");                   // 仅匹配 video4linux 子系统下的设备，通常这些设备为视频捕捉设备
    udev_enumerate_scan_devices(enumerate);                                         // 扫描匹配的设备
    struct udev_list_entry *devices = udev_enumerate_get_list_entry(enumerate);     // 获取设备列表

    struct udev_list_entry *entry;

    // 遍历所有找到的视频设备
    udev_list_entry_foreach(entry, devices) 
    {
        const char *path = udev_list_entry_get_name(entry);
        struct udev_device *device = udev_device_new_from_syspath(udev, path);      // 通过设备路径创建 udev_device 对象，获取设备信息
        std::string dev_node = udev_device_get_devnode(device);                     // 获取设备节点（例如 /dev/video0）
        
        // 检查该设备是否为 USB 摄像头
        struct udev_device *usb_device = udev_device_get_parent_with_subsystem_devtype(device, "usb", "usb_device");
        if (usb_device) 
        {
            
            // std::cout << "dev_node:" << dev_node << std::endl;
            // 尝试使用 OpenCV 打开设备节点
            cap.open(dev_node);
            if (cap.isOpened()) 
            {
                // std::cout << dev_node << std::endl;
                udev_device_unref(device);                                          // 释放设备对象
                udev_enumerate_unref(enumerate);                                    // 释放枚举对象
                udev_unref(udev);                                                   // 释放 udev 对象
                return std::string(dev_node);                                       // 返回找到的第一个可用摄像头设备节点

            }
            else
            {
                std::cout << cap.isOpened() << std::endl;
            }
        }       
        udev_device_unref(device);                                                  // 释放设备对象，避免内存泄漏
    }
    udev_enumerate_unref(enumerate);                                               
    udev_unref(udev);                                                              
    return "";                                                                      // 如果没有找到可用的 USB 摄像头，则返回空字符串
}

static void WarpPlate(const cv::Mat& src, cv::Mat& dst, const std::map<int, KeyPoint>& keypoints) 
{
    CV_Assert(!src.empty() && keypoints.size() >= 4);
    
    std::vector<cv::Point2f> src_pts = {
        cv::Point2f(keypoints.at(0).x, keypoints.at(0).y),  // 左上
        cv::Point2f(keypoints.at(1).x, keypoints.at(1).y),  // 右上
        cv::Point2f(keypoints.at(2).x, keypoints.at(2).y),  // 右下
        cv::Point2f(keypoints.at(3).x, keypoints.at(3).y)   // 左下
    };
    float width = std::max(
        cv::norm(src_pts[1] - src_pts[0]),
        cv::norm(src_pts[2] - src_pts[3])
    );
    float height = std::max(
        cv::norm(src_pts[3] - src_pts[0]),
        cv::norm(src_pts[2] - src_pts[1])
    );

    std::vector<cv::Point2f> dst_pts = {
        cv::Point2f(0, 0),
        cv::Point2f(width, 0),
        cv::Point2f(width, height),
        cv::Point2f(0, height)
    };

    cv::Mat M = cv::getPerspectiveTransform(src_pts, dst_pts);
    if (M.empty()) 
    {
        std::cerr << "Error: Failed to compute perspective transform." << std::endl;
        return;
    }
    cv::Size target_size(static_cast<int>(width), static_cast<int>(height));
    if (target_size.area() <= 0) 
    {
        std::cerr << "Error: Invalid target size for warpPerspective: " << target_size << std::endl;
        return;
    }
    cv::warpPerspective(src, dst, M, target_size);
}

#endif // CAR_PLATE_DETECT_ENGINE_HELPER_H
