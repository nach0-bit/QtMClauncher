#include "utils/JsonParser.h"

bool osMatch(const QJsonObject &os) {
    if (os.isEmpty()) return true;
    if (os.contains("name") && os["name"].toString() != OS_NAME) return false;
    if (os.contains("arch")) {
        const QString a = os["arch"].toString(), cpu = QSysInfo::currentCpuArchitecture();
        if (a == "x86") return cpu == "i386";
        if (a == "arm64" || a == "aarch64") return cpu == "arm64";
    }
    return true;
}

bool rulesAllow(const QJsonArray &rules) {
    if (rules.isEmpty()) return true;
    bool allowed = false;
    for (const auto &v : rules) {
        const QJsonObject r = v.toObject();
        bool matches = osMatch(r["os"].toObject()) && !r.contains("features");
        if (matches) allowed = (r["action"].toString() == "allow");
    }
    return allowed;
}

// "grupo:artefacto[:clasificador]" de una librería, sin la versión: sirve para detectar la misma librería en dos versiones.
static QString libKey(const QJsonObject &lib) {
    const QStringList c = lib["name"].toString().split(':');
    if (c.size() < 2) return QString();
    QString k = c[0] + ":" + c[1];
    if (c.size() >= 4) k += ":" + c[3];
    return k;
}

void mergeVersionJson(QJsonObject &base, const QJsonObject &child) {
    // Las del hijo van primero y pisan a las del padre con el mismo grupo:artefacto (como el launcher oficial):
    // Forge y NeoForge traen versiones propias de librerías que vanilla también incluye, y no pueden convivir las dos.
    QJsonArray libsArr = child["libraries"].toArray();
    QSet<QString> childKeys;
    for (const auto &v : libsArr) {
        const QString k = libKey(v.toObject());
        if (!k.isEmpty()) childKeys.insert(k);
    }
    for (const auto &v : base["libraries"].toArray()) {
        const QString k = libKey(v.toObject());
        if (!k.isEmpty() && childKeys.contains(k)) continue;
        libsArr.append(v);
    }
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
