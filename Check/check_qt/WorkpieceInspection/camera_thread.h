// ============================================================
// camera_thread.h —— OpenCV/V4L2 相机采集线程(真实实现, 非伪代码)
// 默认【不参与编译】; 启用方式(先安装 libopencv-dev):
//   qmake CONFIG+=with_opencv && make
// 用法(MainWindow 内):
//   CameraThread *cam = new CameraThread(0, this);   // /dev/video0
//   connect(cam, &CameraThread::frameReady, view, &InspectionView::showFrame);
//   connect(cam, &QThread::finished, cam, &QObject::deleteLater);
//   cam->start();
//   // 停止(析构前): cam->stop(); cam->quit(); cam->wait();
// ============================================================
#ifndef CAMERATHREAD_H
#define CAMERATHREAD_H

#ifdef WITH_OPENCV

#include <QThread>
#include <QImage>
#include <atomic>

class CameraThread : public QThread
{
    Q_OBJECT

public:
    explicit CameraThread(int deviceIndex = 0, QObject *parent = nullptr);

    void stop();   // 线程安全停止(置位标志, run 循环退出)

signals:
    void frameReady(const QImage &frame);   // 连接到 InspectionView::showFrame

protected:
    void run() override;

private:
    int m_device;
    std::atomic_bool m_stop{false};
};

#endif // WITH_OPENCV
#endif // CAMERATHREAD_H
