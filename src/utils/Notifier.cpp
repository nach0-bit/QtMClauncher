#include "utils/Notifier.h"

Notifier::Notifier(QObject *parent, const QIcon &icon) {
    if (QSystemTrayIcon::isSystemTrayAvailable() && QSystemTrayIcon::supportsMessages()) {
        tray = new QSystemTrayIcon(icon, parent);
        tray->setToolTip("QtMC Launcher");
        tray->show();
    }
}

void Notifier::show(const QString &title, const QString &text) {
    if (tray) { tray->showMessage(title, text, QSystemTrayIcon::Information, 6000); return; }
#ifdef Q_OS_LINUX
    const QString bin = QStandardPaths::findExecutable("notify-send");
    if (!bin.isEmpty()) QProcess::startDetached(bin, {"--app-name=QtMC Launcher", "--", title, text});
#endif
}
