#include "mods/Modrinth.h"
#include "utils/FileManager.h"

QString ModrinthInstaller::enc(const QString &s) { return QString::fromLatin1(QUrl::toPercentEncoding(s)); }

void ModrinthInstaller::install(const QString &id) {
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

void ModrinthInstaller::installVersion(const QJsonObject &chosen) {
    QJsonObject file;
    for (const auto &f : chosen["files"].toArray()) {
        const QJsonObject fo = f.toObject();
        if (file.isEmpty() || fo["primary"].toBool()) file = fo;
    }
    const QString name = QFileInfo(file["filename"].toString()).fileName();
    const QString fileUrl = file["url"].toString();
    if (!name.isEmpty()) {
        const QString dest = destDir + "/" + name;
        const QString sha1 = file["hashes"].toObject()["sha1"].toString();
        if (QFile::exists(dest) && (sha1.isEmpty() || fileMatchesSha1(dest, sha1))) {
            report << "Ya estaba: " + name;
        } else if (!fileUrl.startsWith("https://cdn.modrinth.com/")) {
            report << "Origen de descarga no permitido para " + name;
        } else if (fetchTask(http, {fileUrl, dest, sha1})) {
            report << "Instalado: " + name;
        } else {
            report << "Falló la descarga o la verificación de " + name;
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

QStringList installPerformancePack(const QString &version, const QString &modsDir) {
    Http http;
    ModrinthInstaller inst{http, version, QStringLiteral("[\"fabric\"]"), modsDir};
    const QStringList slugs{"fabric-api", "sodium", "lithium", "ferrite-core", "modernfix", "immediatelyfast", "entityculling"};
    for (const QString &s : slugs) inst.install(s);
    return inst.report;
}
