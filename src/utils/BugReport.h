#pragma once
#include "models/Profile.h"
#include <QtWidgets>

// Oculta datos personales de un texto antes de compartirlo: carpeta personal, nombre de jugador,
// servidor e IPs (de las IPs también se ocupa mclo.gs, pero mejor no depender de eso).
QString sanitizeForSharing(QString s, const Profile &p);

// Muestra un resumen (launcher, SO, Java, perfil, últimos logs) listo para pegar en un issue.
void bugReportDialog(QWidget *parent, const QString &root, const Profile &p, const QString &lastJava);
