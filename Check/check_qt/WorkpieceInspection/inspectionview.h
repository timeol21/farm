#ifndef INSPECTIONVIEW_H
#define INSPECTIONVIEW_H

#include <QWidget>
#include <QImage>
#include "partdata.h"

class QPainter;
class QTimer;
class QShowEvent;
class QHideEvent;
class QMouseEvent;

// 相机画面显示控件: 模拟相机取景 + 扫描动画 + 缺陷标注。
// 相机帧通道已真实实现: showFrame()/clearFrame() 槽 + displayAnchor() 锚区;
// 采集线程用工程内 camera_thread.h(CONFIG+=with_opencv), 见 README 第 4.1 节。
class InspectionView : public QWidget
{
    Q_OBJECT

public:
    explicit InspectionView(QWidget *parent = nullptr);

    // 显示一个新工件的检测结果(实时; 带扫描动画, 扫描结束后展示缺陷标注)
    void showPart(const PartResult &part);

    // 回放历史工件(与实时画面视觉区分: 暗幕 + "回放"角标;
    // 回放期间画面保持, 单击画面退出, 下一件实时 showPart 自动解除)
    void replayPart(const PartResult &part);

    // 是否处于回放态(主窗口据此在回放期间挂起实时画面更新)
    bool isReplaying() const { return m_replay; }

    // 清空画面(待机)
    void clearView();

signals:
    // 扫描动画结束、缺陷标注已落定时发出一次。
    // 主窗口据此抓取"最终画面"作为 NG 缩略图(在扫描中抓会抓到扫描线)。
    void scanFinished();

public slots:
    // 相机帧入口: 采集线程经队列信号送入(见 README「接入真实相机」)。
    // 有帧后画面改为显示帧(等比缩放居中), 缺陷标注锚区自动切换到帧矩形;
    // 无帧时保持模拟工件演示。信号连接示例:
    //   connect(cameraThread, &CameraThread::frameReady, view, &InspectionView::showFrame);
    void showFrame(const QImage &frame);

    // 断开相机后回到模拟画面
    void clearFrame();

    // 最小 360×220: 紧凑布局下主画面纵向预算收敛到 1024×600 可用高度内
    QSize minimumSizeHint() const override { return QSize(360, 220); }

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;   // 回放态单击退出

private slots:
    void advanceScan();
    void onFlashTick();

private:
    void drawWorkpiece(QPainter &p, const QRectF &area);
    void drawScanSweep(QPainter &p, const QRectF &area);
    void drawDefects(QPainter &p, const QRectF &area);
    void drawDimension(QPainter &p, const QRectF &area);
    void drawVerdict(QPainter &p);
    QRectF workSquare(const QRectF &area) const;
    // 标注锚区: 模拟模式=居中工件方区; 相机帧模式=等比显示的帧矩形。
    // DefectItem.region 归一化坐标(0~1)相对于该锚区。
    QRectF displayAnchor(const QRectF &area) const;

    QPixmap m_bgCache;                // 静态背景缓存(网格/四角/相机信息行)

    bool m_hasPart = false;
    bool m_scanning = false;
    qreal m_scanProgress = 0.0;
    PartResult m_part;
    QImage m_currentFrame;            // 最新相机帧(空 = 演示模式)
    bool m_replay = false;            // 回放态(与实时画面视觉区分)
    QTimer *m_scanTimer = nullptr;
    QTimer *m_clockTimer = nullptr;
    QTimer *m_flashTimer = nullptr;   // NG 红框闪烁
    int m_flashCount = 0;
    bool m_flashOn = false;
};

#endif // INSPECTIONVIEW_H
