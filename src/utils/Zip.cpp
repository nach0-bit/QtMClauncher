#include "utils/Zip.h"
#include "miniz.h"

namespace {

// miniz lee a través de QFile, así las rutas con acentos o caracteres Unicode funcionan también en Windows.
size_t readCb(void *opaque, mz_uint64 offset, void *buf, size_t n) {
    QFile *f = static_cast<QFile *>(opaque);
    if (!f->seek(qint64(offset))) return 0;
    const qint64 got = f->read(static_cast<char *>(buf), qint64(n));
    return got < 0 ? 0 : size_t(got);
}

size_t writeCb(void *opaque, mz_uint64 offset, const void *buf, size_t n) {
    QIODevice *d = static_cast<QIODevice *>(opaque);
    if (!d->seek(qint64(offset))) return 0;
    const qint64 w = d->write(static_cast<const char *>(buf), qint64(n));
    return w < 0 ? 0 : size_t(w);
}

struct Reader {
    QFile file;
    mz_zip_archive zip{};
    bool open = false;
    explicit Reader(const QString &path) : file(path) {
        if (!file.open(QIODevice::ReadOnly)) return;
        zip.m_pRead = readCb;
        zip.m_pIO_opaque = &file;
        open = mz_zip_reader_init(&zip, mz_uint64(file.size()), 0);
    }
    ~Reader() { if (open) mz_zip_reader_end(&zip); }
};

bool safeEntryName(const QString &name) {
    if (name.startsWith('/') || name.contains(':')) return false;
    return !name.split('/').contains("..");
}

} // namespace

bool unzipTo(const QString &zipPath, const QString &dir, bool skipMetaInf) {
    Reader r(zipPath);
    if (!r.open || !QDir().mkpath(dir)) return false;
    const mz_uint count = mz_zip_reader_get_num_files(&r.zip);
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&r.zip, i, &st)) return false;
        QString name = QString::fromUtf8(st.m_filename);
        name.replace('\\', '/');
        if (skipMetaInf && name.startsWith("META-INF")) continue;
        if (!safeEntryName(name)) return false;
        const QString path = dir + "/" + name;
        if (st.m_is_directory) { if (!QDir().mkpath(path)) return false; continue; }
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
        QFile out(path);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
        if (!mz_zip_reader_extract_to_callback(&r.zip, i, writeCb, &out, 0)) return false;   // también verifica el CRC
    }
    return true;
}

QByteArray unzipEntry(const QString &zipPath, const QString &entry) {
    Reader r(zipPath);
    if (!r.open) return {};
    const int i = mz_zip_reader_locate_file(&r.zip, entry.toUtf8().constData(), nullptr, 0);
    if (i < 0) return {};
    size_t size = 0;
    void *p = mz_zip_reader_extract_to_heap(&r.zip, mz_uint(i), &size, 0);
    if (!p) return {};
    const QByteArray out(static_cast<const char *>(p), qsizetype(size));
    mz_free(p);
    return out;
}
