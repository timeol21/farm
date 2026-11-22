#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

#include "data_layer/camera/camera_info.h"
#include "data_layer/camera/camera_real_time_frame.h"
#include "data_layer/camera/camera_utils.h"

// =============================================================================
// 最新帧存储(数据层)
//
// 定位: 只做"按摄像头存最新一帧 / 取最新一帧"。
//
// 为什么从 business_layer/device/ 搬过来:
//   写入方是数据层的 Camera, 读取方是业务层的设备服务与检测服务。
//   放在业务层 → Camera 必须反向 include 业务层头文件(数据层 -> 业务层);
//   搬到数据层 → 写是同层, 读是向下, 方向正确。
//   对外接口不变: 设备服务仍通过 IDeviceService::getCameraRealTimeFrame() 提供帧。
//
// 已删除的 5 个方法(全项目调用数为 0, 是"拉流频率策略"的残留):
//   setFramePullInterval / setIdleMode / setWorkingMode / shouldPullFrame / updateLastPullTime
//   拉流频率由 Camera 自己的拉流循环管, 不属于"帧存储"。
//
// 线程安全: 写来自拉流线程, 读来自检测/HTTP 线程, 用一把锁保护。
// =============================================================================
class FrameStore {
public:
    FrameStore() = default;
    ~FrameStore() = default;

    void updateCameraRealTimeFrame(const std::string& cameraId, const FrameData& frameData);
    CameraRealTimeFrame getCameraRealTimeFrame(const CameraInfo& info);

private:
    std::unordered_map<std::string, CameraRealTimeFrame> _cameraFrameMap;
    std::mutex mutex_;
};
