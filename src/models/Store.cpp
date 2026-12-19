#include "models/Profile.h"
#include "utils/FileManager.h"

void Store::save() const {
    QJsonArray a;
    for (const Profile &p : list) a.append(p.toJson());
    QJsonObject o;
    o["profiles"] = a;
    o["current"] = current;
    QFile f(file());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QJsonDocument(o).toJson());
}

void Store::load(QSettings &cfg) {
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

QString Store::uniqueDir(const QString &name) const {
    const QString base = "instances/" + slugify(name);
    QString d = base;
    for (int i = 2;; ++i) {
        bool used = false;
        for (const Profile &p : list) if (p.dir == d) used = true;
        if (!used && !QDir(root + "/" + d).exists()) return d;
        d = base + "-" + QString::number(i);
    }
}

bool Store::nameTaken(const QString &n, int skip) const {
    for (int i = 0; i < list.size(); ++i)
        if (i != skip && list[i].name.compare(n, Qt::CaseInsensitive) == 0) return true;
    return false;
}
