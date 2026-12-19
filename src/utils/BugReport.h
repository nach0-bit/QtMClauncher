#pragma once
#include "models/Profile.h"
#include <QtWidgets>

// Muestra un resumen (launcher, SO, Java, perfil, últimos logs) listo para pegar en un issue.
void bugReportDialog(QWidget *parent, const QString &root, const Profile &p, const QString &lastJava);
