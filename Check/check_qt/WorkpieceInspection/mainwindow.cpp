#include "mainwindow.h"
#include "inspectionview.h"
#include "statspage.h"
#include "alarmpage.h"
#include "settingspage.h"
#include "eventlogwidget.h"
#include "mesclient.h"
#include "csvutil.h"
#include "reportgenerator.h"

#include <QAction>
#include <QApplication>
#include <QBrush>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPolygonF>
#include <QPushButton>
#include <QRandomGenerator>
#include <QResizeEvent>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStringList>
#include <QStyle>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QtMath>

// 侧边导航手绘图标(无图片资源; 提供普通/选中两种颜色, 便于随按钮状态切换)
static QIcon makeNavIcon(int index, const QColor &color)
{
    QPixmap pm(48, 48);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(color, 3);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (index) {
    case 0: {   // 相机
        p.drawRoundedRect(QRectF(6, 15, 36, 24), 4, 4);
        p.drawEllipse(QPointF(24, 27), 7, 7);
        p.drawRect(QRectF(30, 9, 9, 6));
        break;
    }
    case 1: {   // 柱状统计
        p.drawLine(QPointF(10, 38), QPointF(40, 38));
        p.drawLine(QPointF(15, 30), QPointF(15, 36));
        p.drawLine(QPointF(24, 20), QPointF(24, 36));
        p.drawLine(QPointF(33, 26), QPointF(33, 36));
        break;
    }
    case 2: {   // 报警(三角+感叹号)
        QPolygonF tri;
        tri << QPointF(24, 8) << QPointF(42, 40) << QPointF(6, 40);
        p.drawPolygon(tri);
        p.drawLine(QPointF(24, 18), QPointF(24, 29));
        p.drawPoint(QPointF(24, 34));
        break;
    }
    default: {  // 设置(滑杆)
        p.drawLine(QPointF(8, 17), QPointF(40, 17));
        p.drawLine(QPointF(8, 31), QPointF(40, 31));
        p.setBrush(color);
        p.drawEllipse(QPointF(30, 17), 4.5, 4.5);
        p.drawEllipse(QPointF(16, 31), 4.5, 4.5);
        break;
    }
    }
    p.end();

    QIcon icon;
    icon.addPixmap(pm, QIcon::Normal, QIcon::Off);
    return icon;
}

// 状态灯: 纯文本圆点, 颜色即状态
static QLabel *makeLed(const QString &color)
{
    QLabel *led = new QLabel(QStringLiteral("●"));
    led->setStyleSheet(QString("color:%1; font-size:13pt; background:transparent;").arg(color));
    led->setProperty("ledColor", color);
    return led;
}

// 报警灯 500ms 交替: 若每次都 setStyleSheet 会重复解析样式表;
// 颜色未变时直接返回, 把每秒 2 次的样式重算降为零。
static void setLed(QLabel *led, const QString &color)
{
    if (!led || led->property("ledColor").toString() == color)
        return;
    led->setProperty("ledColor", color);
    led->setStyleSheet(QString("color:%1; font-size:13pt; background:transparent;").arg(color));
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    setWindowTitle(tr("工件视觉检测系统 V1.7"));
    resize(1280, 800);
    setMinimumSize(1024, 600);   // 适配 RK3568 常见 1024×600 工控屏
    statusBar()->setSizeGripEnabled(false);
    statusBar()->showMessage(tr("就绪"));

    m_appLogPath = QDir::home().absoluteFilePath(QStringLiteral("WorkpieceInspection.log"));
    m_defectCounts.fill(0, defectCategoryCount());

    // 紧凑布局判定(与 main.cpp 的字号缩放同口径)
    if (QScreen *s = QGuiApplication::primaryScreen())
        m_compact = s->geometry().height() <= 620;

    QWidget *central = new QWidget;
    QVBoxLayout *root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_pages = new QStackedWidget;
    m_pages->addWidget(buildMainPage());          // 0 检测主画面
    m_statsPage = new StatsPage;                  // 1 统计分析
    m_pages->addWidget(m_statsPage);
    m_alarmPage = new AlarmPage;                  // 2 报警记录
    m_pages->addWidget(m_alarmPage);
    m_settingsPage = new SettingsPage;            // 3 参数设置
    m_pages->addWidget(m_settingsPage);

    QFrame *body = new QFrame;
    QHBoxLayout *bodyLay = new QHBoxLayout(body);
    bodyLay->setContentsMargins(0, 0, 0, 0);
    bodyLay->setSpacing(0);
    bodyLay->addWidget(buildSideBar());
    bodyLay->addWidget(m_pages, 1);

    root->addWidget(buildTopBar());
    root->addWidget(body, 1);
    setCentralWidget(central);

    // ================= 定时器 =================
    // 模拟生产节拍(真实项目由相机触发回调驱动, 见 producePart 的 [集成点])
    m_timer = new QTimer(this);
    m_timer->setInterval(1500);
    connect(m_timer, &QTimer::timeout, this, &MainWindow::producePart);

    QTimer *clockTimer = new QTimer(this);
    clockTimer->setInterval(1000);
    connect(clockTimer, &QTimer::timeout, this, &MainWindow::tickClock);
    clockTimer->start();
    tickClock();

    // 未确认报警闪烁定时器: 仅在报警未确认期间运行
    m_alarmBlinkTimer = new QTimer(this);
    m_alarmBlinkTimer->setInterval(500);
    connect(m_alarmBlinkTimer, &QTimer::timeout, this, &MainWindow::onAlarmBlink);

    // 防烧屏息屏遮罩: 10 分钟无触摸/按键时盖住全窗口
    m_idleOverlay = new QWidget(this);
    m_idleOverlay->setStyleSheet(QStringLiteral("background-color: rgba(0,0,0,190);"));
    QVBoxLayout *idleLay = new QVBoxLayout(m_idleOverlay);
    QLabel *idleLbl = new QLabel(tr("触摸屏幕以继续"));
    idleLbl->setAlignment(Qt::AlignCenter);
    idleLbl->setStyleSheet(QStringLiteral(
        "color:#9fb4d0; font-size:16pt; background:transparent;"));
    idleLay->addWidget(idleLbl);
    m_idleOverlay->hide();

    m_idleTimer = new QTimer(this);
    m_idleTimer->setSingleShot(true);
    m_idleTimer->setInterval(10 * 60 * 1000);
    connect(m_idleTimer, &QTimer::timeout, this, [this] {
        if (!m_idleOverlay->isVisible()) {
            m_idleOverlay->setGeometry(rect());
            m_idleOverlay->raise();
            m_idleOverlay->show();
        }
    });
    m_idleTimer->start();
    qApp->installEventFilter(this);   // 全局空闲检测(按下即重置)

    // 统计页节流刷新: 每秒最多一次, 且仅页面可见时才真正重绘图表
    QTimer *pageTimer = new QTimer(this);
    pageTimer->setInterval(1000);
    connect(pageTimer, &QTimer::timeout, this, &MainWindow::refreshPages);
    pageTimer->start();

    // 设置页"保存并应用" -> 更新节拍/合格率/公差
    connect(m_settingsPage, &SettingsPage::applied, this, &MainWindow::applySettings);

    // 统计页: 维度切换 / 周报月报导出(与主画面「导出」菜单共用同一套接口)
    connect(m_statsPage, &StatsPage::dimensionChanged, this, [this](int dim) {
        m_statsDim = dim;
        m_statsDirty = true;
        refreshPages();
        logEvent(EventLogWidget::Oper,
                 tr("统计维度切换为「%1」")
                     .arg(dim == StatsPage::DimShift ? tr("按班次")
                        : dim == StatsPage::DimWeek ? tr("按周") : tr("按小时")));
    });
    connect(m_statsPage, &StatsPage::weekReportRequested,
            this, &MainWindow::exportWeekReportDialog);
    connect(m_statsPage, &StatsPage::monthReportRequested,
            this, &MainWindow::exportMonthReportDialog);

    // 报警页双击运行期 NG 行 -> 切回主画面回放(带"回放"角标)
    connect(m_alarmPage, &AlarmPage::replayRequested, this, [this](const PartResult &part) {
        m_view->replayPart(part);
        switchPage(0);
        statusBar()->showMessage(tr("回放 %1 —— 单击画面返回实时").arg(part.serial), 5000);
    });

    // 运行日志面板的导出按钮 -> 走统一导出通道
    connect(m_log, &EventLogWidget::exportRequested, this, &MainWindow::exportEventLogDialog);

    // MES 上报客户端: 只有状态变化(成功/失败/未编译)才写日志, 不逐条刷屏
    m_mes = new MesClient(this);
    connect(m_mes, &MesClient::statusMessage, this, [this](const QString &msg) {
        logEvent(EventLogWidget::Warn, msg);
    });

    // 扫描结束 -> 若刚判 NG, 抓一张"最终画面"进 NG 图像墙
    connect(m_view, &InspectionView::scanFinished, this, &MainWindow::onScanFinished);

    // F1~F4 切页快捷键
    for (int i = 0; i < 4; ++i) {
        QShortcut *sc = new QShortcut(QKeySequence(QString("F%1").arg(i + 1)), this);
        connect(sc, &QShortcut::activated, this, [this, i] { switchPage(i); });
    }

    switchPage(0);
    applySettings();
    loadStatsSnapshot();                 // 恢复上次运行的统计与编号
    logEvent(EventLogWidget::Info,
             tr("系统启动 · V%1 · 工位 %2")
                 .arg(QApplication::applicationVersion(), m_settingsPage->camId()));
    if (m_settingsPage->autoStart())     // 设置页勾选"自动开始"时, 上电即生产
        toggleRun();
}

// ==================== 顶栏 ====================

QWidget *MainWindow::buildTopBar()
{
    QFrame *topBar = new QFrame;
    topBar->setObjectName(QStringLiteral("topBar"));
    topBar->setFixedHeight(54);
    QHBoxLayout *lay = new QHBoxLayout(topBar);
    lay->setContentsMargins(14, 5, 14, 5);
    lay->setSpacing(8);

    QLabel *title = new QLabel(tr("工件视觉检测系统"));
    title->setObjectName(QStringLiteral("appTitle"));
    QLabel *sub = new QLabel(tr("RK3568 · Qt 5.12 · V1.7"));
    sub->setObjectName(QStringLiteral("appSub"));

    m_ledCam = makeLed(QStringLiteral("#22e084"));
    m_ledRun = makeLed(QStringLiteral("#5a6a80"));
    m_ledAlarm = makeLed(QStringLiteral("#5a6a80"));
    m_lblCamText = new QLabel(tr("CAM-01 在线"));
    m_lblCamText->setObjectName(QStringLiteral("caption"));
    m_lblRunState = new QLabel(tr("已停止"));
    m_lblRunState->setObjectName(QStringLiteral("caption"));
    m_lblAlarmCount = new QLabel(tr("报警 0"));
    m_lblAlarmCount->setObjectName(QStringLiteral("caption"));
    m_lblClock = new QLabel;
    m_lblClock->setObjectName(QStringLiteral("clockLbl"));

    // 启动/停止放在顶栏: 任何页面都能一键停机, 不必先切回主画面
    m_btnRun = new QPushButton(tr("启动检测"));
    m_btnRun->setObjectName(QStringLiteral("btnRun"));
    m_btnRun->setFixedHeight(32);
    m_btnRun->setMinimumWidth(92);
    m_btnRun->setProperty("running", false);
    connect(m_btnRun, &QPushButton::clicked, this, &MainWindow::toggleRun);

    QPushButton *btnExit = new QPushButton(tr("退出"));
    btnExit->setObjectName(QStringLiteral("btnExit"));
    btnExit->setFixedHeight(32);
    btnExit->setMinimumWidth(56);
    connect(btnExit, &QPushButton::clicked, this, &MainWindow::close);

    lay->addWidget(title);
    lay->addWidget(sub);
    lay->addStretch(1);
    lay->addWidget(m_ledCam);
    lay->addWidget(m_lblCamText);
    lay->addSpacing(6);
    lay->addWidget(m_ledRun);
    lay->addWidget(m_lblRunState);
    lay->addSpacing(6);
    lay->addWidget(m_ledAlarm);
    lay->addWidget(m_lblAlarmCount);
    lay->addSpacing(10);
    lay->addWidget(m_btnRun);
    lay->addSpacing(10);
    lay->addWidget(m_lblClock);
    lay->addSpacing(6);
    lay->addWidget(btnExit);
    return topBar;
}

// ==================== 侧边导航 ====================

QWidget *MainWindow::buildSideBar()
{
    QFrame *side = new QFrame;
    side->setObjectName(QStringLiteral("sideBar"));
    side->setFixedWidth(148);
    QVBoxLayout *lay = new QVBoxLayout(side);
    lay->setContentsMargins(8, 14, 8, 12);
    lay->setSpacing(8);

    const QString names[4] = { tr("检测主画面"), tr("统计分析"),
                               tr("报警记录"), tr("参数设置") };
    for (int i = 0; i < 4; ++i) {
        QPushButton *b = new QPushButton(names[i]);
        b->setObjectName(QStringLiteral("navBtn"));
        b->setCheckable(true);
        b->setMinimumHeight(52);
        b->setToolTip(tr("快捷键 F%1").arg(i + 1));
        // 普通态灰蓝图标, 选中态白色图标
        QIcon icon = makeNavIcon(i, QColor(0x9d, 0xb1, 0xcc));
        icon.addPixmap(makeNavIcon(i, QColor(0xff, 0xff, 0xff)).pixmap(48, 48),
                       QIcon::Normal, QIcon::On);
        b->setIcon(icon);
        b->setIconSize(QSize(30, 30));
        connect(b, &QPushButton::clicked, this, [this, i] { switchPage(i); });
        lay->addWidget(b);
        m_navBtns[i] = b;
    }
    lay->addStretch();

    QLabel *ver = new QLabel(tr("V1.7\nRK3568"));
    ver->setObjectName(QStringLiteral("sideVer"));
    ver->setAlignment(Qt::AlignHCenter);
    lay->addWidget(ver);
    return side;
}

void MainWindow::switchPage(int index)
{
    if (index < 0 || index >= m_pages->count())
        return;
    m_pages->setCurrentIndex(index);
    for (int i = 0; i < 4; ++i)
        m_navBtns[i]->setChecked(i == index);
    if (index == 2 && m_alarmUnacked)
        ackAlarm();              // 查看报警页即为确认(工业 HMI 惯例)
    if (index == 1) {            // 进入统计页立即刷新一次
        m_statsDirty = true;
        refreshPages();
    }
}

// ==================== 检测主画面 ====================

QWidget *MainWindow::buildMainPage()
{
    QWidget *page = new QWidget;
    QVBoxLayout *root = new QVBoxLayout(page);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(6);

    QHBoxLayout *mid = new QHBoxLayout;
    mid->setSpacing(6);

    QGroupBox *gbView = new QGroupBox(tr("相机画面 / 检测结果显示"));
    QVBoxLayout *vl = new QVBoxLayout(gbView);
    vl->setContentsMargins(4, 2, 4, 4);
    m_view = new InspectionView;
    vl->addWidget(m_view);
    mid->addWidget(gbView, 1);

    mid->addWidget(buildRightPanel());

    root->addLayout(mid, 3);
    root->addWidget(buildBottomPanel(), 2);
    return page;
}

QWidget *MainWindow::buildRightPanel()
{
    QWidget *w = new QWidget;
    w->setFixedWidth(m_compact ? 214 : 232);   // 单行统计格后可再收窄, 宽度让给画面与记录
    QVBoxLayout *lay = new QVBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    // —— 当前判定(全屏最高优先级的视觉焦点) ——
    QGroupBox *gbNow = new QGroupBox(tr("当前判定"));
    QVBoxLayout *l1 = new QVBoxLayout(gbNow);
    l1->setContentsMargins(8, 2, 8, 6);
    l1->setSpacing(6);

    m_lblBigVerdict = new QLabel(tr("—"));
    m_lblBigVerdict->setObjectName(QStringLiteral("bigVerdict"));
    m_lblBigVerdict->setAlignment(Qt::AlignCenter);
    m_lblBigVerdict->setMinimumHeight(m_compact ? 54 : 72);
    m_lblBigVerdict->setProperty("vState", -99);   // 强制首次必然着色
    setBigVerdict(-1);

    auto cap = [](const QString &t) {
        QLabel *l = new QLabel(t);
        l->setObjectName(QStringLiteral("caption"));
        return l;
    };
    m_lblSerial = new QLabel(QStringLiteral("—"));
    m_lblDefect = new QLabel(QStringLiteral("—"));
    m_lblCost = new QLabel(QStringLiteral("—"));
    QLabel *const values[3] = { m_lblSerial, m_lblDefect, m_lblCost };
    for (int i = 0; i < 3; ++i) {
        values[i]->setObjectName(QStringLiteral("valueSm"));
        values[i]->setTextInteractionFlags(Qt::TextSelectableByMouse);  // 便于抄编号
    }

    QGridLayout *g1 = new QGridLayout;
    g1->setHorizontalSpacing(8);
    g1->setVerticalSpacing(4);
    g1->addWidget(cap(tr("编号")), 0, 0);
    g1->addWidget(m_lblSerial, 0, 1);
    g1->addWidget(cap(tr("缺陷")), 1, 0);
    g1->addWidget(m_lblDefect, 1, 1);
    g1->addWidget(cap(tr("耗时")), 2, 0);
    g1->addWidget(m_lblCost, 2, 1);
    g1->setColumnStretch(1, 1);

    l1->addWidget(m_lblBigVerdict);
    l1->addLayout(g1);

    // —— 检测统计(单行格: 左标签 + 右数值, 比上下两行省约 70px 纵向空间) ——
    QGroupBox *gbStat = new QGroupBox(tr("检测统计"));
    QGridLayout *cells = new QGridLayout(gbStat);
    cells->setContentsMargins(8, 2, 8, 6);
    cells->setSpacing(4);

    auto addCell = [&cells](int row, int col, const QString &caption, QLabel **out) {
        QFrame *cell = new QFrame;
        cell->setObjectName(QStringLiteral("statCell"));
        QHBoxLayout *cl = new QHBoxLayout(cell);
        cl->setContentsMargins(7, 2, 7, 2);
        cl->setSpacing(4);
        QLabel *c = new QLabel(caption);
        c->setObjectName(QStringLiteral("caption"));
        QLabel *v = new QLabel(QStringLiteral("0"));
        v->setObjectName(QStringLiteral("statValue"));
        v->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        cl->addWidget(c);
        cl->addStretch(1);
        cl->addWidget(v);
        cell->setMinimumHeight(24);
        cells->addWidget(cell, row, col);
        *out = v;
    };
    addCell(0, 0, tr("总数"), &m_lblTotal);
    addCell(0, 1, tr("节拍"), &m_lblCycle);
    addCell(1, 0, tr("OK"), &m_lblOk);
    addCell(1, 1, tr("NG"), &m_lblNg);
    addCell(2, 0, tr("良率"), &m_lblYield);
    addCell(2, 1, tr("时长"), &m_lblUptime);
    m_lblCycle->setToolTip(tr("件 / 分"));
    m_lblOk->setStyleSheet(QStringLiteral("color:#37d99c;"));
    m_lblNg->setStyleSheet(QStringLiteral("color:#ff5f5f;"));
    cells->setColumnStretch(0, 1);
    cells->setColumnStretch(1, 1);

    lay->addWidget(gbNow);
    lay->addWidget(gbStat);
    lay->addStretch(1);
    return w;
}

QWidget *MainWindow::buildBottomPanel()
{
    QWidget *w = new QWidget;
    QHBoxLayout *lay = new QHBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    lay->addWidget(buildTablePanel(), 1);

    // 运行日志与检测记录并排常驻: 工人不必切页就能看到"刚刚发生了什么"
    m_log = new EventLogWidget;
    m_log->setFixedWidth(m_compact ? 262 : 300);
    lay->addWidget(m_log);
    return w;
}

QWidget *MainWindow::buildTablePanel()
{
    QGroupBox *gbTable = new QGroupBox(tr("检测记录 (最近 200 条 · 双击回放)"));
    QVBoxLayout *vl = new QVBoxLayout(gbTable);
    vl->setContentsMargins(4, 2, 4, 4);
    vl->setSpacing(4);

    m_table = new QTableWidget(0, 6);
    m_table->setHorizontalHeaderLabels(QStringList()
        << tr("时间") << tr("工件编号") << tr("判定")
        << tr("缺陷类型") << tr("尺寸(mm)") << tr("耗时(ms)"));
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setAlternatingRowColors(true);
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);                    // 固定行高, 免去逐行文本换行测量
    m_table->setTextElideMode(Qt::ElideRight);
    m_table->verticalHeader()->setDefaultSectionSize(26);
    vl->addWidget(m_table, 1);

    // 双击记录行 -> 在相机画面回放该工件的检测过程(带"回放"角标)
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (row >= 0 && row < m_history.size()) {
            m_view->replayPart(m_history.at(row));
            statusBar()->showMessage(tr("回放 %1 —— 单击画面返回实时")
                                         .arg(m_history.at(row).serial), 5000);
        }
    });

    // 右键菜单: 回放 / 复制工件编号(追溯单据粘贴用)
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &QTableWidget::customContextMenuRequested, this,
            [this](const QPoint &pos) {
        const int row = m_table->rowAt(pos.y());
        if (row < 0 || row >= m_history.size())
            return;
        QMenu menu(this);
        QAction *actReplay = menu.addAction(tr("回放该画面"));
        QAction *actCopy = menu.addAction(tr("复制工件编号"));
        QAction *chosen = menu.exec(m_table->viewport()->mapToGlobal(pos));
        if (chosen == actReplay) {
            m_view->replayPart(m_history.at(row));
            statusBar()->showMessage(tr("回放 %1 —— 单击画面返回实时")
                                         .arg(m_history.at(row).serial), 5000);
        } else if (chosen == actCopy) {
            QApplication::clipboard()->setText(m_history.at(row).serial);
            statusBar()->showMessage(tr("已复制 %1")
                                         .arg(m_history.at(row).serial), 2000);
        }
    });

    // —— 工具行: 筛选 + 导出/下载 + 记录维护 ——
    QHBoxLayout *tools = new QHBoxLayout;
    tools->setSpacing(6);

    QLabel *lblFilter = new QLabel(tr("筛选"));
    lblFilter->setObjectName(QStringLiteral("caption"));
    m_recordFilter = new QComboBox;
    m_recordFilter->addItems(QStringList() << tr("全部记录") << tr("仅 NG") << tr("仅 OK"));
    m_recordFilter->setFixedWidth(104);
    connect(m_recordFilter, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::applyRecordFilter);

    // 一个按钮收拢全部导出动作: 现场工位寸土寸金, 不摆一排按钮
    QPushButton *btnExport = new QPushButton(tr("导出 / 下载"));
    btnExport->setFixedHeight(30);
    btnExport->setMinimumWidth(104);
    QMenu *menu = new QMenu(btnExport);
    QAction *actInsp = menu->addAction(tr("检测记录明细 (CSV)"));
    QAction *actAlarm = menu->addAction(tr("报警记录明细 (CSV)"));
    menu->addSeparator();
    QAction *actWeek = menu->addAction(tr("本周汇总报表 (CSV)"));
    QAction *actMonth = menu->addAction(tr("本月汇总报表 (CSV)"));
    menu->addSeparator();
    QAction *actEvent = menu->addAction(tr("运行日志 (CSV)"));
    QAction *actSyslog = menu->addAction(tr("系统日志文件 (.log)"));
    btnExport->setMenu(menu);

    connect(actInsp, &QAction::triggered, this, &MainWindow::exportInspectionLogDialog);
    connect(actAlarm, &QAction::triggered, this, &MainWindow::exportAlarmLogDialog);
    connect(actWeek, &QAction::triggered, this, &MainWindow::exportWeekReportDialog);
    connect(actMonth, &QAction::triggered, this, &MainWindow::exportMonthReportDialog);
    connect(actEvent, &QAction::triggered, this, &MainWindow::exportEventLogDialog);
    connect(actSyslog, &QAction::triggered, this, &MainWindow::exportSystemLogDialog);

    QPushButton *btnReset = new QPushButton(tr("复位统计"));
    QPushButton *btnClear = new QPushButton(tr("清空记录"));
    btnReset->setFixedHeight(30);
    btnClear->setFixedHeight(30);
    connect(btnReset, &QPushButton::clicked, this, &MainWindow::resetStats);
    connect(btnClear, &QPushButton::clicked, this, &MainWindow::clearRecords);

    tools->addWidget(lblFilter);
    tools->addWidget(m_recordFilter);
    tools->addStretch(1);
    tools->addWidget(btnExport);
    tools->addWidget(btnReset);
    tools->addWidget(btnClear);
    vl->addLayout(tools);

    return gbTable;
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    if (m_idleOverlay)
        m_idleOverlay->setGeometry(rect());
}

bool MainWindow::eventFilter(QObject *obj, QEvent *event)
{
    // 全局空闲检测: 任何按下都重置息屏计时;
    // 息屏中的首次按下仅用于唤醒(吞掉, 防误触下面的控件)
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::KeyPress:
        if (m_idleOverlay && m_idleOverlay->isVisible()) {
            m_idleOverlay->hide();
            m_idleTimer->start();
            return true;
        }
        m_idleTimer->start();
        break;
    default:
        break;
    }
    return QMainWindow::eventFilter(obj, event);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    const QMessageBox::StandardButton b = QMessageBox::question(
                this, tr("退出确认"), tr("确认退出检测系统?"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (b == QMessageBox::Yes) {
        saveStatsSnapshot();          // 退出前补写一次, 统计不丢
        m_timer->stop();
        event->accept();
    } else {
        event->ignore();
    }
}

// ==================== 统计快照(断电/重启续算) ====================

void MainWindow::saveStatsSnapshot()
{
    QSettings s;
    s.setValue("stats/total", m_total);
    s.setValue("stats/ok", m_okCount);
    s.setValue("stats/ng", m_ngCount);
    s.setValue("stats/serial", m_serial);       // 编号跨重启连续, 不重复
    QVariantList dc;
    for (int i = 0; i < m_defectCounts.size(); ++i)
        dc << m_defectCounts.at(i);
    s.setValue("stats/defectCounts", dc);

    // 小时桶 / 班次桶: key:total:ok:d0,d1,... (第 4 段起为缺陷分布, 旧版快照无此段)
    auto joinDefects = [](const QVector<int> &v) {
        QStringList out;
        for (int i = 0; i < v.size(); ++i)
            out << QString::number(v.at(i));
        return out.join(QLatin1Char(','));
    };

    QVariantList hb;
    for (int i = 0; i < m_hourBuckets.size(); ++i) {
        const HourBucket &b = m_hourBuckets.at(i);
        hb << QStringLiteral("%1:%2:%3:%4")
              .arg(b.key).arg(b.total).arg(b.ok).arg(joinDefects(b.defects));
    }
    s.setValue("stats/hourBuckets", hb);

    QVariantList sb;
    for (int i = 0; i < m_shiftStats.size(); ++i) {
        const ShiftStat &b = m_shiftStats.at(i);
        sb << QStringLiteral("%1|%2|%3|%4")
              .arg(b.key).arg(b.total).arg(b.ok).arg(joinDefects(b.defects));
    }
    s.setValue("stats/shiftStats", sb);

    // 日桶: date|total|ok|ng|d0,d1,...
    QVariantList ds;
    for (int i = 0; i < m_dayStats.size(); ++i) {
        const DayStat &d = m_dayStats.at(i);
        QStringList df;
        for (int k = 0; k < d.defects.size(); ++k)
            df << QString::number(d.defects.at(k));
        ds << QStringLiteral("%1|%2|%3|%4|%5")
              .arg(d.date).arg(d.total).arg(d.ok).arg(d.ng).arg(df.join(QLatin1Char(',')));
    }
    s.setValue("stats/dayStats", ds);
    m_snapshotDirty = false;
}

void MainWindow::loadStatsSnapshot()
{
    QSettings s;
    m_total = s.value("stats/total", 0).toInt();
    m_okCount = s.value("stats/ok", 0).toInt();
    m_ngCount = s.value("stats/ng", 0).toInt();
    m_serial = s.value("stats/serial", 0).toInt();

    const QVariantList dc = s.value("stats/defectCounts").toList();
    for (int i = 0; i < m_defectCounts.size() && i < dc.size(); ++i)
        m_defectCounts[i] = dc.at(i).toInt();

    // 缺陷分布串解析(旧快照没有该段, 解析为空即可, 不影响其余字段)
    auto parseDefects = [](const QString &s) {
        QVector<int> out;
        out.fill(0, defectCategoryCount());
        if (s.isEmpty())
            return out;
        const QStringList df = s.split(QLatin1Char(','));
        for (int k = 0; k < out.size() && k < df.size(); ++k)
            out[k] = df.at(k).toInt();
        return out;
    };

    m_hourBuckets.clear();
    const QVariantList hb = s.value("stats/hourBuckets").toList();
    for (int i = 0; i < hb.size(); ++i) {
        const QStringList parts = hb.at(i).toString().split(QLatin1Char(':'));
        if (parts.size() < 3)                    // 旧格式: key:total:ok
            continue;
        HourBucket b;
        b.key = parts.at(0).toLongLong();
        b.total = parts.at(1).toInt();
        b.ok = parts.at(2).toInt();
        b.defects = parseDefects(parts.size() >= 4 ? parts.at(3) : QString());
        if (b.total > 0)
            m_hourBuckets.append(b);
    }
    while (m_hourBuckets.size() > 24)
        m_hourBuckets.removeFirst();

    // 班次桶(统计页班次维度): key|total|ok|d0,d1,...
    m_shiftStats.clear();
    const QVariantList sb = s.value("stats/shiftStats").toList();
    for (int i = 0; i < sb.size(); ++i) {
        const QStringList parts = sb.at(i).toString().split(QLatin1Char('|'));
        if (parts.size() < 3)
            continue;
        ShiftStat b;
        b.key = parts.at(0).toLongLong();
        b.total = parts.at(1).toInt();
        b.ok = parts.at(2).toInt();
        b.defects = parseDefects(parts.size() >= 4 ? parts.at(3) : QString());
        if (b.total > 0)
            m_shiftStats.append(b);
    }
    while (m_shiftStats.size() > 21)
        m_shiftStats.removeFirst();

    // 日桶(周报/月报数据源): 最多保留 62 天
    m_dayStats.clear();
    const QVariantList ds = s.value("stats/dayStats").toList();
    for (int i = 0; i < ds.size(); ++i) {
        const QStringList parts = ds.at(i).toString().split(QLatin1Char('|'));
        if (parts.size() < 5)
            continue;
        DayStat d;
        d.date = parts.at(0);
        d.total = parts.at(1).toInt();
        d.ok = parts.at(2).toInt();
        d.ng = parts.at(3).toInt();
        d.defects.fill(0, defectCategoryCount());
        const QStringList df = parts.at(4).split(QLatin1Char(','));
        for (int k = 0; k < d.defects.size() && k < df.size(); ++k)
            d.defects[k] = df.at(k).toInt();
        if (d.total > 0)
            m_dayStats.append(d);
    }
    while (m_dayStats.size() > 62)
        m_dayStats.removeFirst();

    // 恢复面板显示
    m_lblTotal->setNum(m_total);
    m_lblOk->setNum(m_okCount);
    m_lblNg->setNum(m_ngCount);
    const double yield = m_total > 0 ? 100.0 * m_okCount / m_total : -1.0;
    updateYield(m_total > 0
                ? QString::number(yield, 'f', 1) + QStringLiteral("%")
                : QStringLiteral("—"), yield);
    m_statsDirty = true;
}

// ==================== 数据引擎(模拟) ====================

PartResult MainWindow::generatePart()
{
    // ===== [集成点] 真实检测算法 =====
    // 接入真实系统时, 用相机帧 + 检测结果替换本函数:
    //   1) 相机帧来自采集线程(见 README「接入真实相机」)
    //   2) 外观缺陷: OpenCV 阈值分割+轮廓分析, 或 RKNN 模型推理(见 README)
    //   3) 尺寸: 像素当量标定后换算为 mm, 与设置页公差比较
    // 并把 m_view->showPart(part) 的 part 换成真实结果即可, 界面无需改动。
    QRandomGenerator *rng = QRandomGenerator::global();

    PartResult r;
    r.shape = (m_serial % 2 == 0) ? 0 : 1;
    r.serial = QStringLiteral("WP-%1").arg(++m_serial, 6, 10, QChar('0'));
    r.detectMs = 16 + int(rng->bounded(30));
    r.timestampMs = QDateTime::currentMSecsSinceEpoch();
    r.nominalDim = (r.shape == 0) ? m_fNom : m_pNom;
    r.tol = (r.shape == 0) ? m_fTol : m_pTol;
    r.outerDim = r.nominalDim + (rng->generateDouble() - 0.5) * 1.6 * r.tol;
    r.dimOk = true;

    if (rng->bounded(100) >= m_okRate) {
        // —— 生成 NG 工件 ——
        r.ok = false;
        int di = int(rng->bounded(defectCategoryCount()));
        if (r.shape != 0 && di == 4)
            di = 5;   // 矩形垫板无螺栓孔, "孔位缺失"改为"尺寸超差"
        r.category = di;
        r.defectName = defectCategoryName(di);

        if (di == 5) {                       // 尺寸超差
            r.dimOk = false;
            const double dev = r.tol * (1.5 + rng->generateDouble() * 2.0);
            r.outerDim = r.nominalDim + (rng->bounded(2) ? dev : -dev);
        } else if (di == 4) {                // 孔位缺失
            r.missingHole = int(rng->bounded(holeCount()));
            const qreal a = holeAngleRad(r.missingHole);
            DefectItem it;
            it.kind = DefectHole;
            it.name = defectCategoryName(4);
            it.region = QRectF(0.5 + 0.34 * qCos(a) - 0.085,
                               0.5 + 0.34 * qSin(a) - 0.085, 0.17, 0.17);
            r.defects.append(it);
        } else {                             // 划痕/缺口/毛刺/污渍
            const int count = (rng->bounded(100) < 30) ? 2 : 1;
            QStringList names;
            for (int i = 0; i < count; ++i) {
                DefectItem it;
                it.kind = int(rng->bounded(4));
                it.name = defectCategoryName(it.kind);
                if (names.contains(it.name))
                    continue;
                names << it.name;
                it.region = QRectF(0.20 + rng->generateDouble() * 0.45,
                                   0.28 + rng->generateDouble() * 0.30,
                                   0.12 + rng->generateDouble() * 0.08,
                                   0.10 + rng->generateDouble() * 0.08);
                r.defects.append(it);
            }
            r.defectName = names.join(QStringLiteral("、"));
        }
    }
    return r;
}

// 小时桶: 统计页「按小时」维度的数据源
void MainWindow::bucketPart(const PartResult &part)
{
    const qint64 hourKey = QDateTime::currentSecsSinceEpoch() / 3600;
    if (m_hourBuckets.isEmpty() || m_hourBuckets.last().key != hourKey) {
        HourBucket nb;
        nb.key = hourKey;
        nb.defects.fill(0, defectCategoryCount());
        m_hourBuckets.append(nb);
        while (m_hourBuckets.size() > 24)
            m_hourBuckets.removeFirst();
    }

    HourBucket &b = m_hourBuckets.last();
    b.total++;
    if (part.ok) {
        b.ok++;
    } else if (part.category >= 0 && part.category < b.defects.size()) {
        b.defects[part.category]++;
    }
}

// 班次桶: 统计页「按班次」维度。三班制, 口径统一由 Report::shiftKey 给出,
// 界面与报表不会各算一套。时钟大幅回拨属于异常工况, 此处按"开新桶"处理。
void MainWindow::bumpShift(const PartResult &part)
{
    const qint64 key = Report::shiftKey(QDateTime::currentSecsSinceEpoch());

    if (m_shiftStats.isEmpty() || m_shiftStats.last().key != key) {
        if (!m_shiftStats.isEmpty())
            finalizeShift(m_shiftStats.last());   // 上一班结束, 先留档再开新班
        ShiftStat ns;
        ns.key = key;
        ns.defects.fill(0, defectCategoryCount());
        m_shiftStats.append(ns);
        while (m_shiftStats.size() > 21)
            m_shiftStats.removeFirst();
    }

    ShiftStat &s = m_shiftStats.last();
    s.total++;
    if (part.ok) {
        s.ok++;
    } else if (part.category >= 0 && part.category < s.defects.size()) {
        s.defects[part.category]++;
    }
}

// 日桶: 周报/月报的数据源。跨天自动开新桶, 最多保留 62 天(约两个月)
void MainWindow::bumpDay(const PartResult &part)
{
    const QString today = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));

    DayStat *d = nullptr;
    for (int i = m_dayStats.size() - 1; i >= 0; --i) {
        if (m_dayStats.at(i).date == today) {
            d = &m_dayStats[i];
            break;
        }
    }
    if (!d) {
        DayStat ns;
        ns.date = today;
        ns.defects.fill(0, defectCategoryCount());
        m_dayStats.append(ns);
        while (m_dayStats.size() > 62)
            m_dayStats.removeFirst();
        d = &m_dayStats.last();
    }

    d->total++;
    if (part.ok) {
        d->ok++;
    } else {
        d->ng++;
        if (part.category >= 0 && part.category < d->defects.size())
            d->defects[part.category]++;
    }
}

// 按统计页当前维度聚合一份快照。之所以放在主窗口而不是统计页:
// 时间口径与原始桶都在数据层, 页面只负责画。
StatsData MainWindow::buildStatsData()
{
    StatsData d;
    d.total = m_total;
    d.ok = m_okCount;
    d.ng = m_ngCount;
    d.defectCounts = m_defectCounts;
    d.yieldTrend = m_yieldTrend;
    d.seriesDefects.fill(0, defectCategoryCount());

    const int dim = m_statsDim;

    // 三个维度统一原则: 无产出的时间片直接跳过。
    // 若把停机时段画成 0% 良率, 曲线会出现与质量无关的假性暴跌。
    if (dim == StatsPage::DimShift) {
        for (int i = 0; i < m_shiftStats.size(); ++i) {
            const ShiftStat &s = m_shiftStats.at(i);
            if (s.total <= 0)
                continue;
            d.seriesYield.append(100.0 * s.ok / s.total);
            d.seriesLabels << Report::shiftLabel(s.key);
            for (int k = 0; k < d.seriesDefects.size() && k < s.defects.size(); ++k)
                d.seriesDefects[k] += s.defects.at(k);
        }
    } else if (dim == StatsPage::DimWeek) {
        const QList<SeriesPoint> pts = Report::weeklySeries(
                    m_dayStats, QDate::currentDate(), 8);
        for (int i = 0; i < pts.size(); ++i) {
            const SeriesPoint &p = pts.at(i);
            if (p.total <= 0)
                continue;
            d.seriesYield.append(p.yieldPct());
            d.seriesLabels << p.label;
            for (int k = 0; k < d.seriesDefects.size() && k < p.defects.size(); ++k)
                d.seriesDefects[k] += p.defects.at(k);
        }
    } else {
        for (int i = 0; i < m_hourBuckets.size(); ++i) {
            const HourBucket &b = m_hourBuckets.at(i);
            if (b.total <= 0)
                continue;
            d.seriesYield.append(100.0 * b.ok / b.total);
            d.seriesLabels << QDateTime::fromSecsSinceEpoch(b.key * 3600)
                              .toString(QStringLiteral("HH:00"));
            for (int k = 0; k < d.seriesDefects.size() && k < b.defects.size(); ++k)
                d.seriesDefects[k] += b.defects.at(k);
        }
    }
    return d;
}

void MainWindow::producePart()
{
    const PartResult part = generatePart();

    // 历史缓存(供双击记录行回放, 与记录表同序: 最新在最前)
    m_history.prepend(part);
    while (m_history.size() > 200)
        m_history.removeLast();

    // —— 统计 ——
    m_total++;
    if (part.ok) {
        ++m_okCount;
    } else {
        ++m_ngCount;
        if (part.category >= 0 && part.category < m_defectCounts.size())
            m_defectCounts[part.category]++;
    }
    bucketPart(part);
    bumpShift(part);
    bumpDay(part);
    m_yieldTrend.append(100.0 * m_okCount / m_total);
    if (m_yieldTrend.size() > 120)
        m_yieldTrend.remove(0, m_yieldTrend.size() - 120);
    m_statsDirty = true;

    // —— 画面与面板(回放态挂起画面更新, 生产统计不受影响) ——
    if (!m_view->isReplaying())
        m_view->showPart(part);
    m_lblSerial->setText(part.serial);
    m_lblCost->setText(QString::number(part.detectMs) + QStringLiteral(" ms"));
    if (part.ok) {
        setBigVerdict(1);
        m_lblDefect->setText(QStringLiteral("—"));
    } else {
        setBigVerdict(0);
        m_lblDefect->setText(part.defectName);
    }

    m_lblTotal->setNum(m_total);
    m_lblOk->setNum(m_okCount);
    m_lblNg->setNum(m_ngCount);
    const double yield = 100.0 * m_okCount / m_total;
    updateYield(QString::number(yield, 'f', 1) + QStringLiteral("%"), yield);

    appendRecord(part);

    // —— 连续 NG 计数(SPC 判据) + NG 抓图排队 ——
    if (part.ok) {
        m_ngStreak = 0;
    } else {
        ++m_ngStreak;
        m_pendingShot = true;        // 画面扫描定型后再抓, 避免抓到扫描线
        m_pendingSerial = part.serial;
        m_pendingDefect = part.defectName;
    }

    // 统计快照改为 5s 聚合写盘(见 refreshPages), 这里只置脏标记
    m_snapshotDirty = true;

    // —— NG 报警 ——
    if (!part.ok) {
        m_alarmPage->addAlarm(part);
        setAlarmActive(true);    // 顶栏灯保持红色, 直到人员进入报警页确认
        beepIfEnabled();
        logEvent(EventLogWidget::Alarm,
                 QStringLiteral("%1 · %2").arg(part.serial, part.defectName));
    }

    // —— 上位机上报(失败只进内存队列, 不阻塞检测节拍) ——
    m_mes->reportPart(part, m_settingsPage->camId());

    // —— 质量停机判定 ——
    checkSpc(part);
}

void MainWindow::appendRecord(const PartResult &part)
{
    // 一次插入 6 个单元格: 期间关闭重绘, 避免逐格触发视图更新
    m_table->setUpdatesEnabled(false);
    m_table->insertRow(0);

    const QColor okC(53, 217, 154);
    const QColor ngC(255, 99, 99);
    auto setItem = [this](int col, const QString &text, const QColor *color) {
        QTableWidgetItem *it = new QTableWidgetItem(text);
        it->setTextAlignment(Qt::AlignCenter);
        it->setFlags(it->flags() & ~Qt::ItemIsEditable);
        if (color)
            it->setForeground(QBrush(*color));
        m_table->setItem(0, col, it);
    };

    setItem(0, QDateTime::fromMSecsSinceEpoch(part.timestampMs)
                .toString(QStringLiteral("MM-dd hh:mm")),
            static_cast<const QColor *>(nullptr));
    setItem(1, part.serial, static_cast<const QColor *>(nullptr));
    setItem(2, part.ok ? QStringLiteral("OK") : QStringLiteral("NG"),
            part.ok ? &okC : &ngC);
    setItem(3, part.ok ? QStringLiteral("—") : part.defectName,
            part.ok ? static_cast<const QColor *>(nullptr) : &ngC);
    setItem(4, QString::number(part.outerDim, 'f', 2),
            part.dimOk ? static_cast<const QColor *>(nullptr) : &ngC);
    setItem(5, QString::number(part.detectMs), static_cast<const QColor *>(nullptr));

    // 新行遵守当前筛选
    const int f = m_recordFilter ? m_recordFilter->currentIndex() : 0;
    if (f == 1 && part.ok)
        m_table->setRowHidden(0, true);      // 仅 NG, 隐藏 OK 行
    else if (f == 2 && !part.ok)
        m_table->setRowHidden(0, true);      // 仅 OK, 隐藏 NG 行

    while (m_table->rowCount() > 200)
        m_table->removeRow(m_table->rowCount() - 1);
    m_table->setUpdatesEnabled(true);
}

void MainWindow::applyRecordFilter()
{
    const int f = m_recordFilter->currentIndex();   // 0 全部  1 仅NG  2 仅OK
    for (int r = 0; r < m_table->rowCount(); ++r) {
        QTableWidgetItem *it = m_table->item(r, 2); // 判定列
        const QString verdict = it ? it->text() : QString();
        bool match = true;
        if (f == 1)
            match = (verdict == QStringLiteral("NG"));
        else if (f == 2)
            match = (verdict == QStringLiteral("OK"));
        m_table->setRowHidden(r, !match);
    }
}

// ==================== 控制 ====================

void MainWindow::toggleRun()
{
    if (m_running) {
        m_timer->stop();
        m_running = false;
        m_btnRun->setText(tr("启动检测"));
        m_btnRun->setProperty("running", false);
        polish(m_btnRun);
        setRunIndicator(false);
        statusBar()->showMessage(tr("检测已停止"), 3000);
        logEvent(EventLogWidget::Oper, tr("检测已停止 · 累计 %1 件").arg(m_total));
    } else {
        m_running = true;
        m_spcTripped = false;       // 人工点启动 = 已确认停机原因, 重新开始计数
        m_ngStreak = 0;
        if (!m_uptime.isValid())
            m_uptime.start();
        m_timer->start();
        m_btnRun->setText(tr("停止检测"));
        m_btnRun->setProperty("running", true);
        polish(m_btnRun);
        setRunIndicator(true);
        statusBar()->showMessage(tr("检测运行中…"), 3000);
        logEvent(EventLogWidget::Oper,
                 tr("检测开始 · 节拍 %1 ms").arg(m_settingsPage->cycleMs()));
    }
}

void MainWindow::resetStats()
{
    // 复位会清零统计并覆写持久化快照(班次良率不可恢复), 需二次确认
    const QMessageBox::StandardButton btn = QMessageBox::question(
                this, tr("复位统计"),
                tr("确认复位全部统计数据?\n(统计快照与周/月报表数据将一并清零, 工件编号保持连续)"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (btn != QMessageBox::Yes)
        return;

    m_total = m_okCount = m_ngCount = 0;
    m_defectCounts.fill(0);
    m_yieldTrend.clear();
    m_hourBuckets.clear();
    m_shiftStats.clear();
    m_dayStats.clear();
    m_lblTotal->setNum(0);
    m_lblOk->setNum(0);
    m_lblNg->setNum(0);
    updateYield(QStringLiteral("—"), -1.0);
    m_statsDirty = true;
    saveStatsSnapshot();         // 快照一并清零
    refreshPages();
    statusBar()->showMessage(tr("统计已复位"), 3000);
    logEvent(EventLogWidget::Oper, tr("统计已复位(周/月汇总数据同时清零)"));
}

void MainWindow::clearRecords()
{
    m_table->setRowCount(0);
    m_history.clear();
    statusBar()->showMessage(tr("检测记录已清空"), 3000);
    logEvent(EventLogWidget::Oper, tr("检测记录已清空"));
}

void MainWindow::applySettings()
{
    m_timer->setInterval(m_settingsPage->cycleMs());
    m_okRate = m_settingsPage->okRate();
    m_fNom = m_settingsPage->flangeNominal();
    m_fTol = m_settingsPage->flangeTol();
    m_pNom = m_settingsPage->plateNominal();
    m_pTol = m_settingsPage->plateTol();
    m_lblCycle->setText(QString::number(60000.0 / m_settingsPage->cycleMs(), 'f', 1));
    m_lblCamText->setText(tr("%1 在线").arg(m_settingsPage->camId()));

    // 质量停机阈值 + 上位机上报通道
    m_spcNgStreakCfg = m_settingsPage->spcNgStreak();
    m_spcYieldFloor = double(m_settingsPage->spcYieldFloor());
    m_mes->configure(m_settingsPage->mesUrl(), m_settingsPage->mesEnabled());

    statusBar()->showMessage(tr("参数已应用"), 3000);
    logEvent(EventLogWidget::Oper,
             tr("参数已应用 · 节拍 %1 ms · 合格率 %2% · 停机规则 %3")
                 .arg(m_settingsPage->cycleMs())
                 .arg(m_settingsPage->okRate())
                 .arg(m_spcNgStreakCfg > 0
                          ? tr("连续 %1 件 NG").arg(m_spcNgStreakCfg)
                          : tr("关闭")));
    if (m_settingsPage->mesEnabled())
        logEvent(EventLogWidget::Info,
                 tr("MES 上报已启用 → %1").arg(m_settingsPage->mesUrl()));
}

// ==================== 周期刷新 ====================

void MainWindow::tickClock()
{
    m_lblClock->setText(QDateTime::currentDateTime()
                        .toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));
    if (m_running && m_uptime.isValid()) {
        const int s = int(m_uptime.elapsed() / 1000);
        m_lblUptime->setText(s >= 3600
            ? QString("%1:%2:%3").arg(s / 3600)
                  .arg((s % 3600) / 60, 2, 10, QChar('0'))
                  .arg(s % 60, 2, 10, QChar('0'))
            : QString("%1:%2").arg(s / 60, 2, 10, QChar('0'))
                  .arg(s % 60, 2, 10, QChar('0')));
    }
}

void MainWindow::refreshPages()
{
    // 报警计数: 值未变就不 setText(避免每秒钟重建字符串并触发重绘)
    const int alarmCount = m_alarmPage->alarmCount();
    if (m_lblAlarmCount->property("n").toInt() != alarmCount) {
        m_lblAlarmCount->setProperty("n", alarmCount);
        m_lblAlarmCount->setText(tr("报警 %1").arg(alarmCount));
    }

    // 统计页仅在可见且数据有变化时刷新, 避免后台无谓重绘
    if (m_pages->currentWidget() == m_statsPage && m_statsDirty) {
        m_statsPage->refresh(buildStatsData());
        m_statsDirty = false;
    }

    // 统计快照: 每 5 秒最多写盘一次(40 件/分时把 ini 写入从每秒 0.67 次降到 0.2 次)
    if (m_snapshotDirty && ++m_snapshotTick >= 5) {
        m_snapshotTick = 0;
        saveStatsSnapshot();
    }
}

// ==================== 状态指示 ====================

void MainWindow::polish(QWidget *w)
{
    if (!w)
        return;
    w->style()->unpolish(w);
    w->style()->polish(w);
}

void MainWindow::updateYield(const QString &text, double yield)
{
    m_lblYield->setText(text);

    int st;                                  // 仅阈值区间变化时才重设样式
    if (yield < 0.0)        st = -1;         // 未开工
    else if (yield >= 90.0) st = 0;          // 正常
    else if (yield >= 80.0) st = 1;          // 预警
    else                    st = 2;          // 异常

    if (st == m_yieldState)
        return;
    m_yieldState = st;

    static const char *const kCss[] = {
        "color:#e8f0fa;", "color:#37d99c;", "color:#ffc04d;", "color:#ff5f5f;"
    };
    m_lblYield->setStyleSheet(QString::fromLatin1(kCss[st + 1]));
}

void MainWindow::setBigVerdict(int state)
{
    // 同一状态不重复设置样式表(QSS 重解析是每次检测都要付的成本)
    if (m_lblBigVerdict->property("vState").toInt() == state)
        return;
    m_lblBigVerdict->setProperty("vState", state);

    const int bigFont = m_compact ? 28 : 36;
    QString css;
    QString text;
    if (state == 1) {
        css = QStringLiteral("border:2px solid #00d68f; border-radius:8px; color:#00e69a;"
                             "background:rgba(0,230,154,0.12); font-size:%1pt; font-weight:bold;").arg(bigFont);
        text = QStringLiteral("OK");
    } else if (state == 0) {
        css = QStringLiteral("border:2px solid #ff4a4a; border-radius:8px; color:#ff6b6b;"
                             "background:rgba(255,74,74,0.12); font-size:%1pt; font-weight:bold;").arg(bigFont);
        text = QStringLiteral("NG");
    } else {
        css = QStringLiteral("border:2px solid #3a4a63; border-radius:8px; color:#9fb0c8;"
                             "font-size:%1pt; font-weight:bold;").arg(bigFont);
        text = QStringLiteral("—");
    }
    m_lblBigVerdict->setText(text);
    m_lblBigVerdict->setStyleSheet(css);
}

void MainWindow::setRunIndicator(bool running)
{
    if (running) {
        setLed(m_ledRun, QStringLiteral("#22e084"));
        m_lblRunState->setText(tr("运行中"));
        m_lblRunState->setStyleSheet(QStringLiteral("color:#22e084; background:transparent;"));
    } else {
        setLed(m_ledRun, QStringLiteral("#5a6a80"));
        m_lblRunState->setText(tr("已停止"));
        m_lblRunState->setStyleSheet(QStringLiteral("color:#8296b0; background:transparent;"));
    }
}

void MainWindow::setAlarmActive(bool on)
{
    // 侧边栏「报警记录」角标: 未确认时文字变红加粗(动态属性+QSS)
    m_navBtns[2]->setProperty("hasAlarm", on);
    polish(m_navBtns[2]);

    if (on) {
        m_alarmUnacked = true;
        m_alarmBlinkOn = true;
        if (!m_alarmBlinkTimer->isActive())
            m_alarmBlinkTimer->start();
        // 首帧即红色(下次 tick 起交替)
        setLed(m_ledAlarm, QStringLiteral("#ff5f5f"));
        m_lblAlarmCount->setStyleSheet(QStringLiteral("color:#ff5f5f; background:transparent; font-weight:bold;"));
    } else {
        m_alarmUnacked = false;
        m_alarmBlinkTimer->stop();
        setLed(m_ledAlarm, QStringLiteral("#5a6a80"));
        m_lblAlarmCount->setStyleSheet(QStringLiteral("color:#8296b0; background:transparent; font-weight:normal;"));
    }
}

void MainWindow::onAlarmBlink()
{
    m_alarmBlinkOn = !m_alarmBlinkOn;
    // 亮相: 标准红; 暗相: 暗红(保持可辨识, 提示仍未确认)
    setLed(m_ledAlarm, m_alarmBlinkOn ? QStringLiteral("#ff5f5f") : QStringLiteral("#5c2e33"));
    const QString txt = m_alarmBlinkOn ? QStringLiteral("#ff5f5f") : QStringLiteral("#8f5a60");
    m_lblAlarmCount->setStyleSheet(
        QStringLiteral("color:%1; background:transparent; font-weight:bold;").arg(txt));
}

void MainWindow::ackAlarm()
{
    setAlarmActive(false);
    logEvent(EventLogWidget::Info, tr("报警已确认(查看报警页)"));
}

void MainWindow::beepIfEnabled()
{
    if (!m_settingsPage->soundEnabled())
        return;

    // 立即可用的系统蜂鸣(QtWidgets 自带, 零依赖)
    QApplication::beep();

    // ===== [集成点] NG 提示音升级(需更强提示时替换上面一行) =====
    // 方案A QtMultimedia(安装: sudo apt install libqt5multimedia5 libqt5multimedia5-dev):
    //   .pro 添加: QT += multimedia
    //   头文件:   #include <QSoundEffect>
    //   static QSoundEffect effect;
    //   effect.setSource(QUrl::fromLocalFile("/opt/sounds/ng.wav"));
    //   effect.setVolume(0.8);
    //   effect.play();
    // 方案B 板载蜂鸣器(GPIO, 视硬件而定):
    //   QFile f("/sys/class/leds/buzzer/brightness"); f.open(WriteOnly); f.write("1"); ...延时后写"0"
    statusBar()->showMessage(tr("NG! 已触发报警蜂鸣"), 2000);
}

void MainWindow::logEvent(int level, const QString &text)
{
    if (m_log)
        m_log->add(static_cast<EventLogWidget::Level>(level), text);
}

// ==================== 质量停机 / 交班 / 抓图 ====================

// SPC 判据: 连续 NG 件数 + 班次良率。两条规则谁先满足谁触发, 触发后停机待确认。
// 有意做成"停机而不是报警"——产线连续出不良时, 继续跑只会批量报废。
void MainWindow::checkSpc(const PartResult &part)
{
    Q_UNUSED(part)
    if (m_spcTripped)
        return;                                  // 已停机, 不再重复弹窗

    QString reason;
    if (m_spcNgStreakCfg > 0 && m_ngStreak >= m_spcNgStreakCfg) {
        reason = tr("连续 %1 件判定 NG").arg(m_ngStreak);
    } else if (m_spcYieldFloor > 0.0 && !m_shiftStats.isEmpty()) {
        const ShiftStat &s = m_shiftStats.last();
        // 件数太少时良率波动大, 满 20 件才纳入判断, 避免开局误停
        if (s.total >= 20 && s.yieldPct() < m_spcYieldFloor)
            reason = tr("本班良率 %1% 低于下限 %2%")
                         .arg(QString::number(s.yieldPct(), 'f', 1))
                         .arg(QString::number(m_spcYieldFloor, 'f', 0));
    }
    if (reason.isEmpty())
        return;

    m_spcTripped = true;
    if (m_running)
        toggleRun();                             // 停机
    setAlarmActive(true);
    logEvent(EventLogWidget::Alarm, tr("质量停机: %1").arg(reason));

    QMessageBox::warning(this, tr("质量停机"),
        tr("已触发质量停机规则：\n%1\n\n产线检测已停止。\n"
           "请确认原因并排除后, 点击「启动检测」恢复。").arg(reason));
}

// 换班留档: 上一班结束时落一份 CSV 到数据目录, 并上报班次汇总。
// 不弹窗——交班时工人手上正忙, 阻塞式确认会打断流程; 日志与状态栏足够提示。
void MainWindow::finalizeShift(const ShiftStat &done)
{
    if (done.total <= 0)
        return;                                  // 空班不落档

    const QList<QStringList> rows = Report::buildShiftReport(
                done, m_settingsPage->camId(), m_settingsPage->operatorId());

    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    dir += QStringLiteral("/shifts");
    QDir().mkpath(dir);
    const QString path = QDir(dir).absoluteFilePath(Report::shiftReportFileName(done.key));

    QString err;
    if (writeCsvFile(path, QStringList(), rows, QStringList(), &err)) {
        logEvent(EventLogWidget::Oper,
                 tr("交班报表已生成 · %1 · %2 件 · 良率 %3%")
                     .arg(Report::shiftName(done.key))
                     .arg(done.total)
                     .arg(QString::number(done.yieldPct(), 'f', 1)));
        statusBar()->showMessage(tr("交班报表: %1").arg(path), 8000);
    } else {
        logEvent(EventLogWidget::Warn, tr("交班报表写入失败: %1").arg(err));
    }

    m_mes->reportShift(Report::shiftName(done.key), done.total, done.ok,
                       done.yieldPct(), m_settingsPage->camId());
}

// 扫描定型后抓一张画面存进 NG 图像墙(此时缺陷红框与尺寸标注都已画好)
void MainWindow::onScanFinished()
{
    if (!m_pendingShot)
        return;
    m_pendingShot = false;
    if (m_view->isReplaying())
        return;                                  // 回放画面不进图像墙

    const QPixmap shot = m_view->grab();
    m_alarmPage->addShot(m_pendingSerial, m_pendingDefect, shot);
}

// ==================== 导出接口 ====================

bool MainWindow::exportInspectionLog(const QString &path)
{
    if (m_history.isEmpty()) {
        if (path.isEmpty())
            QMessageBox::information(this, tr("导出检测记录"),
                                     tr("暂无检测记录可导出。"));
        return false;
    }

    QStringList header;
    header << tr("检测时间") << tr("工件编号") << tr("判定") << tr("缺陷类型")
           << tr("公称尺寸(mm)") << tr("实测尺寸(mm)") << tr("公差(mm)") << tr("耗时(ms)");

    QList<QStringList> rows;
    rows.reserve(m_history.size());
    for (int i = 0; i < m_history.size(); ++i) {
        const PartResult &p = m_history.at(i);
        QStringList r;
        r << QDateTime::fromMSecsSinceEpoch(p.timestampMs)
                .toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"))
          << p.serial
          << (p.ok ? QStringLiteral("OK") : QStringLiteral("NG"))
          << (p.ok ? QStringLiteral("—") : p.defectName)
          << QString::number(p.nominalDim, 'f', 2)
          << QString::number(p.outerDim, 'f', 2)
          << QString::number(p.tol, 'f', 3)
          << QString::number(p.detectMs);
        rows << r;
    }

    const double yield = m_total > 0 ? 100.0 * m_okCount / m_total : 0.0;
    QStringList summary;
    summary << QString();
    summary << tr("=== 统计汇总(自上次复位起) ===");
    summary << tr("导出时间,%1").arg(QDateTime::currentDateTime()
                                     .toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));
    summary << tr("工位,%1").arg(m_settingsPage->camId());
    summary << tr("检测总数,%1").arg(m_total);
    summary << tr("OK,%1").arg(m_okCount);
    summary << tr("NG,%1").arg(m_ngCount);
    summary << tr("良率,%1%").arg(QString::number(yield, 'f', 1));
    QStringList defectStat;
    for (int i = 0; i < m_defectCounts.size(); ++i)
        defectStat << QStringLiteral("%1:%2").arg(defectCategoryName(i)).arg(m_defectCounts.at(i));
    summary << tr("缺陷分类,%1").arg(defectStat.join(QStringLiteral(" ")));

    const QString name = tr("检测记录_%1.csv")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmm")));

    if (path.isEmpty()) {
        const bool ok = saveCsvWithDialog(this, name, header, rows, summary);
        logEvent(ok ? EventLogWidget::Oper : EventLogWidget::Warn,
                 ok ? tr("导出检测记录 %1 条").arg(rows.size())
                    : tr("导出检测记录未完成"));
        return ok;
    }

    QString err;
    if (!writeCsvFile(path, header, rows, summary, &err)) {
        logEvent(EventLogWidget::Warn, tr("导出检测记录失败: %1").arg(err));
        return false;
    }
    logEvent(EventLogWidget::Oper,
             tr("导出检测记录 %1 条 → %2").arg(rows.size()).arg(QFileInfo(path).fileName()));
    return true;
}

bool MainWindow::exportAlarmLog(const QString &path)
{
    const bool ok = m_alarmPage->exportCsvTo(path);
    logEvent(ok ? EventLogWidget::Oper : EventLogWidget::Warn,
             ok ? tr("导出报警记录") : tr("导出报警记录未完成"));
    return ok;
}

bool MainWindow::exportPeriodReport(int dayCount, const QString &path, const QString &title)
{
    const QDate end = QDate::currentDate();
    const QString tag = title.isEmpty()
            ? (dayCount == 7 ? tr("周报")
                             : (dayCount == 30 ? tr("月报") : tr("%1 天报表").arg(dayCount)))
            : title;

    int withData = 0;
    const QList<QStringList> rows = Report::buildPeriodReport(
                m_dayStats, end, dayCount, tag, m_settingsPage->camId(), &withData);
    if (withData == 0) {
        if (path.isEmpty())
            QMessageBox::information(this, tag,
                tr("所选区间内没有生产数据。\n\n日统计从本次运行开始按天累积, 最多保留 62 天;"
                   "\n若刚复位过统计, 需要重新生产一段时间才有汇总数据。"));
        return false;
    }

    const QString name = Report::suggestedFileName(end, dayCount);
    if (path.isEmpty()) {
        const bool ok = saveCsvWithDialog(this, name, QStringList(), rows);
        logEvent(ok ? EventLogWidget::Oper : EventLogWidget::Warn,
                 ok ? tr("导出%1 · %2 天 · %3 个有效生产日").arg(tag).arg(dayCount).arg(withData)
                    : tr("导出%1未完成").arg(tag));
        return ok;
    }

    QString err;
    if (!writeCsvFile(path, QStringList(), rows, QStringList(), &err)) {
        logEvent(EventLogWidget::Warn, tr("导出%1失败: %2").arg(tag, err));
        return false;
    }
    logEvent(EventLogWidget::Oper,
             tr("导出%1 · %2 天 → %3").arg(tag).arg(dayCount).arg(QFileInfo(path).fileName()));
    return true;
}

bool MainWindow::exportEventLog(const QString &path)
{
    if (!m_log || m_log->count() == 0) {
        if (path.isEmpty())
            QMessageBox::information(this, tr("导出运行日志"), tr("运行日志为空。"));
        return false;
    }

    const QStringList header = m_log->csvHeader();
    const QList<QStringList> rows = m_log->csvRows(false);   // 全量导出, 不受界面筛选影响

    if (path.isEmpty()) {
        const QString name = tr("运行日志_%1.csv")
                .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmm")));
        const bool ok = saveCsvWithDialog(this, name, header, rows);
        logEvent(ok ? EventLogWidget::Oper : EventLogWidget::Warn,
                 ok ? tr("导出运行日志 %1 条").arg(rows.size()) : tr("导出运行日志未完成"));
        return ok;
    }

    QString err;
    if (!writeCsvFile(path, header, rows, QStringList(), &err)) {
        logEvent(EventLogWidget::Warn, tr("导出运行日志失败: %1").arg(err));
        return false;
    }
    logEvent(EventLogWidget::Oper, tr("导出运行日志 %1 条 → %2")
             .arg(rows.size()).arg(QFileInfo(path).fileName()));
    return true;
}

bool MainWindow::exportSystemLog(const QString &path)
{
    QFile src(m_appLogPath);
    if (!src.exists() || src.size() == 0) {
        if (path.isEmpty())
            QMessageBox::information(this, tr("导出系统日志"),
                                     tr("系统日志文件不存在或为空:\n%1").arg(m_appLogPath));
        return false;
    }

    QString target = path;
    if (target.isEmpty()) {
        if (!src.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QMessageBox::warning(this, tr("导出系统日志"),
                                 tr("无法读取日志:\n%1").arg(src.errorString()));
            return false;
        }
        const QString content = QString::fromUtf8(src.readAll());
        src.close();
        target = saveTextFileWithDialog(
                    this,
                    tr("系统日志_%1.log")
                        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmm"))),
                    content);
        if (target.isEmpty())
            return false;
    } else {
        QFile::remove(target);
        if (!QFile::copy(m_appLogPath, target)) {
            logEvent(EventLogWidget::Warn, tr("导出系统日志失败: 无法写入 %1").arg(target));
            return false;
        }
    }

    logEvent(EventLogWidget::Oper,
             tr("导出系统日志 → %1").arg(QFileInfo(target).fileName()));
    return true;
}

void MainWindow::exportInspectionLogDialog() { exportInspectionLog(QString()); }
void MainWindow::exportAlarmLogDialog()      { exportAlarmLog(QString()); }
void MainWindow::exportWeekReportDialog()    { exportPeriodReport(7, QString()); }
void MainWindow::exportMonthReportDialog()   { exportPeriodReport(30, QString()); }
void MainWindow::exportEventLogDialog()      { exportEventLog(QString()); }
void MainWindow::exportSystemLogDialog()     { exportSystemLog(QString()); }
