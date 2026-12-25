#pragma once
#include <QtNetwork>
#include <functional>

struct Http {
    QNetworkAccessManager nam;
    QString lastError;   // motivo del último getToFile() fallido
    bool get(const QString &url, QByteArray &out);
    bool post(const QString &url, const QByteArray &json, QByteArray &out);
    bool getToFile(const QString &url, const QString &path, const std::function<void(qint64, qint64)> &prog = {});
};

struct Task { QString url, path, sha1; };

// Si el archivo ya está y coincide con t.sha1 no baja nada. Lo descargado se verifica
// antes de escribirse. downloaded (opcional) recibe los bytes bajados de la red.
bool fetchTask(Http &http, const Task &t, qint64 *downloaded = nullptr);
