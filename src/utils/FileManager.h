#pragma once
#include <QString>
#include <QByteArray>

// Texto de la salida de un programa: UTF-8 si es válido; si no, la codificación del sistema (Java en Windows).
QString decodeOutput(const QByteArray &bytes);
#include <QtCore>
#include <functional>

QString sha1File(const QString &p);
// Compara el SHA1 de un archivo local con el esperado. Recuerda el resultado por
// (ruta, tamaño, fecha de modificación) para no volver a leer archivos que no cambiaron.
bool fileMatchesSha1(const QString &path, const QString &sha1);
void loadHashCache(const QString &file);
void saveHashCache();
QString hashFileAlg(const QString &p, QCryptographicHash::Algorithm a);
bool extractZip(const QString &zip, const QString &dir);
QByteArray readZipEntry(const QString &zip, const QString &entry);
bool copyDirContents(const QString &src, const QString &dst);
bool copyTree(const QString &src, const QString &dst);
bool runTool(const QString &prog, const QStringList &args);
void runInThread(const std::function<void()> &fn);
QString readProp(const QString &path, const QString &key);
void writeProp(const QString &path, const QString &key, const QString &value);
bool applyLowSpecOptions(const QString &instDir);
QStringList autoBackupWorlds(const QString &instDir, int keep);
QString slugify(const QString &s);
