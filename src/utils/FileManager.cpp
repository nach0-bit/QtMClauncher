#include "utils/FileManager.h"
#include "utils/Zip.h"

QString sha1File(const QString &p) {
    QFile f(p);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash h(QCryptographicHash::Sha1);
    h.addData(&f);
    return QString::fromLatin1(h.result().toHex());
}

namespace {
struct HashEntry { qint64 size, mtime; QString sha1; };
QMutex hashMutex;
QHash<QString, HashEntry> hashCache;
QString hashCacheFile;
bool hashCacheDirty = false;
}

bool fileMatchesSha1(const QString &path, const QString &sha1) {
    const QFileInfo fi(path);
    if (!fi.isFile()) return false;
    const QString key = fi.absoluteFilePath();
    const qint64 size = fi.size(), mtime = fi.lastModified().toMSecsSinceEpoch();
    {
        QMutexLocker lock(&hashMutex);
        const auto it = hashCache.constFind(key);
        if (it != hashCache.constEnd() && it->size == size && it->mtime == mtime)
            return it->sha1.compare(sha1, Qt::CaseInsensitive) == 0;
    }
    const QString actual = sha1File(path);
    if (actual.isEmpty()) return false;
    QMutexLocker lock(&hashMutex);
    hashCache.insert(key, {size, mtime, actual});
    hashCacheDirty = true;
    return actual.compare(sha1, Qt::CaseInsensitive) == 0;
}

void loadHashCache(const QString &file) {
    QMutexLocker lock(&hashMutex);
    hashCacheFile = file;
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = o.begin(); it != o.end(); ++it) {
        const QJsonArray a = it.value().toArray();
        if (a.size() == 3) hashCache.insert(it.key(), {a[0].toInteger(), a[1].toInteger(), a[2].toString()});
    }
}

void saveHashCache() {
    QMutexLocker lock(&hashMutex);
    if (!hashCacheDirty || hashCacheFile.isEmpty()) return;
    QJsonObject o;
    for (auto it = hashCache.constBegin(); it != hashCache.constEnd(); ++it)
        o[it.key()] = QJsonArray{it->size, it->mtime, it->sha1};
    QSaveFile f(hashCacheFile);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    if (f.commit()) hashCacheDirty = false;
}

QString hashFileAlg(const QString &p, QCryptographicHash::Algorithm a) {
    QFile f(p);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash h(a);
    h.addData(&f);
    return QString::fromLatin1(h.result().toHex());
}

bool extractZip(const QString &zip, const QString &dir) {
#ifdef Q_OS_WIN
    return unzipTo(zip, dir, true);   // extractor propio: no depende de "tar"
#else
    const QString bundled = QCoreApplication::applicationDirPath() + "/unzip";
    const QString prog = QFileInfo(bundled).isExecutable() ? bundled : QStringLiteral("unzip");
    const int rc = QProcess::execute(prog, {"-o", "-q", zip, "-d", dir, "-x", "META-INF/*"});
    return rc == 0 || rc == 1;
#endif
}

QByteArray readZipEntry(const QString &zip, const QString &entry) {
#ifdef Q_OS_WIN
    return unzipEntry(zip, entry);
#else
    QProcess pr;
    const QString bundled = QCoreApplication::applicationDirPath() + "/unzip";
    pr.start(QFileInfo(bundled).isExecutable() ? bundled : QStringLiteral("unzip"), {"-p", zip, entry});
    if (!pr.waitForFinished(10000)) { pr.kill(); return {}; }
    return pr.exitCode() == 0 ? pr.readAllStandardOutput() : QByteArray();
#endif
}

bool copyDirContents(const QString &src, const QString &dst) {
    if (!QDir(src).exists()) return true;
    QDir().mkpath(dst);
    bool ok = true;
    const QFileInfoList items = QDir(src).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QFileInfo &fi : items) {
        if (fi.isSymLink()) continue;
        const QString to = dst + "/" + fi.fileName();
        if (fi.isDir()) ok &= copyDirContents(fi.absoluteFilePath(), to);
        else { QFile::remove(to); ok &= QFile::copy(fi.absoluteFilePath(), to); }
    }
    return ok;
}

bool copyTree(const QString &src, const QString &dst) {
    QDir().mkpath(dst);
    bool ok = true;
    const QFileInfoList items = QDir(src).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QFileInfo &fi : items) {
        if (fi.isSymLink()) continue;
        const QString to = dst + "/" + fi.fileName();
        if (fi.isDir()) ok &= copyTree(fi.absoluteFilePath(), to);
        else { QFile::remove(to); ok &= QFile::copy(fi.absoluteFilePath(), to); }
    }
    return ok;
}

bool runTool(const QString &prog, const QStringList &args) {
    QProcess pr;
    QEventLoop loop;
    QObject::connect(&pr, &QProcess::finished, &loop, &QEventLoop::quit);
    QObject::connect(&pr, &QProcess::errorOccurred, &loop, &QEventLoop::quit);
    pr.start(prog, args);
    if (!pr.waitForStarted(5000)) return false;
    if (pr.state() != QProcess::NotRunning) loop.exec();
    return pr.exitStatus() == QProcess::NormalExit && pr.exitCode() == 0;
}

void runInThread(const std::function<void()> &fn) {
    QThread *t = QThread::create(fn);
    QEventLoop loop;
    QObject::connect(t, &QThread::finished, &loop, &QEventLoop::quit);
    t->start();
    loop.exec();
    t->wait();
    delete t;
}

QString readProp(const QString &path, const QString &key) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    for (const QString &l : QString::fromUtf8(f.readAll()).split('\n'))
        if (l.startsWith(key + "=")) return l.mid(key.size() + 1).trimmed();
    return {};
}

void writeProp(const QString &path, const QString &key, const QString &value) {
    QStringList lines;
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) { lines = QString::fromUtf8(f.readAll()).split('\n'); f.close(); }
    bool found = false;
    for (QString &l : lines)
        if (l.startsWith(key + "=")) { l = key + "=" + value; found = true; }
    if (!found) {
        if (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
        lines << key + "=" + value << QString();
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile out(path);
    if (out.open(QIODevice::WriteOnly | QIODevice::Truncate)) out.write(lines.join("\n").toUtf8());
}

bool applyLowSpecOptions(const QString &instDir) {
    const QString path = instDir + "/options.txt";
    QDir().mkpath(instDir);
    QStringList lines;
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) {
        lines = QString::fromUtf8(f.readAll()).split('\n');
        f.close();
        if (!QFile::exists(path + ".bak")) QFile::copy(path, path + ".bak");
    }
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) lines.removeLast();
    const QList<QPair<QString, QString>> opts = {
        {"renderDistance", "6"}, {"simulationDistance", "5"},
        {"graphicsMode", "0"}, {"fancyGraphics", "false"},
        {"particles", "2"}, {"renderClouds", "\"false\""},
        {"biomeBlendRadius", "1"}, {"entityDistanceScaling", "0.5"},
        {"entityShadows", "false"}, {"ao", "false"}, {"mipmapLevels", "2"}};
    for (const auto &kv : opts) {
        bool found = false;
        for (QString &l : lines)
            if (l.startsWith(kv.first + ":")) { l = kv.first + ":" + kv.second; found = true; }
        if (!found) lines << kv.first + ":" + kv.second;
    }
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    out.write((lines.join("\n") + "\n").toUtf8());
    return true;
}

QStringList autoBackupWorlds(const QString &instDir, int keep) {
    QStringList rep;
    const QString saves = instDir + "/saves", backDir = instDir + "/backups";
    const QStringList worlds = QDir(saves).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &wname : worlds) {
        const QFileInfo lvl(saves + "/" + wname + "/level.dat");
        if (!lvl.exists()) continue;
        QStringList mine;
        const QStringList all = QDir(backDir).entryList({"*.tar.gz"}, QDir::Files, QDir::Name);
        for (const QString &f : all)
            if (f.startsWith(wname + "__auto-")) mine << f;
        if (!mine.isEmpty() && QFileInfo(backDir + "/" + mine.last()).lastModified() >= lvl.lastModified()) continue;
        QDir().mkpath(backDir);
        const QString name = wname + "__auto-" + QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss") + ".tar.gz";
        if (!runTool("tar", {"-czf", backDir + "/" + name, "-C", saves, wname})) {
            QFile::remove(backDir + "/" + name);
            rep << "Falló el backup de '" + wname + "'.";
            continue;
        }
        mine << name;
        while (mine.size() > keep) QFile::remove(backDir + "/" + mine.takeFirst());
        rep << "Backup automático: " + wname;
    }
    return rep;
}

QString slugify(const QString &s) {
    QString r = s.toLower();
    r.replace(QRegularExpression("[^a-z0-9]+"), "-");
    r.remove(QRegularExpression("^-+|-+$"));
    return r.isEmpty() ? QStringLiteral("perfil") : r;
}

QString decodeOutput(const QByteArray &bytes) {
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = utf8(bytes);
    return utf8.hasError() ? QString::fromLocal8Bit(bytes) : s;
}
