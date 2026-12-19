#include "mods/ModManager.h"
#include "utils/FileManager.h"

QStringList checkMods(const QString &modsDir) {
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

bool setModEnabled(const QString &path, bool enabled, QString &newPath) {
    newPath = enabled ? path.left(path.size() - 9) : path + ".disabled";
    return QFile::rename(path, newPath);
}

bool findModUpdates(Http &http, const QString &modsDir, const QString &version, int loader,
                    QList<ModUpdate> &updates, int &recognized) {
    updates.clear();
    recognized = 0;
    QJsonArray hashes;
    QMap<QString, QString> fileOf;
    for (const QString &j : QDir(modsDir).entryList({"*.jar"}, QDir::Files)) {
        const QString h = sha1File(modsDir + "/" + j);
        if (h.isEmpty()) continue;
        hashes.append(h);
        fileOf[h] = j;
    }
    if (hashes.isEmpty()) return true;
    QJsonObject body;
    body["hashes"] = hashes;
    body["algorithm"] = "sha1";
    body["loaders"] = QJsonArray::fromStringList(loader == 2 ? QStringList{"quilt", "fabric"} : QStringList{"fabric"});
    body["game_versions"] = QJsonArray::fromStringList(QStringList{version});
    QByteArray resp;
    if (!http.post("https://api.modrinth.com/v2/version_files/update", QJsonDocument(body).toJson(QJsonDocument::Compact), resp))
        return false;
    const QJsonObject res = QJsonDocument::fromJson(resp).object();
    recognized = int(res.size());
    for (auto it = res.begin(); it != res.end(); ++it) {
        QJsonObject file;
        for (const auto &fv : it.value().toObject()["files"].toArray()) {
            const QJsonObject fo = fv.toObject();
            if (file.isEmpty() || fo["primary"].toBool()) file = fo;
        }
        const QString newSha = file["hashes"].toObject()["sha1"].toString();
        if (newSha.isEmpty() || newSha == it.key() || !fileOf.contains(it.key())) continue;
        updates.append({fileOf.value(it.key()), QFileInfo(file["filename"].toString()).fileName(), file["url"].toString(), newSha});
    }
    return true;
}

bool applyModUpdate(Http &http, const QString &modsDir, const ModUpdate &u) {
    if (u.oldFile.isEmpty() || u.newName.isEmpty() || !u.url.startsWith("https://cdn.modrinth.com/")) return false;
    QByteArray data;
    if (!http.get(u.url, data)) return false;
    if (QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex()) != u.sha1) return false;

    // 1. La descarga va a un temporal: hasta acá no se tocó nada.
    QTemporaryFile tmp(modsDir + "/.update-XXXXXX.part");
    if (!tmp.open()) return false;
    if (tmp.write(data) != data.size() || !tmp.flush()) return false;
    tmp.close();

    // 2. El viejo sale primero, así funciona también si el nombre nuevo es el mismo.
    const QString oldDir = QFileInfo(modsDir).absolutePath() + "/mods_old";
    QDir().mkpath(oldDir);
    const QString oldPath = modsDir + "/" + u.oldFile;
    QString backup = oldDir + "/" + u.oldFile;
    for (int i = 2; QFile::exists(backup); ++i) backup = oldDir + "/" + u.oldFile + "." + QString::number(i);
    if (!QFile::rename(oldPath, backup)) return false;

    // 3. El nuevo entra. Si no se puede (o hay otro archivo con ese nombre), se deshace.
    const QString target = modsDir + "/" + u.newName;
    if (QFile::exists(target) || !QFile::copy(tmp.fileName(), target)) {
        QFile::rename(backup, oldPath);
        return false;
    }
    QFile::setPermissions(target, QFile::permissions(backup));
    return true;
}

QStringList installLocalMods(const QStringList &paths, const QString &modsDir) {
    QStringList jars, report;
    for (const QString &p : paths) {
        const QFileInfo fi(p);
        if (fi.isDir()) {
            const QFileInfoList inside = QDir(p).entryInfoList({"*.jar"}, QDir::Files, QDir::Name);
            if (inside.isEmpty()) report << "La carpeta " + fi.fileName() + " no tiene ningún .jar.";
            for (const QFileInfo &j : inside) jars << j.absoluteFilePath();
        } else if (fi.isFile() && fi.suffix().compare("jar", Qt::CaseInsensitive) == 0) {
            jars << fi.absoluteFilePath();
        } else {
            report << "Ignorado (no es .jar, .mrpack ni carpeta): " + fi.fileName();
        }
    }
    if (jars.isEmpty()) return report;
    QDir().mkpath(modsDir);
    for (const QString &src : jars) {
        const QString name = QFileInfo(src).fileName();
        const QString dest = modsDir + "/" + name;
        if (QFile::exists(dest) || QFile::exists(dest + ".disabled")) report << "Ya estaba: " + name;
        else if (QFile::copy(src, dest)) report << "Mod instalado: " + name;
        else report << "No se pudo copiar: " + name;
    }
    return report;
}
