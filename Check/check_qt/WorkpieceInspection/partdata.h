#ifndef PARTDATA_H
#define PARTDATA_H

#include <QObject>
#include <QString>
#include <QList>
#include <QRectF>
#include <QtMath>

// —— 缺陷种类(接入真实算法时, 将算法输出映射到该枚举) ——
enum DefectKind {
    DefectScratch = 0,   // 划痕
    DefectChip    = 1,   // 缺口
    DefectBurr    = 2,   // 毛刺
    DefectStain   = 3,   // 污渍
    DefectHole    = 4    // 孔位缺失
};

// 缺陷类别数(前 5 类为外观缺陷, 第 6 类为尺寸超差), 用于统计与帕累托图
inline int defectCategoryCount() { return 6; }
inline QString defectCategoryName(int i)
{
    static const char *names[] = { "划痕", "缺口", "毛刺", "污渍", "孔位缺失", "尺寸超差" };
    return QObject::tr(names[qBound(0, i, defectCategoryCount() - 1)]);
}

// 单个缺陷: region 为相对"标注锚区"(0~1)的归一化矩形。
// 锚区语义: 模拟演示模式 = 相机画面中控件中央的工件方区;
// 相机帧模式 = 等比缩放居中显示的帧矩形(算法按帧尺寸归一化即可)。
struct DefectItem {
    int kind = DefectScratch;
    QString name;
    QRectF region;
};

// 一个工件的检测结果
struct PartResult {
    int shape = 0;            // 0 圆形法兰  1 矩形垫板
    QString serial;           // 工件编号
    bool ok = true;           // 综合判定
    int category = -1;        // 统计用缺陷类别索引(OK 时为 -1)
    QString defectName;       // NG 时的缺陷名称(多个用顿号分隔)
    double outerDim = 0.0;    // 实测外径/长度 mm
    double nominalDim = 0.0;  // 公称尺寸
    double tol = 0.0;         // 公差
    bool dimOk = true;        // 尺寸是否合格
    int detectMs = 0;         // 检测耗时 ms
    qint64 timestampMs = 0;   // 检测时间戳
    int missingHole = -1;     // 孔位缺失的孔编号(0~5), 其余为 -1
    QList<DefectItem> defects;
};

// 法兰螺栓孔数量与角度: 画面绘制与数据生成共用, 保证孔位一致
inline int holeCount() { return 6; }
inline qreal holeAngleRad(int i) { return i * (M_PI / 3.0) - M_PI / 2.0; }

#endif // PARTDATA_H
