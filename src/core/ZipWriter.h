#pragma once
#include <QtCore>

struct ZipWriter {
    struct Entry { QString name; quint32 crc, size, offset; };
    QFile f;
    QList<Entry> entries;
    quint16 dosTime = 0, dosDate = 0;

    bool open(const QString &path);
    static void le16(QByteArray &b, quint16 v);
    static void le32(QByteArray &b, quint32 v);
    static quint32 crcUpdate(quint32 crc, const char *d, qint64 n);
    bool addDevice(const QString &name, QIODevice &dev);
    bool addData(const QString &name, const QByteArray &data);
    bool addFile(const QString &name, const QString &path);
    bool addTree(const QString &prefix, const QString &dir);
    bool finish();
};
