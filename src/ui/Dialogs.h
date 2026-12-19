#pragma once
#include <QtWidgets>

void modrinthDialog(QWidget *parent, const QString &version, const QString &instDir, int loader, int startType = 0);
void skinsDialog(QWidget *parent, const QString &instDir, const QString &userName, int loader,
                 const QString &version, const QString &tmpDir);
void shadersDialog(QWidget *parent, const QString &instDir, const QString &version, int loader);
QString modpackDialog(QWidget *parent, const QString &tmpDir);
void worldsDialog(QWidget *parent, const QString &instDir);
QString serversDialog(QWidget *parent, const QString &file);
void modsManagerDialog(QWidget *parent, const QString &modsDir, const QString &version, int loader);
