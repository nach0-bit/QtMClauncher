#include "utils/JavaFinder.h"
#include "utils/Zip.h"

QList<QPair<int, QString>> findJavas(const QString &extraRoot) {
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

QString pickJava(int required, int &foundMajor, const QString &extraRoot) {
    QString best;
    foundMajor = 0;
    for (const auto &jv : findJavas(extraRoot)) {
        if (jv.first < required) continue;
        if (foundMajor == 0 || jv.first < foundMajor) { foundMajor = jv.first; best = jv.second; }
    }
    return best;
}

bool downloadJava(Http &http, int req, const QString &root,
                  const std::function<void(const QString &)> &log,
                  const std::function<void(int, int)> &progress) {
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
    log(QString("Descargando Java %1 (Eclipse Temurin)... puede tardar unos minutos.").arg(feature));
    const bool ok = http.getToFile(url, archive, [&](qint64 a, qint64 b) {
        if (b > 0) progress(int(a / 1024), int(b / 1024));
    });
    if (!ok) { log("ERROR: no se pudo descargar Java: " + http.lastError); return false; }
    log("Extrayendo Java...");
#ifdef Q_OS_WIN
    const bool extracted = unzipTo(archive, rt, false);
#else
    const bool extracted = QProcess::execute("tar", {"-xf", archive, "-C", rt}) == 0;
#endif
    QFile::remove(archive);
    if (!extracted) { log("ERROR: no se pudo extraer Java."); return false; }
    return true;
}
