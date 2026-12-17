#include "inspectionview.h"

#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QLinearGradient>
#include <QRadialGradient>
#include <QFontMetrics>
#include <QDateTime>
#include <QTimer>
#include <QtMath>

InspectionView::InspectionView(QWidget *parent) : QWidget(parent)
{
    setMinimumSize(360, 220);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    // paintEvent 每次都填满整个矩形, 声明为不透明绘制可省去背景擦除(嵌入式省 CPU)
    setAttribute(Qt::WA_OpaquePaintEvent, true);

    // 扫描动画定时器: 仅在扫描期间运行(约 0.4s), 平时停止, 避免无谓重绘
    m_scanTimer = new QTimer(this);
    m_scanTimer->setInterval(16);
    connect(m_scanTimer, &QTimer::timeout, this, &InspectionView::advanceScan);

    // 1Hz 重绘: 仅刷新画面右上角的时间戳(控件隐藏时自动暂停)
    // 用局部 update 把重绘面积从整幅降到约 8%(相机 30fps 时无感, 待机时省电明显)
    m_clockTimer = new QTimer(this);
    m_clockTimer->setInterval(1000);
    connect(m_clockTimer, &QTimer::timeout, this, [this] {
        update(QRect(qMax(0, width() - 334), 8, 320, 28));
    });

    // NG 红框闪烁(约 8 次 × 150ms, 扫描出结果后触发)
    m_flashTimer = new QTimer(this);
    m_flashTimer->setInterval(150);
    connect(m_flashTimer, &QTimer::timeout, this, &InspectionView::onFlashTick);
}

void InspectionView::onFlashTick()
{
    m_flashOn = !m_flashOn;
    if (--m_flashCount <= 0) {
        m_flashOn = false;
        m_flashTimer->stop();
    }
    update();
}

void InspectionView::showEvent(QShowEvent *)
{
    if (m_clockTimer && !m_clockTimer->isActive())
        m_clockTimer->start();
}

void InspectionView::hideEvent(QHideEvent *)
{
    if (m_clockTimer)
        m_clockTimer->stop();
    if (m_flashTimer && m_flashTimer->isActive()) {
        m_flashTimer->stop();
        m_flashOn = false;
    }
    if (m_scanTimer && m_scanTimer->isActive()) {
        m_scanTimer->stop();
        m_scanning = false;      // 中断的扫描直接显示结果
    }
}

void InspectionView::showPart(const PartResult &part)
{
    m_part = part;
    m_hasPart = true;
    m_replay = false;               // 实时检测覆盖回放态
    m_scanning = true;
    m_scanProgress = 0.0;
    m_scanTimer->start();
    update();
}

void InspectionView::replayPart(const PartResult &part)
{
    m_part = part;
    m_hasPart = true;
    m_replay = true;
    m_scanning = true;
    m_scanProgress = 0.0;
    m_scanTimer->start();
    update();
}

void InspectionView::clearView()
{
    m_hasPart = false;
    m_scanning = false;
    m_scanTimer->stop();
    if (m_flashTimer->isActive()) {
        m_flashTimer->stop();
        m_flashOn = false;
    }
    update();
}

void InspectionView::mousePressEvent(QMouseEvent *event)
{
    // 回放态单击退出 -> 回到待机(相机实时预览 / 演示"等待检测"提示)
    if (m_replay) {
        m_replay = false;
        m_hasPart = false;
        m_scanning = false;
        if (m_scanTimer)
            m_scanTimer->stop();
        if (m_flashTimer && m_flashTimer->isActive()) {
            m_flashTimer->stop();
            m_flashOn = false;
        }
        update();
    }
    QWidget::mousePressEvent(event);
}

void InspectionView::advanceScan()
{
    m_scanProgress += 0.045;
    if (m_scanProgress >= 1.0) {
        m_scanProgress = 1.0;
        m_scanning = false;
        m_scanTimer->stop();
        if (!m_part.ok) {           // NG 出结果后红框闪烁告警
            m_flashCount = 8;
            m_flashOn = true;
            m_flashTimer->start();
        }
        update();
        emit scanFinished();        // 画面已定型, 此时抓图才是最终结果
    }
    update();
}

// 工件绘制所在的居中正方形(所有缺陷归一化坐标都基于该正方形)
QRectF InspectionView::workSquare(const QRectF &area) const
{
    const qreal s = qMin(area.width(), area.height()) - 12.0;
    const QPointF c = area.center();
    return QRectF(c.x() - s / 2.0, c.y() - s / 2.0, s, s);
}

// 标注锚区: 有相机帧时为帧的等比显示矩形, 否则为模拟工件方区
QRectF InspectionView::displayAnchor(const QRectF &area) const
{
    if (m_currentFrame.isNull())
        return workSquare(area);
    const QSizeF fit = QSizeF(m_currentFrame.size())
            .scaled(area.width(), area.height(), Qt::KeepAspectRatio);
    return QRectF(area.left() + (area.width() - fit.width()) / 2.0,
                  area.top() + (area.height() - fit.height()) / 2.0,
                  fit.width(), fit.height());
}

void InspectionView::showFrame(const QImage &frame)
{
    if (frame.isNull())
        return;
    m_currentFrame = frame;   // QImage 隐式共享, 队列信号跨线程安全(采集侧已拷贝)
    update();
}

void InspectionView::clearFrame()
{
    if (m_currentFrame.isNull())
        return;
    m_currentFrame = QImage();
    update();
}

void InspectionView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // 静态背景缓存: 相机 30fps 下每帧省去约 40 次线条与一次静态文本栅格化
    if (m_bgCache.size() != size()) {
        m_bgCache = QPixmap(size());
        m_bgCache.fill(QColor(8, 12, 18));
        QPainter bp(&m_bgCache);
        bp.setRenderHint(QPainter::Antialiasing, true);
        QPen grid(QColor(24, 32, 44), 1);
        bp.setPen(grid);
        const int step = 36;
        for (int x = step; x < width(); x += step)
            bp.drawLine(x, 0, x, height());
        for (int y = step; y < height(); y += step)
            bp.drawLine(0, y, width(), y);
        bp.setPen(QPen(QColor(0, 176, 110), 2));
        const int m = 12, L = 24;
        bp.drawLine(m, m, m + L, m);                    bp.drawLine(m, m, m, m + L);
        bp.drawLine(width() - m, m, width() - m - L, m);
        bp.drawLine(width() - m, m, width() - m, m + L);
        bp.drawLine(m, height() - m, m + L, height() - m);
        bp.drawLine(m, height() - m, m, height() - m - L);
        bp.drawLine(width() - m, height() - m, width() - m - L, height() - m);
        bp.drawLine(width() - m, height() - m, width() - m, height() - m - L);
        QFont f = p.font();
        f.setPointSize(8);
        f.setBold(false);
        bp.setFont(f);
        bp.setPen(QColor(128, 148, 170));
        bp.drawText(QRect(24, 18, 360, 16), Qt::AlignLeft | Qt::AlignVCenter,
                    tr("CAM-01   1280 × 1024   60 FPS   曝光 2.31 ms"));
    }
    p.drawPixmap(0, 0, m_bgCache);

    // 时间戳每秒变化, 保持实时绘制
    QFont f = p.font();
    f.setPointSize(8);
    f.setBold(false);
    p.setFont(f);
    p.setPen(QColor(128, 148, 170));
    p.drawText(QRect(width() - 324, 18, 300, 16), Qt::AlignRight | Qt::AlignVCenter,
               QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));

    // 相机实时预览: 有帧即显示(即使尚无检测结果); 演示模式无结果时才显示待机提示
    const bool haveFrame = !m_currentFrame.isNull();
    if (!m_hasPart && !haveFrame) {
        QFont f = p.font();
        f.setPointSize(13);
        p.setFont(f);
        p.setPen(QColor(122, 138, 160));
        p.drawText(rect(), Qt::AlignCenter, tr("等待检测\n点击「启动检测」开始模拟生产"));
        return;
    }

    // 工件显示区域(居中, 占视图 66%)
    const qreal w = width() * 0.66;
    const qreal h = height() * 0.66;
    QRectF area((width() - w) / 2.0, (height() - h) / 2.0 + height() * 0.015, w, h);

    drawWorkpiece(p, area);

    // 相机模式下的回放: 底图为当前实时帧(历史帧不持久化), 叠加暗幕
    // 使"历史标注"与实时画面明确区分, 防止误读
    if (m_replay && !m_scanning && !m_currentFrame.isNull()) {
        p.fillRect(rect(), QColor(0, 0, 0, 90));
    }

    // 回放态角标: 提醒操作员当前是历史画面而非实时检测
    if (m_replay && !m_scanning) {
        QFont rf = p.font();
        rf.setPointSize(10);
        rf.setBold(true);
        p.setFont(rf);
        const QFontMetrics rfm(rf);
        const int tw = rfm.horizontalAdvance(tr("回放")) + 16;
        QRectF tag(24, 40, tw, rfm.height() + 6);
        p.fillRect(tag, QColor(255, 176, 66));
        p.setPen(QColor(40, 26, 4));
        p.drawText(tag, Qt::AlignCenter, tr("回放"));
    }

    if (!m_hasPart)
        return;   // 实时预览(尚未有检测结果): 只显示帧, 不叠加判定/标注层

    if (m_scanning) {
        drawScanSweep(p, area);
    } else {
        drawDefects(p, area);
        drawDimension(p, area);
        drawVerdict(p);
        if (!m_part.ok && m_flashOn) {          // NG 红框闪烁
            p.setPen(QPen(QColor(255, 72, 72), 4));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(2, 2, width() - 4, height() - 4));
        }
    }
}

void InspectionView::drawWorkpiece(QPainter &p, const QRectF &area)
{
    // ===== 相机帧显示(纯 Qt 通道已就绪) =====
    // 有帧时直接等比缩放显示; 采集线程接入方法见 README「接入真实相机」:
    //   connect(cameraThread, &CameraThread::frameReady, view, &InspectionView::showFrame);
    // (OpenCV/V4L2 采集线程伪代码见 README, 只需 emit frameReady 即可)
    if (!m_currentFrame.isNull()) {
        p.drawImage(displayAnchor(area), m_currentFrame);
        return;
    }

    // ===== 模拟工件绘制(无相机时的演示) =====
    const QRectF sq = workSquare(area);
    p.save();

    if (m_part.shape == 0) {
        // —— 圆形法兰 ——
        const QPointF c = sq.center();
        const qreal R = sq.width() / 2.0;

        QRadialGradient g(c, R);
        g.setColorAt(0.00, QColor(178, 186, 198));
        g.setColorAt(0.65, QColor(140, 150, 164));
        g.setColorAt(1.00, QColor(104, 114, 128));
        p.setPen(QPen(QColor(34, 42, 56), 2));
        p.setBrush(QBrush(g));
        p.drawEllipse(c, R, R);

        // 中心孔
        p.setBrush(QColor(8, 12, 18));
        p.setPen(QPen(QColor(56, 66, 80), 1));
        p.drawEllipse(c, R * 0.34, R * 0.34);

        // 螺栓孔(扫描结束后隐藏"孔位缺失"的孔, 由缺陷层画 X 标注)
        p.setPen(QPen(QColor(56, 66, 80), 1));
        for (int i = 0; i < holeCount(); ++i) {
            if (!m_scanning && i == m_part.missingHole)
                continue;
            const qreal a = holeAngleRad(i);
            const QPointF hp(c.x() + qCos(a) * R * 0.68, c.y() + qSin(a) * R * 0.68);
            p.drawEllipse(hp, R * 0.13, R * 0.13);
        }
    } else {
        // —— 矩形垫板 ——
        const QRectF plate(sq.center().x() - sq.width() * 0.46,
                           sq.center().y() - sq.height() * 0.33,
                           sq.width() * 0.92,
                           sq.height() * 0.66);
        QLinearGradient lg(plate.topLeft(), plate.bottomRight());
        lg.setColorAt(0.0, QColor(158, 166, 178));
        lg.setColorAt(1.0, QColor(106, 116, 130));
        p.setPen(QPen(QColor(34, 42, 56), 2));
        p.setBrush(QBrush(lg));
        p.drawRoundedRect(plate, 10, 10);

        // 两条腰形槽 + 四角定位孔
        p.setBrush(QColor(8, 12, 18));
        p.setPen(QPen(QColor(56, 66, 80), 1));
        const qreal slotW = plate.width() * 0.36;
        const qreal slotH = plate.height() * 0.16;
        p.drawRoundedRect(QRectF(plate.center().x() - slotW / 2 - plate.width() * 0.08,
                                 plate.center().y() - slotH / 2 - plate.height() * 0.20,
                                 slotW, slotH), slotH / 2, slotH / 2);
        p.drawRoundedRect(QRectF(plate.center().x() - slotW / 2 + plate.width() * 0.08,
                                 plate.center().y() - slotH / 2 + plate.height() * 0.20,
                                 slotW, slotH), slotH / 2, slotH / 2);
        const qreal r = qMin(plate.width(), plate.height()) * 0.06;
        p.drawEllipse(QPointF(plate.left() + r * 1.7,    plate.top() + r * 1.7),    r, r);
        p.drawEllipse(QPointF(plate.right() - r * 1.7,   plate.top() + r * 1.7),    r, r);
        p.drawEllipse(QPointF(plate.left() + r * 1.7,    plate.bottom() - r * 1.7), r, r);
        p.drawEllipse(QPointF(plate.right() - r * 1.7,   plate.bottom() - r * 1.7), r, r);
    }
    p.restore();
}

void InspectionView::drawScanSweep(QPainter &p, const QRectF &area)
{
    const QRectF sa = area.adjusted(-10, -10, 10, 10);
    const qreal y = sa.top() + sa.height() * m_scanProgress;

    // 扫描拖尾
    QLinearGradient g(QPointF(0, y - 46), QPointF(0, y));
    g.setColorAt(0.0, QColor(0, 220, 140, 0));
    g.setColorAt(1.0, QColor(0, 220, 140, 55));
    p.fillRect(QRectF(sa.left(), y - 46, sa.width(), 46), g);

    // 扫描线
    p.setPen(QPen(QColor(0, 232, 152), 2));
    p.drawLine(QPointF(sa.left(), y), QPointF(sa.right(), y));

    QFont f = p.font();
    f.setPointSize(9);
    f.setBold(true);
    p.setFont(f);
    p.setPen(QColor(0, 232, 152));
    p.drawText(QRectF(sa.left(), sa.top() - 24, sa.width(), 18), Qt::AlignHCenter,
               tr("正在检测 %1%").arg(qRound(m_scanProgress * 100)));
}

void InspectionView::drawDefects(QPainter &p, const QRectF &area)
{
    // 锚区随显示内容自动切换(模拟=工件方区, 相机=帧显示矩形)
    const QRectF sq = displayAnchor(area);
    const QColor bad(255, 74, 74);
    const QColor good(0, 224, 140);

    // 工件整体判定框
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(m_part.ok ? good : bad, 2, Qt::DashLine));
    p.drawRect(sq.adjusted(-6, -6, 6, 6));

    // 尺寸超差等无局部缺陷的 NG: 框上方文字说明
    if (!m_part.ok && m_part.defects.isEmpty()) {
        QFont wf = p.font();
        wf.setPointSize(9);
        wf.setBold(true);
        p.setFont(wf);
        p.setPen(bad);
        p.drawText(QRectF(sq.left(), sq.top() - 26, sq.width(), 20),
                   Qt::AlignHCenter, tr("整体缺陷: %1").arg(m_part.defectName));
    }

    QFont f = p.font();
    f.setPointSize(8);
    f.setBold(true);
    p.setFont(f);
    const QFontMetrics fm(f);

    for (int i = 0; i < m_part.defects.size(); ++i) {
        const DefectItem &d = m_part.defects.at(i);
        const QRectF r(sq.left() + d.region.left() * sq.width(),
                       sq.top() + d.region.top() * sq.height(),
                       d.region.width() * sq.width(),
                       d.region.height() * sq.height());

        // —— 缺陷示意图形 ——
        switch (d.kind) {
        case DefectScratch: {                       // 划痕: 白色折线
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(238, 244, 252), 1));
            QPainterPath path;
            path.moveTo(r.left(), r.bottom());
            path.lineTo(r.left() + r.width() * 0.30, r.top() + r.height() * 0.40);
            path.lineTo(r.left() + r.width() * 0.55, r.bottom() - r.height() * 0.18);
            path.lineTo(r.right(), r.top() + r.height() * 0.10);
            p.drawPath(path);
            break;
        }
        case DefectChip: {                          // 缺口: 深色咬合多边形
            p.setPen(QPen(QColor(14, 20, 30), 1));
            p.setBrush(QColor(16, 22, 32));
            QPolygonF bite;
            bite << r.topLeft()
                 << QPointF(r.center().x(), r.top())
                 << QPointF(r.left() + r.width() * 0.35, r.center().y())
                 << QPointF(r.center().x(), r.bottom())
                 << r.bottomLeft();
            p.drawPolygon(bite);
            break;
        }
        case DefectBurr: {                          // 毛刺: 锯齿状凸起
            p.setPen(QPen(QColor(66, 56, 36), 1));
            p.setBrush(QColor(116, 100, 62));
            QPolygonF burst;
            const int n = 6;
            for (int k = 0; k <= n; ++k) {
                const qreal x = r.left() + r.width() * k / n;
                burst << QPointF(x, r.bottom());
                burst << QPointF(x + r.width() / n / 2,
                                 r.top() + (k % 2 == 0 ? r.height() * 0.30 : 0));
            }
            p.drawPolygon(burst);
            break;
        }
        case DefectStain: {                         // 污渍: 径向渐变暗斑
            QRadialGradient g(r.center(), qMax(r.width(), r.height()) / 2.0);
            g.setColorAt(0.0, QColor(34, 26, 16, 210));
            g.setColorAt(1.0, QColor(34, 26, 16, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(QBrush(g));
            p.drawEllipse(r);
            break;
        }
        case DefectHole: {                          // 孔位缺失: 虚线圆 + 叉
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(255, 176, 66), 2, Qt::DotLine));
            p.drawEllipse(r);
            p.setPen(QPen(QColor(255, 176, 66), 2));
            p.drawLine(r.topLeft(), r.bottomRight());
            p.drawLine(r.topRight(), r.bottomLeft());
            break;
        }
        }

        // —— 标注框 + 名称标签 ——
        p.setBrush(QColor(255, 74, 74, 30));
        p.setPen(QPen(bad, 1));
        p.drawRect(r);

        const int tw = fm.horizontalAdvance(d.name) + 12;
        QRectF tag(r.left(), r.top() - fm.height() - 3, tw, fm.height());
        if (tag.top() < area.top())
            tag.moveTop(r.bottom() + 3);
        p.fillRect(tag, bad);
        p.setPen(Qt::white);
        p.drawText(tag, Qt::AlignCenter, d.name);
    }
}

void InspectionView::drawDimension(QPainter &p, const QRectF &area)
{
    const bool ok = m_part.dimOk;
    const QColor c = ok ? QColor(0, 224, 140) : QColor(255, 74, 74);

    qreal y = area.bottom() + 24;
    if (y > height() - 10)
        y = height() - 10;
    const QPointF p1(area.left() + 2, y);
    const QPointF p2(area.right() - 2, y);

    // 延伸线
    p.setPen(QPen(c, 1, Qt::DotLine));
    p.drawLine(QPointF(p1.x(), area.bottom() + 4), QPointF(p1.x(), y));
    p.drawLine(QPointF(p2.x(), area.bottom() + 4), QPointF(p2.x(), y));

    // 尺寸线 + 箭头
    p.setPen(QPen(c, 1));
    p.drawLine(p1, p2);
    p.drawLine(p1.x(), y - 5, p1.x(), y + 5);
    p.drawLine(p2.x(), y - 5, p2.x(), y + 5);
    p.drawLine(p1, QPointF(p1.x() + 7, y - 3));
    p.drawLine(p1, QPointF(p1.x() + 7, y + 3));
    p.drawLine(p2, QPointF(p2.x() - 7, y - 3));
    p.drawLine(p2, QPointF(p2.x() - 7, y + 3));

    // 尺寸文本
    QFont f = p.font();
    f.setPointSize(9);
    f.setBold(true);
    p.setFont(f);
    const QString text = tr("%1 %2 mm  (%3 ±%4)")
            .arg(m_part.shape == 0 ? QStringLiteral("Ø") : QStringLiteral("L"))
            .arg(m_part.outerDim, 0, 'f', 2)
            .arg(m_part.nominalDim, 0, 'f', 1)
            .arg(m_part.tol, 0, 'f', 2);
    const QFontMetrics fm(f);
    const int tw = fm.horizontalAdvance(text) + 12;
    QRectF tb((p1.x() + p2.x()) / 2.0 - tw / 2.0, y - fm.height() / 2 - 3, tw, fm.height() + 6);
    p.fillRect(tb, QColor(8, 12, 18));
    p.setPen(c);
    p.drawText(tb, Qt::AlignCenter, text);
}

void InspectionView::drawVerdict(QPainter &p)
{
    const QString text = m_part.ok ? QStringLiteral("OK") : QStringLiteral("NG");
    const QColor c = m_part.ok ? QColor(0, 214, 134) : QColor(255, 72, 72);

    QFont f = p.font();
    f.setPixelSize(qMax(30, height() / 14));
    f.setBold(true);
    p.setFont(f);
    const QFontMetrics fm(f);
    const int tw = fm.horizontalAdvance(text) + fm.height() * 6 / 5;

    QRectF br(width() / 2.0 - tw / 2.0, 38, tw, fm.height());
    p.fillRect(br, QColor(c.red(), c.green(), c.blue(), 38));
    p.setPen(QPen(c, 2));
    p.setBrush(Qt::NoBrush);
    p.drawRect(br);
    p.setPen(c);
    p.drawText(br, Qt::AlignCenter, text);
}
