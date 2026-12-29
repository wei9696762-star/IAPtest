# Qt 模块：界面 + 串口
QT += widgets serialport

# 用到 C++11（nullptr、override 等）
CONFIG += c++11

TARGET = IapHost
TEMPLATE = app

SOURCES += main.cpp \
           mainwindow.cpp

HEADERS += mainwindow.h