#include "core/ForgeLoader.h"
#include "models/Loader.h"
#include <QXmlStreamReader>

static QList<int> dottedParts(const QString &s) {
    QList<int> out;
    const QString core = s.section('-', 0, 0);
    for (const QString &p : core.split('.')) out << p.toInt();
    return out;
}

int compareDotted(const QString &a, const QString &b) {
    const QList<int> x = dottedParts(a), y = dottedParts(b);
    const int n = int(qMax(x.size(), y.size()));
    for (int i = 0; i < n; ++i) {
        const int xi = i < x.size() ? x[i] : 0, yi = i < y.size() ? y[i] : 0;
        if (xi != yi) return xi < yi ? -1 : 1;
    }
    return 0;
}

bool parseMcVersion(const QString &mc, int &minor, int &patch) {
    static const QRegularExpression rx("^1\\.(\\d+)(?:\\.(\\d+))?$");
    const QRegularExpressionMatch m = rx.match(mc);
    if (!m.hasMatch()) return false;
    minor = m.captured(1).toInt();
    patch = m.captured(2).toInt();
    return true;
}

bool modernForgeSupported(const QString &mc) {
    int mi = 0, pa = 0;
    return parseMcVersion(mc, mi, pa) && mi >= 13;
}

QString neoForgePrefix(const QString &mc) {
    int mi = 0, pa = 0;
    if (!parseMcVersion(mc, mi, pa)) return QString();
    if (mi < 20 || (mi == 20 && pa < 2)) return QString();   // antes de la 1.20.2 usaba otro formato (artefacto "forge")
    return QString("%1.%2.").arg(mi).arg(pa);
}

QString pickForgeVersion(const QByteArray &promotionsJson, const QString &mc) {
    const QJsonObject promos = QJsonDocument::fromJson(promotionsJson).object()["promos"].toObject();
    QString v = promos[mc + "-recommended"].toString();
    if (v.isEmpty()) v = promos[mc + "-latest"].toString();
    return v;
}

QString pickNeoForgeVersion(const QByteArray &metadataXml, const QString &mc) {
    const QString prefix = neoForgePrefix(mc);
    if (prefix.isEmpty()) return QString();
    QString bestStable, bestAny;
    QXmlStreamReader xml(metadataXml);
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement() || xml.name() != QLatin1String("version")) continue;
        const QString v = xml.readElementText().trimmed();
        if (!v.startsWith(prefix)) continue;
        if (bestAny.isEmpty() || compareDotted(v, bestAny) > 0) bestAny = v;
        if (!v.contains('-') && (bestStable.isEmpty() || compareDotted(v, bestStable) > 0)) bestStable = v;
    }
    return bestStable.isEmpty() ? bestAny : bestStable;
}

QString loaderInstallerUrl(int loader, const QString &mc, const QString &ver) {
    if (loader == LoaderNeoForge)
        return QString("https://maven.neoforged.net/releases/net/neoforged/neoforge/%1/neoforge-%1-installer.jar").arg(ver);
    return QString("https://maven.minecraftforge.net/net/minecraftforge/forge/%1-%2/forge-%1-%2-installer.jar").arg(mc, ver);
}

QString expectedVersionId(int loader, const QString &mc, const QString &ver) {
    return loader == LoaderNeoForge ? "neoforge-" + ver : mc + "-forge-" + ver;
}

QString installedLoaderVersion(const QString &root, int loader, const QString &mc) {
    QString best;
    const QDir vers(root + "/versions");
    for (const QString &id : vers.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QString ver;
        if (loader == LoaderNeoForge) {
            if (!id.startsWith("neoforge-")) continue;
            ver = id.mid(9);
        } else {
            const QString marker = mc + "-forge-";
            if (!id.startsWith(marker)) continue;
            ver = id.mid(marker.size());
        }
        QFile f(vers.filePath(id + "/" + id + ".json"));
        if (!f.open(QIODevice::ReadOnly)) continue;
        if (QJsonDocument::fromJson(f.readAll()).object()["inheritsFrom"].toString() != mc) continue;
        if (best.isEmpty() || compareDotted(ver, best) > 0) best = ver;
    }
    return best;
}

QString readInstallerVersionId(const QString &installerJar) {
    QProcess p;
    p.start("unzip", {"-p", installerJar, "install_profile.json"});
    if (!p.waitForFinished(20000) || p.exitCode() != 0) return QString();
    const QJsonObject o = QJsonDocument::fromJson(p.readAllStandardOutput()).object();
    QString id = o["version"].toString();                        // formato moderno (1.13+)
    if (id.isEmpty()) id = o["versionInfo"].toObject()["id"].toString();   // formato viejo
    return id;
}
