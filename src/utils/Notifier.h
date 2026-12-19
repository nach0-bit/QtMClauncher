#pragma once
#include <QtWidgets>

// Notificaciones de escritorio: QSystemTrayIcon y, en Linux sin bandeja, notify-send.
class Notifier {
public:
    Notifier(QObject *parent, const QIcon &icon);
    void show(const QString &title, const QString &text);
private:
    QSystemTrayIcon *tray = nullptr;
};
