#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QScreen>
#include <QSettings>
#include <QStyleFactory>
#include <QTextStream>

#include "mainwindow.h"

// 运行日志落盘: 捕获 Qt 警告(样式表/设备打开失败等), 超 1MB 轮转为 .old
static void fileMessageHandler(QtMsgType type,
                               const QMessageLogContext &context,
                               const QString &msg)
{
    static const QString path =
            QDir::home().absoluteFilePath(QStringLiteral("WorkpieceInspection.log"));

    QFile old(path + QStringLiteral(".old"));
    QFile file(path);
    if (file.size() > 1024 * 1024) {
        old.remove();
        file.rename(path + QStringLiteral(".old"));
    }
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        return;

    const char *level = "Info";
    switch (type) {
    case QtDebugMsg:    level = "Debug"; break;
    case QtWarningMsg:  level = "Warn";  break;
    case QtCriticalMsg: level = "Crit";  break;
    case QtFatalMsg:    level = "Fatal"; break;
    default: break;
    }
    QTextStream ts(&file);
    ts << "[" << QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"))
       << "] [" << level << "] "
       << (context.file ? QString::fromLatin1(context.file) + ": " : QString())
       << msg << "\n";
    file.close();
}

// 全局工业深色主题(Qt 5.12 兼容, 仅使用样式表, 无图片资源)
static const char *kStyle = R"(
/* 去掉了 Qt5.12 上开销最大的全局通配选择器: 只对可聚焦控件清焦点虚线框 */
QPushButton, QComboBox, QLineEdit, QSpinBox, QDoubleSpinBox,
QTableWidget, QCheckBox, QAbstractItemView { outline: none; }
QMainWindow, QDialog { background-color: #0e131d; }
QWidget { background-color: transparent; color: #d5dfea; font-size: 11pt; }

QPushButton {
    background-color: #1d2939; border: 1px solid #33445e; border-radius: 6px;
    padding: 6px 12px; font-size: 12pt; font-weight: bold; color: #e6eef8;
}
QPushButton:hover { background-color: #26344a; }
QPushButton:pressed { background-color: #141d2a; }
QPushButton:disabled { color: #5a6a80; background-color: #16202e; }
QPushButton#btnRun { background-color: #0e5c3f; border-color: #12a06c; color: #c9ffe8; }
QPushButton#btnRun:hover { background-color: #12724e; }
/* 运行中: 同一个按钮切成醒目的告警色, 避免工人误以为它是"启动" */
QPushButton#btnRun[running="true"] { background-color: #5c1f24; border-color: #a03a42; color: #ffd9dc; }
QPushButton#btnRun[running="true"]:hover { background-color: #74272e; }
QPushButton#btnExit { background-color: #5c1f24; border-color: #a03a42; color: #ffd9dc; }
QPushButton#btnExit:hover { background-color: #74272e; }
QPushButton#navBtn {
    background-color: transparent; border: none; border-radius: 8px;
    font-size: 13pt; padding: 10px 6px; color: #9db1cc;
}
QPushButton#navBtn:hover { background-color: #182234; }
QPushButton#navBtn:checked {
    background-color: #1c2f4d; color: #ffffff; border-left: 3px solid #2f81f7;
}
QPushButton#navBtn[hasAlarm="true"] { color: #ff6b6b; font-weight: bold; }

/* 统计页维度切换: 分段按钮, 选中态用蓝色描边区分, 触摸目标 30px 高 */
QPushButton#segBtn {
    background-color: #131a27; border: 1px solid #2a3850; border-radius: 5px;
    padding: 4px 12px; font-size: 11pt; font-weight: normal; color: #9db1cc;
}
QPushButton#segBtn:hover { background-color: #1a2534; }
QPushButton#segBtn:checked {
    background-color: #1c2f4d; border-color: #2f81f7; color: #ffffff; font-weight: bold;
}

QGroupBox {
    background-color: #131a27; border: 1px solid #26324a; border-radius: 8px;
    margin-top: 14px;
}
QGroupBox::title {
    subcontrol-origin: margin; left: 12px; padding: 0 6px;
    color: #6fa8ff; font-size: 11pt; font-weight: bold;
}

QTableWidget {
    background-color: #0d121c; alternate-background-color: #121a28;
    gridline-color: #223046; border: 1px solid #26324a; border-radius: 6px;
    font-size: 10pt; selection-background-color: #24406b; selection-color: #ffffff;
}
QHeaderView::section {
    background-color: #182234; color: #9fb4d0; border: none;
    border-bottom: 1px solid #26324a; padding: 6px; font-size: 10pt; font-weight: bold;
}
/* 运行日志: 比记录表再小一号, 三列内容要塞进 262~300px 宽的侧栏 */
QTableWidget#logTable { font-size: 9pt; border-radius: 4px; }
QTableWidget#logTable::item { padding: 0 2px; }
QTableWidget#logTable QHeaderView::section { padding: 3px 4px; font-size: 9pt; }
/* NG 图像墙: 单行横向滚动, 缩略图区不抢报警表的纵向空间 */
QListWidget#ngGallery {
    background-color: #0d121c; border: 1px solid #26324a; border-radius: 4px; padding: 4px;
}
QListWidget#ngGallery::item {
    color: #9fb4d0; border: 1px solid transparent; border-radius: 3px; padding: 2px;
}
QListWidget#ngGallery::item:selected {
    background-color: #24406b; color: #ffffff; border-color: #2f81f7;
}

QProgressBar {
    background-color: #0d121c; border: 1px solid #26324a; border-radius: 5px;
    text-align: center; color: #d5dfea; font-size: 10pt;
    min-height: 16px; max-height: 16px;
}
QProgressBar::chunk { background-color: #12a06c; border-radius: 4px; }

QFrame#topBar  { background-color: #0a0e16; border: none; border-bottom: 1px solid #26324a; }
QFrame#sideBar { background-color: #0b101a; border: none; border-right: 1px solid #26324a; }
QFrame#statCell { background-color: #0d121c; border: 1px solid #223046; border-radius: 6px; }

QLabel { background: transparent; }
QLabel#caption  { color: #8296b0; font-size: 10pt; }
QLabel#value    { color: #e8f0fa; font-size: 17pt; font-weight: bold; }
/* 右栏判定信息: 12pt 而非 17pt, 让「编号/缺陷/耗时」三行在 232px 宽栏内不换行 */
QLabel#valueSm  { color: #e8f0fa; font-size: 12pt; font-weight: bold; }
/* 统计单行格的数值: 右对齐, 与左侧灰标签形成稳定两段式 */
QLabel#statValue{ color: #e8f0fa; font-size: 11pt; font-weight: bold; }
QLabel#appTitle { font-size: 16pt; font-weight: bold; color: #eaf2fc; }
QLabel#appSub   { color: #6d7f98; font-size: 9pt; }
QLabel#sideVer  { color: #55657e; font-size: 9pt; }
QLabel#clockLbl { color: #bcd0e8; font-size: 12pt; }

QSpinBox, QDoubleSpinBox, QLineEdit {
    background-color: #0d121c; border: 1px solid #2a3850; border-radius: 5px;
    padding: 5px 8px; color: #e8f0fa; font-size: 11pt; min-width: 90px;
}
QSpinBox::up-button, QSpinBox::down-button,
QDoubleSpinBox::up-button, QDoubleSpinBox::down-button { width: 18px; }
QComboBox {
    background-color: #0d121c; border: 1px solid #2a3850; border-radius: 5px;
    padding: 5px 8px; color: #e8f0fa; font-size: 11pt; min-width: 90px;
}
QComboBox::drop-down { border: none; width: 22px; }
QComboBox::down-arrow {
    image: none; width: 0; height: 0;
    border-left: 5px solid transparent; border-right: 5px solid transparent;
    border-top: 6px solid #8296b0; margin-right: 6px;
}
QComboBox QAbstractItemView {
    background-color: #131a27; color: #e8f0fa;
    border: 1px solid #2a3850; selection-background-color: #24406b;
    outline: none; font-size: 11pt;
}
QMenu {
    background-color: #131a27; color: #d5dfea;
    border: 1px solid #2a3850; border-radius: 6px; padding: 4px 0;
}
QMenu::item { padding: 6px 26px; font-size: 12pt; }
QMenu::item:selected { background-color: #24406b; color: #ffffff; }
QMenu::separator { height: 1px; background: #26324a; margin: 4px 8px; }
QToolTip {
    background-color: #131a27; color: #d5dfea;
    border: 1px solid #2a3850; padding: 4px 8px; font-size: 10pt;
}
QCheckBox { color: #d5dfea; font-size: 11pt; spacing: 8px; }

QStatusBar { background-color: #0a0e16; color: #8296b0; }

QScrollBar:vertical { background: #0d121c; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: #2a3a52; border-radius: 5px; min-height: 30px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar:horizontal { background: #0d121c; height: 10px; margin: 0; }
QScrollBar::handle:horizontal { background: #2a3a52; border-radius: 5px; min-width: 30px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
)";

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("ZTL"));
    QApplication::setApplicationName(QStringLiteral("WorkpieceInspection"));
    QApplication::setApplicationVersion(QStringLiteral("1.7.0"));
    QSettings::setDefaultFormat(QSettings::IniFormat);   // 配置固定为 ini, 位置可预期

    // 运行日志(现场排查: ~/WorkpieceInspection.log)
    qInstallMessageHandler(fileMessageHandler);

    // 单实例保护: 板上双开会抢占 framebuffer/相机
    QLockFile lock(QDir::temp().absoluteFilePath(
                       QStringLiteral("WorkpieceInspection.lock")));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0)) {
        qWarning("WorkpieceInspection is already running");
        return 0;
    }

    // Fusion 风格保证各平台(含 linuxfb/eglfs)观感一致
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    // 基准字号按屏幕高度自适应(1024×600 小工控屏用小一号字)
    QFont f = app.font();
    if (QScreen *s = QGuiApplication::primaryScreen()) {
        if (s->geometry().height() <= 620)
            f.setPointSize(9);
        else
            f.setPointSize(10);
    } else {
        f.setPointSize(10);
    }
    app.setFont(f);

    app.setStyleSheet(QString::fromUtf8(kStyle));

    MainWindow w;
    if (app.arguments().contains(QStringLiteral("-fullscreen")))
        w.showFullScreen();     // 工控屏全屏模式
    else
        w.show();
    return app.exec();
}
