// ============================================================
// camera_thread.cpp —— OpenCV 采集线程实现(见头文件启用说明)
// 仅在 CONFIG+=with_opencv 时参与编译(需要 libopencv-dev)。
// ============================================================
#include "camera_thread.h"

#ifdef WITH_OPENCV

#include <opencv2/videoio.hpp>
#include <opencv2/imgproc.hpp>

CameraThread::CameraThread(int deviceIndex, QObject *parent)
    : QThread(parent), m_device(deviceIndex)
{
}

void CameraThread::stop()
{
    m_stop = true;
}

void CameraThread::run()
{
    using namespace cv;

    VideoCapture cap(m_device);
    if (!cap.isOpened()) {
        qWarning("CameraThread: cannot open /dev/video%d", m_device);
        return;
    }
    cap.set(CAP_PROP_FRAME_WIDTH, 1280);
    cap.set(CAP_PROP_FRAME_HEIGHT, 1024);

    Mat frameBgr, frameRgb;
    while (!m_stop) {
        if (!cap.read(frameBgr) || frameBgr.empty()) {
            msleep(10);   // 偶发取帧失败, 短暂等待避免忙转
            continue;
        }
        // Qt 5.12 没有 Format_BGR888(5.14 起才有), 先转 RGB 再用 Format_RGB888
        cvtColor(frameBgr, frameRgb, COLOR_BGR2RGB);
        QImage img(frameRgb.data, frameRgb.cols, frameRgb.rows,
                   static_cast<int>(frameRgb.step), QImage::Format_RGB888);
        // 深拷贝脱离 OpenCV 缓冲, 跨线程队列信号安全
        emit frameReady(img.copy());
    }
    cap.release();
}

#endif // WITH_OPENCV
