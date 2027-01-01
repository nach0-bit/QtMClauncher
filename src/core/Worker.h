#pragma once
#include "core/Http.h"
#include <QtCore>
#include <atomic>
#include <vector>

struct Params {
    QString version, url, user, java;
    int ramMb, preset;
    QString extra;
    int loader;
    bool autoJava;
    QString gameDir;
    int width, height;
    bool fullscreen;
    QString server, wrapper, envVars, customJar;
    QString loaderVersion;   // Forge/NeoForge (vacía = la última recomendada)
};

struct ExportOpts { bool config = true, unknown = true, skins = false, servers = false, saves = false; };

// UUID de un jugador offline (32 hex, sin guiones), el mismo que usa el cliente y el servidor en modo no premium.
QString offlineUuid(const QString &name);

bool exportMrpack(const QString &root, const QString &inst, const QString &name, const QString &mc, int loader,
                  const QString &loaderVer, const QString &outPath, const ExportOpts &opt, QStringList &report);

class Worker : public QObject {
    Q_OBJECT
public:
    QString root;

    void fetchManifest();
    void requestStop() { stopFlag = true; }
    void importPack(const QString &mrpack, const QString &instDir);
    void run(const Params &p);

signals:
    void log(QString);
    void progress(int, int);
    void manifestReady(QByteArray);
    void done(bool);
    void packDone(bool, QString, QString, int, QString);
    void notice(QString title, QString text);
    void javaResolved(QString);
    void loaderResolved(QString);   // versión de Forge/NeoForge que se eligió, para fijarla en el perfil
    void gameStarted();   // el proceso de Minecraft arrancó
    void gameCrashed(int code);   // Minecraft cerró con error (no por tocar "Detener")
    void gameStopped();   // el proceso de Minecraft terminó

private:
    std::atomic<bool> stopFlag{false};

    bool downloadAll(const std::vector<Task> &tasks);
    bool loadVersionJson(Http &http, const QString &verId, const QString &verUrl, QJsonObject &out, QString &jarVerId, QSet<QString> &visited);
    bool loadLoader(Http &http, const Params &p, const QString &mcVer, QJsonObject &out);
    bool doImportPack(const QString &mrpack, const QString &instDir, QString &name, QString &mc, int &loader, QString &loaderVer);
    bool prepareForgeLike(Http &http, const Params &p, QString &forgeId);
    bool buildJarmodClient(const QString &baseJar, const QString &jarmodsDir, const QString &outJar);
    bool launch(const Params &p);
};
