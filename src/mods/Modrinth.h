#pragma once
#include "core/Http.h"
#include <QtCore>

struct ModrinthInstaller {
    Http &http;
    QString version;
    QString loadersJson;
    QString destDir;
    QSet<QString> done;
    QStringList report;

    static QString enc(const QString &s);
    void install(const QString &id);
    void installVersion(const QJsonObject &chosen);
};

QStringList installPerformancePack(const QString &version, const QString &modsDir);
