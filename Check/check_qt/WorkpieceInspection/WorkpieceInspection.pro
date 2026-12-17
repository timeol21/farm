#-------------------------------------------------
# 工件视觉检测系统 V1.0 (工业 HMI 演示界面)
# 适配 RK3568 / Ubuntu 20.04 (aarch64) / Qt 5.12.8
# 只依赖 Qt Widgets(core/gui/widgets), 板上已有, 无需额外库
#-------------------------------------------------
QT       += core gui
greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

CONFIG   += c++11

VERSION  = 1.7.0
TARGET    = WorkpieceInspection
TEMPLATE  = app

SOURCES += \
    main.cpp \
    mainwindow.cpp \
    inspectionview.cpp \
    chartwidgets.cpp \
    statspage.cpp \
    alarmpage.cpp \
    settingspage.cpp \
    eventlogwidget.cpp \
    nggallerywidget.cpp \
    mesclient.cpp \
    reportgenerator.cpp \
    csvutil.cpp

HEADERS += \
    mainwindow.h \
    inspectionview.h \
    partdata.h \
    chartwidgets.h \
    statspage.h \
    alarmpage.h \
    settingspage.h \
    eventlogwidget.h \
    nggallerywidget.h \
    mesclient.h \
    reportgenerator.h \
    csvutil.h

# make install: 二进制安装到 /opt/WorkpieceInspection
# (配合工程内 WorkpieceInspection.desktop 实现开机自启)
target.path = /opt/WorkpieceInspection
INSTALLS += target

# ============ 以下为接入真实设备的可选依赖(按需启用) ============
# 真实相机采集(OpenCV): sudo apt install libopencv-dev 后:
#   qmake CONFIG+=with_opencv && make
# (camera_thread.h/.cpp 即为采集线程真实实现, 由该开关纳入编译)
with_opencv {
    DEFINES     += WITH_OPENCV
    INCLUDEPATH += /usr/include/opencv4
    LIBS        += -lopencv_core -lopencv_imgproc -lopencv_videoio
    HEADERS     += camera_thread.h
    SOURCES     += camera_thread.cpp
}

# NG 蜂鸣(QtMultimedia):      sudo apt install libqt5multimedia5 libqt5multimedia5-dev
# QT += multimedia

# PLC / Modbus 通讯(libmodbus): sudo apt install libmodbus-dev 后:
#   qmake CONFIG+=with_modbus && make
# (modbus_output.h/.cpp 即为剔除信号输出的真实实现)
with_modbus {
    DEFINES += WITH_MODBUS
    LIBS    += -lmodbus
    HEADERS += modbus_output.h
    SOURCES += modbus_output.cpp
}

# MES / 上位机上报(QtNetwork): 需板上有 libqt5network(Qt5 安装包通常自带)
#   ./build.sh with_mes
# 不加该开关时 mesclient 退化为空实现, 只提示一次, 不影响检测运行。
with_mes {
    DEFINES += WITH_MES
    QT      += network
}
#------------------------------------------------------------------
