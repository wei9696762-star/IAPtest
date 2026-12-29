#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QSerialPort>
#include <QTimer>
#include <QByteArray>
#include <QVector>

class QComboBox;
class QPushButton;
class QLabel;
class QProgressBar;
class QPlainTextEdit;

/* 设备回的一帧 ACK：应答哪个命令、状态码、附加数据 */
struct AckInfo
{
    quint16 req;      // 对应请求的命令号
    quint16 status;   // 0=OK，其余为错误码
    quint32 detail;   // 附加信息，正常为 0
};

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void onRefreshPorts();   // 重新枚举可用串口
    void onOpenClose();      // 打开/关闭串口
    void onQuery();          // 发 QUERY，看设备在不在线
    void onEnter();          // 发 ENTER，让 App 置升级标志并复位进 Boot
    void onSelectFile();     // 选择 .bin 固件，显示大小和 crc32
    void onUpgrade();        // 整个升级流程：ENTER -> BEGIN -> DATA -> END
    void pollOnce();         // 读一次串口并解析

private:
    bool sendFrame(quint16 cmd, const QByteArray &payload = QByteArray());
    bool waitAck(quint16 req, quint16 *status, quint32 *detail, int timeoutMs);
    void parseRx();
    void logText(const QString &s);

    static quint16 crc16(const uchar *p, int n);   // 协议帧校验
    static quint32 crc32(const QByteArray &d);     // 固件整体校验

    QSerialPort m_port;
    QTimer m_timer;
    QByteArray m_rx;           // 串口收到、还没解析的原始字节
    QVector<AckInfo> m_acks;   // 解析出来、还没被 waitAck 取走的 ACK
    QByteArray m_firmware;     // 选中的固件内容

    QComboBox *m_portBox;
    QPushButton *m_btnOpen;
    QPushButton *m_btnQuery;
    QPushButton *m_btnEnter;
    QPushButton *m_btnFile;
    QPushButton *m_btnUpgrade;
    QLabel *m_lblFile;
    QProgressBar *m_progress;
    QPlainTextEdit *m_log;
};

#endif // MAINWINDOW_H