#pragma once
#include "core/Http.h"
#include <QtCore>

QStringList checkMods(const QString &modsDir);
// Activa o desactiva un mod renombrándolo (.jar <-> .jar.disabled).
// newPath recibe la ruta de destino. Devuelve false si no se pudo renombrar.
bool setModEnabled(const QString &path, bool enabled, QString &newPath);

struct ModUpdate { QString oldFile, newName, url, sha1; };

// Consulta Modrinth por versiones nuevas de los .jar activos. false = error de red.
bool findModUpdates(Http &http, const QString &modsDir, const QString &version, int loader,
                    QList<ModUpdate> &updates, int &recognized);
// Baja y verifica la versión nueva, mueve la vieja a mods_old y pone la nueva en su lugar.
// Si algo falla, el mod original queda donde estaba.
bool applyModUpdate(Http &http, const QString &modsDir, const ModUpdate &u);
// Copia .jar locales (o los .jar de una carpeta) a modsDir. No pisa archivos existentes.
QStringList installLocalMods(const QStringList &paths, const QString &modsDir);
