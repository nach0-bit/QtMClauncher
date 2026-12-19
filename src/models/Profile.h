#pragma once
#include <QtCore>

struct Profile {
    QString name, user = "Player", version, java = "java", extra, dir;
    int ramMb = 2048, preset = 0, loader = 0;
    bool autoJava = true;
    int width = 0, height = 0;
    bool fullscreen = false;
    QString server;
    QString wrapper, envVars, customJar;
    QString loaderVersion;   // Forge/NeoForge: versión elegida ("47.2.0"); vacía = automática
    qint64 playSeconds = 0;   // tiempo total de juego (segundos)
    qint64 lastPlayed = 0;    // fin de la última partida (epoch en segundos, 0 = nunca)

    QJsonObject toJson() const {
        QJsonObject o;
        o["name"] = name;       o["user"] = user;       o["version"] = version;
        o["java"] = java;       o["extra"] = extra;     o["dir"] = dir;
        o["ramMb"] = ramMb;     o["preset"] = preset;   o["loader"] = loader;
        o["autoJava"] = autoJava;
        o["width"] = width;     o["height"] = height;   o["fullscreen"] = fullscreen;
        o["server"] = server;
        o["wrapper"] = wrapper; o["envVars"] = envVars; o["customJar"] = customJar;
        o["loaderVersion"] = loaderVersion;
        o["playSeconds"] = playSeconds; o["lastPlayed"] = lastPlayed;
        return o;
    }
    static Profile fromJson(const QJsonObject &o) {
        Profile p;
        p.name = o["name"].toString(QStringLiteral("Default"));
        p.user = o["user"].toString(QStringLiteral("Player"));
        p.version = o["version"].toString();
        p.java = o["java"].toString(QStringLiteral("java"));
        p.extra = o["extra"].toString();
        p.dir = o["dir"].toString();
        p.ramMb = o["ramMb"].toInt(2048);
        p.preset = o["preset"].toInt(0);
        p.loader = o["loader"].toInt(0);
        p.autoJava = o["autoJava"].toBool(true);
        p.width = o["width"].toInt(0);
        p.height = o["height"].toInt(0);
        p.fullscreen = o["fullscreen"].toBool(false);
        p.server = o["server"].toString();
        p.wrapper = o["wrapper"].toString();
        p.envVars = o["envVars"].toString();
        p.customJar = o["customJar"].toString();
        p.loaderVersion = o["loaderVersion"].toString();
        p.playSeconds = o["playSeconds"].toInteger(0);
        p.lastPlayed = o["lastPlayed"].toInteger(0);
        return p;
    }
};

struct Store {
    QString root;
    QList<Profile> list;
    int current = 0;

    QString file() const { return root + "/profiles.json"; }
    QString dirOf(const Profile &p) const { return root + "/" + p.dir; }

    void save() const;
    void load(QSettings &cfg);
    QString uniqueDir(const QString &name) const;
    bool nameTaken(const QString &n, int skip = -1) const;
};
