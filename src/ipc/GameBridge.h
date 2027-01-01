#pragma once
// Puente local con el mod QtMC: TCP solo en 127.0.0.1, un JSON por línea y un token por sesión del launcher.
#include <QtCore>
#include <QtNetwork>
#include <functional>

class GameBridge : public QObject {
public:
    std::function<void(const QJsonObject &)> onStatus;

    explicit GameBridge(QObject *parent) : QObject(parent), token(QUuid::createUuid().toString(QUuid::WithoutBraces)) {
        server.listen(QHostAddress::LocalHost, 0);
        connect(&server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = server.nextPendingConnection()) {
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
                connect(s, &QTcpSocket::readyRead, this, [this, s] {
                    while (s->canReadLine()) {
                        const QJsonObject o = QJsonDocument::fromJson(s->readLine()).object();
                        if (o["token"].toString() != token) { s->abort(); return; }
                        game = s;
                        if (onStatus) onStatus(o);
                    }
                    if (s->bytesAvailable() > 65536) s->abort();
                });
            }
        });
    }
    // Variables que el juego recibe en su entorno.
    QString env() const { return QString(" QTMC_PORT=%1 QTMC_TOKEN=%2").arg(server.serverPort()).arg(token); }
    // Ej: {"cmd":"notify","text":"Hola"} o {"cmd":"connect","server":"host:25565"}
    void send(const QJsonObject &cmd) {
        if (game) game->write(QJsonDocument(cmd).toJson(QJsonDocument::Compact) + '\n');
    }

private:
    QTcpServer server;
    QPointer<QTcpSocket> game;
    const QString token;
};
