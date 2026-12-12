#include "mainwindow.h"

#include <QApplication>
#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QPixmap>
#include <QScrollArea>
#include <QScroller>
#include <QUrl>
#include <QVBoxLayout>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
      m_bodyLayout(nullptr),
      m_tcpSocket(new QTcpSocket(this)),
      m_nam(new QNetworkAccessManager(this)),
      m_mjpegReply(nullptr),
      m_pollTimer(new QTimer(this)),
      m_ctrlDebounceTimer(new QTimer(this)),
      m_motorDir(1),
      m_updatingUi(false),
      m_connected(false)
{
    setupUi();

    m_ctrlDebounceTimer->setSingleShot(true);
    m_ctrlDebounceTimer->setInterval(120);
    connect(m_ctrlDebounceTimer, &QTimer::timeout, this, &MainWindow::sendControlCommand);

    connect(m_connectBtn, &QPushButton::clicked, this, &MainWindow::onToggleConnect);
    connect(m_exitBtn, &QPushButton::clicked, qApp, &QApplication::quit);
    connect(m_tcpSocket, &QTcpSocket::connected, this, &MainWindow::onTcpConnected);
    connect(m_tcpSocket, &QTcpSocket::disconnected, this, &MainWindow::onTcpDisconnected);
    connect(m_tcpSocket, &QTcpSocket::readyRead, this, &MainWindow::onTcpReadyRead);

    connect(m_btnStartStream, &QPushButton::clicked, this, &MainWindow::onStartStream);
    connect(m_btnStopStream, &QPushButton::clicked, this, &MainWindow::onStopStream);
    connect(m_btnSnapshot, &QPushButton::clicked, this, &MainWindow::onSnapshot);
    connect(m_btnRecord, &QPushButton::clicked, this, &MainWindow::onToggleRecord);

    connect(m_ledBtn, &QPushButton::toggled, this, [this](bool on) {
        updateToggleButtonStyle(m_ledBtn, on, QStringLiteral("LED 已开启"), QStringLiteral("LED 已关闭"), "#f59e0b");
        if (m_updatingUi) return;
        if (on && !m_ledSlider->value()) m_ledSlider->setValue(60);
        m_pending["led_on"] = on ? 1 : 0;
        sendControlCommand();
    });
    connect(m_motorBtn, &QPushButton::toggled, this, [this](bool on) {
        updateToggleButtonStyle(m_motorBtn, on, QStringLiteral("电机运行中"), QStringLiteral("电机已停止"), "#3b82f6");
        if (!m_updatingUi) { m_pending["motor_on"] = on ? 1 : 0; sendControlCommand(); }
    });
    connect(m_buzzerBtn, &QPushButton::toggled, this, [this](bool on) {
        updateToggleButtonStyle(m_buzzerBtn, on, QStringLiteral("蜂鸣器报警中"), QStringLiteral("蜂鸣器关闭"), "#ef4444");
        if (!m_updatingUi) { m_pending["buzzer"] = on ? 1 : 0; sendControlCommand(); }
    });

    connect(m_ledSlider, &QSlider::valueChanged, this, [this](int v) {
        m_ledBriLabel->setText(QString("%1%").arg(v));
        if (m_updatingUi) return;
        m_pending["led_bri"] = v;
        if (!v && m_ledBtn->isChecked()) m_ledBtn->setChecked(false);
        else scheduleControlCommand();
    });
    connect(m_ledSlider, &QSlider::sliderReleased, this, [this]() {
        m_ctrlDebounceTimer->stop();
        sendControlCommand();
    });

    connect(m_motorSlider, &QSlider::valueChanged, this, [this](int v) {
        m_motorSpdLabel->setText(QString("%1%").arg(v));
        if (!m_updatingUi) { m_pending["motor_spd"] = v; scheduleControlCommand(); }
    });
    connect(m_motorSlider, &QSlider::sliderReleased, this, [this]() {
        m_ctrlDebounceTimer->stop();
        sendControlCommand();
    });

    connect(m_dirFwdBtn, &QPushButton::clicked, this, [this]() {
        m_motorDir = 1;
        m_dirFwdBtn->setChecked(true);
        m_dirRevBtn->setChecked(false);
        if (!m_updatingUi) { m_pending["motor_dir"] = m_motorDir ? 1 : 0; sendControlCommand(); }
    });
    connect(m_dirRevBtn, &QPushButton::clicked, this, [this]() {
        m_motorDir = 0;
        m_dirFwdBtn->setChecked(false);
        m_dirRevBtn->setChecked(true);
        if (!m_updatingUi) { m_pending["motor_dir"] = m_motorDir ? 1 : 0; sendControlCommand(); }
    });

    connect(m_allOffBtn, &QPushButton::clicked, this, &MainWindow::onAllOff);
    connect(m_btnApplyTemp, &QPushButton::clicked, this, &MainWindow::onApplyTempThreshold);
    connect(m_pollTimer, &QTimer::timeout, this, &MainWindow::onPollTimer);

    /* 在 RK3568 板端启动后自动连接本机网关 */
    QTimer::singleShot(180, this, [this]() { if (!m_connected) onToggleConnect(); });
}

MainWindow::~MainWindow()
{
    stopMjpegStream();
}

void MainWindow::updateToggleButtonStyle(QPushButton *btn, bool on, const QString &onText, const QString &offText, const QString &onColor)
{
    btn->setText(on ? onText : offText);
    if (on) {
        btn->setStyleSheet(QString(
            "QPushButton { background:%1; color:white; font-size:15px; font-weight:bold;"
            " padding:10px 14px; border-radius:10px; border:none; min-height:42px; }").arg(onColor));
    } else {
        btn->setStyleSheet(
            "QPushButton { background:#e2e8f0; color:#334155; font-size:15px; font-weight:bold;"
            " padding:10px 14px; border-radius:10px; border:1px solid #cbd5e1; min-height:42px; }");
    }
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    updateResponsiveLayout(event->size().width());
}

void MainWindow::updateResponsiveLayout(int width)
{
    if (!m_bodyLayout) return;
    QBoxLayout::Direction target = (width < 980) ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
    if (m_bodyLayout->direction() != target) {
        m_bodyLayout->setDirection(target);
    }
}

void MainWindow::setupUi()
{
    setWindowTitle(QStringLiteral("RK3568 智能网关板端控制中心 (Qt)"));
    resize(1160, 790);

    setStyleSheet(
        "QMainWindow { background: #f1f5f9; }"
        "QGroupBox { background: #ffffff; border: 1px solid #e2e8f0; border-radius: 12px;"
        "  margin-top: 14px; padding-top: 16px; font-size: 15px; font-weight: bold; color: #1e293b; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 14px; padding: 0 6px; }"
        "QSlider::groove:horizontal { height: 12px; background: #e2e8f0; border-radius: 6px; }"
        "QSlider::sub-page:horizontal { background: #6366f1; border-radius: 6px; }"
        "QSlider::handle:horizontal { width: 28px; height: 28px; margin: -9px 0; border-radius: 14px;"
        "  background: #4f46e5; border: 3px solid #ffffff; }"
    );

    QWidget *outer = new QWidget(this);
    setCentralWidget(outer);
    QVBoxLayout *outerLayout = new QVBoxLayout(outer);
    outerLayout->setContentsMargins(10, 10, 10, 10);
    outerLayout->setSpacing(8);

    /* 顶部状态与连接栏 */
    QFrame *topBar = new QFrame;
    topBar->setObjectName("header");
    topBar->setStyleSheet(
        "QFrame#header { background: qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 #172554, stop:1 #5c67f2);"
        " border-radius: 12px; padding: 8px; }"
        "QLabel { color: white; font-weight: bold; }"
        "QLineEdit { background: rgba(255,255,255,0.92); color:#0f172a; border-radius:6px; padding:4px 6px; }"
    );
    QVBoxLayout *topWrapper = new QVBoxLayout(topBar);
    topWrapper->setSpacing(6);

    QHBoxLayout *topRow1 = new QHBoxLayout;
    QLabel *titleLbl = new QLabel(QStringLiteral("RK3568   智能控制中心"));
    titleLbl->setStyleSheet("font-size: 18px;");
    m_statusLabel = new QLabel(QStringLiteral("初始化中..."));
    m_statusLabel->setStyleSheet("background: rgba(255,255,255,0.2); padding: 4px 10px; border-radius: 10px; font-size: 13px;");
    m_exitBtn = new QPushButton(QStringLiteral("退出"));
    m_exitBtn->setStyleSheet("QPushButton { background:rgba(15,23,42,0.45); color:white; border-radius:8px; padding:6px 12px; font-weight:bold; }");
    topRow1->addWidget(titleLbl);
    topRow1->addStretch();
    topRow1->addWidget(m_statusLabel);
    topRow1->addWidget(m_exitBtn);

    QHBoxLayout *topRow2 = new QHBoxLayout;
    m_ipEdit = new QLineEdit("127.0.0.1");
    m_ipEdit->setFixedWidth(120);
    m_httpPortEdit = new QLineEdit("8080");
    m_httpPortEdit->setFixedWidth(56);
    m_tcpPortEdit = new QLineEdit("9000");
    m_tcpPortEdit->setFixedWidth(56);
    m_connectBtn = new QPushButton(QStringLiteral("连接网关"));
    m_connectBtn->setStyleSheet("QPushButton { background:#10b981; color:white; border-radius:8px; padding:6px 14px; font-weight:bold; }");

    topRow2->addWidget(new QLabel("IP:"));
    topRow2->addWidget(m_ipEdit);
    topRow2->addWidget(new QLabel("HTTP:"));
    topRow2->addWidget(m_httpPortEdit);
    topRow2->addWidget(new QLabel("TCP:"));
    topRow2->addWidget(m_tcpPortEdit);
    topRow2->addStretch();
    topRow2->addWidget(m_connectBtn);

    topWrapper->addLayout(topRow1);
    topWrapper->addLayout(topRow2);
    outerLayout->addWidget(topBar);

    /* 实时告警提示条 */
    m_alarmBanner = new QLabel;
    m_alarmBanner->setVisible(false);
    m_alarmBanner->setAlignment(Qt::AlignCenter);
    m_alarmBanner->setStyleSheet("background:#fee2e2; color:#b91c1c; border:1px solid #fca5a5; border-radius:8px; padding:8px; font-size:15px; font-weight:bold;");
    outerLayout->addWidget(m_alarmBanner);

    /* 主滚动区域（适配 800x1280 竖屏与横屏触摸滑动） */
    QScrollArea *scrollArea = new QScrollArea;
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    QScroller::grabGesture(scrollArea->viewport(), QScroller::LeftMouseButtonGesture);
    outerLayout->addWidget(scrollArea, 1);

    QWidget *scrollContent = new QWidget;
    scrollArea->setWidget(scrollContent);

    m_bodyLayout = new QBoxLayout(QBoxLayout::TopToBottom, scrollContent);
    m_bodyLayout->setContentsMargins(0, 0, 0, 0);
    m_bodyLayout->setSpacing(10);

    /* 第一栏：4 传感器卡片 + 实时监控画面 */
    QVBoxLayout *leftLayout = new QVBoxLayout;
    leftLayout->setSpacing(10);
    m_bodyLayout->addLayout(leftLayout, 1);

    QGridLayout *sensorGrid = new QGridLayout;
    sensorGrid->setSpacing(8);
    auto makeSensorCard = [&](const QString &name, const QString &unit, const QString &accent, QLabel *&valOut) {
        QGroupBox *box = new QGroupBox(name);
        QVBoxLayout *bl = new QVBoxLayout(box);
        bl->setSpacing(2);
        valOut = new QLabel("--");
        valOut->setAlignment(Qt::AlignCenter);
        valOut->setStyleSheet(QString("font-size: 26px; font-weight: bold; color: %1;").arg(accent));
        QLabel *uLbl = new QLabel(unit);
        uLbl->setAlignment(Qt::AlignCenter);
        uLbl->setStyleSheet("color: #64748b; font-size: 12px;");
        bl->addWidget(valOut);
        bl->addWidget(uLbl);
        return box;
    };
    sensorGrid->addWidget(makeSensorCard(QStringLiteral("温度"), QStringLiteral("°C"), "#4f46e5", m_tempVal), 0, 0);
    sensorGrid->addWidget(makeSensorCard(QStringLiteral("湿度"), QStringLiteral("% RH"), "#0ea5e9", m_humiVal), 0, 1);
    sensorGrid->addWidget(makeSensorCard(QStringLiteral("光照强度"), QStringLiteral("Lux"), "#d97706", m_lightVal), 1, 0);
    sensorGrid->addWidget(makeSensorCard(QStringLiteral("红外检测"), QStringLiteral("人体感应"), "#10b981", m_irVal), 1, 1);

    leftLayout->addLayout(sensorGrid);

    QGroupBox *videoBox = new QGroupBox(QStringLiteral("实时监控"));
    QVBoxLayout *vLayout = new QVBoxLayout(videoBox);
    m_camInfoLabel = new QLabel(QStringLiteral("摄像头检测中..."));
    m_camInfoLabel->setWordWrap(true);
    m_camInfoLabel->setStyleSheet("background:#fef3c7; color:#92400e; padding:4px 8px; border-radius:6px; font-size:12px; font-weight:bold;");
    vLayout->addWidget(m_camInfoLabel);
    m_videoLabel = new QLabel(QStringLiteral("点击“开始推流”查看监控画面"));
    m_videoLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    m_videoLabel->setMinimumSize(320, 220);
    m_videoLabel->setAlignment(Qt::AlignCenter);
    m_videoLabel->setStyleSheet("background-color: #0b0f19; color: #94a3b8; border-radius: 8px; font-size: 14px;");
    vLayout->addWidget(m_videoLabel, 1);

    QHBoxLayout *vBtnLayout = new QHBoxLayout;
    m_btnStartStream = new QPushButton(QStringLiteral("开始推流"));
    m_btnStopStream = new QPushButton(QStringLiteral("停止推流"));
    m_btnSnapshot = new QPushButton(QStringLiteral("抓拍照片"));
    m_btnRecord = new QPushButton(QStringLiteral("视频录制"));
    m_btnStartStream->setStyleSheet("QPushButton { background:#3b82f6;color:white;padding:10px;border-radius:8px;font-weight:bold;min-height:38px; }");
    m_btnStopStream->setStyleSheet("QPushButton { background:#64748b;color:white;padding:10px;border-radius:8px;font-weight:bold;min-height:38px; }");
    m_btnSnapshot->setStyleSheet("QPushButton { background:#10b981;color:white;padding:10px;border-radius:8px;font-weight:bold;min-height:38px; }");
    m_btnRecord->setStyleSheet("QPushButton { background:#ef4444;color:white;padding:10px;border-radius:8px;font-weight:bold;min-height:38px; }");
    vBtnLayout->addWidget(m_btnStartStream);
    vBtnLayout->addWidget(m_btnStopStream);
    vBtnLayout->addWidget(m_btnSnapshot);
    vBtnLayout->addWidget(m_btnRecord);
    vLayout->addLayout(vBtnLayout);
    leftLayout->addWidget(videoBox, 1);

    /* 第二栏：STM32 硬件控制 + 阈值设置 + 运行日志 */
    QVBoxLayout *rightLayout = new QVBoxLayout;
    rightLayout->setSpacing(10);
    m_bodyLayout->addLayout(rightLayout, 1);

    QGroupBox *ctrlBox = new QGroupBox(QStringLiteral("设备控制"));
    QVBoxLayout *cLayout = new QVBoxLayout(ctrlBox);
    cLayout->setSpacing(10);

    /* 控制通道选择 (兼容老师 method 与双通道模式) */
    QHBoxLayout *methodRow = new QHBoxLayout;
    QLabel *methodLbl = new QLabel(QStringLiteral("控制下发通道:"));
    methodLbl->setStyleSheet("font-size:14px; font-weight:bold; color:#334155;");
    m_methodCombo = new QComboBox;
    m_methodCombo->addItem(QStringLiteral("双通道 (MQTT + ZigBee)"), "all");
    m_methodCombo->addItem(QStringLiteral("仅 MQTT 下发"), "mqtt");
    m_methodCombo->addItem(QStringLiteral("仅 ZigBee 串口下发"), "zigbee");
    m_methodCombo->setMinimumHeight(44);
    m_methodCombo->setStyleSheet("font-size:14px; padding:4px 8px; border:1px solid #cbd5e1; border-radius:8px;");
    methodRow->addWidget(methodLbl);
    methodRow->addWidget(m_methodCombo, 1);
    cLayout->addLayout(methodRow);
    m_feedback = new QLabel(QStringLiteral("等待节点回报"));
    m_feedback->setStyleSheet("font-size:14px;color:#334155;background:#eef2ff;padding:7px;border-radius:6px;");
    cLayout->addWidget(m_feedback);

    /* LED 控制 */
    m_ledBtn = new QPushButton;
    m_ledBtn->setCheckable(true);
    updateToggleButtonStyle(m_ledBtn, false, QStringLiteral("LED 已开启"), QStringLiteral("LED 已关闭"), "#f59e0b");
    m_ledSlider = new QSlider(Qt::Horizontal);
    m_ledSlider->setRange(0, 100);
    m_ledSlider->setValue(60);
    m_ledSlider->setMinimumHeight(34);
    m_ledBriLabel = new QLabel("60%");
    m_ledBriLabel->setFixedWidth(48);
    m_ledBriLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_ledBriLabel->setStyleSheet("font-weight:bold; font-size:15px;");
    QHBoxLayout *ledRow = new QHBoxLayout;
    ledRow->addWidget(new QLabel(QStringLiteral("亮度:")));
    ledRow->addWidget(m_ledSlider, 1);
    ledRow->addWidget(m_ledBriLabel);
    cLayout->addWidget(m_ledBtn);
    cLayout->addLayout(ledRow);

    /* 直流电机控制 */
    m_motorBtn = new QPushButton;
    m_motorBtn->setCheckable(true);
    updateToggleButtonStyle(m_motorBtn, false, QStringLiteral("电机运行中"), QStringLiteral("电机已停止"), "#3b82f6");
    m_motorSlider = new QSlider(Qt::Horizontal);
    m_motorSlider->setRange(0, 100);
    m_motorSlider->setValue(50);
    m_motorSlider->setMinimumHeight(34);
    m_motorSpdLabel = new QLabel("50%");
    m_motorSpdLabel->setFixedWidth(48);
    m_motorSpdLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_motorSpdLabel->setStyleSheet("font-weight:bold; font-size:15px;");
    QHBoxLayout *motRow = new QHBoxLayout;
    motRow->addWidget(new QLabel(QStringLiteral("转速:")));
    motRow->addWidget(m_motorSlider, 1);
    motRow->addWidget(m_motorSpdLabel);

    m_dirFwdBtn = new QPushButton(QStringLiteral("正向旋转"));
    m_dirRevBtn = new QPushButton(QStringLiteral("反向旋转"));
    m_dirFwdBtn->setCheckable(true);
    m_dirRevBtn->setCheckable(true);
    m_dirFwdBtn->setChecked(true);
    QString dirStyle =
        "QPushButton { background:#e2e8f0; color:#334155; border-radius:8px; padding:10px; font-weight:bold; min-height:38px; }"
        "QPushButton:checked { background:#4f46e5; color:white; }";
    m_dirFwdBtn->setStyleSheet(dirStyle);
    m_dirRevBtn->setStyleSheet(dirStyle);
    QHBoxLayout *dirRow = new QHBoxLayout;
    dirRow->addWidget(m_dirFwdBtn);
    dirRow->addWidget(m_dirRevBtn);

    cLayout->addWidget(m_motorBtn);
    cLayout->addLayout(motRow);
    cLayout->addLayout(dirRow);

    /* 蜂鸣器 & 一键全关 */
    QHBoxLayout *buzzRow = new QHBoxLayout;
    m_buzzerBtn = new QPushButton;
    m_buzzerBtn->setCheckable(true);
    updateToggleButtonStyle(m_buzzerBtn, false, QStringLiteral("蜂鸣器报警中"), QStringLiteral("蜂鸣器关闭"), "#ef4444");
    m_allOffBtn = new QPushButton(QStringLiteral("一键全关 / 消警"));
    m_allOffBtn->setStyleSheet("QPushButton { background:#0f172a; color:white; font-size:14px; font-weight:bold; padding:10px 14px; border-radius:10px; min-height:42px; }");
    buzzRow->addWidget(m_buzzerBtn, 1);
    buzzRow->addWidget(m_allOffBtn);
    cLayout->addLayout(buzzRow);

    /* 高温阈值同步 (/api/temp) */
    QHBoxLayout *threshRow = new QHBoxLayout;
    QLabel *thLbl = new QLabel(QStringLiteral("高温报警阈值(°C):"));
    m_tempThreshSpin = new QDoubleSpinBox;
    m_tempThreshSpin->setRange(10.0, 90.0);
    m_tempThreshSpin->setSingleStep(1.0);
    m_tempThreshSpin->setValue(35.0);
    m_tempThreshSpin->setMinimumHeight(34);
    m_btnApplyTemp = new QPushButton(QStringLiteral("应用阈值"));
    m_btnApplyTemp->setStyleSheet("QPushButton { background:#6366f1; color:white; font-weight:bold; padding:8px 14px; border-radius:8px; min-height:34px; }");
    threshRow->addWidget(thLbl);
    threshRow->addWidget(m_tempThreshSpin);
    threshRow->addWidget(m_btnApplyTemp);
    cLayout->addLayout(threshRow);

    rightLayout->addWidget(ctrlBox);

    QGroupBox *logBox = new QGroupBox(QStringLiteral("系统运行日志"));
    QVBoxLayout *lLayout = new QVBoxLayout(logBox);
    m_logView = new QTextEdit;
    m_logView->document()->setMaximumBlockCount(250);
    m_logView->setReadOnly(true);
    m_logView->setMinimumHeight(140);
    m_logView->setStyleSheet("background:#0b0f19; color:#cbd5e1; font-family:monospace; font-size:12px; border-radius:8px;");
    lLayout->addWidget(m_logView);
    rightLayout->addWidget(logBox, 1);

    updateResponsiveLayout(width());
}

void MainWindow::appendLog(const QString &msg)
{
    QString ts = QDateTime::currentDateTime().toString("HH:mm:ss");
    m_logView->append(QString("[%1] %2").arg(ts, msg));
}

void MainWindow::onToggleConnect()
{
    if (m_connected) {
        m_connected = false;
        m_pollTimer->stop();
        m_ctrlDebounceTimer->stop();
        m_pending = QJsonObject();
        if (m_poll) m_poll->abort();
        m_videoLabel->setText(QStringLiteral("已断开"));
        m_tcpRxBuf.clear();
        for (auto edit : {m_ipEdit, m_httpPortEdit, m_tcpPortEdit}) edit->setEnabled(true);
        stopMjpegStream();
        m_tcpSocket->abort();
        m_connectBtn->setText(QStringLiteral("连接网关"));
        m_feedback->setText(QStringLiteral("暂无节点回报"));
        m_statusLabel->setText(QStringLiteral("已断开"));
        appendLog(QStringLiteral("已断开网关连接"));
        return;
    }

    QString ip = m_ipEdit->text().trimmed();
    quint16 tcpPort = static_cast<quint16>(m_tcpPortEdit->text().toUInt());
    m_tcpSocket->connectToHost(ip, tcpPort);
    for (auto edit : {m_ipEdit, m_httpPortEdit, m_tcpPortEdit}) edit->setEnabled(false);
    m_pollTimer->start(800);
    m_connected = true;
    m_connectBtn->setText(QStringLiteral("断开连接"));
    m_statusLabel->setText(QStringLiteral("连接中..."));
    appendLog(QString("正在连接 RK3568 网关 %1 (HTTP:%2 / TCP:%3)...").arg(ip, m_httpPortEdit->text(), m_tcpPortEdit->text()));
    onPollTimer();
}

void MainWindow::onTcpConnected()
{
    m_statusLabel->setText(QStringLiteral("TCP 已连接"));
    appendLog(QStringLiteral("TCP 实时数据通道已建立"));
}

void MainWindow::onTcpDisconnected()
{
    if (m_connected) {
        m_statusLabel->setText(QStringLiteral("HTTP 轮询模式"));
    }
}

void MainWindow::onTcpReadyRead()
{
    m_tcpRxBuf.append(m_tcpSocket->readAll());
    int idx;
    while ((idx = m_tcpRxBuf.indexOf('\n')) >= 0) {
        QByteArray line = m_tcpRxBuf.left(idx).trimmed();
        m_tcpRxBuf.remove(0, idx + 1);
        if (!line.isEmpty()) {
            applyStateJson(line);
        }
    }
}

void MainWindow::onPollTimer()
{
    if (!m_connected || m_poll) return;
    QUrl url(QString("http://%1:%2/api/status").arg(m_ipEdit->text().trimmed(), m_httpPortEdit->text().trimmed()));
    QNetworkReply *reply = m_nam->get(QNetworkRequest(url));
    m_poll = reply;
    QTimer::singleShot(3500, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        m_poll = nullptr;
        if (!m_connected) { reply->deleteLater(); return; }
        if (reply->error() == QNetworkReply::NoError) {
            applyStateJson(reply->readAll());
        } else {
            m_feedback->setText(QStringLiteral("暂无节点回报"));
            m_statusLabel->setText(m_tcpSocket->state() == QAbstractSocket::ConnectedState ? "TCP 在线 · HTTP 异常" : "网关离线");
        }
        reply->deleteLater();
    });
}

void MainWindow::applyStateJson(const QByteArray &jsonBytes)
{
    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        return;
    }
    QJsonObject obj = doc.object();

    // TCP snapshots omit transport health. Keep the last HTTP reading.
    if (obj.contains("mqtt_online") && obj.contains("zigbee_online")) {
        m_statusLabel->setText(QStringLiteral("MQTT %1  ·  ZigBee %2  ·  节点%3")
            .arg(obj["mqtt_online"].toBool() ? "已连接" : "离线")
            .arg(obj["zigbee_online"].toBool() ? "串口就绪" : "不可用")
            .arg(obj["node_online"].toBool() ? "在线" : "离线"));
    }

    if (obj.contains("reported_led")) {
        const int led = obj["reported_led"].toInt(-1);
        const int buzz = obj["reported_buzzer"].toInt(-1);
        m_feedback->setText(led < 0 || buzz < 0 ? QStringLiteral("暂无节点回报") :
            QStringLiteral("节点回报    LED %1    ·    蜂鸣器 %2").arg(led ? "开" : "关").arg(buzz ? "开" : "关"));
    }
    if (obj.contains("camera_name")) {
        bool camOn = obj["camera_online"].toBool();
        QString camDev = obj["camera_device"].toString();
        QString camName = obj["camera_name"].toString();
        m_camInfoLabel->setText(camOn ? QString("已识别摄像头: %1 (%2)").arg(camName, camDev) : camName);
        m_camInfoLabel->setStyleSheet(camOn
            ? "background:#dcfce7; color:#166534; padding:4px 8px; border-radius:6px; font-size:12px; font-weight:bold;"
            : "background:#fef3c7; color:#92400e; padding:4px 8px; border-radius:6px; font-size:12px; font-weight:bold;");
    }

    if (obj.contains("temp"))  m_tempVal->setText(QString::number(obj["temp"].toDouble(), 'f', 1));
    if (obj.contains("humi"))  m_humiVal->setText(QString::number(obj["humi"].toDouble(), 'f', 1));
    if (obj.contains("light")) {
        m_lightVal->setText(QString::number(obj["light"].toInt()));
    } else if (obj.contains("ntc")) {
        m_lightVal->setText(QString::number(obj["ntc"].toInt()));
    }

    if (obj.contains("ir") || obj.contains("ir_trig")) {
        bool trig = (obj["ir_trig"].toInt() != 0) || (obj["ir"].toInt() == 1) || (obj["ir"].toInt() > 2000);
        m_irVal->setText(trig ? QStringLiteral("有人") : QStringLiteral("正常安全"));
        m_irVal->setStyleSheet(trig
                               ? "font-size: 24px; font-weight: bold; color: #dc2626;"
                               : "font-size: 24px; font-weight: bold; color: #10b981;");
    }

    bool alarmActive = obj["alarm_active"].toBool();
    QString alarmReason = obj["alarm_reason"].toString();
    if (alarmActive && !alarmReason.isEmpty()) {
        m_alarmBanner->setText(QString("⚠ 网关告警: %1").arg(alarmReason));
        m_alarmBanner->setVisible(true);
    } else {
        m_alarmBanner->setVisible(false);
    }

    m_updatingUi = true;
    if (obj.contains("video_streaming")) {
        const bool live = obj["video_streaming"].toBool();
        m_btnStartStream->setEnabled(!live);
        m_btnStopStream->setEnabled(live);
        if (live && !m_mjpegReply) startMjpegStream();
        if (!live && m_mjpegReply) {
            stopMjpegStream();
            m_videoLabel->setText(QStringLiteral("推流已停止"));
        }
    }
    if (m_ledSlider->isSliderDown() || m_pending.contains("led_bri")) {
        obj.remove("led_bri"); obj.remove("led_br");
    }
    if (m_motorSlider->isSliderDown() || m_pending.contains("motor_spd")) {
        obj.remove("motor_spd"); obj.remove("motor_sp");
    }
    if (obj.contains("led_on")) {
        const int brightness = obj["led_bri"].toInt(obj["led_br"].toInt(1));
        m_ledBtn->setChecked(obj["led_on"].toInt() && brightness > 0);
    }
    if (obj.contains("led_bri")) {
        m_ledSlider->setValue(obj["led_bri"].toInt());
    } else if (obj.contains("led_br")) {
        m_ledSlider->setValue(obj["led_br"].toInt());
    }
    if (obj.contains("motor_on")) m_motorBtn->setChecked(obj["motor_on"].toInt() != 0);
    if (obj.contains("motor_spd")) {
        m_motorSlider->setValue(obj["motor_spd"].toInt());
    } else if (obj.contains("motor_sp")) {
        m_motorSlider->setValue(obj["motor_sp"].toInt());
    }
    if (obj.contains("motor_dir")) {
        m_motorDir = obj["motor_dir"].toInt() ? 1 : 0;
        m_dirFwdBtn->setChecked(m_motorDir == 1);
        m_dirRevBtn->setChecked(m_motorDir == 0);
    }
    if (obj.contains("buzzer")) m_buzzerBtn->setChecked(obj["buzzer"].toInt() != 0);
    if (obj.contains("thresholds") && obj["thresholds"].isObject()) {
        QJsonObject th = obj["thresholds"].toObject();
        if (th.contains("temp_max") && !m_tempThreshSpin->hasFocus()) {
            m_tempThreshSpin->setValue(th["temp_max"].toDouble());
        }
    }
    if (obj.contains("video_recording")) {
        m_recording = obj["video_recording"].toBool();
        m_btnRecord->setText(m_recording ? QStringLiteral("停止录制") : QStringLiteral("视频录制"));
    }
    m_updatingUi = false;
}

void MainWindow::scheduleControlCommand()
{
    m_ctrlDebounceTimer->start();
}

void MainWindow::sendControlCommand()
{
    if (m_updatingUi) return;

    if (m_pending.isEmpty()) return;
    m_ctrlDebounceTimer->stop();
    const QJsonObject payloadObj = m_pending;
    m_pending = QJsonObject();
    if (!m_connected) return;

    QJsonObject rootObj;
    rootObj["type"] = "control";
    rootObj["method"] = m_methodCombo->currentData().toString();
    rootObj["payload"] = payloadObj;

    QByteArray payload = QJsonDocument(rootObj).toJson(QJsonDocument::Compact);
    if (m_tcpSocket->state() == QAbstractSocket::ConnectedState) {
        m_tcpSocket->write(payload + "\n");
    } else {
        postHttpAction("/api/control", payload);
    }
    appendLog(QString("下发控制 STM32: %1").arg(QString::fromUtf8(payload)));
}

void MainWindow::onAllOff()
{
    m_updatingUi = true;
    m_pending = QJsonObject{{"led_on", 0}, {"motor_on", 0}, {"buzzer", 0}};
    m_ledBtn->setChecked(false);
    m_motorBtn->setChecked(false);
    m_buzzerBtn->setChecked(false);
    m_updatingUi = false;
    sendControlCommand();
}

void MainWindow::onApplyTempThreshold()
{
    QJsonObject obj;
    obj["temp"] = m_tempThreshSpin->value();
    QByteArray body = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    postHttpAction("/api/temp", body);
    appendLog(QString("设置高温告警阈值: %1 °C").arg(m_tempThreshSpin->value(), 0, 'f', 1));
}

void MainWindow::postHttpAction(const QString &path, const QByteArray &body)
{
    if (!m_connected) return;
    QUrl url(QString("http://%1:%2%3").arg(m_ipEdit->text().trimmed(), m_httpPortEdit->text().trimmed(), path));
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QNetworkReply *reply = m_nam->post(req, body);
    connect(reply, &QNetworkReply::finished, this, [this, path, reply]() {
        if (reply->error() != QNetworkReply::NoError) {
            appendLog(QString("请求 %1 失败: %2").arg(path, reply->errorString()));
        } else {
            QByteArray resp = reply->readAll();
            if (path == "/api/video/snapshot") {
                appendLog(QString("抓拍结果: %1").arg(QString::fromUtf8(resp)));
            }
        }
        reply->deleteLater();
    });
}

void MainWindow::onStartStream()
{
    postHttpAction("/api/video/start");

    appendLog(QStringLiteral("请求开启 GStreamer 视频推流"));
}

void MainWindow::onStopStream()
{
    stopMjpegStream();
    postHttpAction("/api/video/stop");
    m_videoLabel->setPixmap(QPixmap());
    m_videoLabel->setText(QStringLiteral("推流已停止"));
    appendLog(QStringLiteral("请求停止视频推流"));
}

void MainWindow::onSnapshot()
{
    postHttpAction("/api/video/snapshot");
}

void MainWindow::onToggleRecord()
{
    postHttpAction(m_recording ? "/api/camera/stop_record" : "/api/camera/start_record");
    appendLog(QStringLiteral("切换视频录制状态"));
}

void MainWindow::startMjpegStream()
{
    stopMjpegStream();
    QUrl url(QString("http://%1:%2/api/video/stream").arg(m_ipEdit->text().trimmed(), m_httpPortEdit->text().trimmed()));
    m_mjpegReply = m_nam->get(QNetworkRequest(url));
    auto stream = m_mjpegReply;
    connect(stream, &QNetworkReply::finished, this, [this, stream]() {
        stream->deleteLater();
        if (stream != m_mjpegReply) return;
        m_mjpegReply = nullptr;
        m_videoLabel->setText(QStringLiteral("视频中断，等待重连"));
    });
    connect(m_mjpegReply, &QNetworkReply::readyRead, this, &MainWindow::onMjpegReadyRead);
}

void MainWindow::stopMjpegStream()
{
    if (m_mjpegReply) {
        auto stream = m_mjpegReply;
        m_mjpegReply = nullptr;
        stream->abort();
        stream->deleteLater();
    }
    m_mjpegBuf.clear();
}

void MainWindow::onMjpegReadyRead()
{
    if (!m_mjpegReply) return;
    m_mjpegBuf.append(m_mjpegReply->readAll());

    while (true) {
        int soi = m_mjpegBuf.indexOf(QByteArray::fromHex("FFD8"));
        if (soi < 0) {
            if (m_mjpegBuf.size() > 65536) m_mjpegBuf.clear();
            break;
        }
        int eoi = m_mjpegBuf.indexOf(QByteArray::fromHex("FFD9"), soi + 2);
        if (eoi < 0) break;

        QByteArray jpeg = m_mjpegBuf.mid(soi, eoi - soi + 2);
        m_mjpegBuf.remove(0, eoi + 2);

        QPixmap px;
        if (px.loadFromData(jpeg, "JPEG")) {
            m_videoLabel->setPixmap(px.scaled(m_videoLabel->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        }
    }
}
