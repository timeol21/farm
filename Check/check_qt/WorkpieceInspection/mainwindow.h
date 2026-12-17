#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QElapsedTimer>
#include <QVector>
#include <QList>
#include <QString>

#include "partdata.h"
#include "reportgenerator.h"

class QLabel;
class QPushButton;
class QComboBox;
class QFrame;
class QGroupBox;
class QCloseEvent;
class QResizeEvent;
class QStackedWidget;
class QTableWidget;
class QTimer;
class QWidget;
class InspectionView;
class StatsPage;
class AlarmPage;
class SettingsPage;
class EventLogWidget;
class MesClient;

struct StatsData;

// 小时分桶统计(最近 24 小时): key = epoch 秒 / 3600
// 带缺陷分布后, 统计页"按小时"维度才能画出该时段的帕累托
struct HourBucket {
    qint64 key = 0;
    int total = 0;
    int ok = 0;
    QVector<int> defects;
};

// 班次分桶 ShiftStat 定义在 reportgenerator.h(与 shiftKey 同一处)

// 主窗口: 顶栏(标题/状态灯/启动/时钟/退出) + 侧边导航 + 四个页面
//   0 检测主画面  1 统计分析  2 报警记录  3 参数设置
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);

    // ================= 数据导出接口 =================
    // 面向两类调用方: ①工人点按钮 -> 走 *Dialog 版本弹保存框;
    //                 ②脚本/上位机 -> 直接调下面带 path 的版本静默落盘。
    // 统一约定: path 为空 = 弹保存对话框; 返回 false 表示无数据/用户取消/写盘失败。

    // 检测明细(最近 200 件, 含尺寸与公差)
    bool exportInspectionLog(const QString &path = QString());
    // 报警明细(委托报警页, 与其导出按钮同口径)
    bool exportAlarmLog(const QString &path = QString());
    // 周期汇总: dayCount=7 周报, 30 月报(或任意天数)
    bool exportPeriodReport(int dayCount, const QString &path = QString(),
                            const QString &title = QString());
    // 运行日志(界面事件日志: 信息/操作/注意/报警)
    bool exportEventLog(const QString &path = QString());
    // 系统日志文件(~/WorkpieceInspection.log, 现场排障用)
    bool exportSystemLog(const QString &path = QString());

public slots:
    // 界面按钮入口(带对话框)
    void exportInspectionLogDialog();
    void exportAlarmLogDialog();
    void exportWeekReportDialog();
    void exportMonthReportDialog();
    void exportEventLogDialog();
    void exportSystemLogDialog();

protected:
    void closeEvent(QCloseEvent *event) override;   // 退出需二次确认(防误触)
    void resizeEvent(QResizeEvent *event) override; // 同步息屏遮罩尺寸
    bool eventFilter(QObject *obj, QEvent *event) override; // 空闲检测(防烧屏)

private slots:
    void producePart();       // 模拟一个工件通过检测工位
    void toggleRun();
    void resetStats();
    void clearRecords();
    void tickClock();
    void onAlarmBlink();      // 未确认报警: 顶栏灯 500ms 红暗交替
    void refreshPages();      // 1Hz 节流刷新(统计页仅可见时刷新)
    void switchPage(int index);

private:
    QWidget *buildTopBar();
    QWidget *buildMainPage();
    QWidget *buildRightPanel();
    QWidget *buildBottomPanel();
    QWidget *buildTablePanel();
    QWidget *buildSideBar();

    PartResult generatePart();
    void bumpDay(const PartResult &part);    // 日桶(周报/月报数据源)
    void bumpShift(const PartResult &part);  // 班次桶(统计页班次维度)
    void bucketPart(const PartResult &part); // 小时桶(统计页小时维度)
    StatsData buildStatsData();              // 按当前维度聚合给统计页
    void saveStatsSnapshot();                // 统计快照持久化(断电/重启续算)
    void loadStatsSnapshot();
    void applyRecordFilter();                // 检测记录表: 全部/仅NG/仅OK
    void applySettings();
    void appendRecord(const PartResult &part);
    void setBigVerdict(int state);           // -1 无  0 NG  1 OK
    void setRunIndicator(bool running);
    void setAlarmActive(bool on);
    void ackAlarm();                         // 进入报警页时确认, 顶栏报警灯恢复灰色
    void beepIfEnabled();                    // NG 蜂鸣(系统蜂鸣已生效, 音效升级方案见函数内)
    void checkSpc(const PartResult &part);   // 质量停机(连续 NG / 班次良率)
    void finalizeShift(const ShiftStat &done);  // 换班: 落一份交班报表
    void onScanFinished();                   // 扫描定型后抓 NG 画面
    void logEvent(int level, const QString &text);   // 写运行日志(0信息 1操作 2注意 3报警)
    void updateYield(const QString &text, double yield); // 良率显示 + 阈值着色(仅阈值变化时重设样式)
    void polish(QWidget *w);                 // 动态属性变更后重算样式

    // —— 页面与控件 ——
    QStackedWidget *m_pages = nullptr;
    QPushButton *m_navBtns[4];
    InspectionView *m_view = nullptr;
    EventLogWidget *m_log = nullptr;

    QLabel *m_ledRun = nullptr;
    QLabel *m_ledCam = nullptr;
    QLabel *m_ledAlarm = nullptr;
    QLabel *m_lblCamText = nullptr;
    QLabel *m_lblRunState = nullptr;
    QLabel *m_lblClock = nullptr;
    QLabel *m_lblAlarmCount = nullptr;

    QLabel *m_lblBigVerdict = nullptr;
    QLabel *m_lblSerial = nullptr;
    QLabel *m_lblDefect = nullptr;
    QLabel *m_lblCost = nullptr;

    QLabel *m_lblTotal = nullptr;
    QLabel *m_lblOk = nullptr;
    QLabel *m_lblNg = nullptr;
    QLabel *m_lblYield = nullptr;
    QLabel *m_lblCycle = nullptr;
    QLabel *m_lblUptime = nullptr;

    QTableWidget *m_table = nullptr;
    QComboBox *m_recordFilter = nullptr;
    QPushButton *m_btnRun = nullptr;

    StatsPage *m_statsPage = nullptr;
    AlarmPage *m_alarmPage = nullptr;
    SettingsPage *m_settingsPage = nullptr;
    MesClient *m_mes = nullptr;

    // —— 质量停机(SPC)与 NG 抓图 ——
    int m_ngStreak = 0;              // 连续 NG 计数
    int m_spcNgStreakCfg = 0;        // 阈值(0=关闭)
    double m_spcYieldFloor = 0.0;    // 班次良率下限(0=关闭)
    bool m_spcTripped = false;       // 已触发停机(防重复弹窗)
    bool m_pendingShot = false;      // 等待扫描结束再抓图
    QString m_pendingSerial;
    QString m_pendingDefect;

    // —— 数据 ——
    QTimer *m_timer = nullptr;
    QElapsedTimer m_uptime;
    bool m_running = false;
    bool m_compact = false;          // 紧凑布局(≤620px 高的屏: 收窄右栏与判定牌)
    bool m_alarmUnacked = false;     // 有未确认报警(顶栏灯保持红色直到确认)
    bool m_alarmBlinkOn = false;     // 闪烁相位
    QTimer *m_alarmBlinkTimer = nullptr;

    // 防烧屏息屏: 10 分钟无操作盖上黑色遮罩, 触摸恢复
    QWidget *m_idleOverlay = nullptr;
    QTimer *m_idleTimer = nullptr;

    int m_serial = 0;
    int m_total = 0;
    int m_okCount = 0;
    int m_ngCount = 0;
    QVector<int> m_defectCounts;     // 6 类缺陷计数
    QVector<double> m_yieldTrend;    // 最近 120 件的累计良率
    QList<PartResult> m_history;     // 最近 200 件结果(双击记录行回放画面)
    QList<HourBucket> m_hourBuckets; // 最近 24 个有产出的小时桶
    QList<DayStat> m_dayStats;       // 最近 62 天日桶(周报/月报数据源)
    QList<ShiftStat> m_shiftStats;   // 最近 21 班(统计页班次维度)
    int m_statsDim = 0;              // 统计页当前维度(StatsPage::Dimension)
    int m_okRate = 88;               // 模拟合格率(%)
    double m_fNom = 85.0, m_fTol = 0.05;
    double m_pNom = 120.0, m_pTol = 0.10;
    bool m_statsDirty = false;

    // 持久化节流: 每件都写 ini 在 40 件/分时是纯磁盘浪费, 改为 5s 一次 + 退出时补写
    bool m_snapshotDirty = false;
    int m_snapshotTick = 0;

    // 良率着色状态(-1 未定, 0 正常, 1 预警, 2 异常), 仅变化时改样式表
    int m_yieldState = -2;

    QString m_appLogPath;
};

#endif // MAINWINDOW_H
