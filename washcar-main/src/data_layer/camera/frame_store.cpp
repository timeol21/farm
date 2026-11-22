#include "data_layer/camera/frame_store.h"

void FrameStore::updateCameraRealTimeFrame(const std::string& cameraId, const FrameData& frameData) {
    std::lock_guard<std::mutex> lock(mutex_);
    CameraRealTimeFrame realtimeFrame(frameData);
    _cameraFrameMap[cameraId] = realtimeFrame;
}

CameraRealTimeFrame FrameStore::getCameraRealTimeFrame(const CameraInfo& info) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = _cameraFrameMap.find(info.getDeviceId());
    if (it == _cameraFrameMap.end()) {
        return CameraRealTimeFrame();
    }
    return it->second;
}
