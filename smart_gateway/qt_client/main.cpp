#include "mainwindow.h"
#include <QApplication>
#include <QFont>
#include <QScreen>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);

#ifdef Q_OS_LINUX
    QFont appFont(QStringLiteral("Source Han Sans CN"), 11);
    a.setFont(appFont);
#endif

    MainWindow w;
#ifdef __aarch64__
    w.showMaximized();
#else
    QScreen *scr = QApplication::primaryScreen();
    if (scr && scr->availableGeometry().width() <= 900) {
        w.showMaximized();
    } else {
        w.show();
    }
#endif
    return a.exec();
}
