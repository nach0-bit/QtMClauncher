#include "core/Worker.h"
#include "core/ZipWriter.h"
#include "core/ForgeLoader.h"
#include "models/Loader.h"
#include "utils/FileManager.h"
#include "utils/JavaFinder.h"
#include "utils/JsonParser.h"
#include <algorithm>

static const QString MANIFEST_URL = "https://piston-meta.mojang.com/mc/game/version_manifest_v2.json";
static const QString ASSETS_URL   = "https://resources.download.minecraft.net/";

QString offlineUuid(const QString &name) {
    QByteArray h = QCryptographicHash::hash(("OfflinePlayer:" + name).toUtf8(), QCryptographicHash::Md5);
    h[6] = char((h[6] & 0x0f) | 0x30);
    h[8] = char((h[8] & 0x3f) | 0x80);
    return QString::fromLatin1(h.toHex());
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
    if (has("ResolutionException") && has("export package"))
        r << "- Dos módulos de Java exportan el mismo paquete: suele ser un mod repetido (o dos versiones del mismo mod/librería) en la carpeta de mods, o un jar de Minecraft de más en el module path de Forge. Revisá 'Gestionar mods'.";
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

void Worker::fetchManifest() {
    Http http; QByteArray d;
    if (http.get(MANIFEST_URL, d)) emit manifestReady(d);
    else emit log("No se pudo descargar la lista de versiones (¿sin internet?).");
}

void Worker::importPack(const QString &mrpack, const QString &instDir) {
    stopFlag = false;
    QString name, mc, loaderVer;
    int loader = 0;
    const bool ok = doImportPack(mrpack, instDir, name, mc, loader, loaderVer);
    emit packDone(ok, name, mc, loader, loaderVer);
}

void Worker::run(const Params &p) {
    stopFlag = false;
    bool ok = launch(p);
    emit done(ok);
}

bool Worker::downloadAll(const std::vector<Task> &input) {
    // Un mismo objeto puede figurar varias veces (pasa con los assets): se baja una sola vez.
    std::vector<Task> tasks;
    QSet<QString> paths;
    for (const Task &t : input)
        if (!paths.contains(t.path)) { paths.insert(t.path); tasks.push_back(t); }
    if (tasks.empty()) return true;
    std::atomic<size_t> next{0};
    std::atomic<int> finished{0};
    std::atomic<bool> fail{false};
    std::atomic<qint64> bytes{0};
    const int total = int(tasks.size());
    QList<QThread *> threads;
    for (int i = 0; i < std::min(8, total); ++i) {
        QThread *t = QThread::create([&, this] {
            Http http;
            for (;;) {
                if (stopFlag) break;
                size_t k = next++;
                if (k >= tasks.size()) break;
                qint64 got = 0;
                if (!fetchTask(http, tasks[k], &got)) {
                    fail = true;
                    emit log("No se pudo descargar o verificar: " + QFileInfo(tasks[k].path).fileName());
                }
                bytes += got;
                emit progress(++finished, total);
            }
        });
        t->start();
        threads << t;
    }
    for (QThread *t : threads) { t->wait(); delete t; }
    saveHashCache();
    const qint64 mb = bytes / (1024 * 1024);
    if (mb >= 50 && !fail && !stopFlag)
        emit notice("Descarga terminada", QString("Se descargaron %1 MB.").arg(mb));
    return !fail && !stopFlag;
}

bool Worker::loadVersionJson(Http &http, const QString &verId, const QString &verUrl, QJsonObject &out, QString &jarVerId, QSet<QString> &visited) {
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

bool Worker::loadLoader(Http &http, const Params &p, const QString &mcVer, QJsonObject &out) {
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

bool Worker::doImportPack(const QString &mrpack, const QString &instDir, QString &name, QString &mc, int &loader, QString &loaderVer) {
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
    else if (deps.contains("neoforge")) { loader = LoaderNeoForge; loaderVer = deps["neoforge"].toString(); }
    else if (deps.contains("forge")) { loader = LoaderForge; loaderVer = deps["forge"].toString(); }
    else loader = 0;
    if (isForgeLike(loader) && !modernForgeSupported(mc)) {
        emit log("ERROR: este modpack usa " + loaderLabel(loader) + " con Minecraft " + mc + ". Por ahora solo se soporta 1.13 o superior."); return false;
    }
    emit log(QString("Modpack '%1' para Minecraft %2 (%3)").arg(name, mc, loaderLabel(loader)));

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

bool Worker::buildJarmodClient(const QString &baseJar, const QString &jarmodsDir, const QString &outJar) {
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

// Forge / NeoForge modernos: deja instalada (con el instalador oficial) la versión que hay que arrancar y devuelve su id.
// Si ya está instalada no toca la red, así se puede jugar sin internet.
bool Worker::prepareForgeLike(Http &http, const Params &p, QString &forgeId) {
    const int kind = p.loader;
    const QString name = loaderLabel(kind), mc = p.version;
    const QString key = kind == LoaderNeoForge ? QStringLiteral("neoforge") : QStringLiteral("forge");
    if (!modernForgeSupported(mc)) {
        emit log("ERROR: " + name + " por ahora solo funciona con Minecraft 1.13 o superior (las versiones anteriores llegan en una próxima etapa).");
        return false;
    }
    if (kind == LoaderNeoForge && neoForgePrefix(mc).isEmpty()) {
        emit log("ERROR: NeoForge existe desde Minecraft 1.20.2. Para la " + mc + " usá Forge.");
        return false;
    }
    const QString loadersDir = root + "/loaders";
    auto jsonOf = [&](const QString &id) { return root + "/versions/" + id + "/" + id + ".json"; };

    // 1) Ya instalada: se usa tal cual.
    QString ver = p.loaderVersion.trimmed();
    static const QRegularExpression verRx("^[0-9A-Za-z._-]{1,40}$");
    if (!ver.isEmpty() && !verRx.match(ver).hasMatch()) {
        emit log("ERROR: la versión del loader tiene caracteres no permitidos: '" + ver + "'.");
        return false;
    }
    if (!ver.isEmpty()) {
        QString id;
        QFile cf(loadersDir + "/" + key + "-" + mc + "-" + ver + ".id");
        if (cf.open(QIODevice::ReadOnly)) id = QString::fromUtf8(cf.readAll()).trimmed();
        if (id.isEmpty()) id = expectedVersionId(kind, mc, ver);
        if (QFile::exists(jsonOf(id))) { forgeId = id; emit log(name + " " + ver + " ya está instalado."); return true; }
    } else {
        const QString inst = installedLoaderVersion(root, kind, mc);
        if (!inst.isEmpty()) {
            emit loaderResolved(inst);
            forgeId = expectedVersionId(kind, mc, inst);
            emit log(name + " " + inst + " ya está instalado.");
            return true;
        }
    }

    // 2) Qué versión instalar.
    if (ver.isEmpty()) {
        emit log("Buscando " + name + " para Minecraft " + mc + "...");
        QByteArray data;
        const bool neo = kind == LoaderNeoForge;
        if (!http.get(neo ? "https://maven.neoforged.net/releases/net/neoforged/neoforge/maven-metadata.xml"
                          : "https://files.minecraftforge.net/net/minecraftforge/forge/promotions_slim.json", data)) {
            emit log("ERROR: no pude consultar las versiones de " + name + " (¿sin internet?).");
            return false;
        }
        ver = neo ? pickNeoForgeVersion(data, mc) : pickForgeVersion(data, mc);
        if (ver.isEmpty()) { emit log("ERROR: " + name + " no tiene una versión para Minecraft " + mc + "."); return false; }
        emit loaderResolved(ver);
    }
    emit log(name + " " + ver + " para Minecraft " + mc);

    // 3) El instalador necesita la versión de Minecraft ya descargada (JSON y jar).
    QJsonObject mj;
    QString jarId = mc;
    QSet<QString> visited;
    if (!loadVersionJson(http, mc, p.url, mj, jarId, visited)) return false;
    const QJsonObject client = mj["downloads"].toObject()["client"].toObject();
    emit log("Descargando Minecraft " + mc + " (lo necesita el instalador)...");
    if (!fetchTask(http, {client["url"].toString(), root + "/versions/" + mc + "/" + mc + ".jar", client["sha1"].toString()})) {
        emit log("ERROR: no se pudo descargar el cliente de Minecraft " + mc + ".");
        return false;
    }

    // 4) Java con el que correr el instalador (el mismo que pide esa versión de Minecraft).
    const int req = mj["javaVersion"].toObject()["majorVersion"].toInt(17);
    QString java = p.java;
    if (p.autoJava) {
        int fm = 0;
        QString found = pickJava(req, fm, root + "/runtimes");
        if (found.isEmpty() && !stopFlag) {
            emit log(QString("No encontré Java %1 o superior en el sistema.").arg(req));
            if (downloadJava(http, req, root, [this](const QString &s) { emit log(s); }, [this](int a, int b) { emit progress(a, b); }))
                found = pickJava(req, fm, root + "/runtimes");
        }
        if (!found.isEmpty()) java = found;
    }

    // 5) Instalador oficial (se verifica con el .sha1 que publica el mismo Maven).
    const QString url = loaderInstallerUrl(kind, mc, ver);
    const QString dest = loadersDir + "/installers/" + QFileInfo(QUrl(url).path()).fileName();
    QString sha1;
    QByteArray shaData;
    static const QRegularExpression shaRx("^[0-9a-fA-F]{40}$");
    if (http.get(url + ".sha1", shaData)) {
        const QString s = QString::fromLatin1(shaData).trimmed().left(40);
        if (shaRx.match(s).hasMatch()) sha1 = s.toLower();
    }
    if (sha1.isEmpty()) emit log("Aviso: no pude obtener el .sha1 del instalador; no se puede verificar.");
    emit log("Descargando el instalador de " + name + "...");
    if (!fetchTask(http, {url, dest, sha1})) {
        emit log("ERROR: no se pudo descargar el instalador de " + name + " (" + url + ").");
        return false;
    }

    // 6) El instalador exige estos archivos del launcher oficial.
    QDir().mkpath(root);
    for (const QString &fn : {QStringLiteral("launcher_profiles.json"), QStringLiteral("launcher_profiles_microsoft_store.json")}) {
        const QString lp = root + "/" + fn;
        if (QFile::exists(lp)) continue;
        QFile f(lp);
        if (f.open(QIODevice::WriteOnly)) f.write("{\"profiles\":{},\"settings\":{},\"version\":3}\n");
    }

    // 7) Correr el instalador sin ventana.
    QDir().mkpath(loadersDir);
    QProcess proc;
    proc.setWorkingDirectory(loadersDir);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(java, {"-jar", dest, "--installClient", root});
    if (!proc.waitForStarted(10000)) { emit log("ERROR: no se pudo ejecutar Java para el instalador (" + QDir::toNativeSeparators(java) + ")."); return false; }
    emit log("Instalando " + name + " (baja y procesa librerías: puede tardar varios minutos)...");
    QString buf;
    auto pump = [&] {
        buf += decodeOutput(proc.readAll());
        buf.remove('\r');
        int nl;
        while ((nl = buf.indexOf('\n')) >= 0) {
            const QString line = buf.left(nl).trimmed();
            buf.remove(0, nl + 1);
            if (line.isEmpty() || line.startsWith("Considering") || line.startsWith("File exists") || line.startsWith("Checksum")) continue;
            emit log("  [instalador] " + line);
        }
    };
    while (!proc.waitForFinished(300)) {
        pump();
        if (stopFlag) { proc.kill(); proc.waitForFinished(3000); emit log("Cancelado."); return false; }
    }
    pump();
    if (!buf.trimmed().isEmpty()) emit log("  [instalador] " + buf.trimmed());
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        emit log(QString("ERROR: el instalador de %1 terminó con código %2. Mirá las líneas [instalador] de arriba y %3.")
                     .arg(name).arg(proc.exitCode()).arg(QDir::toNativeSeparators(loadersDir + "/installer.log")));
        return false;
    }

    // 8) La versión que dejó instalada.
    QString id = readInstallerVersionId(dest);
    if (id.isEmpty()) id = expectedVersionId(kind, mc, ver);
    if (!QFile::exists(jsonOf(id))) {
        emit log("ERROR: el instalador terminó pero no encontré la versión " + id + " en versions/.");
        return false;
    }
    QFile idf(loadersDir + "/" + key + "-" + mc + "-" + ver + ".id");
    if (idf.open(QIODevice::WriteOnly | QIODevice::Truncate)) idf.write(id.toUtf8());
    emit log(name + " instalado (" + id + ").");
    forgeId = id;
    return true;
}

bool Worker::launch(const Params &pIn) {
    Params p = pIn;
    Http http;
    if (isForgeLike(p.loader)) {
        QString forgeId;
        if (!prepareForgeLike(http, p, forgeId)) return false;
        // A partir de acá se arranca la versión que dejó el instalador (hereda de la de Minecraft), como un perfil vanilla.
        p.version = forgeId;
        p.url.clear();
        p.loader = LoaderVanilla;
    }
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

    if (p.loader == LoaderFabric || p.loader == LoaderQuilt) {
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
            if (downloadJava(http, req, root,
                             [this](const QString &s) { emit log(s); },
                             [this](int a, int b) { emit progress(a, b); })) {
                emit notice("Descarga terminada", "Java se descargó e instaló.");
                found = pickJava(req, fm, root + "/runtimes");
            }
            if (found.isEmpty()) found = fallback;
        }
        if (!found.isEmpty()) {
            javaPath = found;
            emit log(QString("Java automático: %1 (%2)").arg(fm).arg(QDir::toNativeSeparators(found)));
        } else {
            emit log(QString("No encontré Java %1 o superior en el sistema; uso '%2'.").arg(req).arg(p.java));
        }
    }

    emit javaResolved(javaPath);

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
    QFile af(idxPath);
    if (!af.open(QIODevice::ReadOnly)) {
        emit log("ERROR: no se pudo abrir el índice de assets."); return false;
    }
    const QJsonObject idx = QJsonDocument::fromJson(af.readAll()).object();
    af.close();
    const QJsonObject objs = idx["objects"].toObject();
    for (auto it = objs.begin(); it != objs.end(); ++it) {
        QString hash = it.value().toObject()["hash"].toString();
        QString h2 = hash.left(2);
        tasks.push_back({ASSETS_URL + h2 + "/" + hash, root + "/assets/objects/" + h2 + "/" + hash, hash});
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
        if (!extractZip(n, natDir)) emit log("Aviso: no se pudo extraer " + n + " (¿archivo dañado, o falta `unzip`?)");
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
        // ${version_name} es la versión de la que sale el client.jar (la de Minecraft en Forge/NeoForge/Fabric), no el id del
        // perfil: el -DignoreList de Forge termina en "${version_name}.jar" y así deja afuera al jar vanilla del module path.
        {"auth_player_name", p.user}, {"version_name", jarVerId},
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
#ifdef Q_OS_WIN
    const QStringList wr;   // el "comando previo" es cosa de Linux (gamemode, mangohud): en Windows se ignora
#else
    const QStringList wr = QProcess::splitCommand(p.wrapper);
#endif
    if (!wr.isEmpty()) {
        prog = wr.first();
        fullArgs = wr.mid(1) + QStringList{javaPath} + args;
        emit log("Comando previo: " + p.wrapper);
    }
    proc.start(prog, fullArgs);
    if (!proc.waitForStarted(5000)) {
        emit log("ERROR: no se pudo ejecutar '" + prog + "'. Revisá la ruta de Java o el comando previo."); return false;
    }
    emit gameStarted();
    QString output;
    auto grab = [&] {
        const QString chunk = decodeOutput(proc.readAll());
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
    emit gameStopped();
    const int code = proc.exitCode();
    emit log(QString("Minecraft cerró (código %1).").arg(code));
    if (code != 0 && !stopFlag) {
        emit gameCrashed(code);
        emit log("=== Diagnóstico ===");
        for (const QString &l : diagnose(output)) emit log(l);
    }
    return code == 0;
}

bool exportMrpack(const QString &root, const QString &inst, const QString &name, const QString &mc, int loader,
                         const QString &loaderVer, const QString &outPath, const ExportOpts &opt, QStringList &report) {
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
    if (isForgeLike(loader)) {
        QString lv = loaderVer;
        if (lv.isEmpty()) lv = installedLoaderVersion(root, loader, mc);
        if (lv.isEmpty()) {
            report << "ERROR: no sé qué versión de " + loaderLabel(loader) + " usa el perfil. Abrilo con Jugar al menos una vez y probá de nuevo.";
            return false;
        }
        deps[loader == LoaderNeoForge ? QStringLiteral("neoforge") : QStringLiteral("forge")] = lv;
    } else if (loader >= 1) {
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
