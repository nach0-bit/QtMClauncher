#include "utils/Updater.h"

#ifndef QTMC_COMMIT
#define QTMC_COMMIT ""
#endif
#ifndef QTMC_CHANNEL
#define QTMC_CHANNEL ""
#endif

static const QString kRepo = QStringLiteral("nach0-bit/QtMClauncher");

QString normalizeChannel(const QString &c) {
    return c.trimmed().toLower() == "nightly" ? QStringLiteral("nightly") : QStringLiteral("stable");
}

QString installedCommit() { return QString::fromLatin1(QTMC_COMMIT).trimmed(); }

QString installedChannel() {
    const QString c = QString::fromLatin1(QTMC_CHANNEL).trimmed().toLower();
    return (c == "stable" || c == "nightly") ? c : QString();
}

// Último commit de una rama por el protocolo git de GitHub (la misma consulta que hace "git clone").
// A diferencia de la API, no tiene el límite de 60 consultas por hora por IP.
static QString shaFromGitRefs(Http &http, const QString &branch) {
    QByteArray data;
    if (!http.get(QStringLiteral("https://github.com/%1.git/info/refs?service=git-upload-pack").arg(kRepo), data)) return QString();
    // Cada línea es "<4 dígitos de largo><sha de 40 hex> refs/heads/<rama>".
    const QRegularExpression rx("([0-9a-f]{40}) refs/heads/" + QRegularExpression::escape(branch) + "(?![A-Za-z0-9_./-])");
    const QRegularExpressionMatch m = rx.match(QString::fromLatin1(data));
    return m.hasMatch() ? m.captured(1) : QString();
}

QString installMethod() {
    QFile f(QCoreApplication::applicationDirPath() + "/install-method");
    if (!f.open(QIODevice::ReadOnly)) return QString();
    const QString m = QString::fromUtf8(f.readLine()).trimmed();
    return (m == "binary" || m == "source") ? m : QString();
}

LauncherUpdate fetchLauncherUpdate(Http &http, const QString &channel) {
    LauncherUpdate r;
    r.branch = normalizeChannel(channel);
    QString sha;
    QByteArray data;
    // 1) API de GitHub: trae también el mensaje del commit.
    if (http.get(QStringLiteral("https://api.github.com/repos/%1/commits/%2").arg(kRepo, r.branch), data)) {
        const QJsonObject o = QJsonDocument::fromJson(data).object();
        sha = o["sha"].toString();
        r.latestMsg = o["commit"].toObject()["message"].toString().section('\n', 0, 0).trimmed();
    }
    // 2) Si la API falla (límite por IP, bloqueo, etc.), el protocolo git.
    if (sha.size() < 7) { sha = shaFromGitRefs(http, r.branch); r.latestMsg.clear(); }
    if (sha.size() < 7) return r;
    r.ok = true;
    r.latestSha = sha;
    const QString mine = installedCommit();
    if (mine.isEmpty()) { r.noBuildInfo = true; return r; }
    r.channelChange = installedChannel() != r.branch;
    r.available = r.channelChange || sha.compare(mine, Qt::CaseInsensitive) != 0;
    return r;
}

QString updateShellCommand(const QString &channel) {
    // El canal pasa por normalizeChannel: solo puede ser "stable" o "nightly" (nada de la config llega crudo al shell).
    const QString b = normalizeChannel(channel);
    QString cmd = QStringLiteral("curl -fsSL https://raw.githubusercontent.com/%1/refs/heads/%2/Install.sh | bash -s -- --branch %2")
                      .arg(kRepo, b);
    // Se reinstala con el mismo método que se usó la primera vez; si no se sabe, el instalador pregunta.
    const QString m = installMethod();
    if (m == "binary") cmd += " --binary";
    else if (m == "source") cmd += " --build";
    return cmd;
}

bool runUpdateInTerminal(const QString &channel) {
#ifdef Q_OS_LINUX
    const QString script = updateShellCommand(channel)
                           + QStringLiteral("; echo; read -rp 'Listo. Cerrá y volvé a abrir QtMC Launcher. Enter para cerrar esta ventana...' _");
    struct Term { QString exe; QStringList pre; };
    QList<Term> terms;
    const QString envTerm = qEnvironmentVariable("TERMINAL");
    if (!envTerm.isEmpty()) terms.append({envTerm, {"-e"}});
    terms << Term{"kitty", {}} << Term{"foot", {}} << Term{"alacritty", {"-e"}} << Term{"wezterm", {"start", "--"}}
          << Term{"konsole", {"-e"}} << Term{"gnome-terminal", {"--"}} << Term{"xfce4-terminal", {"-x"}}
          << Term{"x-terminal-emulator", {"-e"}} << Term{"xterm", {"-e"}};
    for (const Term &t : terms) {
        const QString bin = QStandardPaths::findExecutable(t.exe);
        if (bin.isEmpty()) continue;
        QStringList args = t.pre;
        args << "bash" << "-c" << script;
        if (QProcess::startDetached(bin, args)) return true;
    }
    return false;
#else
    Q_UNUSED(channel);
    return false;
#endif
}
