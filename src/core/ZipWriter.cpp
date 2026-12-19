#include "core/ZipWriter.h"

bool ZipWriter::open(const QString &path) {
    const QDateTime n = QDateTime::currentDateTime();
    dosTime = quint16((n.time().hour() << 11) | (n.time().minute() << 5) | (n.time().second() / 2));
    dosDate = quint16(((n.date().year() - 1980) << 9) | (n.date().month() << 5) | n.date().day());
    f.setFileName(path);
    return f.open(QIODevice::WriteOnly | QIODevice::Truncate);
}
void ZipWriter::le16(QByteArray &b, quint16 v) { b.append(char(v & 0xFF)); b.append(char(v >> 8)); }
void ZipWriter::le32(QByteArray &b, quint32 v) { le16(b, quint16(v & 0xFFFF)); le16(b, quint16(v >> 16)); }
quint32 ZipWriter::crcUpdate(quint32 crc, const char *d, qint64 n) {
    static quint32 table[256];
    static bool ready = false;
    if (!ready) {
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        ready = true;
    }
    for (qint64 i = 0; i < n; ++i) crc = table[(crc ^ quint8(d[i])) & 0xFF] ^ (crc >> 8);
    return crc;
}
bool ZipWriter::addDevice(const QString &name, QIODevice &dev) {
    quint32 crc = 0xFFFFFFFFu;
    qint64 size = 0, n = 0;
    char buf[65536];
    dev.seek(0);
    while ((n = dev.read(buf, sizeof buf)) > 0) { crc = crcUpdate(crc, buf, n); size += n; }
    crc ^= 0xFFFFFFFFu;
    if (size > 0xFFFFFFF0LL || f.pos() > 0xFFFFFF00LL || entries.size() >= 65000) return false;
    const QByteArray nm = name.toUtf8();
    QByteArray h;
    le32(h, 0x04034b50); le16(h, 20); le16(h, 0x0800); le16(h, 0); le16(h, dosTime); le16(h, dosDate);
    le32(h, crc); le32(h, quint32(size)); le32(h, quint32(size)); le16(h, quint16(nm.size())); le16(h, 0);
    h.append(nm);
    entries.append({name, crc, quint32(size), quint32(f.pos())});
    f.write(h);
    dev.seek(0);
    while ((n = dev.read(buf, sizeof buf)) > 0) f.write(buf, n);
    return true;
}
bool ZipWriter::addData(const QString &name, const QByteArray &data) {
    QByteArray copy = data;
    QBuffer b(&copy);
    b.open(QIODevice::ReadOnly);
    return addDevice(name, b);
}
bool ZipWriter::addFile(const QString &name, const QString &path) {
    QFile src(path);
    if (!src.open(QIODevice::ReadOnly)) return false;
    return addDevice(name, src);
}
bool ZipWriter::addTree(const QString &prefix, const QString &dir) {
    bool ok = true;
    const QDir base(dir);
    QDirIterator it(dir, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString p = it.next();
        const QString rel = base.relativeFilePath(p);
        const QString entryName = prefix.isEmpty() ? rel : (prefix + "/" + rel);
        ok &= addFile(entryName, p);
    }
    return ok;
}
bool ZipWriter::finish() {
    QByteArray cd;
    const quint32 start = quint32(f.pos());
    for (const Entry &e : entries) {
        const QByteArray nm = e.name.toUtf8();
        le32(cd, 0x02014b50); le16(cd, 20); le16(cd, 20); le16(cd, 0x0800); le16(cd, 0); le16(cd, dosTime); le16(cd, dosDate);
        le32(cd, e.crc); le32(cd, e.size); le32(cd, e.size);
        le16(cd, quint16(nm.size())); le16(cd, 0); le16(cd, 0); le16(cd, 0); le16(cd, 0); le32(cd, 0); le32(cd, e.offset);
        cd.append(nm);
    }
    QByteArray end;
    le32(end, 0x06054b50); le16(end, 0); le16(end, 0);
    le16(end, quint16(entries.size())); le16(end, quint16(entries.size()));
    le32(end, quint32(cd.size())); le32(end, start); le16(end, 0);
    f.write(cd);
    f.write(end);
    f.close();
    return true;
}
