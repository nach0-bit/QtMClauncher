#include "utils/BugReport.h"

static QString javaVersionOf(const QString &java) {
    QProcess pr;
    pr.setProcessChannelMode(QProcess::MergedChannels);
    pr.start(java, {"-version"});
    if (!pr.waitForFinished(5000)) { pr.kill(); pr.waitForFinished(1000); return "no se pudo ejecutar"; }
    return QString::fromUtf8(pr.readAll()).trimmed();
}

static QString lastLog(const QString &root, int maxLines) {
    const QFileInfoList logs = QDir(root + "/logs").entryInfoList({"*.log"}, QDir::Files, QDir::Time);
    if (logs.isEmpty()) return "(todavía no hay logs)";
    QFile f(logs.first().absoluteFilePath());
    if (!f.open(QIODevice::ReadOnly)) return "(no se pudo leer el log)";
    if (f.size() > 512 * 1024) f.seek(f.size() - 512 * 1024);
    QStringList lines = QString::fromUtf8(f.readAll()).split('\n');
    if (lines.size() > maxLines) lines = lines.mid(lines.size() - maxLines);
    return lines.join('\n').right(45000);
}

QString sanitizeForSharing(QString s, const Profile &p) {
    const QString home = QDir::homePath();
    if (home.size() > 1) {
        s.replace(home, "~");
        s.replace(QDir::toNativeSeparators(home), "~");
    }
    if (p.user.size() >= 3 && p.user != "Player")   // "Player" es el nombre por defecto, no es un dato personal
        s.replace(QRegularExpression("(?<![A-Za-z0-9_])" + QRegularExpression::escape(p.user) + "(?![A-Za-z0-9_])"), "<jugador>");
    if (!p.server.isEmpty()) s.replace(p.server, "<servidor>");
    s.replace(QRegularExpression("\\b(?:\\d{1,3}\\.){3}\\d{1,3}\\b"), "<ip>");
    return s;
}

void bugReportDialog(QWidget *parent, const QString &root, const Profile &p, const QString &lastJava) {
    const QString java = lastJava.isEmpty() ? p.java : lastJava;
    static const char *loaders[] = {"Vanilla", "Fabric", "Quilt", "Forge", "NeoForge"};
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const QString javaInfo = javaVersionOf(java);
    QApplication::restoreOverrideCursor();

    QString r;
    r += "### Descripción\n\n<!-- Contá qué hiciste, qué esperabas y qué pasó -->\n\n";
    r += "### Entorno\n\n";
    r += "- Launcher: QtMC Launcher 1.0 (Qt " + QString::fromLatin1(qVersion()) + ")\n";
    r += "- SO: " + QSysInfo::prettyProductName() + " / " + QSysInfo::kernelType() + " " + QSysInfo::kernelVersion()
         + " (" + QSysInfo::currentCpuArchitecture() + ")\n";
    r += "- Minecraft: " + p.version + " (" + loaders[qBound(0, p.loader, 4)] + ")\n";
    r += "- RAM máxima: " + QString::number(p.ramMb) + " MB\n";
    r += "- Java " + QString(lastJava.isEmpty() ? "configurado" : "usado en la última partida") + ": `" + java + "`\n";
    r += "\n```\n" + javaInfo + "\n```\n\n";
    r += "### Últimas líneas del log\n\n````text\n" + lastLog(root, 150) + "\n````\n";
    r = sanitizeForSharing(r, p);

    QDialog dlg(parent);
    dlg.setWindowTitle("Reportar un problema");
    dlg.resize(720, 560);
    auto *lay = new QVBoxLayout(&dlg);
    auto *info = new QLabel("Revisalo antes de publicarlo. Se ocultan tu carpeta personal, tu nombre de jugador y las IPs, "
                            "pero el log puede tener otros datos.");
    info->setWordWrap(true);
    auto *edit = new QPlainTextEdit(r);
    auto *row = new QHBoxLayout;
    auto *copy = new QPushButton("Copiar para GitHub");
    auto *close = new QPushButton("Cerrar");
    row->addStretch(1);
    row->addWidget(copy);
    row->addWidget(close);
    lay->addWidget(info);
    lay->addWidget(edit, 1);
    lay->addLayout(row);
    QObject::connect(copy, &QPushButton::clicked, &dlg, [edit, copy] {
        QGuiApplication::clipboard()->setText(edit->toPlainText());
        copy->setText("Copiado");
    });
    QObject::connect(close, &QPushButton::clicked, &dlg, &QDialog::accept);
    dlg.exec();
}
