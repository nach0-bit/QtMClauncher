#include "ui/ServerDialog.h"
#include "core/Http.h"
#include "core/Worker.h"
#include "utils/FileManager.h"
#include "utils/JavaFinder.h"
#include <QtNetwork>
#include <memory>

static QString dashedUuid(const QString &u) {
    return u.mid(0, 8) + "-" + u.mid(8, 4) + "-" + u.mid(12, 4) + "-" + u.mid(16, 4) + "-" + u.mid(20);
}

// Hasta la 1.7.5 la lista blanca es white-list.txt (solo nombres); desde la 1.7.6 es whitelist.json (con UUID).
static bool legacyWhitelist(const QString &ver) {
    static const QRegularExpression rx("^1\\.(\\d+)(?:\\.(\\d+))?");
    const QRegularExpressionMatch m = rx.match(ver);
    if (!m.hasMatch()) return false;
    const int minor = m.captured(1).toInt(), patch = m.captured(2).toInt();
    return minor < 7 || (minor == 7 && patch < 6);
}

static QString safeName(QString v) {
    v.replace(QRegularExpression("[^A-Za-z0-9._-]"), "_");
    if (v.isEmpty() || v.startsWith('.')) v.prepend('v');
    return v;
}

LocalServerDialog::LocalServerDialog(QWidget *parent, const QString &root, int maxRamMb,
                                     std::function<void(const QString &)> useAddr,
                                     std::function<void(bool, int)> stateCb)
    : QDialog(parent), rootDir(root), useAddress(std::move(useAddr)), stateChanged(std::move(stateCb)) {
    setWindowTitle("Servidor local");
    resize(780, 680);
    auto *lay = new QVBoxLayout(this);

    auto *intro = new QLabel("Un servidor oficial de Minecraft (el server.jar de Mojang) corriendo en tu PC, sin premium. "
                             "Por defecto solo podés entrar vos, desde esta misma PC.");
    intro->setWordWrap(true);
    lay->addWidget(intro);

    verBox = new QComboBox;
    ramBox = new QSpinBox;
    ramBox->setRange(512, qMax(1024, maxRamMb));
    ramBox->setSingleStep(256);
    ramBox->setSuffix(" MB");
    portBox = new QSpinBox;
    portBox->setRange(1024, 65535);
    auto *form = new QFormLayout;
    form->addRow("Versión", verBox);
    form->addRow("RAM del servidor", ramBox);
    form->addRow("Puerto", portBox);
    lay->addLayout(form);

    lanChk = new QCheckBox("Permitir conexiones desde la red local (por defecto solo esta PC)");
    lanNote = new QLabel("El modo no premium no verifica quién es cada jugador: con la red local activada, cualquiera que llegue a "
                         "tu PC puede entrar usando el nombre de alguien de la lista. No abras este puerto a internet.");
    lanNote->setWordWrap(true);
    lanNote->setObjectName("muted");
    lanNote->setVisible(false);
    lay->addWidget(lanChk);
    lay->addWidget(lanNote);

    lay->addWidget(new QLabel("Jugadores permitidos (lista blanca, uno por línea):"));
    wlEdit = new QPlainTextEdit;
    wlEdit->setMaximumHeight(84);
    wlEdit->setPlaceholderText("Tu nombre de usuario del launcher, por ejemplo");
    applyBtn = new QPushButton("Aplicar lista");
    applyBtn->setToolTip("Guarda la lista; si el servidor está corriendo, la recarga sin reiniciarlo");
    auto *wlRow = new QHBoxLayout;
    wlRow->addWidget(wlEdit, 1);
    wlRow->addWidget(applyBtn, 0, Qt::AlignTop);
    lay->addLayout(wlRow);

    console = new QPlainTextEdit;
    console->setObjectName("log");
    console->setReadOnly(true);
    console->setUndoRedoEnabled(false);
    console->setMaximumBlockCount(5000);
    lay->addWidget(console, 1);
    cmdEdit = new QLineEdit;
    cmdEdit->setPlaceholderText("Comando del servidor (ej: list, say hola, op NombreDeUsuario) y Enter");
    lay->addWidget(cmdEdit);

    status = new QLabel("Elegí una versión y tocá Iniciar.");
    status->setWordWrap(true);
    busyBar = new QProgressBar;
    busyBar->setRange(0, 0);
    busyBar->setTextVisible(false);
    busyBar->setFixedHeight(6);
    busyBar->setVisible(false);
    lay->addWidget(status);
    lay->addWidget(busyBar);

    startBtn = new QPushButton("Iniciar");
    useBtn = new QPushButton("Entrar con mi perfil");
    useBtn->setToolTip("Pone este servidor como \"Entrar al servidor\" de tu perfil; después tocá Jugar");
    folderBtn = new QPushButton("Abrir carpeta");
    auto *closeBtn = new QPushButton("Cerrar");
    // Sin esto, Enter en el cuadro de comandos también aprieta el botón por defecto del diálogo.
    for (QPushButton *b : {startBtn, applyBtn, useBtn, folderBtn, closeBtn}) b->setAutoDefault(false);
    auto *row = new QHBoxLayout;
    row->addWidget(startBtn);
    row->addWidget(useBtn);
    row->addWidget(folderBtn);
    row->addStretch(1);
    row->addWidget(closeBtn);
    lay->addLayout(row);

    QObject::connect(verBox, &QComboBox::currentIndexChanged, this, [this](int) { if (!loadingCfg) loadCfg(); });
    QObject::connect(lanChk, &QCheckBox::toggled, this, [this](bool on) { lanNote->setVisible(on); if (!loadingCfg) saveCfg(); });
    QObject::connect(ramBox, &QSpinBox::valueChanged, this, [this](int) { if (!loadingCfg) saveCfg(); });
    QObject::connect(portBox, &QSpinBox::valueChanged, this, [this](int) { if (!loadingCfg) saveCfg(); });
    QObject::connect(startBtn, &QPushButton::clicked, this, [this] {
        if (isRunning()) stopServer(); else startFlow();
    });
    QObject::connect(applyBtn, &QPushButton::clicked, this, [this] {
        QStringList names;
        QString err;
        if (!parseNames(names, err)) { QMessageBox::warning(this, "Lista blanca", err); return; }
        const QString dir = serverDir(verBox->currentText());
        saveCfg();
        writeServerFiles(dir, names, verBox->currentText());
        if (isRunning()) { proc->write("whitelist reload\n"); say("Lista aplicada y recargada en el servidor."); }
        else say("Lista guardada.");
    });
    QObject::connect(useBtn, &QPushButton::clicked, this, [this] {
        if (!isRunning()) return;
        if (useAddress) useAddress("127.0.0.1:" + QString::number(runningPort));
        say("Listo: este servidor quedó como \"Entrar al servidor\" de tu perfil. Cerrá esta ventana y tocá Jugar.");
    });
    QObject::connect(folderBtn, &QPushButton::clicked, this, [this] {
        const QString dir = serverDir(verBox->currentText());
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    QObject::connect(closeBtn, &QPushButton::clicked, this, [this] { hide(); });
    QObject::connect(cmdEdit, &QLineEdit::returnPressed, this, [this] {
        const QString c = cmdEdit->text().trimmed();
        if (c.isEmpty()) return;
        if (!isRunning()) { console->appendPlainText("(el servidor no está en marcha)"); return; }
        console->appendPlainText("> " + c);
        proc->write(c.toUtf8() + "\n");
        cmdEdit->clear();
    });
    updateUi();
}

QString LocalServerDialog::serverDir(const QString &ver) const { return rootDir + "/servers/" + safeName(ver); }
QString LocalServerDialog::cfgPath() const { return serverDir(verBox->currentText()) + "/qtmc-server.json"; }

void LocalServerDialog::say(const QString &s) { status->setText(s); }

// Primera IPv4 privada de la PC (192.168.x.x, 10.x.x.x o 172.16-31.x.x), la que se usa desde otros aparatos del wifi.
QString LocalServerDialog::lanAddress() const {
    QString fallback;
    for (const QHostAddress &a : QNetworkInterface::allAddresses()) {
        if (a.protocol() != QAbstractSocket::IPv4Protocol || a.isLoopback()) continue;
        const quint32 v = a.toIPv4Address();
        const bool priv = (v >> 24) == 10 || (v >> 16) == 0xC0A8 || ((v >> 20) == 0xAC1);
        if (priv) return a.toString();
        if (fallback.isEmpty() && (v >> 16) != 0xA9FE) fallback = a.toString();   // 169.254.x.x no sirve
    }
    return fallback;
}

void LocalServerDialog::refresh(const QJsonArray &versions, const QString &wanted, const QString &userName) {
    defaultUser = userName;
    if (isRunning() || busy) return;   // no tocar la lista con el servidor en marcha
    const QString before = verBox->currentText();
    const QString keep = before.isEmpty() ? wanted : before;
    loadingCfg = true;
    verBox->clear();
    urlOf.clear();
    for (const auto &v : versions) {
        const QJsonObject o = v.toObject();
        if (o["type"].toString() != "release") continue;
        const QString id = o["id"].toString();
        if (id.isEmpty() || urlOf.contains(id)) continue;
        urlOf[id] = o["url"].toString();
        verBox->addItem(id);
    }
    const QDir localVers(rootDir + "/versions");
    for (const QString &id : localVers.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (urlOf.contains(id)) continue;
        QFile f(localVers.filePath(id + "/" + id + ".json"));
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QJsonObject j = QJsonDocument::fromJson(f.readAll()).object();
        if (j.contains("inheritsFrom") || j["type"].toString() != "release") continue;   // Fabric/Quilt y snapshots no
        urlOf[id] = QString();
        verBox->addItem(id);
    }
    int idx = verBox->findText(keep);
    if (idx < 0) idx = verBox->findText(wanted);
    verBox->setCurrentIndex(idx >= 0 ? idx : 0);
    loadingCfg = false;
    if (verBox->currentText() != before) loadCfg();   // misma versión: se deja lo que ya está en pantalla
}

void LocalServerDialog::loadCfg() {
    if (verBox->currentText().isEmpty()) return;
    const bool prevLoading = loadingCfg;
    loadingCfg = true;
    QJsonObject o;
    QFile f(cfgPath());
    if (f.open(QIODevice::ReadOnly)) o = QJsonDocument::fromJson(f.readAll()).object();
    ramBox->setValue(o["ramMb"].toInt(1024));
    portBox->setValue(o["port"].toInt(25565));
    lanChk->setChecked(o["lan"].toBool(false));
    QStringList names;
    if (o.contains("whitelist")) {
        for (const auto &v : o["whitelist"].toArray()) names << v.toString();
    } else {
        static const QRegularExpression rx("^[A-Za-z0-9_]{3,16}$");
        if (rx.match(defaultUser).hasMatch()) names << defaultUser;
    }
    wlEdit->setPlainText(names.join('\n'));
    loadingCfg = prevLoading;
}

void LocalServerDialog::saveCfg() {
    if (verBox->currentText().isEmpty()) return;
    QStringList names;
    QString err;
    parseNames(names, err);
    QJsonObject o;
    o["ramMb"] = ramBox->value();
    o["port"] = portBox->value();
    o["lan"] = lanChk->isChecked();
    o["whitelist"] = QJsonArray::fromStringList(names);
    QDir().mkpath(serverDir(verBox->currentText()));
    QFile f(cfgPath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QJsonDocument(o).toJson());
}

// Lee la lista blanca del cuadro de texto. Devuelve false (con el motivo en error) si hay nombres inválidos.
bool LocalServerDialog::parseNames(QStringList &names, QString &error) const {
    static const QRegularExpression rx("^[A-Za-z0-9_]{3,16}$");
    names.clear();
    QStringList bad;
    QSet<QString> seen;
    for (const QString &raw : wlEdit->toPlainText().split('\n')) {
        const QString n = raw.trimmed();
        if (n.isEmpty()) continue;
        if (!rx.match(n).hasMatch()) { bad << n; continue; }
        if (seen.contains(n.toLower())) continue;
        seen.insert(n.toLower());
        names << n;
    }
    if (!bad.isEmpty()) {
        error = "Estos nombres no son válidos (3 a 16 caracteres: letras, números o _):\n\n" + bad.join("\n");
        return false;
    }
    return true;
}

void LocalServerDialog::writeServerFiles(const QString &dir, const QStringList &names, const QString &ver) {
    // Solo se tocan las claves que maneja el launcher; el resto de server.properties queda como esté.
    const QString props = dir + "/server.properties";
    writeProp(props, "server-port", QString::number(portBox->value()));
    writeProp(props, "online-mode", "false");
    writeProp(props, "white-list", "true");
    writeProp(props, "enforce-whitelist", "true");
    writeProp(props, "server-ip", lanChk->isChecked() ? QString() : QStringLiteral("127.0.0.1"));
    if (legacyWhitelist(ver)) {
        // El servidor viejo lee white-list.txt (un nombre por línea) y lo pasa a minúsculas solo.
        QDir().mkpath(dir);
        QFile lf(dir + "/white-list.txt");
        if (lf.open(QIODevice::WriteOnly | QIODevice::Truncate)) lf.write((names.join('\n') + "\n").toUtf8());
        return;
    }
    QJsonArray arr;
    for (const QString &n : names) {
        QJsonObject e;
        e["uuid"] = dashedUuid(offlineUuid(n));
        e["name"] = n;
        arr.append(e);
    }
    QDir().mkpath(dir);
    QFile f(dir + "/whitelist.json");
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QJsonDocument(arr).toJson());
}

bool LocalServerDialog::acceptEula(const QString &dir) {
    const QString eula = dir + "/eula.txt";
    if (readProp(eula, "eula") == "true") return true;
    const auto r = QMessageBox::question(this, "EULA de Minecraft",
        "Para correr un servidor de Minecraft tenés que aceptar el EULA de Mojang:\n\n"
        "https://aka.ms/MinecraftEULA\n\n"
        "Léelo y, si estás de acuerdo, tocá Sí. Si no, el servidor no se inicia.\n\n¿Aceptás el EULA?",
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (r != QMessageBox::Yes) return false;
    QDir().mkpath(dir);
    QFile f(eula);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    f.write("# Aceptado por el usuario desde QtMC Launcher (https://aka.ms/MinecraftEULA)\neula=true\n");
    return true;
}

void LocalServerDialog::startFlow() {
    if (busy) return;
    const QString ver = verBox->currentText();
    if (ver.isEmpty()) { say("No hay versiones para elegir (¿sin internet y sin versiones descargadas?)."); return; }
    QStringList names;
    QString err;
    if (!parseNames(names, err)) { QMessageBox::warning(this, "Lista blanca", err); return; }
    if (names.isEmpty()) {
        QMessageBox::warning(this, "Lista blanca", "La lista blanca está vacía y el servidor no dejaría entrar a nadie. Agregá al menos tu nombre de usuario.");
        return;
    }
    const QString dir = serverDir(ver);
    if (!acceptEula(dir)) { say("Sin aceptar el EULA no se puede iniciar el servidor."); return; }
    saveCfg();

    struct Prep { bool ok = false; QString error, java; };
    auto res = std::make_shared<Prep>();
    const QString url = urlOf.value(ver), root = rootDir, jar = dir + "/server.jar";
    busy = true;
    updateUi();
    say("Preparando el servidor...");
    QThread *t = QThread::create([this, res, ver, url, root, dir, jar] {
        Http http;
        auto post = [this](const QString &s) { QMetaObject::invokeMethod(this, [this, s] { say(s); }, Qt::QueuedConnection); };
        QByteArray data;
        QFile lf(root + "/versions/" + ver + "/" + ver + ".json");
        if (lf.open(QIODevice::ReadOnly)) {
            data = lf.readAll();
        } else if (!url.isEmpty()) {
            post("Consultando los datos de la versión...");
            if (!http.get(url, data)) { res->error = "No pude consultar la versión (¿sin internet?)."; return; }
        } else {
            res->error = "No encontré los datos de la versión " + ver + ".";
            return;
        }
        const QJsonObject j = QJsonDocument::fromJson(data).object();
        const QJsonObject srv = j["downloads"].toObject()["server"].toObject();
        const QString surl = srv["url"].toString(), ssha = srv["sha1"].toString();
        if (surl.isEmpty()) { res->error = "Mojang no publicó un servidor oficial para la " + ver + " (los hay desde la 1.2.5)."; return; }
        const QUrl u(surl);
        static const QStringList okHosts{"piston-data.mojang.com", "launcher.mojang.com"};
        if (u.scheme() != "https" || !okHosts.contains(u.host()) || ssha.size() != 40) {
            res->error = "La dirección del server.jar no parece de Mojang; por seguridad no la descargo.";
            return;
        }
        post("Descargando server.jar...");
        QDir().mkpath(dir);
        if (!fetchTask(http, Task{surl, jar, ssha})) { res->error = "No pude descargar o verificar el server.jar."; return; }
        const int req = j["javaVersion"].toObject()["majorVersion"].toInt(8);
        int fm = 0;
        QString java = pickJava(req, fm, root + "/runtimes");
        if (java.isEmpty()) {
            post(QString("Descargando Java %1 (hace falta para este servidor)...").arg(req));
            downloadJava(http, req, root, [post](const QString &s) { post(s); }, [](int, int) {});
            java = pickJava(req, fm, root + "/runtimes");
        }
        if (java.isEmpty()) { res->error = QString("No encontré Java %1 ni pude descargarlo.").arg(req); return; }
        res->java = java;
        res->ok = true;
    });
    QObject::connect(t, &QThread::finished, this, [this, res, dir, names, ver] {
        busy = false;
        if (!res->ok) {
            say(res->error);
            console->appendPlainText(res->error);
            updateUi();
            return;
        }
        writeServerFiles(dir, names, ver);
        launchProcess(res->java, dir);
    });
    QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

void LocalServerDialog::launchProcess(const QString &java, const QString &dir) {
    portBusy = false;
    stopping = false;
    lineBuf.clear();
    runningPort = portBox->value();
    runningLan = lanChk->isChecked();
    const int ram = ramBox->value();
    QProcess *p = new QProcess(this);
    proc = p;
    p->setWorkingDirectory(dir);
    p->setProcessChannelMode(QProcess::MergedChannels);
    QObject::connect(p, &QProcess::readyRead, this, [this, p] { onOutput(QString::fromUtf8(p->readAll())); });
    QObject::connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus) {
        if (p != proc) return;
        onFinished(code);
    });
    QObject::connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart || p != proc) return;
        console->appendPlainText("ERROR: no se pudo ejecutar Java (" + p->program() + ").");
        onFinished(-1);
    });
    console->appendPlainText("--- Iniciando el servidor en el puerto " + QString::number(runningPort)
                             + (runningLan ? " (accesible desde la red local) ---" : " (solo esta PC) ---"));
    p->start(java, {"-Xms" + QString::number(qMin(512, ram)) + "M", "-Xmx" + QString::number(ram) + "M", "-jar", "server.jar", "nogui"});
    say("Servidor iniciando... (la primera vez genera el mundo y tarda un rato)");
    if (stateChanged) stateChanged(true, runningPort);
    updateUi();
}

void LocalServerDialog::onOutput(const QString &text) {
    lineBuf += text;
    lineBuf.remove('\r');
    int nl;
    while ((nl = lineBuf.indexOf('\n')) >= 0) {
        const QString line = lineBuf.left(nl);
        lineBuf.remove(0, nl + 1);
        console->appendPlainText(line);
        if (line.contains("Done (") && line.contains("For help")) {
            const QString port = QString::number(runningPort);
            QString msg = "Servidor listo en 127.0.0.1:" + port + " (esta PC).";
            if (runningLan) {
                const QString ip = lanAddress();
                msg += ip.isEmpty() ? QString(" Red local activada.")
                                    : " Desde otros aparatos del wifi: " + ip + ":" + port + ".";
            } else {
                msg += " Red local desactivada: otros aparatos no pueden entrar.";
            }
            say(msg + " Para jugar acá tocá \"Entrar con mi perfil\" y después Jugar.");
        }
        if (line.contains("FAILED TO BIND") || line.contains("Address already in use")) portBusy = true;
    }
}

void LocalServerDialog::onFinished(int code) {
    if (!lineBuf.isEmpty()) { console->appendPlainText(lineBuf); lineBuf.clear(); }
    if (proc) { proc->deleteLater(); proc = nullptr; }
    const bool wasStopping = stopping;
    stopping = false;
    console->appendPlainText("--- Servidor detenido (código " + QString::number(code) + ") ---");
    if (portBusy) say("El puerto " + QString::number(runningPort) + " ya está en uso. Cambialo o cerrá lo que lo usa.");
    else if (code == 0 || wasStopping) say("Servidor detenido.");
    else say("El servidor terminó con error (código " + QString::number(code) + "). Mirá la consola.");
    if (stateChanged) stateChanged(false, 0);
    updateUi();
}

void LocalServerDialog::stopServer() {
    if (!isRunning() || stopping) return;
    stopping = true;
    say("Deteniendo el servidor (guarda el mundo antes de cerrar)...");
    QProcess *p = proc;
    p->write("stop\n");
    QTimer::singleShot(30000, p, [p] { if (p->state() != QProcess::NotRunning) p->terminate(); });
    QTimer::singleShot(40000, p, [p] { if (p->state() != QProcess::NotRunning) p->kill(); });
    updateUi();
}

void LocalServerDialog::shutdown() {
    if (!isRunning()) return;
    stopping = true;
    QProcess *p = proc;   // onFinished pone proc en nullptr, por eso se usa una copia local
    p->write("stop\n");
    if (!p->waitForFinished(20000)) {
        p->terminate();
        if (!p->waitForFinished(5000)) { p->kill(); p->waitForFinished(3000); }
    }
}

void LocalServerDialog::updateUi() {
    const bool run = isRunning();
    startBtn->setText(run ? (stopping ? "Deteniendo..." : "Detener") : "Iniciar");
    startBtn->setEnabled(!busy && !stopping);
    useBtn->setEnabled(run && !stopping);
    const bool edit = !run && !busy;
    verBox->setEnabled(edit);
    ramBox->setEnabled(edit);
    portBox->setEnabled(edit);
    lanChk->setEnabled(edit);
    busyBar->setVisible(busy);
}
