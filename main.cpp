#include <QtWidgets>
#include <QtNetwork>
#ifdef Q_OS_WIN
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <atomic>
#include <functional>
#include <memory>
#include <vector>

static const QString MANIFEST_URL = "https://piston-meta.mojang.com/mc/game/version_manifest_v2.json";
static const QString ASSETS_URL   = "https://resources.download.minecraft.net/";
#ifdef Q_OS_WIN
static const QString OS_NAME = "windows";
#else
static const QString OS_NAME = "linux";
#endif

struct Http {
    QNetworkAccessManager nam;
    bool get(const QString &url, QByteArray &out) {
        QNetworkRequest req((QUrl(url)));
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("qtmclauncher/1.0"));
        req.setTransferTimeout(30000);
        std::unique_ptr<QNetworkReply> r(nam.get(req));
        QEventLoop loop;
        QObject::connect(r.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec();
        if (r->error() != QNetworkReply::NoError) return false;
        out = r->readAll();
        return true;
    }

    bool post(const QString &url, const QByteArray &json, QByteArray &out) {
        QNetworkRequest req((QUrl(url)));
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("qtmclauncher/1.0"));
        req.setTransferTimeout(30000);
        std::unique_ptr<QNetworkReply> r(nam.post(req, json));
        QEventLoop loop;
        QObject::connect(r.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec();
        if (r->error() != QNetworkReply::NoError) return false;
        out = r->readAll();
        return true;
    }

    bool getToFile(const QString &url, const QString &path, const std::function<void(qint64, qint64)> &prog = {}) {
        QNetworkRequest req((QUrl(url)));
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("qtmclauncher/1.0"));
        req.setTransferTimeout(60000);
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path + ".part");
        if (!f.open(QIODevice::WriteOnly)) return false;
        std::unique_ptr<QNetworkReply> r(nam.get(req));
        QObject::connect(r.get(), &QNetworkReply::readyRead, [&] { f.write(r->readAll()); });
        if (prog) QObject::connect(r.get(), &QNetworkReply::downloadProgress, [&](qint64 a, qint64 b) { prog(a, b); });
        QEventLoop loop;
        QObject::connect(r.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec();
        f.write(r->readAll());
        f.close();
        if (r->error() != QNetworkReply::NoError) { QFile::remove(path + ".part"); return false; }
        QFile::remove(path);
        return QFile::rename(path + ".part", path);
    }
};

struct Task { QString url, path, sha1; };

static QString sha1File(const QString &p) {
    QFile f(p);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash h(QCryptographicHash::Sha1);
    h.addData(&f);
    return QString::fromLatin1(h.result().toHex());
}

static bool fetchTask(Http &http, const Task &t) {
    if (QFile::exists(t.path) && (t.sha1.isEmpty() || sha1File(t.path) == t.sha1)) return true;
    if (t.url.isEmpty()) return false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        QByteArray data;
        if (!http.get(t.url, data)) continue;
        QDir().mkpath(QFileInfo(t.path).absolutePath());
        QFile f(t.path);
        if (f.open(QIODevice::WriteOnly)) { f.write(data); f.close(); return true; }
    }
    return false;
}

static bool osMatch(const QJsonObject &os) {
    if (os.isEmpty()) return true;
    if (os.contains("name") && os["name"].toString() != OS_NAME) return false;
    if (os.contains("arch")) {
        const QString a = os["arch"].toString(), cpu = QSysInfo::currentCpuArchitecture();
        if (a == "x86") return cpu == "i386";
        if (a == "arm64" || a == "aarch64") return cpu == "arm64";
    }
    return true;
}

static bool rulesAllow(const QJsonArray &rules) {
    if (rules.isEmpty()) return true;
    bool allowed = false;
    for (const auto &v : rules) {
        const QJsonObject r = v.toObject();
        bool matches = osMatch(r["os"].toObject()) && !r.contains("features");
        if (matches) allowed = (r["action"].toString() == "allow");
    }
    return allowed;
}

static QString offlineUuid(const QString &name) {
    QByteArray h = QCryptographicHash::hash(("OfflinePlayer:" + name).toUtf8(), QCryptographicHash::Md5);
    h[6] = char((h[6] & 0x0f) | 0x30);
    h[8] = char((h[8] & 0x3f) | 0x80);
    return QString::fromLatin1(h.toHex());
}

struct ZipWriter {
    struct Entry { QString name; quint32 crc, size, offset; };
    QFile f;
    QList<Entry> entries;
    quint16 dosTime = 0, dosDate = 0;

    bool open(const QString &path) {
        const QDateTime n = QDateTime::currentDateTime();
        dosTime = quint16((n.time().hour() << 11) | (n.time().minute() << 5) | (n.time().second() / 2));
        dosDate = quint16(((n.date().year() - 1980) << 9) | (n.date().month() << 5) | n.date().day());
        f.setFileName(path);
        return f.open(QIODevice::WriteOnly | QIODevice::Truncate);
    }
    static void le16(QByteArray &b, quint16 v) { b.append(char(v & 0xFF)); b.append(char(v >> 8)); }
    static void le32(QByteArray &b, quint32 v) { le16(b, quint16(v & 0xFFFF)); le16(b, quint16(v >> 16)); }
    static quint32 crcUpdate(quint32 crc, const char *d, qint64 n) {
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
    bool addDevice(const QString &name, QIODevice &dev) {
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
    bool addData(const QString &name, const QByteArray &data) {
        QByteArray copy = data;
        QBuffer b(&copy);
        b.open(QIODevice::ReadOnly);
        return addDevice(name, b);
    }
    bool addFile(const QString &name, const QString &path) {
        QFile src(path);
        if (!src.open(QIODevice::ReadOnly)) return false;
        return addDevice(name, src);
    }
    bool addTree(const QString &prefix, const QString &dir) {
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
    bool finish() {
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
};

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
};

static QList<QPair<int, QString>> findJavas(const QString &extraRoot = QString()) {
    QList<QPair<int, QString>> out;
    QSet<QString> seen;
    QFileInfoList dirs;
#ifdef Q_OS_WIN
    QString pf = qEnvironmentVariable("ProgramFiles");
    if (pf.isEmpty()) pf = "C:/Program Files";
    for (const QString &sub : QStringList{"Java", "Eclipse Adoptium", "Microsoft", "Zulu", "BellSoft", "Amazon Corretto", "Semeru"})
        dirs += QDir(pf + "/" + sub).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    const QString exe = "/bin/java.exe";
#else
    dirs = QDir("/usr/lib/jvm").entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    const QString exe = "/bin/java";
#endif
    if (!extraRoot.isEmpty()) dirs += QDir(extraRoot).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &fi : dirs) {
        const QString bin = fi.absoluteFilePath() + exe;
        if (!QFileInfo(bin).isExecutable()) continue;
        const QString canon = QFileInfo(bin).canonicalFilePath();
        if (seen.contains(canon)) continue;
        seen.insert(canon);
        QFile rel(fi.absoluteFilePath() + "/release");
        if (!rel.open(QIODevice::ReadOnly)) continue;
        static const QRegularExpression rx("JAVA_VERSION=\"(\\d+)(?:\\.(\\d+))?");
        const QRegularExpressionMatch m = rx.match(QString::fromUtf8(rel.readAll()));
        if (!m.hasMatch()) continue;
        int major = m.captured(1).toInt();
        if (major == 1) major = m.captured(2).toInt();
        if (major > 0) out.append({major, bin});
    }
    return out;
}

static QString pickJava(int required, int &foundMajor, const QString &extraRoot = QString()) {
    QString best;
    foundMajor = 0;
    for (const auto &jv : findJavas(extraRoot)) {
        if (jv.first < required) continue;
        if (foundMajor == 0 || jv.first < foundMajor) { foundMajor = jv.first; best = jv.second; }
    }
    return best;
}

static QStringList presetArgs(int preset) {
    if (preset == 1)
        return {"-XX:+UseG1GC", "-XX:+ParallelRefProcEnabled", "-XX:MaxGCPauseMillis=50",
                "-XX:+DisableExplicitGC", "-XX:+PerfDisableSharedMem"};
    if (preset == 2)
        return {"-XX:+UseG1GC", "-XX:+ParallelRefProcEnabled", "-XX:MaxGCPauseMillis=200",
                "-XX:+UnlockExperimentalVMOptions", "-XX:+DisableExplicitGC", "-XX:+AlwaysPreTouch",
                "-XX:G1NewSizePercent=30", "-XX:G1MaxNewSizePercent=40", "-XX:G1HeapRegionSize=8M",
                "-XX:G1ReservePercent=20", "-XX:G1HeapWastePercent=5", "-XX:G1MixedGCCountTarget=4",
                "-XX:InitiatingHeapOccupancyPercent=15", "-XX:G1MixedGCLiveThresholdPercent=90",
                "-XX:G1RSetUpdatingPauseTimePercent=5", "-XX:SurvivorRatio=32",
                "-XX:+PerfDisableSharedMem", "-XX:MaxTenuringThreshold=1"};
    if (preset == 3)
        return {"-XX:+UseSerialGC", "-XX:+DisableExplicitGC"};
    return {};
}

static bool extractZip(const QString &zip, const QString &dir) {
#ifdef Q_OS_WIN
    return QProcess::execute("tar", {"-xf", zip, "-C", dir, "--exclude", "META-INF*"}) == 0;
#else
    const QString bundled = QCoreApplication::applicationDirPath() + "/unzip";
    const QString prog = QFileInfo(bundled).isExecutable() ? bundled : QStringLiteral("unzip");
    const int rc = QProcess::execute(prog, {"-o", "-q", zip, "-d", dir, "-x", "META-INF/*"});
    return rc == 0 || rc == 1;
#endif
}

static QStringList diagnose(const QString &out) {
    QStringList r;
    auto has = [&](const char *s) { return out.contains(QLatin1String(s)); };

    if (has("UnsupportedClassVersionError")) {
        const QRegularExpression rx("class file version (\\d+)\\.\\d+");
        const QRegularExpressionMatch m = rx.match(out);
        const int need = m.hasMatch() ? m.captured(1).toInt() - 44 : 0;
        r << (need > 0 ? QString("- Java demasiado viejo: este juego o mod necesita Java %1 o superior. Elegí ese Java (o activá el Java automático).").arg(need)
                       : QString("- Java demasiado viejo para esta versión o mod. Usá un Java más nuevo."));
    }
    if (has("Incompatible mods found") || has("Mod resolution failed")) {
        QSet<QString> seen;
        const QRegularExpression missing("HARD_DEP_NO_CANDIDATE (\\S+) \\S+ \\{depends (\\S+) @");
        for (auto it = missing.globalMatch(out); it.hasNext();) {
            const auto m = it.next();
            const QString line = QString("- El mod '%1' necesita '%2', que no está instalado%3.")
                                     .arg(m.captured(1), m.captured(2),
                                          QString(m.captured(2) == "fabric-api" ? " (instalá Fabric API)" : ""));
            if (!seen.contains(line)) { seen.insert(line); r << line; }
        }
        const QRegularExpression wrongMc("HARD_DEP (\\S+) \\S+ \\{depends minecraft @ \\[([^\\]]*)\\]");
        for (auto it = wrongMc.globalMatch(out); it.hasNext();) {
            const auto m = it.next();
            const QString line = QString("- El mod '%1' no es para esta versión de Minecraft (pide %2). Bajá la versión correcta.")
                                     .arg(m.captured(1), m.captured(2));
            if (!seen.contains(line)) { seen.insert(line); r << line; }
        }
        if (seen.isEmpty())
            r << "- Hay mods incompatibles entre sí o con dependencias faltantes. Mirá las líneas de 'Dependencias no satisfechas' en el log.";
    }
    if (has("Duplicate mod") || has("duplicate mod") || has("Duplicate ID"))
        r << "- Hay un mod duplicado (dos .jar del mismo mod). Dejá solo uno en la carpeta de mods.";
    if (has("Mixin apply failed") || has("InvalidInjectionException") || has("MixinTransformerError") || has("Mixin transformation"))
        r << "- Un mod falla al modificar el juego (Mixin). Suele ser un mod incompatible con otro o con esta versión: desactivá los últimos que instalaste desde 'Gestionar mods'.";
    if (has("NoSuchMethodError") || has("NoSuchFieldError") || has("NoClassDefFoundError"))
        r << "- Falta o sobra una clase/método: típico de un mod hecho para otra versión de Minecraft o de una librería faltante (¿Fabric API?).";
    if (has("OutOfMemoryError") || has("Java heap space"))
        r << "- Se quedó sin memoria: subí la RAM del perfil.";
    if (has("Could not reserve enough space") || has("Invalid maximum heap size") || has("Too small maximum heap"))
        r << "- La RAM pedida no es válida o no hay tanta disponible: bajá la RAM máxima del perfil.";
    if (has("Unrecognized VM option") || has("Unrecognized option") || has("Invalid argument"))
        r << "- Java rechazó un argumento: probá con 'Optimización JVM = Ninguno' y vaciá 'Args JVM extra'.";
    if (has("ELFCLASS32"))
        r << "- LWJGL 2 (versiones <= 1.12) no pudo cargar su librería de 64 bits y Java probó la de 32 bits. Mirá en el registro si el launcher avisó 'Falta una librería'. Con Java 8 y las librerías X11 instaladas suele resolverse.";
    if (has("UnsatisfiedLinkError"))
        r << "- No se pudo cargar una librería nativa (LWJGL). En versiones <= 1.12 usá Java 8 y revisá que estén instaladas las librerías X11 (libXrandr, libXcursor, libXxf86vm).";
    if (has("GLFW error") || has("Failed to create window") || has("Pixel format not accepted") || has("OpenGL"))
        r << "- Falló la ventana/OpenGL: revisá los drivers gráficos (Mesa/NVIDIA). Si tenés GPU dedicada, probá lanzar el launcher con DRI_PRIME=1.";
    if (has("A fatal error has been detected by the Java Runtime Environment") || has("SIGSEGV"))
        r << "- La JVM se cayó con un error nativo (driver gráfico o un mod con código nativo). Probá sin mods y con otro Java.";
    if (has("Address already in use"))
        r << "- Un puerto ya está en uso: hay otra instancia de Minecraft/servidor abierta.";
    if (r.isEmpty())
        r << "- No reconozco la causa. Mirá las últimas líneas del log (carpeta 'logs' del launcher) y pasámelas.";
    return r;
}

static bool hasFeature(const QJsonObject &j, const QString &feature) {
    for (const auto &v : j["arguments"].toObject()["game"].toArray())
        for (const auto &r : v.toObject()["rules"].toArray())
            if (r.toObject()["features"].toObject().contains(feature)) return true;
    return false;
}

static int clearExecStack(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadWrite)) return -1;
    const QByteArray eh = f.read(64);
    if (eh.size() < 52 || eh.left(4) != QByteArray("\x7f" "ELF", 4) || eh[5] != 1) return -1;
    const bool is64 = eh[4] == 2;
    auto le = [](const QByteArray &b, int off, int bytes) {
        quint64 v = 0;
        for (int i = bytes - 1; i >= 0; --i) v = (v << 8) | quint8(b[off + i]);
        return v;
    };
    const quint64 phoff = is64 ? le(eh, 32, 8) : le(eh, 28, 4);
    const int phentsize = int(is64 ? le(eh, 54, 2) : le(eh, 42, 2));
    const int phnum = int(is64 ? le(eh, 56, 2) : le(eh, 44, 2));
    for (int i = 0; i < phnum; ++i) {
        const qint64 off = qint64(phoff) + qint64(i) * phentsize;
        f.seek(off);
        const QByteArray ph = f.read(phentsize);
        if (ph.size() < phentsize) return -1;
        if (le(ph, 0, 4) != 0x6474e551u) continue;
        const int flagsOff = is64 ? 4 : 24;
        quint32 flags = quint32(le(ph, flagsOff, 4));
        if (!(flags & 1u)) return 0;
        flags &= ~1u;
        char b[4] = {char(flags & 0xFF), char((flags >> 8) & 0xFF), char((flags >> 16) & 0xFF), char((flags >> 24) & 0xFF)};
        f.seek(off + flagsOff);
        f.write(b, 4);
        return 1;
    }
    return 0;
}

static void mergeVersionJson(QJsonObject &base, const QJsonObject &child) {
    QJsonArray libsArr = child["libraries"].toArray();
    for (const auto &v : base["libraries"].toArray()) libsArr.append(v);
    base["libraries"] = libsArr;

    if (child.contains("mainClass") && !child["mainClass"].toString().isEmpty())
        base["mainClass"] = child["mainClass"];

    if (child.contains("minecraftArguments") && !child["minecraftArguments"].toString().isEmpty())
        base["minecraftArguments"] = child["minecraftArguments"];

    if (child.contains("arguments")) {
        QJsonObject va = base["arguments"].toObject();
        const QJsonObject ca = child["arguments"].toObject();
        for (const QString &k : {QStringLiteral("jvm"), QStringLiteral("game")}) {
            QJsonArray a = va[k].toArray();
            for (const auto &x : ca[k].toArray()) a.append(x);
            va[k] = a;
        }
        base["arguments"] = va;
    }
}

class Worker : public QObject {
    Q_OBJECT
public:
    QString root;

    void fetchManifest() {
        Http http; QByteArray d;
        if (http.get(MANIFEST_URL, d)) emit manifestReady(d);
        else emit log("No se pudo descargar la lista de versiones (¿sin internet?).");
    }

    void requestStop() { stopFlag = true; }

    void importPack(const QString &mrpack, const QString &instDir) {
        stopFlag = false;
        QString name, mc;
        int loader = 0;
        const bool ok = doImportPack(mrpack, instDir, name, mc, loader);
        emit packDone(ok, name, mc, loader);
    }

    void run(const Params &p) {
        stopFlag = false;
        bool ok = launch(p);
        emit done(ok);
    }

signals:
    void log(QString);
    void progress(int, int);
    void manifestReady(QByteArray);
    void done(bool);
    void packDone(bool, QString, QString, int);

private:
    std::atomic<bool> stopFlag{false};

    bool downloadAll(const std::vector<Task> &tasks) {
        if (tasks.empty()) return true;
        std::atomic<size_t> next{0};
        std::atomic<int> finished{0};
        std::atomic<bool> fail{false};
        const int total = int(tasks.size());
        QList<QThread *> threads;
        for (int i = 0; i < std::min(8, total); ++i) {
            QThread *t = QThread::create([&, this] {
                Http http;
                for (;;) {
                    if (stopFlag) break;
                    size_t k = next++;
                    if (k >= tasks.size()) break;
                    if (!fetchTask(http, tasks[k])) fail = true;
                    emit progress(++finished, total);
                }
            });
            t->start();
            threads << t;
        }
        for (QThread *t : threads) { t->wait(); delete t; }
        return !fail && !stopFlag;
    }

    bool loadVersionJson(Http &http, const QString &verId, const QString &verUrl, QJsonObject &out, QString &jarVerId, QSet<QString> &visited) {
        if (visited.contains(verId)) {
            emit log("ERROR: dependencia circular en inheritsFrom (" + verId + ").");
            return false;
        }
        visited.insert(verId);

        const QString verJson = root + "/versions/" + verId + "/" + verId + ".json";
        if (!QFile::exists(verJson)) {
            QString dlUrl = verUrl;
            if (dlUrl.isEmpty()) {
                QByteArray man;
                if (http.get(MANIFEST_URL, man)) {
                    for (const auto &v : QJsonDocument::fromJson(man).object()["versions"].toArray()) {
                        const QJsonObject o = v.toObject();
                        if (o["id"].toString() == verId) { dlUrl = o["url"].toString(); break; }
                    }
                }
            }
            if (dlUrl.isEmpty() || !fetchTask(http, {dlUrl, verJson, ""})) {
                emit log("ERROR: no se pudo obtener el JSON de la versión " + verId + ".");
                return false;
            }
        }

        QFile jf(verJson);
        if (!jf.open(QIODevice::ReadOnly)) {
            emit log("ERROR: no se pudo leer el JSON de " + verId + ".");
            return false;
        }
        QJsonObject cur = QJsonDocument::fromJson(jf.readAll()).object();
        jf.close();

        if (cur.contains("inheritsFrom")) {
            const QString parentId = cur["inheritsFrom"].toString();
            emit log("Cargando versión base: " + parentId + "...");
            QJsonObject base;
            if (!loadVersionJson(http, parentId, QString(), base, jarVerId, visited)) return false;
            mergeVersionJson(base, cur);
            out = base;
            if (cur.contains("downloads") && cur["downloads"].toObject().contains("client"))
                jarVerId = verId;
        } else {
            out = cur;
            jarVerId = verId;
        }
        return true;
    }

    bool loadLoader(Http &http, const Params &p, const QString &mcVer, QJsonObject &out) {
        const bool quilt = p.loader == 2;
        const QString kind = quilt ? "Quilt" : "Fabric";
        const QString api = quilt ? "https://meta.quiltmc.org/v3/versions/loader/" : "https://meta.fabricmc.net/v2/versions/loader/";
        const QString cache = root + "/versions/" + mcVer + (quilt ? "/quilt-profile.json" : "/fabric-profile.json");
        QByteArray list;
        if (http.get(api + mcVer, list)) {
            QString loaderVer;
            for (const auto &v : QJsonDocument::fromJson(list).array()) {
                const QJsonObject l = v.toObject()["loader"].toObject();
                const QString lv = l["version"].toString();
                const bool stable = quilt ? !lv.contains('-') : l["stable"].toBool();
                if (stable) { loaderVer = lv; break; }
            }
            if (loaderVer.isEmpty()) { emit log(kind + " no soporta la versión " + mcVer + "."); return false; }
            QByteArray prof;
            if (http.get(api + mcVer + "/" + loaderVer + "/profile/json", prof)) {
                QDir().mkpath(QFileInfo(cache).absolutePath());
                QFile f(cache);
                if (f.open(QIODevice::WriteOnly)) { f.write(prof); f.close(); }
                emit log(kind + " Loader " + loaderVer);
            }
        }
        QFile f(cache);
        if (!f.open(QIODevice::ReadOnly)) { emit log("ERROR: no se pudo obtener el perfil de " + kind + " para " + mcVer + "."); return false; }
        out = QJsonDocument::fromJson(f.readAll()).object();
        return !out.isEmpty();
    }

    static bool copyDirContents(const QString &src, const QString &dst) {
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

    bool doImportPack(const QString &mrpack, const QString &instDir, QString &name, QString &mc, int &loader) {
        const QString tmp = root + "/tmp/pack-" + QString::number(QDateTime::currentMSecsSinceEpoch());
        QDir().mkpath(tmp);
        struct Cleanup { QString d; ~Cleanup() { QDir(d).removeRecursively(); } } cleanup{tmp};
        emit log("Leyendo modpack...");
        if (!extractZip(mrpack, tmp)) { emit log("ERROR: no se pudo abrir el .mrpack."); return false; }
        QFile jf(tmp + "/modrinth.index.json");
        if (!jf.open(QIODevice::ReadOnly)) { emit log("ERROR: el archivo no tiene modrinth.index.json (¿es un .mrpack?)."); return false; }
        const QJsonObject idx = QJsonDocument::fromJson(jf.readAll()).object();
        jf.close();
        name = idx["name"].toString(QFileInfo(mrpack).completeBaseName());
        const QJsonObject deps = idx["dependencies"].toObject();
        mc = deps["minecraft"].toString();
        if (mc.isEmpty()) { emit log("ERROR: el modpack no indica la versión de Minecraft."); return false; }
        if (deps.contains("fabric-loader")) loader = 1;
        else if (deps.contains("quilt-loader")) loader = 2;
        else if (deps.contains("forge") || deps.contains("neoforge")) {
            emit log("ERROR: este modpack usa Forge/NeoForge, que el launcher todavía no soporta."); return false;
        } else loader = 0;
        emit log(QString("Modpack '%1' para Minecraft %2 (%3)").arg(name, mc, QString(loader == 1 ? "Fabric" : loader == 2 ? "Quilt" : "vanilla")));

        static const QStringList okHosts{"cdn.modrinth.com", "github.com", "raw.githubusercontent.com", "gitlab.com"};
        QDir().mkpath(instDir);
        std::vector<Task> tasks;
        QList<QPair<QString, QString>> checks;
        for (const auto &v : idx["files"].toArray()) {
            const QJsonObject f = v.toObject();
            if (f["env"].toObject()["client"].toString() == "unsupported") continue;
            const QString rel = QDir::cleanPath(f["path"].toString());
            if (rel.isEmpty() || QDir::isAbsolutePath(rel) || rel == ".." || rel.startsWith("../")) {
                emit log("Ignorado (ruta insegura): " + rel); continue;
            }
            const QJsonArray dl = f["downloads"].toArray();
            if (dl.isEmpty()) continue;
            const QString url = dl.first().toString();
            if (!url.startsWith("https://") || !okHosts.contains(QUrl(url).host())) {
                emit log("Ignorado (origen no permitido): " + url); continue;
            }
            const QString sha1 = f["hashes"].toObject()["sha1"].toString();
            tasks.push_back({url, instDir + "/" + rel, sha1});
            checks.append({instDir + "/" + rel, sha1});
        }
        emit log(QString("Descargando %1 archivos del modpack...").arg(tasks.size()));
        if (!downloadAll(tasks)) { emit log(stopFlag ? "Cancelado." : "ERROR: fallaron algunas descargas. Reintentá."); return false; }
        for (const auto &c : checks)
            if (!c.second.isEmpty() && sha1File(c.first) != c.second) {
                emit log("ERROR: hash incorrecto en " + QFileInfo(c.first).fileName() + " (descarga corrupta o alterada).");
                QFile::remove(c.first);
                return false;
            }
        copyDirContents(tmp + "/overrides", instDir);
        copyDirContents(tmp + "/client-overrides", instDir);
        emit log("Modpack importado: " + name);
        return true;
    }

    bool downloadJava(Http &http, int req) {
        int feature = req;
        for (int v : {8, 11, 17, 21, 25}) if (v >= req) { feature = v; break; }
#ifdef Q_OS_WIN
        const QString osn = "windows", ext = ".zip";
#else
        const QString osn = "linux", ext = ".tar.gz";
#endif
        const QString arch = QSysInfo::currentCpuArchitecture() == "arm64" ? "aarch64" : "x64";
        const QString url = QString("https://api.adoptium.net/v3/binary/latest/%1/ga/%2/%3/jdk/hotspot/normal/eclipse")
                                .arg(feature).arg(osn, arch);
        const QString rt = root + "/runtimes";
        const QString archive = rt + "/temurin-" + QString::number(feature) + ext;
        emit log(QString("Descargando Java %1 (Eclipse Temurin)... puede tardar unos minutos.").arg(feature));
        const bool ok = http.getToFile(url, archive, [this](qint64 a, qint64 b) {
            if (b > 0) emit progress(int(a / 1024), int(b / 1024));
        });
        if (!ok) { emit log("ERROR: no se pudo descargar Java."); return false; }
        emit log("Extrayendo Java...");
        const int rc = QProcess::execute("tar", {"-xf", archive, "-C", rt});
        QFile::remove(archive);
        if (rc != 0) { emit log("ERROR: no se pudo extraer Java (¿está instalado `tar`?)."); return false; }
        return true;
    }

    bool buildJarmodClient(const QString &baseJar, const QString &jarmodsDir, const QString &outJar) {
        const QFileInfoList mods = QDir(jarmodsDir).entryInfoList({"*.zip", "*.jar"}, QDir::Files, QDir::Name | QDir::IgnoreCase);
        if (mods.isEmpty()) return false;

        const QString tmp = root + "/tmp/jarmod-" + QString::number(QDateTime::currentMSecsSinceEpoch());
        QDir().mkpath(tmp);
        struct Cleanup { QString d; ~Cleanup() { QDir(d).removeRecursively(); } } cleanup{tmp};

        emit log(QString("Aplicando %1 jarmod(s) sobre el cliente...").arg(mods.size()));
        if (!extractZip(baseJar, tmp)) {
            emit log("ERROR: no se pudo extraer el client.jar base para aplicar jarmods.");
            return false;
        }
        for (const QFileInfo &fi : mods) {
            emit log("  + " + fi.fileName());
            if (!extractZip(fi.absoluteFilePath(), tmp)) {
                emit log("ERROR: no se pudo extraer el jarmod " + fi.fileName());
                return false;
            }
        }
        QDir().mkpath(QFileInfo(outJar).absolutePath());
        QFile::remove(outJar);
        ZipWriter zw;
        if (!zw.open(outJar)) {
            emit log("ERROR: no se pudo crear " + QFileInfo(outJar).fileName());
            return false;
        }
        if (!zw.addTree(QString(), tmp) || !zw.finish()) {
            QFile::remove(outJar);
            emit log("ERROR: falló el reempaquetado del jar modificado.");
            return false;
        }
        return true;
    }

    bool launch(const Params &p) {
        Http http;
        const QString verDir = root + "/versions/" + p.version;
        const QString libs = root + "/libraries";
        const QString natDir = verDir + "/natives";
        const QString gameDir = p.gameDir;
        QDir().mkpath(gameDir);

        emit log("Obteniendo datos de la versión " + p.version + "...");
        QJsonObject j;
        QString jarVerId = p.version;
        QSet<QString> visited;
        if (!loadVersionJson(http, p.version, p.url, j, jarVerId, visited)) return false;

        emit log(QString("Esta versión necesita Java %1 o superior.")
                     .arg(j["javaVersion"].toObject()["majorVersion"].toInt(8)));

        if (p.loader >= 1) {
            if (!j.contains("arguments")) { emit log("ERROR: Fabric y Quilt solo soportan Minecraft 1.14 o superior."); return false; }
            QJsonObject fab;
            if (!loadLoader(http, p, jarVerId, fab)) return false;
            mergeVersionJson(j, fab);
        }

        QString javaPath = p.java;
        if (p.autoJava) {
            const int req = j["javaVersion"].toObject()["majorVersion"].toInt(8);
            int fm = 0;
            QString found = pickJava(req, fm, root + "/runtimes");
            const QString fallback = found;
            if (req <= 8 && fm != 8) found.clear();
            if (found.isEmpty() && !stopFlag) {
                emit log(req <= 8 ? QString("Esta versión usa LWJGL 2 y necesita Java 8, que no encontré en el sistema.")
                                  : QString("No encontré Java %1 o superior en el sistema.").arg(req));
                if (downloadJava(http, req)) found = pickJava(req, fm, root + "/runtimes");
                if (found.isEmpty()) found = fallback;
            }
            if (!found.isEmpty()) {
                javaPath = found;
                emit log(QString("Java automático: %1 (%2)").arg(fm).arg(found));
            } else {
                emit log(QString("No encontré Java %1 o superior en /usr/lib/jvm; uso '%2'.").arg(req).arg(p.java));
            }
        }

        std::vector<Task> tasks;
        QStringList cpList;
        QStringList natives;
        const QJsonObject client = j["downloads"].toObject()["client"].toObject();
        const QString defaultClientJar = root + "/versions/" + jarVerId + "/" + jarVerId + ".jar";
        const bool useCustomJar = !p.customJar.isEmpty() && QFileInfo::exists(p.customJar);
        QString activeClientJar = defaultClientJar;

        if (!p.customJar.isEmpty() && !useCustomJar) {
            emit log("Aviso: el client.jar personalizado no existe (" + p.customJar + "); uso el oficial.");
        }

        if (useCustomJar) {
            activeClientJar = p.customJar;
            emit log("Usando client.jar personalizado: " + activeClientJar);
        } else {
            tasks.push_back({client["url"].toString(), defaultClientJar, client["sha1"].toString()});
        }

        for (const auto &v : j["libraries"].toArray()) {
            const QJsonObject lib = v.toObject();
            if (!rulesAllow(lib["rules"].toArray())) continue;
            const QJsonObject dl = lib["downloads"].toObject();
            if (dl.isEmpty() && lib.contains("name")) {
                const QStringList c = lib["name"].toString().split(':');
                if (c.size() >= 3) {
                    QString base = lib["url"].toString(QStringLiteral("https://maven.fabricmc.net/"));
                    if (!base.endsWith('/')) base += '/';
                    QString pkg = c[0];
                    pkg.replace('.', '/');
                    QString verPart = c[2];
                    QString classifier;
                    if (c.size() >= 4) classifier = "-" + c[3];
                    const QString rel = pkg + "/" + c[1] + "/" + verPart + "/" + c[1] + "-" + verPart + classifier + ".jar";
                    const QString dest = libs + "/" + rel;
                    if (!QFile::exists(dest))
                        tasks.push_back({base + rel, dest, lib["sha1"].toString()});
                    if (!cpList.contains(dest)) cpList << dest;
                }
                continue;
            }
            auto add = [&](const QJsonObject &a, bool native) {
                if (a.isEmpty()) return;
                QString path = libs + "/" + a["path"].toString();
                if (!QFile::exists(path) || !a["url"].toString().isEmpty())
                    tasks.push_back({a["url"].toString(), path, a["sha1"].toString()});
                if (native) natives << path;
                else if (!cpList.contains(path)) cpList << path;
            };
            add(dl["artifact"].toObject(), false);
            const QJsonObject nat = lib["natives"].toObject();
            if (nat.contains(OS_NAME)) {
                QString cls = nat[OS_NAME].toString().replace("${arch}", "64");
                add(dl["classifiers"].toObject()[cls].toObject(), true);
            }
        }

        const QJsonObject ai = j["assetIndex"].toObject();
        const QString aid = ai["id"].toString();
        const QString idxPath = root + "/assets/indexes/" + aid + ".json";
        if (!fetchTask(http, {ai["url"].toString(), idxPath, ai["sha1"].toString()})) {
            emit log("ERROR: no se pudo bajar el índice de assets."); return false;
        }
        QFile af(idxPath); af.open(QIODevice::ReadOnly);
        const QJsonObject idx = QJsonDocument::fromJson(af.readAll()).object();
        af.close();
        const QJsonObject objs = idx["objects"].toObject();
        for (auto it = objs.begin(); it != objs.end(); ++it) {
            QString hash = it.value().toObject()["hash"].toString();
            QString h2 = hash.left(2);
            tasks.push_back({ASSETS_URL + h2 + "/" + hash, root + "/assets/objects/" + h2 + "/" + hash, ""});
        }

        emit log(QString("Descargando/verificando %1 archivos...").arg(tasks.size()));
        if (!downloadAll(tasks)) { emit log(stopFlag ? "Cancelado." : "ERROR: fallaron algunas descargas. Reintentá."); return false; }

        const QString jarmodsDir = gameDir + "/jarmods";
        if (QDir(jarmodsDir).exists() && !QDir(jarmodsDir).entryList({"*.zip", "*.jar"}, QDir::Files).isEmpty()) {
            const QString moddedJar = verDir + "/" + p.version + "-modded.jar";
            if (!buildJarmodClient(activeClientJar, jarmodsDir, moddedJar)) return false;
            activeClientJar = moddedJar;
        }
        cpList << activeClientJar;

        const bool isVirtual = idx["virtual"].toBool(), toRes = idx["map_to_resources"].toBool();
        if (isVirtual || toRes) {
            for (auto it = objs.begin(); it != objs.end(); ++it) {
                QString hash = it.value().toObject()["hash"].toString();
                QString src = root + "/assets/objects/" + hash.left(2) + "/" + hash;
                QString dst = (isVirtual ? root + "/assets/virtual/" + aid : gameDir + "/resources") + "/" + it.key();
                if (QFile::exists(dst)) continue;
                QDir().mkpath(QFileInfo(dst).absolutePath());
                QFile::copy(src, dst);
            }
        }

        QDir(natDir).removeRecursively();
        QDir().mkpath(natDir);
        for (const QString &n : natives)
            if (!extractZip(n, natDir)) emit log("Aviso: no se pudo extraer " + n + " (¿está instalado `unzip`?)");
#ifndef Q_OS_WIN
        {
            int patched = 0;
            const QFileInfoList sos = QDir(natDir).entryInfoList({"*.so", "*.so.*"}, QDir::Files);
            for (const QFileInfo &fi : sos) if (clearExecStack(fi.absoluteFilePath()) == 1) ++patched;
            if (patched > 0) emit log(QString("Natives: se quitó la pila ejecutable de %1 librerías (compatibilidad con glibc nuevo).").arg(patched));
        }
#endif

        const QString cp = cpList.join(QDir::listSeparator());
        QMap<QString, QString> vars = {
            {"auth_player_name", p.user}, {"version_name", p.version},
            {"game_directory", gameDir}, {"assets_root", root + "/assets"},
            {"game_assets", root + "/assets/virtual/" + aid}, {"assets_index_name", aid},
            {"auth_uuid", offlineUuid(p.user)}, {"auth_access_token", "0"}, {"auth_session", "0"},
            {"clientid", "0"}, {"auth_xuid", "0"}, {"user_type", "legacy"},
            {"version_type", j["type"].toString()}, {"user_properties", "{}"},
            {"natives_directory", natDir}, {"launcher_name", "qtmclauncher"}, {"launcher_version", "1.0"},
            {"classpath", cp}, {"library_directory", libs}, {"classpath_separator", QString(QDir::listSeparator())},
        };
        auto subst = [&](QString s) {
            for (auto it = vars.begin(); it != vars.end(); ++it) s.replace("${" + it.key() + "}", it.value());
            return s;
        };
        auto collect = [&](const QJsonArray &arr, QStringList &out) {
            for (const auto &v : arr) {
                if (v.isString()) { out << subst(v.toString()); continue; }
                const QJsonObject o = v.toObject();
                if (!rulesAllow(o["rules"].toArray())) continue;
                const QJsonValue val = o["value"];
                if (val.isString()) out << subst(val.toString());
                else for (const auto &x : val.toArray()) out << subst(x.toString());
            }
        };
        QStringList jvm, game;
        if (j.contains("arguments")) {
            collect(j["arguments"].toObject()["jvm"].toArray(), jvm);
            collect(j["arguments"].toObject()["game"].toArray(), game);
        } else {
            jvm << "-Djava.library.path=" + natDir << "-cp" << cp;
            for (const QString &s : j["minecraftArguments"].toString().split(' ', Qt::SkipEmptyParts))
                game << subst(s);
        }

        QStringList args;
        if (p.width > 0 && p.height > 0)
            game << "--width" << QString::number(p.width) << "--height" << QString::number(p.height);
        if (p.fullscreen) game << "--fullscreen";
        if (!p.server.isEmpty()) {
            QString host = p.server, port = "25565";
            const int c = p.server.lastIndexOf(':');
            if (c > 0 && c < p.server.size() - 1 && p.server.mid(c + 1).toInt() > 0) {
                host = p.server.left(c);
                port = p.server.mid(c + 1);
            }
            if (hasFeature(j, "is_quick_play_multiplayer")) game << "--quickPlayMultiplayer" << host + ":" + port;
            else game << "--server" << host << "--port" << port;
        }

        const int xms = (p.preset == 2) ? p.ramMb : std::min(512, p.ramMb);
        args << QString("-Xms%1M").arg(xms) << QString("-Xmx%1M").arg(p.ramMb);
        args << presetArgs(p.preset);
        args << QProcess::splitCommand(p.extra);
        args << jvm << j["mainClass"].toString() << game;

        emit log(QString("Iniciando Minecraft como '%1' con %2 MB de RAM...").arg(p.user).arg(p.ramMb));
        QProcess proc;
        proc.setWorkingDirectory(gameDir);
        proc.setProcessChannelMode(QProcess::MergedChannels);
        QProcessEnvironment userEnv = QProcessEnvironment::systemEnvironment();
        for (const QString &kv : QProcess::splitCommand(p.envVars)) {
            const int eq = kv.indexOf('=');
            if (eq > 0) userEnv.insert(kv.left(eq), kv.mid(eq + 1));
        }
        proc.setProcessEnvironment(userEnv);
#ifndef Q_OS_WIN
        {
            QString jp = javaPath.contains('/') ? javaPath : QStandardPaths::findExecutable(javaPath);
            QString real = QFileInfo(jp).canonicalFilePath();
            QProcessEnvironment env = userEnv;
            if (!real.isEmpty()) {
                QDir jh(QFileInfo(real).absolutePath());
                jh.cdUp();
                QStringList dirs;
                for (const QString &sub : QStringList{"lib", "lib/amd64", "jre/lib/amd64", "jre/lib"})
                    if (QDir(jh.absoluteFilePath(sub)).exists()) dirs << jh.absoluteFilePath(sub);
                dirs << natDir;
                const QString ld = dirs.join(":");
                const QString old = env.value("LD_LIBRARY_PATH");
                env.insert("LD_LIBRARY_PATH", old.isEmpty() ? ld : ld + ":" + old);
            }
            if (!env.contains("GLIBC_TUNABLES"))
                env.insert("GLIBC_TUNABLES", "glibc.rtld.execstack=2");
            if (!env.contains("mesa_glthread"))
                env.insert("mesa_glthread", "true");
            proc.setProcessEnvironment(env);
            {
                const QString lw = natDir + "/liblwjgl64.so";
                if (QFile::exists(lw)) {
                    QProcess ldd;
                    ldd.setProcessEnvironment(env);
                    ldd.start("ldd", {lw});
                    if (ldd.waitForFinished(5000)) {
                        QStringList miss;
                        for (const QString &l : QString::fromUtf8(ldd.readAllStandardOutput()).split('\n'))
                            if (l.contains("not found")) miss << l.trimmed();
                        for (const QString &m : miss) emit log("Falta una librería para LWJGL 2: " + m);
                        if (!miss.isEmpty())
                            emit log("Instalala con tu gestor de paquetes (ej: sudo dnf install libXxf86vm libXrandr libXcursor libXi openal-soft) o probá con otro Java.");
                    }
                }
            }
        }
#endif
        QString prog = javaPath;
        QStringList fullArgs = args;
        const QStringList wr = QProcess::splitCommand(p.wrapper);
        if (!wr.isEmpty()) {
            prog = wr.first();
            fullArgs = wr.mid(1) + QStringList{javaPath} + args;
            emit log("Comando previo: " + p.wrapper);
        }
        proc.start(prog, fullArgs);
        if (!proc.waitForStarted(5000)) {
            emit log("ERROR: no se pudo ejecutar '" + prog + "'. Revisá la ruta de Java o el comando previo."); return false;
        }
        QString output;
        auto grab = [&] {
            const QString chunk = QString::fromUtf8(proc.readAll());
            if (chunk.isEmpty()) return;
            output += chunk;
            if (output.size() > 400000) output.remove(0, output.size() - 400000);
            emit log(chunk.trimmed());
        };
        while (proc.state() != QProcess::NotRunning) {
            if (stopFlag) {
                emit log("Deteniendo Minecraft...");
                proc.terminate();
                if (!proc.waitForFinished(5000)) { proc.kill(); proc.waitForFinished(2000); }
                break;
            }
            if (proc.waitForReadyRead(300)) grab();
        }
        grab();
        const int code = proc.exitCode();
        emit log(QString("Minecraft cerró (código %1).").arg(code));
        if (code != 0 && !stopFlag) {
            emit log("=== Diagnóstico ===");
            for (const QString &l : diagnose(output)) emit log(l);
        }
        return code == 0;
    }
};

#ifdef Q_OS_WIN
static int totalRamMb() {
    MEMORYSTATUSEX m;
    m.dwLength = sizeof(m);
    if (GlobalMemoryStatusEx(&m)) return int(m.ullTotalPhys / (1024 * 1024));
    return 8192;
}
#else
static int totalRamMb() {
    QFile f("/proc/meminfo");
    if (f.open(QIODevice::ReadOnly)) {
        const QList<QByteArray> parts = f.readLine().simplified().split(' ');
        if (parts.size() >= 2) return int(parts[1].toLongLong() / 1024);
    }
    return 8192;
}
#endif

struct ModrinthInstaller {
    Http &http;
    QString version;
    QString loadersJson;
    QString destDir;
    QSet<QString> done;
    QStringList report;

    static QString enc(const QString &s) { return QString::fromLatin1(QUrl::toPercentEncoding(s)); }

    void install(const QString &id) {
        if (done.contains(id)) return;
        done.insert(id);
        QByteArray d;
        const QString url = "https://api.modrinth.com/v2/project/" + id + "/version?game_versions="
                            + enc(QString("[\"%1\"]").arg(version)) + "&loaders=" + enc(loadersJson);
        if (!http.get(url, d)) { report << "Error de red con " + id; return; }
        const QJsonArray vers = QJsonDocument::fromJson(d).array();
        if (vers.isEmpty()) { report << "Sin versión compatible con " + version + ": " + id; return; }
        QJsonObject chosen = vers.first().toObject();
        for (const auto &v : vers)
            if (v.toObject()["version_type"].toString() == "release") { chosen = v.toObject(); break; }
        installVersion(chosen);
    }

    void installVersion(const QJsonObject &chosen) {
        QJsonObject file;
        for (const auto &f : chosen["files"].toArray()) {
            const QJsonObject fo = f.toObject();
            if (file.isEmpty() || fo["primary"].toBool()) file = fo;
        }
        const QString name = QFileInfo(file["filename"].toString()).fileName();
        const QString fileUrl = file["url"].toString();
        if (!name.isEmpty()) {
            const QString dest = destDir + "/" + name;
            if (QFile::exists(dest)) {
                report << "Ya estaba: " + name;
            } else if (!fileUrl.startsWith("https://cdn.modrinth.com/")) {
                report << "Origen de descarga no permitido para " + name;
            } else {
                QByteArray data;
                QDir().mkpath(destDir);
                QFile out(dest);
                if (http.get(fileUrl, data) && out.open(QIODevice::WriteOnly)) {
                    out.write(data);
                    out.close();
                    report << "Instalado: " + name;
                } else {
                    report << "Falló la descarga de " + name;
                }
            }
        }
        for (const auto &dep : chosen["dependencies"].toArray()) {
            const QJsonObject o = dep.toObject();
            if (o["dependency_type"].toString() != "required") continue;
            const QString pid = o["project_id"].toString(), vid = o["version_id"].toString();
            if (!vid.isEmpty()) {
                if (!pid.isEmpty()) { if (done.contains(pid)) continue; done.insert(pid); }
                QByteArray d;
                if (http.get("https://api.modrinth.com/v2/version/" + vid, d)) installVersion(QJsonDocument::fromJson(d).object());
                else report << "No se pudo leer la versión requerida " + vid;
            } else if (!pid.isEmpty()) {
                install(pid);
            }
        }
    }
};

static QStringList installPerformancePack(const QString &version, const QString &modsDir) {
    Http http;
    ModrinthInstaller inst{http, version, QStringLiteral("[\"fabric\"]"), modsDir};
    const QStringList slugs{"fabric-api", "sodium", "lithium", "ferrite-core", "modernfix", "immediatelyfast", "entityculling"};
    for (const QString &s : slugs) inst.install(s);
    return inst.report;
}

static void modrinthDialog(QWidget *parent, const QString &version, const QString &instDir, int loader, int startType = 0) {
    const bool quilt = loader == 2;
    QDialog dlg(parent);
    dlg.setWindowTitle("Modrinth - Minecraft " + version);
    dlg.resize(620, 500);
    auto *lay = new QVBoxLayout(&dlg);
    auto *row = new QHBoxLayout;
    auto *type = new QComboBox;
    if (loader != 0) { type->addItem("Mods", 0); type->addItem("Shaders", 1); }
    type->addItem("Resource packs", 2);
    { const int si = type->findData(startType); if (si >= 0) type->setCurrentIndex(si); }
    auto *q = new QLineEdit;
    q->setPlaceholderText("Buscar (ej: sodium)");
    auto *searchBtn = new QPushButton("Buscar");
    row->addWidget(type);
    row->addWidget(q, 1);
    row->addWidget(searchBtn);
    auto *list = new QListWidget;
    auto *installBtn = new QPushButton("Instalar seleccionado (con dependencias)");
    auto *status = new QLabel;
    status->setWordWrap(true);
    lay->addLayout(row);
    lay->addWidget(list, 1);
    lay->addWidget(installBtn);
    lay->addWidget(status);

    Http http;
    auto enc = [](const QString &s) { return QString::fromLatin1(QUrl::toPercentEncoding(s)); };
    auto kind = [&] { return type->currentData().toInt(); };
    auto facetsFor = [&](int t) {
        const QString v = QString("[\"versions:%1\"]").arg(version);
        if (t == 0) return "[" + v + ",[" + QString(quilt ? "\"categories:quilt\",\"categories:fabric\"" : "\"categories:fabric\"") + "],[\"project_type:mod\"]]";
        if (t == 1) return "[" + v + ",[\"categories:iris\"],[\"project_type:shader\"]]";
        return "[" + v + ",[\"project_type:resourcepack\"]]";
    };
    auto loadersFor = [&](int t) {
        if (t == 0) return QString(quilt ? "[\"quilt\",\"fabric\"]" : "[\"fabric\"]");
        if (t == 1) return QString("[\"iris\"]");
        return QString("[\"minecraft\"]");
    };
    auto folderFor = [&](int t) { return QString(t == 0 ? "mods" : t == 1 ? "shaderpacks" : "resourcepacks"); };

    auto doSearch = [&] {
        dlg.setEnabled(false);
        status->setText("Buscando...");
        QByteArray d;
        const bool ok = http.get("https://api.modrinth.com/v2/search?limit=20&query=" + enc(q->text()) + "&facets=" + enc(facetsFor(kind())), d);
        dlg.setEnabled(true);
        list->clear();
        if (!ok) { status->setText("Error de red."); return; }
        for (const auto &h : QJsonDocument::fromJson(d).object()["hits"].toArray()) {
            const QJsonObject o = h.toObject();
            auto *it = new QListWidgetItem(o["title"].toString() + " - " + o["description"].toString());
            it->setData(Qt::UserRole, o["project_id"].toString());
            list->addItem(it);
        }
        status->setText(QString("%1 resultados para Minecraft %2").arg(list->count()).arg(version));
    };
    QObject::connect(searchBtn, &QPushButton::clicked, doSearch);
    QObject::connect(q, &QLineEdit::returnPressed, doSearch);
    QObject::connect(type, &QComboBox::currentIndexChanged, [&](int) { list->clear(); status->clear(); });

    QObject::connect(installBtn, &QPushButton::clicked, [&] {
        auto *it = list->currentItem();
        if (!it) { status->setText("Elegí un elemento de la lista."); return; }
        const int t = kind();
        dlg.setEnabled(false);
        status->setText("Instalando...");
        ModrinthInstaller inst{http, version, loadersFor(t), instDir + "/" + folderFor(t)};
        inst.install(it->data(Qt::UserRole).toString());
        dlg.setEnabled(true);
        QString msg = inst.report.join("\n");
        if (t == 1) msg += "\n\nLos shaders necesitan el mod Iris (buscalo en 'Mods'). Se activan en Opciones > Video > Shaders.";
        status->setText(msg);
    });
    dlg.exec();
}

static QImage skinFront(const QImage &src, bool &slim) {
    slim = false;
    const QImage img = src.convertToFormat(QImage::Format_ARGB32);
    const int k = img.width() / 64;
    if (k < 1 || img.width() != 64 * k || (img.height() != 64 * k && img.height() != 32 * k)) return QImage();
    const bool legacy = img.height() == 32 * k;
    if (!legacy) {
        slim = true;
        for (int y = 20; y < 32 && slim; ++y)
            for (int dx = 0; dx < k; ++dx)
                if (qAlpha(img.pixel(47 * k + dx, y * k)) != 0) slim = false;
    }
    const int aw = slim ? 3 : 4;
    QImage out(16 * k, 32 * k, QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter p(&out);
    auto draw = [&](int sx, int sy, int w, int h, int dx, int dy, bool mirror = false) {
        QImage part = img.copy(sx * k, sy * k, w * k, h * k);
        if (mirror) part = part.mirrored(true, false);
        p.drawImage(dx * k, dy * k, part);
    };
    draw(8, 8, 8, 8, 4, 0);
    draw(20, 20, 8, 12, 4, 8);
    draw(44, 20, aw, 12, 4 - aw, 8);
    draw(4, 20, 4, 12, 4, 20);
    if (legacy) {
        draw(44, 20, aw, 12, 12, 8, true);
        draw(4, 20, 4, 12, 8, 20, true);
    } else {
        draw(36, 52, aw, 12, 12, 8);
        draw(20, 52, 4, 12, 8, 20);
    }
    draw(40, 8, 8, 8, 4, 0);
    if (!legacy) {
        draw(20, 36, 8, 12, 4, 8);
        draw(44, 36, aw, 12, 4 - aw, 8);
        draw(52, 52, aw, 12, 12, 8);
        draw(4, 36, 4, 12, 4, 20);
        draw(4, 52, 4, 12, 8, 20);
    }
    p.end();
    return out;
}

static QString fetchPremiumSkin(Http &http, const QString &name, const QString &tmpDir, QString &err) {
    static const QRegularExpression nameRx("^[A-Za-z0-9_]{1,16}$");
    if (!nameRx.match(name).hasMatch()) { err = "Nombre inválido."; return {}; }
    QByteArray d;
    QString id;
    if (http.get("https://api.minecraftservices.com/minecraft/profile/lookup/name/" + name, d))
        id = QJsonDocument::fromJson(d).object()["id"].toString();
    if (id.isEmpty() && http.get("https://api.mojang.com/users/profiles/minecraft/" + name, d))
        id = QJsonDocument::fromJson(d).object()["id"].toString();
    if (id.isEmpty()) { err = "No encontré a ese jugador (o no hay conexión)."; return {}; }
    if (!http.get("https://sessionserver.mojang.com/session/minecraft/profile/" + id, d)) {
        err = "No se pudo leer el perfil (Mojang limita las consultas repetidas: esperá un minuto)."; return {};
    }
    QString url;
    for (const auto &pr : QJsonDocument::fromJson(d).object()["properties"].toArray()) {
        if (pr.toObject()["name"].toString() != "textures") continue;
        const QJsonObject tex = QJsonDocument::fromJson(QByteArray::fromBase64(pr.toObject()["value"].toString().toUtf8())).object();
        url = tex["textures"].toObject()["SKIN"].toObject()["url"].toString();
    }
    if (url.startsWith("http://textures.minecraft.net/")) url.replace(0, 4, QStringLiteral("https"));
    if (!url.startsWith("https://textures.minecraft.net/")) { err = "Ese jugador no tiene un skin personalizado."; return {}; }
    QByteArray png;
    if (!http.get(url, png)) { err = "No se pudo descargar el skin."; return {}; }
    QDir().mkpath(tmpDir);
    const QString path = tmpDir + "/skin-" + name + ".png";
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) { err = "No se pudo guardar el skin."; return {}; }
    f.write(png);
    f.close();
    return path;
}

static void skinsDialog(QWidget *parent, const QString &instDir, const QString &userName, int loader,
                        const QString &version, const QString &tmpDir) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Skins - " + userName);
    dlg.resize(600, 560);
    const QString skinDest = instDir + "/CustomSkinLoader/LocalSkin/skins/" + userName + ".png";
    const QString capeDest = instDir + "/CustomSkinLoader/LocalSkin/capes/" + userName + ".png";
    const QString modsDir = instDir + "/mods";
    QString pendingSkin = QFile::exists(skinDest) ? skinDest : QString();
    QString pendingCape;

    auto *lay = new QHBoxLayout(&dlg);
    auto *preview = new QLabel("Sin skin");
    preview->setFixedSize(180, 360);
    preview->setAlignment(Qt::AlignCenter);
    preview->setFrameShape(QFrame::StyledPanel);
    auto *side = new QVBoxLayout;
    auto *note = new QLabel("Los skins propios los carga el mod CustomSkinLoader (Fabric o Quilt). "
                            "Si tu nombre coincide con el de una cuenta premium real, el mod puede mostrar el skin de esa cuenta: usá un nombre que no exista.");
    note->setWordWrap(true);
    auto *info = new QLabel;
    info->setWordWrap(true);
    auto *pickBtn = new QPushButton("Elegir archivo PNG...");
    auto *premiumBtn = new QPushButton("Bajar el skin de un jugador premium...");
    auto *capeBtn = new QPushButton("Elegir capa (opcional)...");
    auto *applyBtn = new QPushButton("Aplicar a '" + userName + "'");
    auto *removeBtn = new QPushButton("Quitar skin y capa");
    auto *cslBtn = new QPushButton("Instalar CustomSkinLoader");
    auto *openBtn = new QPushButton("Abrir carpeta de skins");
    auto *status = new QLabel;
    status->setWordWrap(true);
    side->addWidget(note);
    side->addWidget(info);
    side->addWidget(pickBtn);
    side->addWidget(premiumBtn);
    side->addWidget(capeBtn);
    side->addWidget(applyBtn);
    side->addWidget(removeBtn);
    side->addSpacing(8);
    side->addWidget(cslBtn);
    side->addWidget(openBtn);
    side->addWidget(status);
    side->addStretch(1);
    lay->addWidget(preview);
    lay->addLayout(side, 1);

    Http http;
    auto hasCsl = [&] {
        for (const QString &f : QDir(modsDir).entryList({"*.jar"}, QDir::Files))
            if (f.contains("customskinloader", Qt::CaseInsensitive)) return true;
        return false;
    };
    auto refreshCsl = [&] {
        const bool ok = hasCsl();
        cslBtn->setEnabled(!ok && loader != 0 && !version.isEmpty());
        status->setText(loader == 0 ? "Con Loader Vanilla no se pueden usar skins propios: elegí Fabric o Quilt."
                        : ok ? "CustomSkinLoader está instalado: los skins locales se cargan solos."
                             : "Falta el mod CustomSkinLoader. Instalalo con el botón.");
    };
    auto showSkin = [&](const QString &path) -> bool {
        const QImage img(path);
        bool slim = false;
        const QImage front = img.isNull() ? QImage() : skinFront(img, slim);
        if (front.isNull()) {
            preview->setPixmap(QPixmap());
            preview->setText("PNG inválido\n(debe ser 64x64 o 64x32)");
            return false;
        }
        preview->setPixmap(QPixmap::fromImage(front.scaled(preview->width() - 10, preview->height() - 10,
                                                           Qt::KeepAspectRatio, Qt::FastTransformation)));
        info->setText(QString("Modelo detectado: %1 | %2x%3 px")
                          .arg(QString(slim ? "slim (Alex)" : "clásico (Steve)")).arg(img.width()).arg(img.height()));
        return true;
    };

    QObject::connect(pickBtn, &QPushButton::clicked, [&] {
        const QString f = QFileDialog::getOpenFileName(&dlg, "Elegir skin", QString(), "Imágenes PNG (*.png)");
        if (f.isEmpty()) return;
        if (showSkin(f)) { pendingSkin = f; status->setText("Skin cargado. Tocá Aplicar para usarlo."); }
    });
    QObject::connect(premiumBtn, &QPushButton::clicked, [&] {
        bool ok = false;
        const QString name = QInputDialog::getText(&dlg, "Skin de un jugador", "Nombre del jugador (cuenta premium):",
                                                   QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        dlg.setEnabled(false);
        status->setText("Buscando a " + name + "...");
        QString err;
        const QString path = fetchPremiumSkin(http, name, tmpDir, err);
        dlg.setEnabled(true);
        if (path.isEmpty()) { status->setText(err); return; }
        if (showSkin(path)) { pendingSkin = path; status->setText("Skin de " + name + " listo. Tocá Aplicar para usarlo."); }
    });
    QObject::connect(capeBtn, &QPushButton::clicked, [&] {
        const QString f = QFileDialog::getOpenFileName(&dlg, "Elegir capa", QString(), "Imágenes PNG (*.png)");
        if (f.isEmpty()) return;
        pendingCape = f;
        status->setText("Capa elegida. Tocá Aplicar para usarla.");
    });
    QObject::connect(applyBtn, &QPushButton::clicked, [&] {
        static const QRegularExpression nameRx("^[A-Za-z0-9_]{1,16}$");
        if (!nameRx.match(userName).hasMatch()) { status->setText("El usuario del perfil no es válido."); return; }
        if (pendingSkin.isEmpty() && pendingCape.isEmpty()) { status->setText("Elegí un skin o una capa primero."); return; }
        QStringList done;
        bool fail = false;
        auto put = [&](const QString &from, const QString &to, const QString &what) {
            if (from.isEmpty() || from == to) return;
            QDir().mkpath(QFileInfo(to).absolutePath());
            QFile::remove(to);
            if (QFile::copy(from, to)) done << what; else fail = true;
        };
        put(pendingSkin, skinDest, "skin");
        put(pendingCape, capeDest, "capa");
        QString msg = fail ? "No se pudo copiar algún archivo." : (done.isEmpty() ? "Ya estaba aplicado." : "Aplicado: " + done.join(" y ") + ".");
        if (loader == 0) msg += " Ojo: con Loader Vanilla no se cargan skins propios.";
        else if (!hasCsl()) msg += " Falta instalar CustomSkinLoader.";
        else msg += " Se ve al abrir el juego.";
        status->setText(msg);
    });
    QObject::connect(removeBtn, &QPushButton::clicked, [&] {
        QFile::remove(skinDest);
        QFile::remove(capeDest);
        pendingSkin.clear();
        pendingCape.clear();
        preview->setPixmap(QPixmap());
        preview->setText("Sin skin");
        info->clear();
        status->setText("Skin y capa quitados.");
    });
    QObject::connect(cslBtn, &QPushButton::clicked, [&] {
        dlg.setEnabled(false);
        status->setText("Instalando CustomSkinLoader...");
        ModrinthInstaller inst{http, version, QString(loader == 2 ? "[\"quilt\",\"fabric\"]" : "[\"fabric\"]"), modsDir};
        inst.install("idMHQ4n2");
        dlg.setEnabled(true);
        refreshCsl();
        status->setText(inst.report.join("\n") + "\n\n" + status->text());
    });
    QObject::connect(openBtn, &QPushButton::clicked, [&] {
        const QString d = QFileInfo(skinDest).absolutePath();
        QDir().mkpath(d);
        QDesktopServices::openUrl(QUrl::fromLocalFile(d));
    });

    if (!pendingSkin.isEmpty()) showSkin(pendingSkin);
    refreshCsl();
    dlg.exec();
}

static QString readProp(const QString &path, const QString &key) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    for (const QString &l : QString::fromUtf8(f.readAll()).split('\n'))
        if (l.startsWith(key + "=")) return l.mid(key.size() + 1).trimmed();
    return {};
}

static void writeProp(const QString &path, const QString &key, const QString &value) {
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

static void shadersDialog(QWidget *parent, const QString &instDir, const QString &version, int loader) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Shaders");
    dlg.resize(580, 560);
    const QString packsDir = instDir + "/shaderpacks";
    const QString modsDir = instDir + "/mods";
    const QString irisCfg = instDir + "/config/iris.properties";

    auto *lay = new QVBoxLayout(&dlg);
    auto *irisLbl = new QLabel;
    irisLbl->setWordWrap(true);
    auto *irisBtn = new QPushButton("Instalar Iris + Sodium");
    auto *list = new QListWidget;
    auto *searchBtn = new QPushButton("Buscar shaders en Modrinth...");
    auto *actBtn = new QPushButton("Activar seleccionado");
    auto *offBtn = new QPushButton("Desactivar shaders");
    auto *delBtn = new QPushButton("Eliminar");
    auto *openBtn = new QPushButton("Abrir carpeta");
    auto *status = new QLabel;
    status->setWordWrap(true);
    auto *row = new QHBoxLayout;
    row->addWidget(actBtn);
    row->addWidget(offBtn);
    row->addWidget(delBtn);
    row->addWidget(openBtn);
    lay->addWidget(irisLbl);
    lay->addWidget(irisBtn);
    lay->addWidget(new QLabel("Shader packs instalados (★ = activo):"));
    lay->addWidget(list, 1);
    lay->addWidget(searchBtn);
    lay->addLayout(row);
    lay->addWidget(status);

    Http http;
    auto hasMod = [&](const QString &part) {
        for (const QString &f : QDir(modsDir).entryList({"*.jar"}, QDir::Files))
            if (f.contains(part, Qt::CaseInsensitive)) return true;
        return false;
    };
    auto reload = [&] {
        const bool iris = hasMod("iris");
        irisLbl->setText(loader == 0 ? "Los shaders necesitan Fabric o Quilt (con los mods Iris y Sodium). Elegí uno de esos loaders en el perfil."
                         : iris ? "Iris está instalado: los shader packs se pueden activar."
                                : "Falta el mod Iris (y Sodium). Instalalos con el botón de abajo.");
        irisBtn->setEnabled(loader != 0 && !iris && !version.isEmpty());
        searchBtn->setEnabled(loader != 0 && !version.isEmpty());
        const bool on = readProp(irisCfg, "enableShaders") == "true";
        const QString active = readProp(irisCfg, "shaderPack");
        list->clear();
        const QStringList names = QDir(packsDir).entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase);
        for (const QString &n : names) {
            if (n.endsWith(".txt")) continue;
            auto *it = new QListWidgetItem(QString(on && n == active ? "★ " : "") + n);
            it->setData(Qt::UserRole, n);
            list->addItem(it);
        }
    };

    QObject::connect(irisBtn, &QPushButton::clicked, [&] {
        dlg.setEnabled(false);
        status->setText("Instalando Iris...");
        ModrinthInstaller inst{http, version, QString(loader == 2 ? "[\"quilt\",\"fabric\"]" : "[\"fabric\"]"), modsDir};
        inst.install("iris");
        if (!hasMod("sodium")) inst.install("sodium");
        dlg.setEnabled(true);
        reload();
        status->setText(inst.report.join("\n"));
    });
    QObject::connect(searchBtn, &QPushButton::clicked, [&] {
        modrinthDialog(&dlg, version, instDir, loader, 1);
        reload();
    });
    QObject::connect(actBtn, &QPushButton::clicked, [&] {
        auto *it = list->currentItem();
        if (!it) { status->setText("Elegí un shader pack de la lista."); return; }
        const QString name = it->data(Qt::UserRole).toString();
        writeProp(irisCfg, "shaderPack", name);
        writeProp(irisCfg, "enableShaders", "true");
        reload();
        status->setText("Activado: " + name + ". Se aplica al abrir el juego (también se cambia en Opciones > Video > Shaders).");
    });
    QObject::connect(offBtn, &QPushButton::clicked, [&] {
        writeProp(irisCfg, "enableShaders", "false");
        reload();
        status->setText("Shaders desactivados.");
    });
    QObject::connect(delBtn, &QPushButton::clicked, [&] {
        auto *it = list->currentItem();
        if (!it) { status->setText("Elegí un shader pack de la lista."); return; }
        const QString name = it->data(Qt::UserRole).toString();
        if (QMessageBox::question(&dlg, "Eliminar shader", "¿Borrar " + name + " del disco?") != QMessageBox::Yes) return;
        const QString path = packsDir + "/" + name;
        if (QFileInfo(path).isDir()) QDir(path).removeRecursively(); else QFile::remove(path);
        QFile::remove(path + ".txt");
        if (readProp(irisCfg, "shaderPack") == name) writeProp(irisCfg, "enableShaders", "false");
        reload();
        status->setText("Eliminado: " + name);
    });
    QObject::connect(openBtn, &QPushButton::clicked, [&] {
        QDir().mkpath(packsDir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(packsDir));
    });

    status->setText("Los shaders consumen mucha GPU: si ves pocos FPS, bajá la distancia de renderizado o probá un pack liviano.");
    reload();
    dlg.exec();
}

static QString modpackDialog(QWidget *parent, const QString &tmpDir) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Modpacks");
    dlg.resize(600, 500);
    QString result;
    auto *lay = new QVBoxLayout(&dlg);
    auto *row = new QHBoxLayout;
    auto *q = new QLineEdit;
    q->setPlaceholderText("Buscar modpack (ej: fabulously optimized)");
    auto *searchBtn = new QPushButton("Buscar");
    row->addWidget(q, 1);
    row->addWidget(searchBtn);
    auto *list = new QListWidget;
    auto *installBtn = new QPushButton("Instalar seleccionado como perfil nuevo");
    auto *fileBtn = new QPushButton("Elegir un archivo .mrpack del disco...");
    auto *status = new QLabel("Buscá un modpack de Modrinth. Se instala en un perfil nuevo, sin tocar los que ya tenés.");
    status->setWordWrap(true);
    lay->addLayout(row);
    lay->addWidget(list, 1);
    lay->addWidget(installBtn);
    lay->addWidget(fileBtn);
    lay->addWidget(status);

    Http http;
    auto enc = [](const QString &s) { return QString::fromLatin1(QUrl::toPercentEncoding(s)); };

    auto doSearch = [&] {
        dlg.setEnabled(false);
        status->setText("Buscando...");
        QByteArray d;
        const bool ok = http.get("https://api.modrinth.com/v2/search?limit=20&query=" + enc(q->text())
                                     + "&facets=" + enc(QStringLiteral("[[\"project_type:modpack\"]]")), d);
        dlg.setEnabled(true);
        list->clear();
        if (!ok) { status->setText("Error de red."); return; }
        for (const auto &h : QJsonDocument::fromJson(d).object()["hits"].toArray()) {
            const QJsonObject o = h.toObject();
            auto *it = new QListWidgetItem(o["title"].toString() + " - " + o["description"].toString());
            it->setData(Qt::UserRole, o["project_id"].toString());
            list->addItem(it);
        }
        status->setText(QString("%1 resultados").arg(list->count()));
    };
    QObject::connect(searchBtn, &QPushButton::clicked, doSearch);
    QObject::connect(q, &QLineEdit::returnPressed, doSearch);

    QObject::connect(installBtn, &QPushButton::clicked, [&] {
        auto *it = list->currentItem();
        if (!it) { status->setText("Elegí un modpack de la lista."); return; }
        dlg.setEnabled(false);
        status->setText("Buscando la última versión...");
        QByteArray d;
        QString url, fname;
        if (http.get("https://api.modrinth.com/v2/project/" + it->data(Qt::UserRole).toString() + "/version", d)) {
            for (const auto &v : QJsonDocument::fromJson(d).array()) {
                for (const auto &f : v.toObject()["files"].toArray()) {
                    const QJsonObject fo = f.toObject();
                    const QString n = QFileInfo(fo["filename"].toString()).fileName();
                    if (n.endsWith(".mrpack")) { url = fo["url"].toString(); fname = n; break; }
                }
                if (!url.isEmpty()) break;
            }
        }
        if (url.isEmpty() || !url.startsWith("https://cdn.modrinth.com/")) {
            dlg.setEnabled(true);
            status->setText("No encontré un .mrpack descargable para ese modpack.");
            return;
        }
        const QString dest = tmpDir + "/" + fname;
        const bool ok = http.getToFile(url, dest, [&](qint64 a, qint64 b) {
            status->setText(QString("Descargando... %1 / %2 MB").arg(a / 1048576).arg(b / 1048576));
        });
        dlg.setEnabled(true);
        if (!ok) { status->setText("Falló la descarga."); return; }
        result = dest;
        dlg.accept();
    });
    QObject::connect(fileBtn, &QPushButton::clicked, [&] {
        const QString f = QFileDialog::getOpenFileName(&dlg, "Elegir modpack", QString(), "Modpack de Modrinth (*.mrpack)");
        if (f.isEmpty()) return;
        result = f;
        dlg.accept();
    });
    dlg.exec();
    return result;
}

static bool runTool(const QString &prog, const QStringList &args) {
    QProcess pr;
    QEventLoop loop;
    QObject::connect(&pr, &QProcess::finished, &loop, &QEventLoop::quit);
    QObject::connect(&pr, &QProcess::errorOccurred, &loop, &QEventLoop::quit);
    pr.start(prog, args);
    if (!pr.waitForStarted(5000)) return false;
    if (pr.state() != QProcess::NotRunning) loop.exec();
    return pr.exitStatus() == QProcess::NormalExit && pr.exitCode() == 0;
}

static void worldsDialog(QWidget *parent, const QString &instDir) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Mundos y backups");
    dlg.resize(600, 580);
    const QString savesDir = instDir + "/saves";
    const QString backDir = instDir + "/backups";
    auto *lay = new QVBoxLayout(&dlg);
    auto *worlds = new QListWidget;
    auto *backups = new QListWidget;
    auto *mkBtn = new QPushButton("Crear backup del mundo seleccionado");
    auto *restBtn = new QPushButton("Restaurar seleccionado");
    auto *delBtn = new QPushButton("Eliminar backup");
    auto *openBtn = new QPushButton("Abrir carpeta de backups");
    auto *status = new QLabel;
    status->setWordWrap(true);
    lay->addWidget(new QLabel("Mundos de este perfil:"));
    lay->addWidget(worlds, 1);
    lay->addWidget(mkBtn);
    lay->addWidget(new QLabel("Backups guardados:"));
    lay->addWidget(backups, 1);
    auto *row = new QHBoxLayout;
    row->addWidget(restBtn);
    row->addWidget(delBtn);
    row->addWidget(openBtn);
    lay->addLayout(row);
    lay->addWidget(status);

    auto reload = [&] {
        worlds->clear();
        const QStringList names = QDir(savesDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase);
        for (const QString &n : names) worlds->addItem(n);
        backups->clear();
        const QFileInfoList bs = QDir(backDir).entryInfoList({"*.tar.gz"}, QDir::Files, QDir::Name | QDir::Reversed);
        for (const QFileInfo &fi : bs) {
            auto *it = new QListWidgetItem(QString("%1   (%2 MB)").arg(fi.fileName()).arg(fi.size() / (1024 * 1024)));
            it->setData(Qt::UserRole, fi.absoluteFilePath());
            backups->addItem(it);
        }
        if (names.isEmpty()) status->setText("Este perfil todavía no tiene mundos (se crean al jugar).");
    };

    QObject::connect(mkBtn, &QPushButton::clicked, [&] {
        auto *it = worlds->currentItem();
        if (!it) { status->setText("Elegí un mundo de la lista."); return; }
        const QString world = it->text();
        QDir().mkpath(backDir);
        const QString out = backDir + "/" + world + "__" + QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss") + ".tar.gz";
        dlg.setEnabled(false);
        status->setText("Creando backup (puede tardar con mundos grandes)...");
        const bool ok = runTool("tar", {"-czf", out, "-C", savesDir, world});
        dlg.setEnabled(true);
        if (!ok) QFile::remove(out);
        reload();
        status->setText(ok ? "Backup creado: " + QFileInfo(out).fileName() : "Falló el backup (¿está instalado `tar`?).");
    });
    QObject::connect(restBtn, &QPushButton::clicked, [&] {
        auto *it = backups->currentItem();
        if (!it) { status->setText("Elegí un backup de la lista."); return; }
        const QString file = it->data(Qt::UserRole).toString();
        QString base = QFileInfo(file).fileName();
        base.chop(7);
        const int k = base.lastIndexOf("__");
        const QString world = k > 0 ? base.left(k) : base;
        if (QMessageBox::question(&dlg, "Restaurar backup",
                QString("¿Restaurar el mundo '%1'?\nSi ya existe, la versión actual se guarda aparte en la carpeta de backups.").arg(world))
            != QMessageBox::Yes)
            return;
        const QString ts = QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss");
        if (QDir(savesDir + "/" + world).exists()) {
            QDir().mkpath(backDir);
            QDir().rename(savesDir + "/" + world, backDir + "/" + world + ".antes-de-restaurar-" + ts);
        }
        QDir().mkpath(savesDir);
        dlg.setEnabled(false);
        status->setText("Restaurando...");
        const bool ok = runTool("tar", {"-xf", file, "-C", savesDir});
        dlg.setEnabled(true);
        reload();
        status->setText(ok ? "Mundo restaurado: " + world : "Falló la restauración.");
    });
    QObject::connect(delBtn, &QPushButton::clicked, [&] {
        auto *it = backups->currentItem();
        if (!it) { status->setText("Elegí un backup de la lista."); return; }
        const QString file = it->data(Qt::UserRole).toString();
        if (QMessageBox::question(&dlg, "Eliminar backup", "¿Borrar " + QFileInfo(file).fileName() + "?") != QMessageBox::Yes) return;
        QFile::remove(file);
        reload();
    });
    QObject::connect(openBtn, &QPushButton::clicked, [&] {
        QDir().mkpath(backDir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(backDir));
    });
    reload();
    dlg.exec();
}

static QByteArray readZipEntry(const QString &zip, const QString &entry) {
    QProcess pr;
#ifdef Q_OS_WIN
    pr.start("tar", {"-xOf", zip, entry});
#else
    const QString bundled = QCoreApplication::applicationDirPath() + "/unzip";
    pr.start(QFileInfo(bundled).isExecutable() ? bundled : QStringLiteral("unzip"), {"-p", zip, entry});
#endif
    if (!pr.waitForFinished(10000)) { pr.kill(); return {}; }
    return pr.exitCode() == 0 ? pr.readAllStandardOutput() : QByteArray();
}

static QStringList checkMods(const QString &modsDir) {
    struct M { QString file, id; QStringList provides; QJsonObject depends; };
    QList<M> mods;
    const QStringList jars = QDir(modsDir).entryList({"*.jar"}, QDir::Files, QDir::Name);
    for (const QString &f : jars) {
        const QJsonObject o = QJsonDocument::fromJson(readZipEntry(modsDir + "/" + f, "fabric.mod.json")).object();
        if (o["id"].toString().isEmpty()) continue;
        M m;
        m.file = f;
        m.id = o["id"].toString();
        for (const auto &p : o["provides"].toArray()) m.provides << p.toString();
        m.depends = o["depends"].toObject();
        mods.append(m);
    }
    QStringList problems;
    QSet<QString> ids;
    QMap<QString, QString> idFile;
    for (const M &m : mods) {
        if (idFile.contains(m.id))
            problems << QString("Mod duplicado: '%1' está en %2 y en %3.").arg(m.id, idFile[m.id], m.file);
        else
            idFile[m.id] = m.file;
        ids.insert(m.id);
        for (const QString &p : m.provides) ids.insert(p);
    }
    const bool hasFabricApi = ids.contains("fabric-api") || ids.contains("fabric");
    static const QSet<QString> builtin{"minecraft", "java", "fabricloader", "fabric-loader", "quilt_loader", "quilt_base"};
    for (const M &m : mods)
        for (auto it = m.depends.begin(); it != m.depends.end(); ++it) {
            const QString dep = it.key();
            if (builtin.contains(dep) || ids.contains(dep)) continue;
            if (dep.startsWith("fabric-") && hasFabricApi) continue;
            problems << QString("%1 necesita '%2'%3.").arg(m.file, dep, dep.startsWith("fabric") ? QString(" (instalá Fabric API)") : QString());
        }
    return problems;
}

static bool applyLowSpecOptions(const QString &instDir) {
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

static bool copyTree(const QString &src, const QString &dst) {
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

static void runInThread(const std::function<void()> &fn) {
    QThread *t = QThread::create(fn);
    QEventLoop loop;
    QObject::connect(t, &QThread::finished, &loop, &QEventLoop::quit);
    t->start();
    loop.exec();
    t->wait();
    delete t;
}

static QStringList autoBackupWorlds(const QString &instDir, int keep) {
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

struct ServerInfo {
    QString name, address, motd, version, error, access;
    bool ok = false;
    int online = 0, max = 0, ping = -1, protocol = 0;
};

static void writeVarInt(QByteArray &b, int v) {
    quint32 u = quint32(v);
    do {
        char c = char(u & 0x7F);
        u >>= 7;
        if (u) c = char(c | 0x80);
        b.append(c);
    } while (u);
}

static bool readVarInt(QTcpSocket &s, int &out, int timeoutMs) {
    quint32 r = 0;
    for (int i = 0, shift = 0; i < 5; ++i, shift += 7) {
        if (s.bytesAvailable() < 1 && !s.waitForReadyRead(timeoutMs)) return false;
        char c = 0;
        if (s.read(&c, 1) != 1) return false;
        r |= quint32(c & 0x7F) << shift;
        if (!(c & 0x80)) { out = int(r); return true; }
    }
    return false;
}

static bool readBytes(QTcpSocket &s, QByteArray &out, int n, int timeoutMs) {
    while (out.size() < n) {
        if (s.bytesAvailable() == 0 && !s.waitForReadyRead(timeoutMs)) return false;
        out.append(s.read(n - out.size()));
    }
    return true;
}

static QString flattenMotd(const QJsonValue &v) {
    if (v.isString()) return v.toString();
    const QJsonObject o = v.toObject();
    QString out = o["text"].toString();
    for (const auto &e : o["extra"].toArray()) out += flattenMotd(e);
    return out;
}

static void pingServer(ServerInfo &s) {
    QString host = s.address;
    quint16 port = 25565;
    const int c = host.lastIndexOf(':');
    if (c > 0 && host.mid(c + 1).toInt() > 0) { port = quint16(host.mid(c + 1).toInt()); host = host.left(c); }
    QTcpSocket sock;
    sock.connectToHost(host, port);
    if (!sock.waitForConnected(2500)) { s.error = "sin conexión"; return; }

    QByteArray hs;
    writeVarInt(hs, 0x00);
    writeVarInt(hs, -1);
    const QByteArray hb = host.toUtf8();
    writeVarInt(hs, hb.size());
    hs.append(hb);
    hs.append(char(port >> 8));
    hs.append(char(port & 0xFF));
    writeVarInt(hs, 1);
    QByteArray pkt;
    writeVarInt(pkt, hs.size());
    pkt.append(hs);
    sock.write(pkt);
    sock.write(QByteArray("\x01\x00", 2));
    sock.flush();

    int len = 0, id = 0, jlen = 0;
    if (!readVarInt(sock, len, 2500) || !readVarInt(sock, id, 2500) || id != 0 || !readVarInt(sock, jlen, 2500)
        || jlen <= 0 || jlen > (1 << 20)) { s.error = "respuesta inválida"; return; }
    QByteArray json;
    if (!readBytes(sock, json, jlen, 2500)) { s.error = "respuesta incompleta"; return; }
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    s.motd = flattenMotd(o["description"]);
    s.motd.remove(QRegularExpression(QString(QChar(0x00A7)) + "."));
    s.motd.replace('\n', ' ');
    s.motd = s.motd.simplified();
    s.online = o["players"].toObject()["online"].toInt();
    s.max = o["players"].toObject()["max"].toInt();
    s.version = o["version"].toObject()["name"].toString();
    s.protocol = o["version"].toObject()["protocol"].toInt();
    s.ok = true;

    QByteArray ping;
    ping.append(char(9));
    ping.append(char(1));
    const qint64 stamp = QDateTime::currentMSecsSinceEpoch();
    for (int i = 7; i >= 0; --i) ping.append(char((stamp >> (8 * i)) & 0xFF));
    QElapsedTimer tm;
    tm.start();
    sock.write(ping);
    sock.flush();
    int pl = 0, pid = 0;
    QByteArray pong;
    if (readVarInt(sock, pl, 2500) && readVarInt(sock, pid, 2500) && pid == 1 && readBytes(sock, pong, 8, 2500))
        s.ping = int(tm.elapsed());
}

static void probeAccess(ServerInfo &s) {
    if (!s.ok || s.protocol <= 0) { s.access = "actualizá la lista primero"; return; }
    QString host = s.address;
    quint16 port = 25565;
    const int c = host.lastIndexOf(':');
    if (c > 0 && host.mid(c + 1).toInt() > 0) { port = quint16(host.mid(c + 1).toInt()); host = host.left(c); }
    QTcpSocket sock;
    sock.connectToHost(host, port);
    if (!sock.waitForConnected(2500)) { s.access = "sin conexión"; return; }

    QByteArray hs;
    writeVarInt(hs, 0x00);
    writeVarInt(hs, s.protocol);
    const QByteArray hb = host.toUtf8();
    writeVarInt(hs, hb.size());
    hs.append(hb);
    hs.append(char(port >> 8));
    hs.append(char(port & 0xFF));
    writeVarInt(hs, 2);
    QByteArray pkt;
    writeVarInt(pkt, hs.size());
    pkt.append(hs);

    QByteArray ls;
    writeVarInt(ls, 0x00);
    const QByteArray name = QByteArrayLiteral("QtMC_Check");
    writeVarInt(ls, name.size());
    ls.append(name);
    if (s.protocol >= 764) ls.append(QByteArray(16, '\0'));
    else if (s.protocol == 760) ls.append(QByteArray(2, '\0'));
    else if (s.protocol >= 759 && s.protocol <= 763) ls.append(QByteArray(1, '\0'));
    QByteArray lp;
    writeVarInt(lp, ls.size());
    lp.append(ls);
    sock.write(pkt);
    sock.write(lp);
    sock.flush();

    int len = 0, id = 0;
    if (!readVarInt(sock, len, 3000) || !readVarInt(sock, id, 3000)) { s.access = "sin respuesta"; return; }
    if (id == 0x01) { s.access = "solo premium"; }
    else if (id == 0x02 || id == 0x03) { s.access = "acepta no premium"; }
    else if (id == 0x04) { s.access = "indeterminado (proxy/mod)"; }
    else if (id == 0x00) {
        int jl = 0;
        QByteArray js;
        QString why;
        if (readVarInt(sock, jl, 2000) && jl > 0 && jl < 65536 && readBytes(sock, js, jl, 2000))
            why = js.trimmed().startsWith('{') ? flattenMotd(QJsonDocument::fromJson(js).object()) : QString::fromUtf8(js).remove('"');
        why.remove(QRegularExpression(QString(QChar(0x00A7)) + "."));
        const QString low = why.toLower();
        if (low.contains("whitelist") || low.contains("white-list") || low.contains("lista blanca"))
            s.access = "no premium + whitelist (necesitás permiso)";
        else if (low.contains("outdated") || low.contains("incompatible") || low.contains("versi"))
            s.access = "versión incompatible";
        else
            s.access = "rechazó: " + why.simplified().left(50);
    } else {
        s.access = "indeterminado";
    }
    sock.disconnectFromHost();
}

static QString serversDialog(QWidget *parent, const QString &file) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Servidores");
    dlg.resize(940, 460);
    QString result;
    std::vector<ServerInfo> servers;
    {
        QFile f(file);
        if (f.open(QIODevice::ReadOnly))
            for (const auto &v : QJsonDocument::fromJson(f.readAll()).array()) {
                ServerInfo s;
                s.name = v.toObject()["name"].toString();
                s.address = v.toObject()["address"].toString();
                if (!s.address.isEmpty()) servers.push_back(s);
            }
    }
    auto save = [&] {
        QJsonArray a;
        for (const ServerInfo &s : servers) {
            QJsonObject o;
            o["name"] = s.name;
            o["address"] = s.address;
            a.append(o);
        }
        QDir().mkpath(QFileInfo(file).absolutePath());
        QFile f(file);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QJsonDocument(a).toJson());
    };

    auto *lay = new QVBoxLayout(&dlg);
    auto *table = new QTableWidget(0, 7);
    table->setHorizontalHeaderLabels(QStringList{"Nombre", "Dirección", "Jugadores", "Versión", "Ping", "Acceso", "MOTD"});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setStretchLastSection(true);
    auto *addBtn = new QPushButton("Agregar");
    auto *delBtn = new QPushButton("Quitar");
    auto *refBtn = new QPushButton("Actualizar");
    auto *useBtn = new QPushButton("Usar en el perfil");
    auto *probeBtn = new QPushButton("Probar acceso (¿no premium?)");
    auto *importBtn = new QPushButton("Importar lista...");
    auto *seedBtn = new QPushButton("Agregar mi lista");
    auto *row = new QHBoxLayout;
    row->addWidget(addBtn);
    row->addWidget(delBtn);
    row->addWidget(refBtn);
    row->addWidget(importBtn);
    row->addWidget(seedBtn);
    row->addWidget(probeBtn);
    row->addStretch(1);
    row->addWidget(useBtn);
    auto *status = new QLabel("Poné host o host:puerto. No resuelve registros SRV: si el servidor usa uno, escribí el puerto.");
    status->setWordWrap(true);
    lay->addWidget(table, 1);
    lay->addLayout(row);
    lay->addWidget(status);

    auto fillTable = [&] {
        table->setRowCount(int(servers.size()));
        for (int r = 0; r < int(servers.size()); ++r) {
            const ServerInfo &s = servers[r];
            auto put = [&](int col, const QString &text) { table->setItem(r, col, new QTableWidgetItem(text)); };
            put(0, s.name);
            put(1, s.address);
            put(2, s.ok ? QString("%1/%2").arg(s.online).arg(s.max) : QString("-"));
            put(3, s.ok ? s.version : QString("-"));
            put(4, s.ok && s.ping >= 0 ? QString::number(s.ping) + " ms" : (s.error.isEmpty() ? QString("-") : s.error));
            put(5, s.access.isEmpty() ? QString("-") : s.access);
            put(6, s.ok ? s.motd : QString());
        }
        table->resizeColumnsToContents();
        table->horizontalHeader()->setStretchLastSection(true);
    };
    auto refresh = [&] {
        if (servers.empty()) { fillTable(); return; }
        dlg.setEnabled(false);
        status->setText("Consultando servidores...");
        QList<QThread *> ths;
        for (ServerInfo &s : servers) {
            const QString prevAccess = s.access;
            s = ServerInfo{s.name, s.address};
            s.access = prevAccess;
            ServerInfo *p = &s;
            QThread *t = QThread::create([p] { pingServer(*p); });
            t->start();
            ths << t;
        }
        for (QThread *t : ths) { t->wait(); delete t; }
        dlg.setEnabled(true);
        fillTable();
        status->setText("Listo.");
    };

    QObject::connect(addBtn, &QPushButton::clicked, [&] {
        bool ok = false;
        const QString addr = QInputDialog::getText(&dlg, "Agregar servidor", "Dirección (host o host:puerto):", QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || addr.isEmpty()) return;
        QString name = QInputDialog::getText(&dlg, "Agregar servidor", "Nombre (opcional):", QLineEdit::Normal, addr, &ok).trimmed();
        if (!ok) return;
        ServerInfo s;
        s.name = name.isEmpty() ? addr : name;
        s.address = addr;
        servers.push_back(s);
        save();
        refresh();
    });
    QObject::connect(delBtn, &QPushButton::clicked, [&] {
        const int r = table->currentRow();
        if (r < 0 || r >= int(servers.size())) { status->setText("Elegí un servidor de la lista."); return; }
        servers.erase(servers.begin() + r);
        save();
        fillTable();
    });
    QObject::connect(seedBtn, &QPushButton::clicked, [&] {
        static const QStringList seed{
            "UniversoCraft,mc.universocraft.com", "LibreCraft,librecraft.com", "MineLatino,jugar.minelatino.net",
            "MineArg,MINEARG.NET", "SurviArg,survi.ar", "PikaNetwork,pika.host", "JartexNetwork,jartex.fun",
            "ComuGamers,mc.comugamers.com", "Minebox,mc.minebox.es", "ZoneCraft,play.zonecraft.es"};
        int added = 0;
        for (const QString &line : seed) {
            const int comma = line.indexOf(',');
            const QString nm = line.left(comma), addr = line.mid(comma + 1);
            bool dup = false;
            for (const ServerInfo &e : servers) if (e.address.compare(addr, Qt::CaseInsensitive) == 0) dup = true;
            if (dup) continue;
            ServerInfo ns;
            ns.name = nm;
            ns.address = addr;
            servers.push_back(ns);
            ++added;
        }
        save();
        status->setText(QString("Agregados: %1. Usá 'Probar acceso' para ver cuáles aceptan no premium.").arg(added));
        refresh();
    });
    QObject::connect(importBtn, &QPushButton::clicked, [&] {
        bool ok = false;
        const QString text = QInputDialog::getMultiLineText(&dlg, "Importar servidores",
                "Pegá una dirección por línea (o  nombre,dirección):", QString(), &ok);
        if (!ok) return;
        static const QRegularExpression addrRx("^[A-Za-z0-9._-]+(:\\d{1,5})?$");
        int added = 0;
        for (QString line : text.split('\n', Qt::SkipEmptyParts)) {
            line = line.trimmed();
            if (line.isEmpty() || line.startsWith('#')) continue;
            QString nm, addr = line;
            const int comma = line.indexOf(',');
            if (comma > 0) { nm = line.left(comma).trimmed(); addr = line.mid(comma + 1).trimmed(); }
            if (!addrRx.match(addr).hasMatch()) continue;
            bool dup = false;
            for (const ServerInfo &e : servers) if (e.address.compare(addr, Qt::CaseInsensitive) == 0) dup = true;
            if (dup) continue;
            ServerInfo ns;
            ns.name = nm.isEmpty() ? addr : nm;
            ns.address = addr;
            servers.push_back(ns);
            ++added;
        }
        save();
        status->setText(QString("Agregados: %1.").arg(added));
        refresh();
    });
    QObject::connect(probeBtn, &QPushButton::clicked, [&] {
        const int r = table->currentRow();
        if (r < 0 || r >= int(servers.size())) { status->setText("Elegí un servidor de la lista."); return; }
        dlg.setEnabled(false);
        status->setText("Probando el acceso a " + servers[r].address + "...");
        runInThread([&] { probeAccess(servers[r]); });
        dlg.setEnabled(true);
        fillTable();
        table->selectRow(r);
        status->setText("Resultado: " + servers[r].access + ". (Probar acceso intenta un inicio de sesión sin completarlo.)");
    });
    QObject::connect(refBtn, &QPushButton::clicked, refresh);
    QObject::connect(useBtn, &QPushButton::clicked, [&] {
        const int r = table->currentRow();
        if (r < 0 || r >= int(servers.size())) { status->setText("Elegí un servidor de la lista."); return; }
        result = servers[r].address;
        dlg.accept();
    });

    fillTable();
    QTimer::singleShot(0, &dlg, refresh);
    dlg.exec();
    return result;
}

struct ExportOpts { bool config = true, unknown = true, skins = false, servers = false, saves = false; };

static QString hashFileAlg(const QString &p, QCryptographicHash::Algorithm a) {
    QFile f(p);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash h(a);
    h.addData(&f);
    return QString::fromLatin1(h.result().toHex());
}

static bool exportMrpack(const QString &root, const QString &inst, const QString &name, const QString &mc, int loader,
                         const QString &outPath, const ExportOpts &opt, QStringList &report) {
    struct Cand { QString rel, abs, sha1, sha512; };
    QList<Cand> cands;
    auto collect = [&](const QString &sub, const QString &ext) {
        const QStringList names = QDir(inst + "/" + sub).entryList({"*" + ext}, QDir::Files, QDir::Name);
        for (const QString &fn : names) cands.append({sub + "/" + fn, inst + "/" + sub + "/" + fn, QString(), QString()});
    };
    collect("mods", ".jar");
    collect("resourcepacks", ".zip");
    collect("shaderpacks", ".zip");

    QJsonArray hashes;
    for (Cand &c : cands) {
        c.sha1 = hashFileAlg(c.abs, QCryptographicHash::Sha1);
        c.sha512 = hashFileAlg(c.abs, QCryptographicHash::Sha512);
        hashes.append(c.sha1);
    }
    QJsonObject known;
    if (!cands.isEmpty()) {
        Http http;
        QJsonObject body;
        body["hashes"] = hashes;
        body["algorithm"] = "sha1";
        QByteArray resp;
        if (http.post("https://api.modrinth.com/v2/version_files", QJsonDocument(body).toJson(QJsonDocument::Compact), resp))
            known = QJsonDocument::fromJson(resp).object();
        else
            report << "No pude consultar Modrinth: todo lo que no se pueda enlazar irá dentro del archivo.";
    }

    QJsonArray files;
    QList<Cand> embedded;
    int linked = 0;
    for (const Cand &c : cands) {
        const QJsonObject ver = known.value(c.sha1).toObject();
        QJsonObject match;
        for (const auto &fv : ver["files"].toArray()) {
            const QJsonObject fo = fv.toObject();
            if (fo["hashes"].toObject()["sha1"].toString() == c.sha1) match = fo;
        }
        const QString url = match["url"].toString();
        if (!match.isEmpty() && url.startsWith("https://cdn.modrinth.com/")) {
            QJsonObject h;
            h["sha1"] = c.sha1;
            h["sha512"] = c.sha512;
            QJsonObject env;
            env["client"] = "required";
            env["server"] = "optional";
            QJsonArray urls;
            urls.append(url);
            QJsonObject fo;
            fo["path"] = c.rel;
            fo["hashes"] = h;
            fo["env"] = env;
            fo["downloads"] = urls;
            fo["fileSize"] = double(QFileInfo(c.abs).size());
            files.append(fo);
            ++linked;
        } else {
            embedded.append(c);
        }
    }

    QJsonObject deps;
    deps["minecraft"] = mc;
    if (loader >= 1) {
        QString lv;
        QFile pf(root + "/versions/" + mc + (loader == 2 ? "/quilt-profile.json" : "/fabric-profile.json"));
        if (pf.open(QIODevice::ReadOnly)) {
            const QString id = QJsonDocument::fromJson(pf.readAll()).object()["id"].toString();
            const QString pre = loader == 2 ? QStringLiteral("quilt-loader-") : QStringLiteral("fabric-loader-");
            if (id.startsWith(pre) && id.endsWith("-" + mc)) lv = id.mid(pre.size(), id.size() - pre.size() - mc.size() - 1);
        }
        if (lv.isEmpty()) {
            report << "ERROR: no pude saber la versión del loader. Abrí el perfil con Jugar al menos una vez y probá de nuevo.";
            return false;
        }
        const QString key = loader == 2 ? QStringLiteral("quilt-loader") : QStringLiteral("fabric-loader");
        deps[key] = lv;
    }
    QJsonObject idx;
    idx["formatVersion"] = 1;
    idx["game"] = "minecraft";
    idx["versionId"] = "1.0.0";
    idx["name"] = name;
    idx["summary"] = "Exportado con QtMC Launcher";
    idx["files"] = files;
    idx["dependencies"] = deps;

    ZipWriter zip;
    if (!zip.open(outPath)) { report << "ERROR: no se pudo crear el archivo de salida."; return false; }
    bool ok = zip.addData("modrinth.index.json", QJsonDocument(idx).toJson(QJsonDocument::Indented));
    int embeddedCount = 0;
    if (opt.unknown) {
        for (const Cand &c : embedded) {
            ok &= zip.addFile("overrides/" + c.rel, c.abs);
            ++embeddedCount;
            report << "Va dentro del archivo (no está en Modrinth): " + c.rel;
        }
    } else if (!embedded.isEmpty()) {
        report << QString("%1 archivos no están en Modrinth y NO se incluyeron.").arg(embedded.size());
    }
    if (opt.config) {
        if (QDir(inst + "/config").exists()) ok &= zip.addTree("overrides/config", inst + "/config");
        if (QFile::exists(inst + "/options.txt")) ok &= zip.addFile("overrides/options.txt", inst + "/options.txt");
        const QStringList txts = QDir(inst + "/shaderpacks").entryList({"*.txt"}, QDir::Files);
        for (const QString &t : txts) ok &= zip.addFile("overrides/shaderpacks/" + t, inst + "/shaderpacks/" + t);
    }
    if (opt.unknown) {
        for (const QString &sub : QStringList{"resourcepacks", "shaderpacks"}) {
            const QStringList dirs = QDir(inst + "/" + sub).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            for (const QString &d : dirs) ok &= zip.addTree("overrides/" + sub + "/" + d, inst + "/" + sub + "/" + d);
        }
    }
    if (opt.skins && QDir(inst + "/CustomSkinLoader").exists()) ok &= zip.addTree("overrides/CustomSkinLoader", inst + "/CustomSkinLoader");
    if (opt.servers && QFile::exists(inst + "/servers.dat")) ok &= zip.addFile("overrides/servers.dat", inst + "/servers.dat");
    if (opt.saves && QDir(inst + "/saves").exists()) ok &= zip.addTree("overrides/saves", inst + "/saves");
    ok &= zip.finish();
    if (!ok) {
        QFile::remove(outPath);
        report << "ERROR: falló al escribir el archivo (el límite es 4 GB y 65000 archivos).";
        return false;
    }
    report << QString("Exportado: %1 enlazados a Modrinth, %2 dentro del archivo -> %3 (%4 MB)")
                  .arg(linked).arg(embeddedCount).arg(QFileInfo(outPath).fileName()).arg(QFileInfo(outPath).size() / (1024 * 1024));
    return true;
}

static void modsManagerDialog(QWidget *parent, const QString &modsDir, const QString &version, int loader) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Mods instalados");
    dlg.resize(580, 480);
    auto *lay = new QVBoxLayout(&dlg);
    auto *info = new QLabel("Tildado = activo. Destildá un mod para desactivarlo sin borrarlo (se renombra a .jar.disabled).");
    info->setWordWrap(true);
    auto *list = new QListWidget;
    auto *btns = new QHBoxLayout;
    auto *refreshBtn = new QPushButton("Actualizar");
    auto *openBtn = new QPushButton("Abrir carpeta");
    auto *delBtn = new QPushButton("Eliminar seleccionado");
    auto *updBtn = new QPushButton("Buscar actualizaciones");
    btns->addWidget(refreshBtn);
    btns->addWidget(openBtn);
    btns->addWidget(updBtn);
    btns->addStretch(1);
    btns->addWidget(delBtn);
    auto *status = new QLabel;
    status->setWordWrap(true);
    lay->addWidget(info);
    lay->addWidget(list, 1);
    lay->addLayout(btns);
    lay->addWidget(status);

    auto reload = [&] {
        QSignalBlocker blk(list);
        list->clear();
        const QFileInfoList files = QDir(modsDir).entryInfoList({"*.jar", "*.jar.disabled"}, QDir::Files, QDir::Name | QDir::IgnoreCase);
        for (const QFileInfo &fi : files) {
            const bool off = fi.fileName().endsWith(".disabled");
            auto *it = new QListWidgetItem(QString("%1   (%2 KB)").arg(fi.fileName()).arg(fi.size() / 1024));
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(off ? Qt::Unchecked : Qt::Checked);
            it->setData(Qt::UserRole, fi.absoluteFilePath());
            list->addItem(it);
        }
        status->setText(QString("%1 mods en %2").arg(list->count()).arg(modsDir));
    };

    QObject::connect(list, &QListWidget::itemChanged, [&](QListWidgetItem *it) {
        const QString path = it->data(Qt::UserRole).toString();
        const bool wantOn = it->checkState() == Qt::Checked;
        const bool isOff = path.endsWith(".disabled");
        if (wantOn != isOff) return;
        const QString np = wantOn ? path.left(path.size() - 9) : path + ".disabled";
        QSignalBlocker blk(list);
        if (QFile::rename(path, np)) {
            it->setData(Qt::UserRole, np);
            it->setText(QString("%1   (%2 KB)").arg(QFileInfo(np).fileName()).arg(QFileInfo(np).size() / 1024));
            status->setText(wantOn ? "Activado: " + QFileInfo(np).fileName() : "Desactivado: " + QFileInfo(path).fileName());
        } else {
            it->setCheckState(wantOn ? Qt::Unchecked : Qt::Checked);
            status->setText("No se pudo renombrar " + QFileInfo(path).fileName());
        }
    });
    QObject::connect(updBtn, &QPushButton::clicked, [&] {
        if (loader == 0 || version.isEmpty()) { status->setText("Las actualizaciones necesitan un perfil con Fabric o Quilt."); return; }
        const QStringList jars = QDir(modsDir).entryList({"*.jar"}, QDir::Files);
        if (jars.isEmpty()) { status->setText("No hay mods activos para revisar."); return; }
        dlg.setEnabled(false);
        status->setText("Consultando Modrinth...");
        QJsonArray hashes;
        QMap<QString, QString> fileOf;
        for (const QString &j : jars) {
            const QString h = sha1File(modsDir + "/" + j);
            if (h.isEmpty()) continue;
            hashes.append(h);
            fileOf[h] = j;
        }
        QJsonObject body;
        body["hashes"] = hashes;
        body["algorithm"] = "sha1";
        body["loaders"] = QJsonArray::fromStringList(loader == 2 ? QStringList{"quilt", "fabric"} : QStringList{"fabric"});
        body["game_versions"] = QJsonArray::fromStringList(QStringList{version});
        Http http;
        QByteArray resp;
        const bool ok = http.post("https://api.modrinth.com/v2/version_files/update", QJsonDocument(body).toJson(QJsonDocument::Compact), resp);
        dlg.setEnabled(true);
        if (!ok) { status->setText("Error de red al consultar Modrinth."); return; }
        struct Upd { QString oldFile, newName, url, sha1; };
        QList<Upd> upds;
        const QJsonObject res = QJsonDocument::fromJson(resp).object();
        for (auto it = res.begin(); it != res.end(); ++it) {
            const QJsonObject ver = it.value().toObject();
            QJsonObject file;
            for (const auto &fv : ver["files"].toArray()) {
                const QJsonObject fo = fv.toObject();
                if (file.isEmpty() || fo["primary"].toBool()) file = fo;
            }
            const QString newSha = file["hashes"].toObject()["sha1"].toString();
            if (newSha.isEmpty() || newSha == it.key()) continue;
            upds.append({fileOf.value(it.key()), QFileInfo(file["filename"].toString()).fileName(), file["url"].toString(), newSha});
        }
        if (upds.isEmpty()) { status->setText(QString("Todo al día (%1 mods reconocidos en Modrinth).").arg(res.size())); return; }
        QStringList lines;
        for (const Upd &u : upds) lines << u.oldFile + "  ->  " + u.newName;
        if (QMessageBox::question(&dlg, "Actualizaciones disponibles",
                QString("Hay %1 actualizaciones:\n\n%2\n\nLos archivos viejos se mueven a la carpeta mods_old. ¿Aplicar?")
                    .arg(upds.size()).arg(lines.join("\n"))) != QMessageBox::Yes) {
            status->setText(QString("%1 actualizaciones disponibles (sin aplicar).").arg(upds.size()));
            return;
        }
        dlg.setEnabled(false);
        const QString oldDir = QFileInfo(modsDir).absolutePath() + "/mods_old";
        int done = 0, failed = 0;
        for (const Upd &u : upds) {
            status->setText("Descargando " + u.newName + "...");
            QByteArray data;
            const bool good = u.url.startsWith("https://cdn.modrinth.com/") && http.get(u.url, data)
                              && QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex()) == u.sha1;
            QFile out(modsDir + "/" + u.newName);
            if (good && out.open(QIODevice::WriteOnly)) {
                out.write(data);
                out.close();
                QDir().mkpath(oldDir);
                QFile::remove(oldDir + "/" + u.oldFile);
                QFile::rename(modsDir + "/" + u.oldFile, oldDir + "/" + u.oldFile);
                ++done;
            } else {
                ++failed;
            }
        }
        dlg.setEnabled(true);
        reload();
        status->setText(QString("Actualizados: %1. Fallaron: %2. Los .jar viejos están en mods_old.").arg(done).arg(failed));
    });
    QObject::connect(refreshBtn, &QPushButton::clicked, reload);
    QObject::connect(openBtn, &QPushButton::clicked, [&] {
        QDir().mkpath(modsDir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(modsDir));
    });
    QObject::connect(delBtn, &QPushButton::clicked, [&] {
        auto *it = list->currentItem();
        if (!it) { status->setText("Elegí un mod de la lista."); return; }
        const QString path = it->data(Qt::UserRole).toString();
        if (QMessageBox::question(&dlg, "Eliminar mod", "¿Borrar " + QFileInfo(path).fileName() + " del disco?") != QMessageBox::Yes)
            return;
        QFile::remove(path);
        reload();
    });
    reload();
    dlg.exec();
}

struct Profile {
    QString name, user = "Player", version, java = "java", extra, dir;
    int ramMb = 2048, preset = 0, loader = 0;
    bool autoJava = true;
    int width = 0, height = 0;
    bool fullscreen = false;
    QString server;
    QString wrapper, envVars, customJar;

    QJsonObject toJson() const {
        QJsonObject o;
        o["name"] = name;       o["user"] = user;       o["version"] = version;
        o["java"] = java;       o["extra"] = extra;     o["dir"] = dir;
        o["ramMb"] = ramMb;     o["preset"] = preset;   o["loader"] = loader;
        o["autoJava"] = autoJava;
        o["width"] = width;     o["height"] = height;   o["fullscreen"] = fullscreen;
        o["server"] = server;
        o["wrapper"] = wrapper; o["envVars"] = envVars; o["customJar"] = customJar;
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
        return p;
    }
};

static QString slugify(const QString &s) {
    QString r = s.toLower();
    r.replace(QRegularExpression("[^a-z0-9]+"), "-");
    r.remove(QRegularExpression("^-+|-+$"));
    return r.isEmpty() ? QStringLiteral("perfil") : r;
}

struct Store {
    QString root;
    QList<Profile> list;
    int current = 0;

    QString file() const { return root + "/profiles.json"; }
    QString dirOf(const Profile &p) const { return root + "/" + p.dir; }

    void save() const {
        QJsonArray a;
        for (const Profile &p : list) a.append(p.toJson());
        QJsonObject o;
        o["profiles"] = a;
        o["current"] = current;
        QFile f(file());
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QJsonDocument(o).toJson());
    }

    void load(QSettings &cfg) {
        QFile f(file());
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
            for (const auto &v : o["profiles"].toArray()) list << Profile::fromJson(v.toObject());
            current = o["current"].toInt(0);
        }
        if (list.isEmpty()) {
            Profile p;
            p.name = "Default";
            p.user = cfg.value("user", "Player").toString();
            p.version = cfg.value("version").toString();
            p.java = cfg.value("java", "java").toString();
            p.extra = cfg.value("extra").toString();
            p.ramMb = cfg.value("ram", 2048).toInt();
            p.preset = cfg.value("preset", 0).toInt();
            p.loader = cfg.value("loader", 0).toInt();
            p.autoJava = cfg.value("autojava", true).toBool();
            p.dir = (p.loader == 1 && !p.version.isEmpty()) ? "fabric-" + p.version : QStringLiteral("game");
            list << p;
            current = 0;
            save();
        }
        current = qBound(0, current, int(list.size()) - 1);
    }

    QString uniqueDir(const QString &name) const {
        const QString base = "instances/" + slugify(name);
        QString d = base;
        for (int i = 2;; ++i) {
            bool used = false;
            for (const Profile &p : list) if (p.dir == d) used = true;
            if (!used && !QDir(root + "/" + d).exists()) return d;
            d = base + "-" + QString::number(i);
        }
    }

    bool nameTaken(const QString &n, int skip = -1) const {
        for (int i = 0; i < list.size(); ++i)
            if (i != skip && list[i].name.compare(n, Qt::CaseInsensitive) == 0) return true;
        return false;
    }
};

static QString modernStyle(bool dark) {
    const QString BG = dark ? "#16181d" : "#f3f4f7";
    const QString SIDE = dark ? "#1d2027" : "#ffffff";
    const QString SURFACE = dark ? "#22252d" : "#ffffff";
    const QString BORDER = dark ? "#2f333d" : "#dcdfe5";
    const QString TEXT = dark ? "#e8eaed" : "#1c1f26";
    const QString MUTED = dark ? "#8b93a1" : "#6b7280";
    const QString HOVER = dark ? "#2c303a" : "#eceef2";
    QString s = QString::fromUtf8(R"QSS(
QWidget { color: @TEXT@; font-size: 10pt; }
QWidget#root, QDialog { background: @BG@; }
QWidget#sidebar { background: @SIDE@; border-right: 1px solid @BORDER@; }
QLabel#brand { font-size: 24pt; font-weight: 800; color: @ACCENT@; }
QLabel#muted { color: @MUTED@; }
QLabel#section { color: @MUTED@; font-size: 8pt; font-weight: 700; margin-top: 8px; }
QLineEdit, QComboBox, QSpinBox, QPlainTextEdit, QListWidget, QTableWidget {
    background: @SURFACE@; border: 1px solid @BORDER@; border-radius: 8px; padding: 6px 8px;
    selection-background-color: @ACCENT@; selection-color: #ffffff;
}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QPlainTextEdit:focus { border: 1px solid @ACCENT@; }
QComboBox::drop-down { border: none; width: 24px; }
QComboBox QAbstractItemView { background: @SURFACE@; border: 1px solid @BORDER@; selection-background-color: @ACCENT@; outline: 0; }
QPushButton { background: @SURFACE@; border: 1px solid @BORDER@; border-radius: 8px; padding: 8px 14px; }
QPushButton:hover { background: @HOVER@; border-color: @MUTED@; }
QPushButton:pressed { background: @BORDER@; }
QPushButton:disabled { color: @MUTED@; background: @BG@; }
QPushButton[small="true"] { padding: 5px 8px; font-size: 9pt; }
QPushButton#card { text-align: left; padding: 14px 16px; border-radius: 10px; }
QPushButton#card:hover { border-color: @ACCENT@; }
QPushButton#play { background: @ACCENT@; color: #ffffff; border: none; border-radius: 10px; font-size: 15pt; font-weight: 800; }
QPushButton#play:hover { background: @ACCENTH@; }
QPushButton#play:pressed { background: @ACCENTP@; }
QPushButton#play:disabled { background: @BORDER@; color: @MUTED@; }
QPushButton#play[running="true"] { background: #e5484d; }
QPushButton#play[running="true"]:hover { background: #ee5a5f; }
QCheckBox { spacing: 8px; }
QCheckBox::indicator { width: 16px; height: 16px; border-radius: 4px; border: 1px solid @MUTED@; background: @SURFACE@; }
QCheckBox::indicator:checked { background: @ACCENT@; border-color: @ACCENT@; }
QGroupBox { border: 1px solid @BORDER@; border-radius: 10px; margin-top: 14px; padding: 16px 12px 10px 12px; background: @SURFACE@; font-weight: 600; }
QGroupBox::title { subcontrol-origin: margin; left: 14px; padding: 0 6px; color: @MUTED@; background: @BG@; }
QTabWidget::pane { border: none; }
QTabBar::tab { background: transparent; color: @MUTED@; padding: 10px 16px; margin-right: 4px; border-bottom: 2px solid transparent; font-weight: 600; }
QTabBar::tab:selected { color: @TEXT@; border-bottom: 2px solid @ACCENT@; }
QTabBar::tab:hover { color: @TEXT@; }
QProgressBar { background: @BORDER@; border: none; border-radius: 3px; }
QProgressBar::chunk { background: @ACCENT@; border-radius: 3px; }
QSlider::groove:horizontal { height: 6px; background: @BORDER@; border-radius: 3px; }
QSlider::sub-page:horizontal { background: @ACCENT@; border-radius: 3px; }
QSlider::handle:horizontal { background: #ffffff; border: 2px solid @ACCENT@; width: 14px; height: 14px; margin: -6px 0; border-radius: 9px; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: @BORDER@; border-radius: 5px; min-height: 28px; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }
QScrollBar::handle:horizontal { background: @BORDER@; border-radius: 5px; min-width: 28px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QPlainTextEdit#log { font-family: monospace; font-size: 9pt; }
QHeaderView::section { background: @SURFACE@; border: none; border-bottom: 1px solid @BORDER@; padding: 6px; color: @MUTED@; }
QToolTip { background: @SURFACE@; color: @TEXT@; border: 1px solid @BORDER@; padding: 4px; }
)QSS");
    s.replace("@ACCENTH@", "#4ccb5e");
    s.replace("@ACCENTP@", "#35a047");
    s.replace("@ACCENT@", "#3fb950");
    s.replace("@SURFACE@", SURFACE);
    s.replace("@BORDER@", BORDER);
    s.replace("@SIDE@", SIDE);
    s.replace("@TEXT@", TEXT);
    s.replace("@MUTED@", MUTED);
    s.replace("@HOVER@", HOVER);
    s.replace("@BG@", BG);
    return s;
}

static QIcon makeAppIcon() {
    QPixmap pm(128, 128);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            const int n = ((x * 73856093) ^ (y * 19349663)) % 5;
            QColor c = y < 2 ? QColor(70 + n * 6, 160 + n * 7, 60 + n * 4) : QColor(132 + n * 5, 96 + n * 4, 66 + n * 3);
            if (y == 2 && (x * 3 + n) % 4 == 0) c = QColor(70 + n * 6, 160 + n * 7, 60 + n * 4);
            p.fillRect(x * 16, y * 16, 16, 16, c);
        }
    }
    p.setPen(QColor(40, 30, 20));
    p.drawRect(0, 0, 127, 127);
    p.end();
    return QIcon(pm);
}

struct WidgetGroup {
    QList<QWidget *> ws;
    void setEnabled(bool v) { for (QWidget *w : ws) w->setEnabled(v); }
};

static void applyTheme(bool dark) {
    qApp->setStyle(QStyleFactory::create("Fusion"));
    QPalette p;
    if (dark) {
        p.setColor(QPalette::Window, QColor(22, 24, 29));
        p.setColor(QPalette::WindowText, QColor(232, 234, 237));
        p.setColor(QPalette::Base, QColor(34, 37, 45));
        p.setColor(QPalette::AlternateBase, QColor(29, 32, 39));
        p.setColor(QPalette::ToolTipBase, QColor(34, 37, 45));
        p.setColor(QPalette::ToolTipText, QColor(232, 234, 237));
        p.setColor(QPalette::Text, QColor(232, 234, 237));
        p.setColor(QPalette::Button, QColor(34, 37, 45));
        p.setColor(QPalette::ButtonText, QColor(232, 234, 237));
        p.setColor(QPalette::BrightText, Qt::red);
        p.setColor(QPalette::Link, QColor(80, 160, 255));
        p.setColor(QPalette::Highlight, QColor(63, 185, 80));
        p.setColor(QPalette::HighlightedText, Qt::white);
        p.setColor(QPalette::PlaceholderText, QColor(120, 127, 140));
        p.setColor(QPalette::Disabled, QPalette::Text, QColor(120, 127, 140));
        p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(120, 127, 140));
        p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(120, 127, 140));
    } else {
        p = qApp->style()->standardPalette();
    }
    qApp->setPalette(p);
    qApp->setStyleSheet(modernStyle(dark));
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QSettings cfg("qtmclauncher", "qtmclauncher");
    applyTheme(cfg.value("dark", true).toBool());

    Worker worker;
    worker.root = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/qtmclauncher";
    QDir().mkpath(worker.root);
    Store store;
    store.root = worker.root;
    store.load(cfg);

    QWidget w;
    w.setWindowTitle("QtMC Launcher");
    w.resize(1060, 700);
    w.setMinimumSize(940, 620);
    app.setWindowIcon(makeAppIcon());

    auto *profCombo = new QComboBox;
    auto *newBtn = new QPushButton("Nuevo");
    auto *renBtn = new QPushButton("Renombrar");
    auto *cloneBtn = new QPushButton("Clonar");
    auto *delBtn = new QPushButton("Eliminar");
    auto *user = new QLineEdit;
    user->setMaxLength(16);
    auto *ver = new QComboBox;
    auto *snap = new QCheckBox("Mostrar snapshots / betas / alphas");
    auto *loader = new QComboBox;
    loader->addItems({"Vanilla", "Fabric", "Quilt"});
    auto *ram = new QSlider(Qt::Horizontal);
    const int maxRam = std::max(1024, totalRamMb());
    ram->setRange(512, maxRam);
    ram->setSingleStep(256);
    auto *ramLbl = new QLabel;
    auto updRam = [=] { ramLbl->setText(QString("%1 MB (%2 GB)").arg(ram->value()).arg(ram->value() / 1024.0, 0, 'f', 1)); };
    QObject::connect(ram, &QSlider::valueChanged, updRam);
    auto *autoJava = new QCheckBox("Java automático según la versión (descarga Temurin si falta)");
    auto *java = new QLineEdit;
    auto *preset = new QComboBox;
    preset->addItems({"Ninguno (por defecto de Java)",
                      "Equilibrado (G1GC, menos tirones)",
                      "Aikar (G1GC afinado, para 4 GB o más)",
                      "CPU modesto / Legacy (SerialGC)"});
    auto *extra = new QLineEdit;
    extra->setPlaceholderText("ej: -XX:+UseZGC -Dsun.java2d.opengl=true");
    auto *customJarEdit = new QLineEdit;
    customJarEdit->setPlaceholderText("vacío = usar client.jar oficial de la versión");
    auto *customJarBrowseBtn = new QPushButton("Elegir...");
    auto *customJarClearBtn = new QPushButton("Limpiar");
    customJarBrowseBtn->setProperty("small", true);
    customJarClearBtn->setProperty("small", true);
    auto *resW = new QSpinBox;
    auto *resH = new QSpinBox;
    for (QSpinBox *sb : {resW, resH}) { sb->setRange(0, 7680); sb->setSpecialValueText("auto"); }
    auto *fullChk = new QCheckBox("Pantalla completa");
    auto *serverEdit = new QLineEdit;
    serverEdit->setPlaceholderText("ej: mc.ejemplo.com:25565 (vacío = menú principal)");
    auto *wrapperEdit = new QLineEdit;
    wrapperEdit->setPlaceholderText("ej: gamemoderun   o   mangohud --dlsym");
    auto *envEdit = new QLineEdit;
    envEdit->setPlaceholderText("ej: DRI_PRIME=1 __GL_THREADED_OPTIMIZATIONS=1");
    auto *manageBtn = new QPushButton("Gestionar mods");
    auto *worldsBtn = new QPushButton("Mundos y backups");
    auto *logsBtn = new QPushButton("Abrir carpeta de logs");
    auto *modpackBtn = new QPushButton("Modpacks (.mrpack)");
    auto *perfBtn = new QPushButton("Pack de rendimiento (Fabric)");
    auto *skinsBtn = new QPushButton("Skins");
    auto *shadersBtn = new QPushButton("Shaders");
    auto *lowBtn = new QPushButton("Ajustes para PC modesta");
    auto *serversBtn = new QPushButton("Servidores");
    auto *exportBtn = new QPushButton("Exportar .mrpack");
    auto *modsBtn = new QPushButton("Abrir carpeta de mods");
    auto *jarmodsBtn = new QPushButton("Jar mods (Legacy)");
    auto *modrinthBtn = new QPushButton("Buscar en Modrinth");
    auto *play = new QPushButton("Jugar");
    play->setMinimumHeight(40);
    auto *bar = new QProgressBar;
    auto *logBox = new QPlainTextEdit;
    logBox->setReadOnly(true);
    auto *chkMods = new QCheckBox("Revisar mods antes de jugar (avisa de duplicados y dependencias faltantes)");
    chkMods->setChecked(cfg.value("checkmods", true).toBool());
    auto *chkBackup = new QCheckBox("Backup automático de mundos al jugar (guarda los últimos 5 de cada mundo)");
    chkBackup->setChecked(cfg.value("autobackup", false).toBool());
    auto *darkChk = new QCheckBox("Tema oscuro");
    darkChk->setChecked(cfg.value("dark", true).toBool());

    w.setObjectName("root");
    w.setAttribute(Qt::WA_StyledBackground, true);
    play->setObjectName("play");
    play->setMinimumHeight(52);
    play->setCursor(Qt::PointingHandCursor);
    bar->setTextVisible(false);
    bar->setFixedHeight(6);
    logBox->setObjectName("log");
    snap->setText("Mostrar snapshots y betas");
    autoJava->setText("Java automático (descarga Temurin si falta)");
    chkMods->setText("Revisar mods antes de jugar");
    chkMods->setToolTip("Avisa de mods duplicados y dependencias que faltan (Fabric/Quilt)");
    chkBackup->setText("Backup automático de mundos al jugar");
    chkBackup->setToolTip("Guarda los últimos 5 backups de cada mundo que cambió");
    auto section = [](const QString &t) {
        auto *l = new QLabel(t);
        l->setObjectName("section");
        return l;
    };
    for (QPushButton *b : {newBtn, cloneBtn, renBtn, delBtn}) b->setProperty("small", true);
    auto card = [](QPushButton *b, const QString &text) {
        b->setObjectName("card");
        b->setText(text);
        b->setMinimumHeight(60);
        b->setCursor(Qt::PointingHandCursor);
    };
    card(modrinthBtn, "Buscar en Modrinth\nMods, shaders y resource packs");
    card(manageBtn, "Gestionar mods\nActivar, desactivar y actualizar");
    card(perfBtn, "Pack de rendimiento\nSodium, Lithium y más (Fabric)");
    card(modsBtn, "Carpeta de mods\nAbrir en el explorador");
    card(jarmodsBtn, "Jar mods (Legacy)\nAbrir carpeta jarmods/ (<= 1.5.2)");
    card(skinsBtn, "Skins\nSkin y capa en modo offline");
    card(shadersBtn, "Shaders\nIris y packs de shaders");
    card(modpackBtn, "Modpacks\nImportar .mrpack o buscar en Modrinth");
    card(exportBtn, "Exportar perfil\nComo modpack .mrpack");
    card(worldsBtn, "Mundos y backups\nCopias de seguridad de tus mundos");
    card(serversBtn, "Servidores\nPing, jugadores y acceso");
    card(logsBtn, "Carpeta de logs\nRegistro de cada partida");

    WidgetGroup formBoxGroup;
    auto *formBox = &formBoxGroup;

    auto *side = new QWidget;
    side->setObjectName("sidebar");
    side->setAttribute(Qt::WA_StyledBackground, true);
    side->setFixedWidth(270);
    auto *sl = new QVBoxLayout(side);
    sl->setContentsMargins(20, 20, 20, 20);
    sl->setSpacing(6);
    auto *brand = new QLabel("QtMC");
    brand->setObjectName("brand");
    auto *tagline = new QLabel("Launcher de Minecraft");
    tagline->setObjectName("muted");
    sl->addWidget(brand);
    sl->addWidget(tagline);
    sl->addSpacing(12);
    auto *sideCfg = new QWidget;
    auto *cl = new QVBoxLayout(sideCfg);
    cl->setContentsMargins(0, 0, 0, 0);
    cl->setSpacing(6);
    cl->addWidget(section("PERFIL"));
    cl->addWidget(profCombo);
    auto *profBtns = new QGridLayout;
    profBtns->setSpacing(6);
    profBtns->addWidget(newBtn, 0, 0);
    profBtns->addWidget(cloneBtn, 0, 1);
    profBtns->addWidget(renBtn, 1, 0);
    profBtns->addWidget(delBtn, 1, 1);
    cl->addLayout(profBtns);
    cl->addWidget(section("JUGADOR (OFFLINE)"));
    cl->addWidget(user);
    cl->addWidget(section("VERSIÓN"));
    cl->addWidget(ver);
    cl->addWidget(snap);
    cl->addWidget(section("LOADER"));
    cl->addWidget(loader);
    formBoxGroup.ws << sideCfg;
    sl->addWidget(sideCfg);
    sl->addStretch(1);
    sl->addWidget(darkChk);
    sl->addSpacing(4);
    sl->addWidget(bar);
    sl->addSpacing(6);
    sl->addWidget(play);

    auto *tabs = new QTabWidget;
    tabs->setDocumentMode(true);
    auto newPage = [&](const QString &title) -> QVBoxLayout * {
        auto *page = new QWidget;
        auto *l = new QVBoxLayout(page);
        l->setContentsMargins(4, 14, 4, 4);
        l->setSpacing(14);
        formBoxGroup.ws << page;
        tabs->addTab(page, title);
        return l;
    };

    auto *pgGame = newPage("Juego");
    auto *gScreen = new QGroupBox("Pantalla");
    auto *fScreen = new QFormLayout(gScreen);
    auto *resRow = new QHBoxLayout;
    resRow->addWidget(resW);
    resRow->addWidget(new QLabel("×"));
    resRow->addWidget(resH);
    resRow->addWidget(fullChk);
    resRow->addStretch(1);
    fScreen->addRow("Resolución", resRow);
    pgGame->addWidget(gScreen);
    auto *gNet = new QGroupBox("Conexión");
    auto *fNet = new QFormLayout(gNet);
    fNet->addRow("Entrar al servidor", serverEdit);
    pgGame->addWidget(gNet);
    auto *gLaunch = new QGroupBox("Lanzamiento");
    auto *fLaunch = new QFormLayout(gLaunch);
    fLaunch->addRow("Comando previo", wrapperEdit);
    fLaunch->addRow("Variables de entorno", envEdit);
    auto *customJarRow = new QHBoxLayout;
    customJarRow->addWidget(customJarEdit, 1);
    customJarRow->addWidget(customJarBrowseBtn);
    customJarRow->addWidget(customJarClearBtn);
    fLaunch->addRow("Custom client.jar", customJarRow);
    pgGame->addWidget(gLaunch);
    pgGame->addStretch(1);

    auto *pgPerf = newPage("Rendimiento");
    auto *gMem = new QGroupBox("Memoria");
    auto *fMem = new QFormLayout(gMem);
    auto *ramRow = new QHBoxLayout;
    ramRow->addWidget(ram, 1);
    ramRow->addWidget(ramLbl);
    fMem->addRow("RAM máxima", ramRow);
    pgPerf->addWidget(gMem);
    auto *gJava = new QGroupBox("Java");
    auto *fJava = new QFormLayout(gJava);
    fJava->addRow("", autoJava);
    fJava->addRow("Ruta de Java", java);
    fJava->addRow("Optimización JVM", preset);
    fJava->addRow("Args JVM extra", extra);
    pgPerf->addWidget(gJava);
    pgPerf->addWidget(lowBtn, 0, Qt::AlignLeft);
    pgPerf->addStretch(1);

    auto *pgContent = newPage("Contenido");
    auto *grid = new QGridLayout;
    grid->setSpacing(10);
    QPushButton *cards[] = {modrinthBtn, manageBtn, perfBtn, modsBtn, jarmodsBtn, skinsBtn, shadersBtn, modpackBtn, exportBtn};
    for (int i = 0; i < 9; ++i) grid->addWidget(cards[i], i / 2, i % 2);
    pgContent->addLayout(grid);
    pgContent->addStretch(1);

    auto *pgWorlds = newPage("Mundos y red");
    auto *grid2 = new QGridLayout;
    grid2->setSpacing(10);
    grid2->addWidget(worldsBtn, 0, 0);
    grid2->addWidget(serversBtn, 0, 1);
    grid2->addWidget(logsBtn, 1, 0);
    pgWorlds->addLayout(grid2);
    auto *gSafe = new QGroupBox("Seguridad y copias");
    auto *vSafe = new QVBoxLayout(gSafe);
    vSafe->addWidget(chkMods);
    vSafe->addWidget(chkBackup);
    pgWorlds->addWidget(gSafe);
    pgWorlds->addStretch(1);

    auto *logPage = new QWidget;
    auto *ll = new QVBoxLayout(logPage);
    ll->setContentsMargins(4, 14, 4, 4);
    ll->addWidget(logBox, 1);
    tabs->addTab(logPage, "Registro");

    auto *rootLay = new QHBoxLayout(&w);
    rootLay->setContentsMargins(0, 0, 0, 0);
    rootLay->setSpacing(0);
    rootLay->addWidget(side);
    auto *right = new QWidget;
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(22, 14, 22, 18);
    rl->addWidget(tabs);
    rootLay->addWidget(right, 1);

    auto markRunning = [play](bool on) {
        play->setProperty("running", on);
        play->style()->unpolish(play);
        play->style()->polish(play);
    };

    auto logFile = std::make_shared<QFile>();
    auto logLine = [=](const QString &m) {
        logBox->appendPlainText(m);
        if (logFile->isOpen()) { logFile->write(m.toUtf8() + "\n"); logFile->flush(); }
    };
    QObject::connect(&worker, &Worker::log, logBox, logLine);
    QObject::connect(&worker, &Worker::progress, bar, [bar](int a, int b) { bar->setMaximum(b); bar->setValue(a); });

    auto versions = std::make_shared<QJsonArray>();
    auto wanted = std::make_shared<QString>();
    auto fill = [&] {
        QSignalBlocker blk(ver);
        ver->clear();
        QSet<QString> seen;
        const QDir localVers(worker.root + "/versions");
        for (const QString &id : localVers.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            if (QFile::exists(localVers.filePath(id + "/" + id + ".json"))) {
                ver->addItem(id, QString());
                seen.insert(id);
            }
        }
        for (const auto &v : *versions) {
            const QJsonObject o = v.toObject();
            const QString id = o["id"].toString();
            if (seen.contains(id)) {
                const int idx = ver->findText(id);
                if (idx >= 0) ver->setItemData(idx, o["url"].toString());
                continue;
            }
            if (o["type"].toString() != "release" && !snap->isChecked()) continue;
            ver->addItem(id, o["url"].toString());
        }
        const int i = ver->findText(*wanted);
        ver->setCurrentIndex(i >= 0 ? i : 0);
    };
    auto ensureVisible = [=] {
        if (!versions->isEmpty() && !wanted->isEmpty() && ver->findText(*wanted) < 0 && !snap->isChecked())
            snap->setChecked(true);
    };
    QObject::connect(snap, &QCheckBox::toggled, fill);
    QObject::connect(ver, &QComboBox::activated, [=](int) { *wanted = ver->currentText(); });
    QObject::connect(&worker, &Worker::manifestReady, &w, [=](QByteArray d) {
        *versions = QJsonDocument::fromJson(d).object()["versions"].toArray();
        fill();
        ensureVisible();
    });

    auto loadProfile = [&](int idx) {
        const Profile p = store.list[idx];
        user->setText(p.user);
        loader->setCurrentIndex(p.loader);
        ram->setValue(std::min(p.ramMb, maxRam));
        updRam();
        autoJava->setChecked(p.autoJava);
        java->setText(p.java);
        preset->setCurrentIndex(p.preset);
        extra->setText(p.extra);
        resW->setValue(p.width);
        resH->setValue(p.height);
        fullChk->setChecked(p.fullscreen);
        serverEdit->setText(p.server);
        wrapperEdit->setText(p.wrapper);
        envEdit->setText(p.envVars);
        customJarEdit->setText(p.customJar);
        *wanted = p.version;
        fill();
        ensureVisible();
    };
    auto storeCurrent = [&] {
        if (store.list.isEmpty()) return;
        Profile &p = store.list[store.current];
        p.user = user->text().trimmed();
        if (!ver->currentText().isEmpty()) p.version = ver->currentText();
        p.loader = loader->currentIndex();
        p.ramMb = ram->value();
        p.java = java->text().trimmed().isEmpty() ? QStringLiteral("java") : java->text().trimmed();
        p.autoJava = autoJava->isChecked();
        p.preset = preset->currentIndex();
        p.extra = extra->text().trimmed();
        p.width = resW->value();
        p.height = resH->value();
        p.fullscreen = fullChk->isChecked();
        p.server = serverEdit->text().trimmed();
        p.wrapper = wrapperEdit->text().trimmed();
        p.envVars = envEdit->text().trimmed();
        p.customJar = customJarEdit->text().trimmed();
        store.save();
    };
    auto refreshProfiles = [&] {
        QSignalBlocker blk(profCombo);
        profCombo->clear();
        for (const Profile &p : store.list) profCombo->addItem(p.name);
        profCombo->setCurrentIndex(store.current);
    };

    QObject::connect(profCombo, &QComboBox::activated, [&](int i) {
        if (i < 0 || i == store.current) return;
        storeCurrent();
        store.current = i;
        store.save();
        loadProfile(i);
    });
    QObject::connect(newBtn, &QPushButton::clicked, [&] {
        bool ok = false;
        const QString name = QInputDialog::getText(&w, "Nuevo perfil", "Nombre del perfil:", QLineEdit::Normal, "", &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        if (store.nameTaken(name)) { logLine("Ya existe un perfil con ese nombre."); return; }
        storeCurrent();
        Profile np = store.list[store.current];
        np.name = name;
        np.dir = store.uniqueDir(name);
        store.list << np;
        store.current = int(store.list.size()) - 1;
        store.save();
        refreshProfiles();
        loadProfile(store.current);
    });
    QObject::connect(renBtn, &QPushButton::clicked, [&] {
        bool ok = false;
        const QString name = QInputDialog::getText(&w, "Renombrar perfil", "Nuevo nombre:", QLineEdit::Normal,
                                                   store.list[store.current].name, &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        if (store.nameTaken(name, store.current)) { logLine("Ya existe un perfil con ese nombre."); return; }
        store.list[store.current].name = name;
        store.save();
        refreshProfiles();
    });
    QObject::connect(cloneBtn, &QPushButton::clicked, [&] {
        bool ok = false;
        const QString name = QInputDialog::getText(&w, "Clonar perfil", "Nombre del perfil nuevo:", QLineEdit::Normal,
                                                   store.list[store.current].name + " (copia)", &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        if (store.nameTaken(name)) { logLine("Ya existe un perfil con ese nombre."); return; }
        storeCurrent();
        Profile np = store.list[store.current];
        np.name = name;
        np.dir = store.uniqueDir(name);
        const QString src = store.dirOf(store.list[store.current]);
        const QString dst = store.root + "/" + np.dir;
        formBox->setEnabled(false);
        play->setEnabled(false);
        logLine("Clonando '" + store.list[store.current].name + "' (puede tardar si hay mundos grandes)...");
        bool copied = false;
        runInThread([&] { copied = copyTree(src, dst); });
        formBox->setEnabled(true);
        play->setEnabled(true);
        if (!copied) { logLine("Falló la copia de algunos archivos; el perfil no se creó."); return; }
        store.list << np;
        store.current = int(store.list.size()) - 1;
        store.save();
        refreshProfiles();
        loadProfile(store.current);
        logLine("Perfil clonado: " + name);
    });
    QObject::connect(delBtn, &QPushButton::clicked, [&] {
        if (store.list.size() <= 1) { logLine("No se puede eliminar el único perfil."); return; }
        const QString name = store.list[store.current].name;
        if (QMessageBox::question(&w, "Eliminar perfil",
                QString("¿Eliminar el perfil '%1'?\nSu carpeta (mundos, mods) no se borra del disco.").arg(name)) != QMessageBox::Yes)
            return;
        store.list.removeAt(store.current);
        store.current = std::max(0, store.current - 1);
        store.save();
        refreshProfiles();
        loadProfile(store.current);
    });

    QObject::connect(customJarBrowseBtn, &QPushButton::clicked, [&] {
        const QString f = QFileDialog::getOpenFileName(&w, "Elegir client.jar personalizado", QString(), "Archivos JAR (*.jar)");
        if (!f.isEmpty()) customJarEdit->setText(f);
    });
    QObject::connect(customJarClearBtn, &QPushButton::clicked, [&] {
        customJarEdit->clear();
    });

    QObject::connect(modsBtn, &QPushButton::clicked, [&] {
        const QString d = store.dirOf(store.list[store.current]) + "/mods";
        QDir().mkpath(d);
        QDesktopServices::openUrl(QUrl::fromLocalFile(d));
    });
    QObject::connect(jarmodsBtn, &QPushButton::clicked, [&] {
        const QString d = store.dirOf(store.list[store.current]) + "/jarmods";
        QDir().mkpath(d);
        QDesktopServices::openUrl(QUrl::fromLocalFile(d));
    });
    QObject::connect(modrinthBtn, &QPushButton::clicked, [&] {
        if (ver->currentText().isEmpty()) return;
        modrinthDialog(&w, ver->currentText(), store.dirOf(store.list[store.current]), loader->currentIndex());
    });

    QObject::connect(manageBtn, &QPushButton::clicked, [&] {
        modsManagerDialog(&w, store.dirOf(store.list[store.current]) + "/mods", ver->currentText(), loader->currentIndex());
    });

    QObject::connect(worldsBtn, &QPushButton::clicked, [&] {
        worldsDialog(&w, store.dirOf(store.list[store.current]));
    });
    QObject::connect(logsBtn, &QPushButton::clicked, [&] {
        const QString d = worker.root + "/logs";
        QDir().mkpath(d);
        QDesktopServices::openUrl(QUrl::fromLocalFile(d));
    });

    auto pendingDir = std::make_shared<QString>();
    QObject::connect(&worker, &Worker::packDone, &w, [&, pendingDir](bool ok, QString name, QString mc, int ld) {
        formBox->setEnabled(true);
        play->setEnabled(true);
        if (!ok) { logLine("No se pudo importar el modpack."); return; }
        Profile np = store.list[store.current];
        QString n = name;
        for (int i = 2; store.nameTaken(n); ++i) n = name + " (" + QString::number(i) + ")";
        np.name = n;
        np.version = mc;
        np.loader = ld;
        np.dir = *pendingDir;
        np.ramMb = std::max(np.ramMb, std::min(4096, maxRam));
        store.list << np;
        store.current = int(store.list.size()) - 1;
        store.save();
        refreshProfiles();
        loadProfile(store.current);
        logLine("Modpack instalado como perfil '" + n + "'. Ya podés tocar Jugar.");
    });
    QObject::connect(modpackBtn, &QPushButton::clicked, [&, pendingDir] {
        QDir().mkpath(worker.root + "/tmp");
        const QString f = modpackDialog(&w, worker.root + "/tmp");
        if (f.isEmpty()) return;
        storeCurrent();
        *pendingDir = store.uniqueDir(QFileInfo(f).completeBaseName());
        formBox->setEnabled(false);
        play->setEnabled(false);
        const QString root = worker.root;
        const QString instDir = root + "/" + *pendingDir;
        QThread *t = QThread::create([&worker, f, instDir, root] {
            worker.importPack(f, instDir);
            if (f.startsWith(root + "/tmp/")) QFile::remove(f);
        });
        QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
        t->start();
    });

    QObject::connect(perfBtn, &QPushButton::clicked, [&] {
        if (loader->currentIndex() != 1) { logLine("El pack de rendimiento es para Fabric: elegí Loader = Fabric."); return; }
        if (ver->currentText().isEmpty()) return;
        if (QMessageBox::question(&w, "Pack de rendimiento",
                "Se van a instalar en este perfil (Minecraft " + ver->currentText() + "):\n\nFabric API, Sodium, Lithium, FerriteCore, ModernFix, ImmediatelyFast y EntityCulling.\n\n"
                "Conviene hacerlo en un perfil sin mods propios para evitar duplicados. ¿Continuar?") != QMessageBox::Yes)
            return;
        formBox->setEnabled(false);
        play->setEnabled(false);
        logLine("Instalando el pack de rendimiento...");
        const QStringList rep = installPerformancePack(ver->currentText(), store.dirOf(store.list[store.current]) + "/mods");
        for (const QString &l : rep) logLine("  " + l);
        logLine("Pack de rendimiento terminado.");
        play->setEnabled(true);
        formBox->setEnabled(true);
    });

    QObject::connect(skinsBtn, &QPushButton::clicked, [&] {
        const QString u = user->text().trimmed();
        if (u.isEmpty()) { logLine("Poné un usuario primero."); return; }
        skinsDialog(&w, store.dirOf(store.list[store.current]), u, loader->currentIndex(), ver->currentText(), worker.root + "/tmp");
    });

    QObject::connect(shadersBtn, &QPushButton::clicked, [&] {
        shadersDialog(&w, store.dirOf(store.list[store.current]), ver->currentText(), loader->currentIndex());
    });

    QObject::connect(chkMods, &QCheckBox::toggled, [&](bool on) { cfg.setValue("checkmods", on); });
    QObject::connect(chkBackup, &QCheckBox::toggled, [&](bool on) { cfg.setValue("autobackup", on); });
    QObject::connect(exportBtn, &QPushButton::clicked, [&] {
        storeCurrent();
        const Profile pr = store.list[store.current];
        if (pr.version.isEmpty()) { logLine("Elegí una versión primero."); return; }
        QDialog od(&w);
        od.setWindowTitle("Exportar perfil");
        auto *ol = new QVBoxLayout(&od);
        auto *info = new QLabel("Se exporta '" + pr.name + "' (Minecraft " + pr.version + ") como modpack .mrpack.\n"
                                "Los mods y packs que están en Modrinth se enlazan; el resto va dentro del archivo.");
        info->setWordWrap(true);
        auto *cConfig = new QCheckBox("Incluir configuración (config/, options.txt)");
        cConfig->setChecked(true);
        auto *cUnknown = new QCheckBox("Incluir mods y packs que NO están en Modrinth (respetá sus licencias si lo compartís)");
        cUnknown->setChecked(true);
        auto *cSkins = new QCheckBox("Incluir mis skins (CustomSkinLoader)");
        auto *cServers = new QCheckBox("Incluir la lista de servidores guardada en el juego (servers.dat)");
        auto *cSaves = new QCheckBox("Incluir mundos (saves/): puede pesar mucho");
        auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        QObject::connect(bb, &QDialogButtonBox::accepted, &od, &QDialog::accept);
        QObject::connect(bb, &QDialogButtonBox::rejected, &od, &QDialog::reject);
        ol->addWidget(info);
        for (QCheckBox *c : {cConfig, cUnknown, cSkins, cServers, cSaves}) ol->addWidget(c);
        ol->addWidget(bb);
        if (od.exec() != QDialog::Accepted) return;
        QString out = QFileDialog::getSaveFileName(&w, "Guardar modpack", QDir::homePath() + "/" + slugify(pr.name) + ".mrpack",
                                                   "Modpack de Modrinth (*.mrpack)");
        if (out.isEmpty()) return;
        if (!out.endsWith(".mrpack")) out += ".mrpack";
        ExportOpts opt;
        opt.config = cConfig->isChecked();
        opt.unknown = cUnknown->isChecked();
        opt.skins = cSkins->isChecked();
        opt.servers = cServers->isChecked();
        opt.saves = cSaves->isChecked();
        formBox->setEnabled(false);
        play->setEnabled(false);
        logLine("Exportando el perfil (consulta Modrinth y arma el archivo)...");
        QStringList report;
        bool ok = false;
        runInThread([&] { ok = exportMrpack(store.root, store.dirOf(pr), pr.name, pr.version, pr.loader, out, opt, report); });
        formBox->setEnabled(true);
        play->setEnabled(true);
        for (const QString &l : report) logLine(l);
        if (ok) logLine("Listo. Para probarlo: Modpacks (.mrpack) > Elegir un archivo del disco.");
    });
    QObject::connect(serversBtn, &QPushButton::clicked, [&] {
        const QString addr = serversDialog(&w, worker.root + "/servers.json");
        if (addr.isEmpty()) return;
        serverEdit->setText(addr);
        logLine("Servidor de entrada del perfil: " + addr);
    });
    QObject::connect(lowBtn, &QPushButton::clicked, [&] {
        if (QMessageBox::question(&w, "Ajustes para PC modesta",
                "Se va a editar el options.txt de este perfil:\n\n"
                "distancia de renderizado 6, simulación 5, gráficos rápidos, partículas mínimas, nubes apagadas, "
                "mezcla de biomas 1, sombras de entidades y oclusión ambiental desactivadas, mipmaps 2.\n\n"
                "Se guarda una copia como options.txt.bak. Cerrá Minecraft antes de aplicar. ¿Continuar?") != QMessageBox::Yes)
            return;
        const bool ok = applyLowSpecOptions(store.dirOf(store.list[store.current]));
        logLine(ok ? "Opciones livianas aplicadas al perfil (copia anterior: options.txt.bak)." : "No se pudo escribir options.txt.");
    });

    QObject::connect(darkChk, &QCheckBox::toggled, [&](bool on) { cfg.setValue("dark", on); applyTheme(on); });

    auto running = std::make_shared<bool>(false);
    QObject::connect(&worker, &Worker::done, play, [=](bool) {
        *running = false;
        formBox->setEnabled(true);
        play->setEnabled(true);
        play->setText("Jugar");
        markRunning(false);
        if (logFile->isOpen()) logFile->close();
    });
    QObject::connect(play, &QPushButton::clicked, [&, running] {
        if (*running) {
            play->setEnabled(false);
            play->setText("Deteniendo...");
            worker.requestStop();
            return;
        }
        storeCurrent();
        const Profile pr = store.list[store.current];
        Params p{ver->currentText(), ver->currentData().toString(), pr.user, pr.java, pr.ramMb,
                 pr.preset, pr.extra, pr.loader, pr.autoJava, store.dirOf(pr),
                 pr.width, pr.height, pr.fullscreen, pr.server, pr.wrapper, pr.envVars, pr.customJar};
        static const QRegularExpression nameRx("^[A-Za-z0-9_]{3,16}$");
        if (p.version.isEmpty()) { logLine("Elegí una versión."); return; }
        if (!nameRx.match(p.user).hasMatch()) {
            logLine("El usuario debe tener 3-16 caracteres (letras, números o _)."); return;
        }
        if (chkMods->isChecked() && pr.loader >= 1) {
            const QStringList probs = checkMods(store.dirOf(pr) + "/mods");
            if (!probs.isEmpty() &&
                QMessageBox::warning(&w, "Revisión de mods",
                    "Encontré posibles problemas:\n\n- " + probs.join("\n- ") + "\n\n¿Jugar de todos modos?",
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
                return;
        }
        const QString logDir = worker.root + "/logs";
        QDir().mkpath(logDir);
        const QFileInfoList olds = QDir(logDir).entryInfoList({"*.log"}, QDir::Files, QDir::Name);
        for (int i = 0; i < int(olds.size()) - 19; ++i) QFile::remove(olds[i].absoluteFilePath());
        logFile->setFileName(logDir + "/" + QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss") + "_" + slugify(pr.name) + ".log");
        logFile->open(QIODevice::WriteOnly | QIODevice::Append);
        logLine("Perfil '" + pr.name + "' - log: " + logFile->fileName());

        if (chkBackup->isChecked()) {
            formBox->setEnabled(false);
            play->setEnabled(false);
            play->setText("Haciendo backup...");
            for (const QString &l : autoBackupWorlds(store.dirOf(pr), 5)) logLine(l);
            play->setEnabled(true);
        }

        *running = true;
        formBox->setEnabled(false);
        play->setText("Detener");
        markRunning(true);
        tabs->setCurrentIndex(tabs->count() - 1);
        QThread *t = QThread::create([&worker, p] { worker.run(p); });
        QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
        t->start();
    });

    QObject::connect(&app, &QApplication::aboutToQuit, [&] { storeCurrent(); });

    refreshProfiles();
    loadProfile(store.current);
    QThread::create([&worker] { worker.fetchManifest(); })->start();

    w.show();
    return app.exec();
}

#include "main.moc"
