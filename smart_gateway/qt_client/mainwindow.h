#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QBoxLayout>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QJsonObject>
#include <QLineEdit>
#include <QMainWindow>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPushButton>
#include <QResizeEvent>
#include <QSlider>
#include <QTcpSocket>
#include <QTextEdit>
#include <QTimer>

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

protected:
    void resizeEvent(QResizeEvent *event) override;

private slots:
    void onToggleConnect();
    void onTcpConnected();
    void onTcpDisconnected();
    void onTcpReadyRead();
    void onPollTimer();

    void sendControlCommand();
    void scheduleControlCommand();
    void onApplyTempThreshold();
    void onAllOff();

    void onStartStream();
    void onStopStream();
    void onSnapshot();
    void onToggleRecord();
    void onMjpegReadyRead();

private:
    void setupUi();
    void updateResponsiveLayout(int width);
    void appendLog(const QString &msg);
    void applyStateJson(const QByteArray &jsonBytes);
    void postHttpAction(const QString &path, const QByteArray &body = QByteArray());
    void startMjpegStream();
    void stopMjpegStream();
    static void updateToggleButtonStyle(QPushButton *btn, bool on, const QString &onText, const QString &offText, const QString &onColor);

    QBoxLayout *m_bodyLayout;

    QLineEdit *m_ipEdit;
    QLineEdit *m_httpPortEdit;
    QLineEdit *m_tcpPortEdit;
    QPushButton *m_connectBtn;
    QPushButton *m_exitBtn;
    QLabel *m_statusLabel;
    QLabel *m_alarmBanner;

    QLabel *m_videoLabel;
    QLabel *m_camInfoLabel;
    QPushButton *m_btnStartStream;
    QPushButton *m_btnStopStream;
    QPushButton *m_btnSnapshot;
    QPushButton *m_btnRecord;

    QLabel *m_tempVal;
    QLabel *m_humiVal;
    QLabel *m_lightVal;
    QLabel *m_irVal;

    QLabel *m_feedback;
    QComboBox *m_methodCombo;
    QPushButton *m_ledBtn;
    QSlider *m_ledSlider;
    QLabel *m_ledBriLabel;

    QPushButton *m_motorBtn;
    QSlider *m_motorSlider;
    QLabel *m_motorSpdLabel;
    QPushButton *m_dirFwdBtn;
    QPushButton *m_dirRevBtn;

    QPushButton *m_buzzerBtn;
    QPushButton *m_allOffBtn;

    QDoubleSpinBox *m_tempThreshSpin;
    QPushButton *m_btnApplyTemp;

    QTextEdit *m_logView;

    QTcpSocket *m_tcpSocket;
    QNetworkAccessManager *m_nam;
    QNetworkReply *m_mjpegReply;
    QByteArray m_mjpegBuf;
    QByteArray m_tcpRxBuf;
    QTimer *m_pollTimer;
    QTimer *m_ctrlDebounceTimer;

    int m_motorDir;
    bool m_updatingUi;
    bool m_connected;
    bool m_recording = false;
    QJsonObject m_pending;
    QNetworkReply *m_poll = nullptr;
};

#endif // MAINWINDOW_H
