#include "mainwindow.h"

#include <QComboBox>
#include <QPushButton>
#include <QLabel>
#include <QProgressBar>
#include <QPlainTextEdit>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QWidget>
#include <QFileDialog>
#include <QMessageBox>
#include <QSerialPortInfo>
#include <QElapsedTimer>
#include <QThread>
#include <QCoreApplication>
#include <QTextCursor>

/* 协议命令号，要和下位机 app_Modbus.h / Int_Modbus.h 里的定义一致 */
static const quint16 CMD_QUERY = 0x0001;   // 查询设备是否在线
static const quint16 CMD_ENTER = 0x0002;   // 请求升级：App 写标志后复位进 Boot
static const quint16 CMD_BEGIN = 0x0003;   // 开始升级：后面跟 4 字节长度 + 4 字节 crc32
static const quint16 CMD_DATA  = 0x0004;   // 数据帧：后面跟 4 字节偏移 + 数据
static const quint16 CMD_END   = 0x0005;   // 结束升级：Boot 校验 crc32

/* 32 位整数拆成 4 字节小端 */
static QByteArray le32(quint32 v)
{
    QByteArray b(4, 0);
    b[0] = char(v & 0xFF);
    b[1] = char((v >> 8) & 0xFF);
    b[2] = char((v >> 16) & 0xFF);
    b[3] = char((v >> 24) & 0xFF);
    return b;
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    setWindowTitle("IAP/OTA Host (Qt) - STM32F103C8T6");

    /* 界面控件 */
    m_portBox = new QComboBox;
    m_btnOpen = new QPushButton("打开串口");
    m_btnQuery = new QPushButton("QUERY 查询");
    m_btnEnter = new QPushButton("ENTER 请求升级");
    m_btnFile = new QPushButton("选择固件 .bin");
    m_lblFile = new QLabel("未选择固件");
    m_btnUpgrade = new QPushButton("开始升级");
    m_progress = new QProgressBar;
    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_progress->setRange(0, 100);
    m_progress->setValue(0);

    /* 三行按钮 + 底部日志框 */
    QHBoxLayout *row1 = new QHBoxLayout;
    row1->addWidget(new QLabel("串口:"));
    row1->addWidget(m_portBox, 1);
    row1->addWidget(m_btnOpen);

    QHBoxLayout *row2 = new QHBoxLayout;
    row2->addWidget(m_btnQuery);
    row2->addWidget(m_btnEnter);
    row2->addWidget(m_btnFile);
    row2->addWidget(m_lblFile, 1);

    QHBoxLayout *row3 = new QHBoxLayout;
    row3->addWidget(m_btnUpgrade);
    row3->addWidget(m_progress, 1);

    QVBoxLayout *lay = new QVBoxLayout;
    lay->addLayout(row1);
    lay->addLayout(row2);
    lay->addLayout(row3);
    lay->addWidget(m_log, 1);

    QWidget *w = new QWidget;
    w->setLayout(lay);
    setCentralWidget(w);

    /* 按钮对应的槽函数 */
    connect(m_btnOpen, &QPushButton::clicked, this, &MainWindow::onOpenClose);
    connect(m_btnQuery, &QPushButton::clicked, this, &MainWindow::onQuery);
    connect(m_btnEnter, &QPushButton::clicked, this, &MainWindow::onEnter);
    connect(m_btnFile, &QPushButton::clicked, this, &MainWindow::onSelectFile);
    connect(m_btnUpgrade, &QPushButton::clicked, this, &MainWindow::onUpgrade);

    /* 50ms 定时读一次串口，不卡界面 */
    m_timer.setInterval(50);
    connect(&m_timer, &QTimer::timeout, this, &MainWindow::pollOnce);
    m_timer.start();

    /* 先把电脑上的串口列出来 */
    onRefreshPorts();
    resize(760, 520);
}

MainWindow::~MainWindow()
{
    if (m_port.isOpen())
        m_port.close();
}

/* ---------------- 工具函数 ---------------- */
/* CRC16，多项式 0xA001（Modbus 用的那种），和 STM32 端一致 */
quint16 MainWindow::crc16(const uchar *p, int n)
{
    quint16 crc = 0xFFFF;
    for (int i = 0; i < n; ++i) {
        crc ^= p[i];
        for (int j = 0; j < 8; ++j)
            crc = (crc & 1) ? quint16((crc >> 1) ^ 0xA001) : quint16(crc >> 1);
    }
    return crc;
}

/* 标准 CRC32，用来校验整个固件 */
quint32 MainWindow::crc32(const QByteArray &d)
{
    quint32 crc = 0xFFFFFFFF;
    for (int i = 0; i < d.size(); ++i) {
        crc ^= (uchar)d[i];
        for (int j = 0; j < 8; ++j)
            crc = (crc & 1) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
    return crc ^ 0xFFFFFFFF;
}

/* 往日志框末尾追加文字 */
void MainWindow::logText(const QString &s)
{
    if (s.isEmpty())
        return;
    m_log->moveCursor(QTextCursor::End);
    m_log->insertPlainText(s);
    m_log->moveCursor(QTextCursor::End);
}

/* 按协议拼一帧发出去：cmd(2) + len(2) + payload + 4 字节保留 + crc16(2)，多字节都是小端 */
bool MainWindow::sendFrame(quint16 cmd, const QByteArray &payload)
{
    if (!m_port.isOpen())
        return false;

    QByteArray f;
    quint16 len = quint16(payload.size());
    f.append(char(cmd & 0xFF));
    f.append(char((cmd >> 8) & 0xFF));
    f.append(char(len & 0xFF));
    f.append(char((len >> 8) & 0xFF));
    f.append(payload);
    f.append(QByteArray(4, '\0'));

    quint16 c = crc16(reinterpret_cast<const uchar *>(f.constData()), f.size());
    f.append(char(c & 0xFF));
    f.append(char((c >> 8) & 0xFF));

    qint64 n = m_port.write(f);
    m_port.flush();
    return n == f.size();
}

/* 定时器调用：把串口里到的数据全读出来，再解析出 ACK 和普通文字 */
void MainWindow::pollOnce()
{
    if (!m_port.isOpen())
        return;
    QByteArray d = m_port.readAll();
    if (d.isEmpty())
        return;
    m_rx.append(d);
    parseRx();
}

/* 从 m_rx 里找完整的 ACK 帧：
   cmd(2)=00 80 + len(2)=08 00 + data(8) + 保留(4) + crc16(2)，一共 18 字节，crc 对上才算；
   ACK 前面的普通文字直接打印到日志框 */
void MainWindow::parseRx()
{
    for (;;) {
        int idx = -1;
        for (int i = 0; i + 18 <= m_rx.size(); ++i) {
            const uchar *p = reinterpret_cast<const uchar *>(m_rx.constData()) + i;
            if (p[0] == 0x00 && p[1] == 0x80 && p[2] == 0x08 && p[3] == 0x00) {
                quint16 want = quint16(p[16] | (quint16(p[17]) << 8));
                if (crc16(p, 16) == want) {
                    idx = i;
                    break;
                }
            }
        }
        if (idx < 0)
            break;

        if (idx > 0)
            logText(QString::fromUtf8(m_rx.left(idx)));

        /* 取出 req / status / detail，存起来等 waitAck 来取 */
        const uchar *p = reinterpret_cast<const uchar *>(m_rx.constData()) + idx;
        AckInfo a;
        a.req = quint16(p[4] | (quint16(p[5]) << 8));
        a.status = quint16(p[6] | (quint16(p[7]) << 8));
        a.detail = quint32(p[8]) | (quint32(p[9]) << 8)
                 | (quint32(p[10]) << 16) | (quint32(p[11]) << 24);
        m_acks.append(a);
        m_rx.remove(0, idx + 18);
    }

    /* 剩下的不足 17 字节可能是半个 ACK，先留在 m_rx 等下次；
       多出来的部分当普通文字打印 */
    if (m_rx.size() > 17) {
        int n = m_rx.size() - 17;
        logText(QString::fromUtf8(m_rx.left(n)));
        m_rx.remove(0, n);
    }
}

/* 在 timeoutMs 时间内等指定命令的 ACK，期间继续收串口、处理界面事件；超时返回 false */
bool MainWindow::waitAck(quint16 req, quint16 *status, quint32 *detail, int timeoutMs)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs) {
        pollOnce();
        for (int i = 0; i < m_acks.size(); ++i) {
            if (m_acks[i].req == req) {
                if (status) *status = m_acks[i].status;
                if (detail) *detail = m_acks[i].detail;
                m_acks.remove(i);
                return true;
            }
        }
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        QThread::msleep(5);
    }
    return false;
}

/* ---------------- 界面槽函数 ---------------- */
/* 把系统里能找到的串口名字填进下拉框 */
void MainWindow::onRefreshPorts()
{
    m_portBox->clear();
    const QList<QSerialPortInfo> list = QSerialPortInfo::availablePorts();
    for (int i = 0; i < list.size(); ++i)
        m_portBox->addItem(list[i].portName());
}

void MainWindow::onOpenClose()
{
    if (m_port.isOpen()) {
        m_port.close();
        m_btnOpen->setText("打开串口");
        logText("\r\n[host] port closed\r\n");
        return;
    }
    if (m_portBox->currentText().isEmpty()) {
        QMessageBox::warning(this, "提示", "没有可用串口");
        return;
    }
    /* 和下位机一致的串口参数：115200 8N1 无流控 */
    m_port.setPortName(m_portBox->currentText());
    m_port.setBaudRate(115200);
    m_port.setDataBits(QSerialPort::Data8);
    m_port.setParity(QSerialPort::NoParity);
    m_port.setStopBits(QSerialPort::OneStop);
    m_port.setFlowControl(QSerialPort::NoFlowControl);
    if (!m_port.open(QIODevice::ReadWrite)) {
        QMessageBox::warning(this, "提示", "打开串口失败: " + m_port.errorString());
        return;
    }
    /* 清掉上一次留下的接收缓存 */
    m_rx.clear();
    m_acks.clear();
    m_btnOpen->setText("关闭串口");
    logText("\r\n[host] port opened\r\n");
}

/* 发 QUERY，1 秒内没回 ACK 就判超时 */
void MainWindow::onQuery()
{
    if (!m_port.isOpen()) {
        QMessageBox::warning(this, "提示", "请先打开串口");
        return;
    }
    quint16 st = 0; quint32 det = 0;
    if (!sendFrame(CMD_QUERY)) { logText("\r\n[host] send fail\r\n"); return; }
    if (waitAck(CMD_QUERY, &st, &det, 1000))
        logText(QString("\r\n[host] QUERY ack: status=%1 detail=%2\r\n").arg(st).arg(det));
    else
        logText("\r\n[host] QUERY no ack\r\n");
}

/* 发 ENTER，等 ACK 后再收 600ms，把板子复位进 Boot 时打的日志带进来 */
void MainWindow::onEnter()
{
    if (!m_port.isOpen()) {
        QMessageBox::warning(this, "提示", "请先打开串口");
        return;
    }
    quint16 st = 0; quint32 det = 0;
    if (!sendFrame(CMD_ENTER)) { logText("\r\n[host] send fail\r\n"); return; }
    if (waitAck(CMD_ENTER, &st, &det, 1000))
        logText(QString("\r\n[host] ENTER ack: status=%1\r\n").arg(st));
    else
        logText("\r\n[host] ENTER no ack\r\n");
    for (int i = 0; i < 60; ++i) { pollOnce(); QThread::msleep(10); }
}

/* 选 .bin 固件，整个读进内存，顺便算好 crc32 显示出来 */
void MainWindow::onSelectFile()
{
    QString name = QFileDialog::getOpenFileName(this, "选择固件(.bin)", QString(), "BIN (*.bin)");
    if (name.isEmpty())
        return;
    QFile f(name);
    if (!f.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, "提示", "读取文件失败");
        return;
    }
    m_firmware = f.readAll();
    f.close();

    m_lblFile->setText(QString("%1   %2 字节   crc32=0x%3")
                       .arg(name.section('/', -1).section('\\', -1))
                       .arg(m_firmware.size())
                       .arg(crc32(m_firmware), 8, 16, QChar('0')));
}

/* 完整升级流程：先让 App 进 Boot，再按 128 字节一帧把固件发完 */
void MainWindow::onUpgrade()
{
    if (!m_port.isOpen()) {
        QMessageBox::warning(this, "提示", "请先打开串口");
        return;
    }
    if (m_firmware.isEmpty()) {
        QMessageBox::warning(this, "提示", "请先选择 .bin 固件");
        return;
    }

    quint16 st = 0; quint32 det = 0;
    const quint32 fwCrc = crc32(m_firmware);
    const int total = m_firmware.size();
    const int chunk = 128;              // 每帧 DATA 带的固件字节数

    m_btnUpgrade->setEnabled(false);
    m_progress->setValue(0);
    logText(QString("\r\n[host] === upgrade start: %1 bytes, crc32=0x%2 ===\r\n")
            .arg(total).arg(fwCrc, 8, 16, QChar('0')));

    /* 1. ENTER：让 App 置升级标志并复位进 Boot */
    sendFrame(CMD_ENTER);
    if (!waitAck(CMD_ENTER, &st, &det, 1500) || st != 0) {
        logText("[host] ENTER failed\r\n");
        m_btnUpgrade->setEnabled(true);
        return;
    }
    /* 等 600ms，让板子复位、Boot 把日志打出来 */
    for (int i = 0; i < 60; ++i) { pollOnce(); QThread::msleep(10); }

    /* 2. BEGIN：告诉 Boot 固件总长度和 crc32 */
    QByteArray beginPayload = le32(quint32(total)) + le32(fwCrc);
    sendFrame(CMD_BEGIN, beginPayload);
    if (!waitAck(CMD_BEGIN, &st, &det, 5000) || st != 0) {
        logText(QString("[host] BEGIN failed, status=%1\r\n").arg(st));
        m_btnUpgrade->setEnabled(true);
        return;
    }

    /* 3. DATA：从偏移 0 开始按 128 字节一帧发，每帧等 ACK */
    int off = 0;
    while (off < total) {
        QByteArray part = m_firmware.mid(off, chunk);
        sendFrame(CMD_DATA, le32(quint32(off)) + part);
        if (!waitAck(CMD_DATA, &st, &det, 3000) || st != 0) {
            logText(QString("[host] DATA failed at %1, status=%2\r\n").arg(off).arg(st));
            m_btnUpgrade->setEnabled(true);
            return;
        }
        off += part.size();
        m_progress->setValue(off * 100 / total);
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    }

    /* 4. END：Boot 校验整个固件的 crc32，回 ACK 后重启搬运到 App 区 */
    sendFrame(CMD_END);
    if (!waitAck(CMD_END, &st, &det, 5000) || st != 0) {
        logText(QString("[host] END failed, status=%1\r\n").arg(st));
        m_btnUpgrade->setEnabled(true);
        return;
    }

    /* 等 1.5 秒，把 Boot 搬运、跳 App 的日志收完 */
    for (int i = 0; i < 150; ++i) { pollOnce(); QThread::msleep(10); }
    logText("\r\n[host] === upgrade done ===\r\n");
    m_progress->setValue(100);
    m_btnUpgrade->setEnabled(true);
}