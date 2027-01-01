#include "ui/MainWindow.h"
#include "mods/ModManager.h"
#include "mods/Modrinth.h"
#include "ui/Dialogs.h"
#include "ui/ServerDialog.h"
#include "ui/PluginsPage.h"
#include "models/Loader.h"
#include "ui/Theme.h"
#include "utils/BugReport.h"
#include "utils/FileManager.h"
#include "utils/Updater.h"
#include <algorithm>
#ifdef Q_OS_WIN
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#ifdef Q_OS_WIN
static int totalRamMb() {
    MEMORYSTATUSEX m;
    m.dwLength = sizeof(m);
    if (GlobalMemoryStatusEx(&m)) return int(m.ullTotalPhys / (1024 * 1024));
    return 8192;
}
#else
static int totalRamMb() {
    QFile f("/proc/meminfo");
    if (f.open(QIODevice::ReadOnly)) {
        const QList<QByteArray> parts = f.readLine().simplified().split(' ');
        if (parts.size() >= 2) return int(parts[1].toLongLong() / 1024);
    }
    return 8192;
}
#endif

QIcon makeAppIcon() {
    QPixmap pm(128, 128);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            const int n = ((x * 73856093) ^ (y * 19349663)) % 5;
            QColor c = y < 2 ? QColor(70 + n * 6, 160 + n * 7, 60 + n * 4) : QColor(132 + n * 5, 96 + n * 4, 66 + n * 3);
            if (y == 2 && (x * 3 + n) % 4 == 0) c = QColor(70 + n * 6, 160 + n * 7, 60 + n * 4);
            p.fillRect(x * 16, y * 16, 16, 16, c);
        }
    }
    p.setPen(QColor(40, 30, 20));
    p.drawRect(0, 0, 127, 127);
    p.end();
    return QIcon(pm);
}


MainWindow::MainWindow(QSettings &cfg, Worker &worker, Store &store)
    : cfg(cfg), worker(worker), store(store) {
    buildUi();
    connectWorker();
    connectProfiles();
    connectContent();
    connectPlay();
    refreshProfiles();
    loadProfile(store.current);
    notifier = std::make_unique<Notifier>(this, makeAppIcon());
    setAcceptDrops(true);
    qApp->installEventFilter(this);
    QTimer::singleShot(2500, this, [this] { checkUpdatesInBackground(); });
    QTimer::singleShot(4000, this, [this] { checkLauncherUpdate(false); });
}

static QString formatPlayTime(qint64 s) {
    if (s <= 0) return QStringLiteral("0 min");
    if (s < 60) return QStringLiteral("menos de 1 min");
    const qint64 m = s / 60, h = m / 60;
    if (h == 0) return QString("%1 min").arg(m);
    return QString("%1 h %2 min").arg(h).arg(m % 60);
}

static QString formatLastPlayed(qint64 ts) {
    if (ts <= 0) return QStringLiteral("nunca");
    const QDateTime dt = QDateTime::fromSecsSinceEpoch(ts);
    const qint64 days = dt.date().daysTo(QDate::currentDate());
    const QString hm = dt.time().toString("HH:mm");
    if (days == 0) return "hoy " + hm;
    if (days == 1) return "ayer " + hm;
    return dt.toString("dd/MM/yyyy") + " " + hm;
}

void MainWindow::buildUi() {
    setWindowTitle("QtMC Launcher");
    resize(1060, 700);
    setMinimumSize(940, 620);
    profCombo = new QComboBox;
    newBtn = new QPushButton("Nuevo");
    renBtn = new QPushButton("Renombrar");
    cloneBtn = new QPushButton("Clonar");
    delBtn = new QPushButton("Eliminar");
    user = new QLineEdit;
    user->setMaxLength(16);
    ver = new QComboBox;
    snap = new QCheckBox("Mostrar snapshots / betas / alphas");
    loader = new QComboBox;
    loader->addItems({"Vanilla", "Fabric", "Quilt", "Forge", "NeoForge"});
    loaderVer = new QLineEdit;
    loaderVer->setPlaceholderText("Versión (vacío = automática)");
    loaderVer->setToolTip("Forge/NeoForge: la versión exacta a usar, por ejemplo 47.2.0. Vacío = la recomendada; queda fijada la primera vez que se instala.");
    loaderVer->setVisible(false);
    ram = new QSlider(Qt::Horizontal);
    maxRam = std::max(1024, totalRamMb());
    ram->setRange(512, maxRam);
    ram->setSingleStep(256);
    ramLbl = new QLabel;
    QObject::connect(ram, &QSlider::valueChanged, this, [this] { updRam(); });
    autoJava = new QCheckBox("Java automático según la versión (descarga Temurin si falta)");
    java = new QLineEdit;
    preset = new QComboBox;
    preset->addItems({"Ninguno (por defecto de Java)",
                      "Equilibrado (G1GC, menos tirones)",
                      "Aikar (G1GC afinado, para 4 GB o más)",
                      "CPU modesto / Legacy (SerialGC)"});
    extra = new QLineEdit;
    extra->setPlaceholderText("ej: -XX:+UseZGC -Dsun.java2d.opengl=true");
    customJarEdit = new QLineEdit;
    customJarEdit->setPlaceholderText("vacío = usar client.jar oficial de la versión");
    customJarBrowseBtn = new QPushButton("Elegir...");
    customJarClearBtn = new QPushButton("Limpiar");
    customJarBrowseBtn->setProperty("small", true);
    customJarClearBtn->setProperty("small", true);
    resW = new QSpinBox;
    resH = new QSpinBox;
    for (QSpinBox *sb : {resW, resH}) { sb->setRange(0, 7680); sb->setSpecialValueText("auto"); }
    fullChk = new QCheckBox("Pantalla completa");
    serverEdit = new QLineEdit;
    serverEdit->setPlaceholderText("ej: mc.ejemplo.com:25565 (vacío = menú principal)");
    wrapperEdit = new QLineEdit;
    wrapperEdit->setPlaceholderText("ej: gamemoderun   o   mangohud --dlsym");
    envEdit = new QLineEdit;
#ifdef Q_OS_WIN
    envEdit->setPlaceholderText("NOMBRE=valor (varias separadas por espacios)");
#else
    envEdit->setPlaceholderText("ej: DRI_PRIME=1 __GL_THREADED_OPTIMIZATIONS=1");
#endif
    manageBtn = new QPushButton("Gestionar mods");
    worldsBtn = new QPushButton("Mundos y backups");
    logsBtn = new QPushButton("Abrir carpeta de logs");
    modpackBtn = new QPushButton("Modpacks (.mrpack)");
    perfBtn = new QPushButton("Pack de rendimiento (Fabric)");
    skinsBtn = new QPushButton("Skins");
    shadersBtn = new QPushButton("Shaders");
    lowBtn = new QPushButton("Ajustes para PC modesta");
    serversBtn = new QPushButton("Servidores");
    localServerBtn = new QPushButton;
    exportBtn = new QPushButton("Exportar .mrpack");
    modsBtn = new QPushButton("Abrir carpeta de mods");
    jarmodsBtn = new QPushButton("Jar mods (Legacy)");
    modrinthBtn = new QPushButton("Buscar en Modrinth");
    play = new QPushButton("Jugar");
    play->setMinimumHeight(40);
    bar = new QProgressBar;
    logBox = new LogView;
    chkMods = new QCheckBox("Revisar mods antes de jugar (avisa de duplicados y dependencias faltantes)");
    chkMods->setChecked(cfg.value("checkmods", true).toBool());
    chkBackup = new QCheckBox("Backup automático de mundos al jugar (guarda los últimos 5 de cada mundo)");
    chkBackup->setChecked(cfg.value("autobackup", false).toBool());
    darkChk = new QCheckBox("Tema oscuro");
    darkChk->setChecked(cfg.value("dark", true).toBool());

    setObjectName("root");
    setAttribute(Qt::WA_StyledBackground, true);
    play->setObjectName("play");
    play->setMinimumHeight(52);
    play->setCursor(Qt::PointingHandCursor);
    bar->setTextVisible(false);
    bar->setFixedHeight(6);
    snap->setText("Mostrar snapshots y betas");
    autoJava->setText("Java automático (descarga Temurin si falta)");
    chkMods->setText("Revisar mods antes de jugar");
    chkMods->setToolTip("Avisa de mods duplicados y dependencias que faltan (Fabric/Quilt)");
    chkBackup->setText("Backup automático de mundos al jugar");
    chkBackup->setToolTip("Guarda los últimos 5 backups de cada mundo que cambió");
    auto section = [](const QString &t) {
        auto *l = new QLabel(t);
        l->setObjectName("section");
        return l;
    };
    for (QPushButton *b : {newBtn, cloneBtn, renBtn, delBtn}) b->setProperty("small", true);
    auto card = [](QPushButton *b, const QString &text) {
        b->setObjectName("card");
        b->setText(text);
        b->setMinimumHeight(60);
        b->setCursor(Qt::PointingHandCursor);
    };
    card(modrinthBtn, "Buscar en Modrinth\nMods, shaders y resource packs");
    card(manageBtn, "Gestionar mods\nActivar, desactivar y actualizar");
    card(perfBtn, "Pack de rendimiento\nSodium, Lithium y más (Fabric)");
    card(modsBtn, "Carpeta de mods\nAbrir en el explorador");
    card(jarmodsBtn, "Jar mods (Legacy)\nAbrir carpeta jarmods/ (<= 1.5.2)");
    card(skinsBtn, "Skins\nSkin y capa en modo offline");
    card(shadersBtn, "Shaders\nIris y packs de shaders");
    card(modpackBtn, "Modpacks\nImportar .mrpack o buscar en Modrinth");
    card(exportBtn, "Exportar perfil\nComo modpack .mrpack");
    card(worldsBtn, "Mundos y backups\nCopias de seguridad de tus mundos");
    card(serversBtn, "Servidores\nPing, jugadores y acceso");
    card(localServerBtn, "Servidor local\nUn servidor no premium en tu PC");
    card(logsBtn, "Carpeta de logs\nRegistro de cada partida");


    auto *side = new QWidget;
    side->setObjectName("sidebar");
    side->setAttribute(Qt::WA_StyledBackground, true);
    side->setFixedWidth(270);
    auto *sl = new QVBoxLayout(side);
    sl->setContentsMargins(20, 20, 20, 20);
    sl->setSpacing(6);
    auto *brand = new QLabel("QtMC");
    brand->setObjectName("brand");
    auto *tagline = new QLabel("Launcher de Minecraft");
    tagline->setObjectName("muted");
    sl->addWidget(brand);
    sl->addWidget(tagline);
    sl->addSpacing(12);
    auto *sideCfg = new QWidget;
    auto *cl = new QVBoxLayout(sideCfg);
    cl->setContentsMargins(0, 0, 0, 0);
    cl->setSpacing(6);
    cl->addWidget(section("PERFIL"));
    cl->addWidget(profCombo);
    auto *profBtns = new QGridLayout;
    profBtns->setSpacing(6);
    profBtns->addWidget(newBtn, 0, 0);
    profBtns->addWidget(cloneBtn, 0, 1);
    profBtns->addWidget(renBtn, 1, 0);
    profBtns->addWidget(delBtn, 1, 1);
    cl->addLayout(profBtns);
    cl->addWidget(section("JUGADOR (OFFLINE)"));
    cl->addWidget(user);
    cl->addWidget(section("VERSIÓN"));
    cl->addWidget(ver);
    cl->addWidget(snap);
    cl->addWidget(section("LOADER"));
    cl->addWidget(loader);
    cl->addWidget(loaderVer);
    QObject::connect(loader, &QComboBox::currentIndexChanged, this, [this](int i) {
        loaderVer->setVisible(isForgeLike(i));
        loaderVer->clear();   // la versión de un loader no sirve para otro
    });
    formBox.ws << sideCfg;
    sl->addWidget(sideCfg);
    playInfo = new QLabel;
    playInfo->setObjectName("muted");
    playInfo->setWordWrap(true);
    sl->addWidget(playInfo);
    sl->addStretch(1);
    sl->addWidget(darkChk);
    sl->addSpacing(4);
    sl->addWidget(bar);
    sl->addSpacing(6);
    sl->addWidget(play);

    tabs = new QTabWidget;
    tabs->setDocumentMode(true);
    auto newPage = [this](const QString &title) -> QVBoxLayout * {
        auto *page = new QWidget;
        auto *l = new QVBoxLayout(page);
        l->setContentsMargins(4, 14, 4, 4);
        l->setSpacing(14);
        formBox.ws << page;
        tabs->addTab(page, title);
        return l;
    };

    auto *pgGame = newPage("Juego");
    auto *gScreen = new QGroupBox("Pantalla");
    auto *fScreen = new QFormLayout(gScreen);
    auto *resRow = new QHBoxLayout;
    resRow->addWidget(resW);
    resRow->addWidget(new QLabel("×"));
    resRow->addWidget(resH);
    resRow->addWidget(fullChk);
    resRow->addStretch(1);
    fScreen->addRow("Resolución", resRow);
    pgGame->addWidget(gScreen);
    auto *gNet = new QGroupBox("Conexión");
    auto *fNet = new QFormLayout(gNet);
    fNet->addRow("Entrar al servidor", serverEdit);
    pgGame->addWidget(gNet);
    auto *gLaunch = new QGroupBox("Lanzamiento");
    auto *fLaunch = new QFormLayout(gLaunch);
    fLaunch->addRow("Comando previo", wrapperEdit);
    fLaunch->addRow("Variables de entorno", envEdit);
#ifdef Q_OS_WIN
    // gamemode, mangohud y compañía son de Linux: en Windows no se muestra el campo.
    fLaunch->labelForField(wrapperEdit)->hide();
    wrapperEdit->hide();
#endif
    auto *customJarRow = new QHBoxLayout;
    customJarRow->addWidget(customJarEdit, 1);
    customJarRow->addWidget(customJarBrowseBtn);
    customJarRow->addWidget(customJarClearBtn);
    fLaunch->addRow("Custom client.jar", customJarRow);
    pgGame->addWidget(gLaunch);
    pgGame->addStretch(1);

    auto *pgPerf = newPage("Rendimiento");
    auto *gMem = new QGroupBox("Memoria");
    auto *fMem = new QFormLayout(gMem);
    auto *ramRow = new QHBoxLayout;
    ramRow->addWidget(ram, 1);
    ramRow->addWidget(ramLbl);
    fMem->addRow("RAM máxima", ramRow);
    pgPerf->addWidget(gMem);
    auto *gJava = new QGroupBox("Java");
    auto *fJava = new QFormLayout(gJava);
    fJava->addRow("", autoJava);
    fJava->addRow("Ruta de Java", java);
    fJava->addRow("Optimización JVM", preset);
    fJava->addRow("Args JVM extra", extra);
    pgPerf->addWidget(gJava);
    pgPerf->addWidget(lowBtn, 0, Qt::AlignLeft);
    pgPerf->addStretch(1);

    auto *pgContent = newPage("Contenido");
    auto *grid = new QGridLayout;
    grid->setSpacing(10);
    QPushButton *cards[] = {modrinthBtn, manageBtn, perfBtn, modsBtn, jarmodsBtn, skinsBtn, shadersBtn, modpackBtn, exportBtn};
    for (int i = 0; i < 9; ++i) grid->addWidget(cards[i], i / 2, i % 2);
    pgContent->addLayout(grid);
    pgContent->addStretch(1);

    auto *pgWorlds = newPage("Mundos y red");
    auto *grid2 = new QGridLayout;
    grid2->setSpacing(10);
    grid2->addWidget(worldsBtn, 0, 0);
    grid2->addWidget(serversBtn, 0, 1);
    grid2->addWidget(logsBtn, 1, 0);
    auto *bugBtn = new QPushButton;
    card(bugBtn, "Reportar un problema\nResumen listo para GitHub Issues");
    QObject::connect(bugBtn, &QPushButton::clicked, this, [this] {
        storeCurrent();
        bugReportDialog(this, worker.root, store.list[store.current], lastJava);
    });
    grid2->addWidget(bugBtn, 1, 1);
    grid2->addWidget(localServerBtn, 2, 0);
    pgWorlds->addLayout(grid2);
    auto *gSafe = new QGroupBox("Seguridad y copias");
    auto *vSafe = new QVBoxLayout(gSafe);
    vSafe->addWidget(chkMods);
    vSafe->addWidget(chkBackup);
    pgWorlds->addWidget(gSafe);
    pgWorlds->addStretch(1);

    tabs->addTab(buildAppearancePage(), "Apariencia");

    auto *pgPlugins = newPage("Plugins");
    plugins = new PluginsPage(worker.root + "/plugins", cfg);
    pgPlugins->addWidget(plugins, 1);

    auto *logPage = new QWidget;
    auto *ll = new QVBoxLayout(logPage);
    ll->setContentsMargins(4, 14, 4, 4);
    ll->addWidget(logBox, 1);
    tabs->addTab(logPage, "Registro");
    QObject::connect(logBox->uploadButton(), &QPushButton::clicked, this, [this] { uploadLogToMclogs(); });

    PluginManager &pm = plugins->manager();
    pm.onLog = [this](const QString &line) { logLine(line); };
    pm.onMessage = [this](const QString &text) {
        QMessageBox box(QMessageBox::Information, "Plugin", text, QMessageBox::Ok, this);
        box.setTextFormat(Qt::PlainText);
        box.exec();
    };
    pm.profileInfo = [this] { return store.list.isEmpty() ? QVariantMap() : pluginProfile(store.list[store.current]); };
    // Se cargan cuando la ventana ya está armada y el perfil elegido.
    QTimer::singleShot(0, this, [this] { plugins->manager().reload(); });

    auto *rootLay = new QHBoxLayout(this);
    rootLay->setContentsMargins(0, 0, 0, 0);
    rootLay->setSpacing(0);
    rootLay->addWidget(side);
    auto *right = new QWidget;
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(22, 14, 22, 18);
    rl->addWidget(tabs);
    rootLay->addWidget(right, 1);

}

void MainWindow::updRam() {
    ramLbl->setText(QString("%1 MB (%2 GB)").arg(ram->value()).arg(ram->value() / 1024.0, 0, 'f', 1));
}

void MainWindow::markRunning(bool on) {
        play->setProperty("running", on);
        play->style()->unpolish(play);
        play->style()->polish(play);
}

void MainWindow::logLine(const QString &m) {
        logBox->append(m);
        if (logFile.isOpen()) { logFile.write(m.toUtf8() + "\n"); logFile.flush(); }
}

void MainWindow::connectWorker() {
    QObject::connect(&worker, &Worker::log, logBox, [this](const QString &m) { logLine(m); });
    QObject::connect(&worker, &Worker::progress, bar, [this](int a, int b) { bar->setMaximum(b); bar->setValue(a); });
    QObject::connect(&worker, &Worker::notice, this, [this](const QString &title, const QString &text) { notifier->show(title, text); });
    QObject::connect(&worker, &Worker::javaResolved, this, [this](const QString &j) { lastJava = j; });
    QObject::connect(&worker, &Worker::gameStarted, this, [this] {
        sessionStart = QDateTime::currentSecsSinceEpoch();
        sessionDir = store.list[store.current].dir;
    });
    QObject::connect(&worker, &Worker::gameStopped, this, [this] {
        const qint64 secs = sessionStart > 0 ? qMax<qint64>(0, QDateTime::currentSecsSinceEpoch() - sessionStart) : 0;
        recordSession();
        updatePlayInfo();   // puente: vuelve al texto normal
        for (const Profile &p : store.list) {
            if (p.dir != sessionDir) continue;
            QVariantMap e = pluginProfile(p);
            e["seconds"] = secs;
            plugins->manager().emitEvent("game_exit", e);
            break;
        }
    });
    QObject::connect(&worker, &Worker::gameCrashed, this, [this](int code) {
        QVariantMap e = pluginProfile(store.list[store.current]);
        e["code"] = code;
        plugins->manager().emitEvent("crash", e);
    });
    QObject::connect(&worker, &Worker::loaderResolved, this, [this](const QString &v) {
        // La primera vez queda fijada la versión elegida, para que una versión nueva de Forge no cambie el perfil sola.
        if (!isForgeLike(loader->currentIndex()) || !loaderVer->text().trimmed().isEmpty()) return;
        loaderVer->setText(v);
        storeCurrent();
        store.save();
    });
    QObject::connect(snap, &QCheckBox::toggled, this, [this] { fillVersions(); });
    QObject::connect(ver, &QComboBox::activated, [this](int) { wanted = ver->currentText(); });
    QObject::connect(&worker, &Worker::manifestReady, this, [this](QByteArray d) {
        versions = QJsonDocument::fromJson(d).object()["versions"].toArray();
        fillVersions();
        ensureVisible();
    });
}

void MainWindow::fillVersions() {
        QSignalBlocker blk(ver);
        ver->clear();
        QSet<QString> seen;
        const QDir localVers(worker.root + "/versions");
        for (const QString &id : localVers.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            if (QFile::exists(localVers.filePath(id + "/" + id + ".json"))) {
                ver->addItem(id, QString());
                seen.insert(id);
            }
        }
        for (const auto &v : versions) {
            const QJsonObject o = v.toObject();
            const QString id = o["id"].toString();
            if (seen.contains(id)) {
                const int idx = ver->findText(id);
                if (idx >= 0) ver->setItemData(idx, o["url"].toString());
                continue;
            }
            if (o["type"].toString() != "release" && !snap->isChecked()) continue;
            ver->addItem(id, o["url"].toString());
        }
        const int i = ver->findText(wanted);
        ver->setCurrentIndex(i >= 0 ? i : 0);
}

void MainWindow::ensureVisible() {
        if (!versions.isEmpty() && !wanted.isEmpty() && ver->findText(wanted) < 0 && !snap->isChecked())
            snap->setChecked(true);
}

void MainWindow::loadProfile(int idx) {
        const Profile p = store.list[idx];
        user->setText(p.user);
        loader->setCurrentIndex(p.loader);
        loaderVer->setText(p.loaderVersion);
        loaderVer->setVisible(isForgeLike(p.loader));
        ram->setValue(std::min(p.ramMb, maxRam));
        updRam();
        autoJava->setChecked(p.autoJava);
        java->setText(p.java);
        preset->setCurrentIndex(p.preset);
        extra->setText(p.extra);
        resW->setValue(p.width);
        resH->setValue(p.height);
        fullChk->setChecked(p.fullscreen);
        serverEdit->setText(p.server);
        wrapperEdit->setText(p.wrapper);
        envEdit->setText(p.envVars);
        customJarEdit->setText(p.customJar);
        wanted = p.version;
        fillVersions();
        ensureVisible();
        updatePlayInfo();
}

void MainWindow::storeCurrent() {
        if (store.list.isEmpty()) return;
        Profile &p = store.list[store.current];
        p.user = user->text().trimmed();
        if (!ver->currentText().isEmpty()) p.version = ver->currentText();
        p.loader = loader->currentIndex();
        p.loaderVersion = isForgeLike(p.loader) ? loaderVer->text().trimmed() : QString();
        p.ramMb = ram->value();
        p.java = java->text().trimmed().isEmpty() ? QStringLiteral("java") : java->text().trimmed();
        p.autoJava = autoJava->isChecked();
        p.preset = preset->currentIndex();
        p.extra = extra->text().trimmed();
        p.width = resW->value();
        p.height = resH->value();
        p.fullscreen = fullChk->isChecked();
        p.server = serverEdit->text().trimmed();
        p.wrapper = wrapperEdit->text().trimmed();
        p.envVars = envEdit->text().trimmed();
        p.customJar = customJarEdit->text().trimmed();
        store.save();
}

void MainWindow::refreshProfiles() {
        QSignalBlocker blk(profCombo);
        profCombo->clear();
        for (const Profile &p : store.list) profCombo->addItem(p.name);
        profCombo->setCurrentIndex(store.current);
}

void MainWindow::connectProfiles() {
    QObject::connect(profCombo, &QComboBox::activated, [this](int i) {
        if (i < 0 || i == store.current) return;
        storeCurrent();
        store.current = i;
        store.save();
        loadProfile(i);
    });
    QObject::connect(newBtn, &QPushButton::clicked, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, "Nuevo perfil", "Nombre del perfil:", QLineEdit::Normal, "", &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        if (store.nameTaken(name)) { logLine("Ya existe un perfil con ese nombre."); return; }
        storeCurrent();
        Profile np = store.list[store.current];
        np.name = name;
        np.dir = store.uniqueDir(name);
        np.playSeconds = 0;
        np.lastPlayed = 0;
        store.list << np;
        store.current = int(store.list.size()) - 1;
        store.save();
        refreshProfiles();
        loadProfile(store.current);
    });
    QObject::connect(renBtn, &QPushButton::clicked, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, "Renombrar perfil", "Nuevo nombre:", QLineEdit::Normal,
                                                   store.list[store.current].name, &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        if (store.nameTaken(name, store.current)) { logLine("Ya existe un perfil con ese nombre."); return; }
        store.list[store.current].name = name;
        store.save();
        refreshProfiles();
    });
    QObject::connect(cloneBtn, &QPushButton::clicked, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, "Clonar perfil", "Nombre del perfil nuevo:", QLineEdit::Normal,
                                                   store.list[store.current].name + " (copia)", &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        if (store.nameTaken(name)) { logLine("Ya existe un perfil con ese nombre."); return; }
        storeCurrent();
        Profile np = store.list[store.current];
        np.name = name;
        np.dir = store.uniqueDir(name);
        np.playSeconds = 0;
        np.lastPlayed = 0;
        const QString src = store.dirOf(store.list[store.current]);
        const QString dst = store.root + "/" + np.dir;
        formBox.setEnabled(false);
        play->setEnabled(false);
        logLine("Clonando '" + store.list[store.current].name + "' (puede tardar si hay mundos grandes)...");
        bool copied = false;
        runInThread([&] { copied = copyTree(src, dst); });
        formBox.setEnabled(true);
        play->setEnabled(true);
        if (!copied) { logLine("Falló la copia de algunos archivos; el perfil no se creó."); return; }
        store.list << np;
        store.current = int(store.list.size()) - 1;
        store.save();
        refreshProfiles();
        loadProfile(store.current);
        logLine("Perfil clonado: " + name);
    });
    QObject::connect(delBtn, &QPushButton::clicked, [this] {
        if (store.list.size() <= 1) { logLine("No se puede eliminar el único perfil."); return; }
        const QString name = store.list[store.current].name;
        if (QMessageBox::question(this, "Eliminar perfil",
                QString("¿Eliminar el perfil '%1'?\nSu carpeta (mundos, mods) no se borra del disco.").arg(name)) != QMessageBox::Yes)
            return;
        store.list.removeAt(store.current);
        store.current = std::max(0, store.current - 1);
        store.save();
        refreshProfiles();
        loadProfile(store.current);
    });

    QObject::connect(customJarBrowseBtn, &QPushButton::clicked, [this] {
        const QString f = QFileDialog::getOpenFileName(this, "Elegir client.jar personalizado", QString(), "Archivos JAR (*.jar)");
        if (!f.isEmpty()) customJarEdit->setText(f);
    });
    QObject::connect(customJarClearBtn, &QPushButton::clicked, [this] {
        customJarEdit->clear();
    });
}

void MainWindow::connectContent() {
    QObject::connect(modsBtn, &QPushButton::clicked, [this] {
        const QString d = store.dirOf(store.list[store.current]) + "/mods";
        QDir().mkpath(d);
        QDesktopServices::openUrl(QUrl::fromLocalFile(d));
    });
    QObject::connect(jarmodsBtn, &QPushButton::clicked, [this] {
        const QString d = store.dirOf(store.list[store.current]) + "/jarmods";
        QDir().mkpath(d);
        QDesktopServices::openUrl(QUrl::fromLocalFile(d));
    });
    QObject::connect(modrinthBtn, &QPushButton::clicked, [this] {
        if (ver->currentText().isEmpty()) return;
        modrinthDialog(this, ver->currentText(), store.dirOf(store.list[store.current]), loader->currentIndex());
    });

    QObject::connect(manageBtn, &QPushButton::clicked, [this] {
        modsManagerDialog(this, store.dirOf(store.list[store.current]) + "/mods", ver->currentText(), loader->currentIndex());
    });

    QObject::connect(worldsBtn, &QPushButton::clicked, [this] {
        worldsDialog(this, store.dirOf(store.list[store.current]));
    });
    QObject::connect(logsBtn, &QPushButton::clicked, [this] {
        const QString d = worker.root + "/logs";
        QDir().mkpath(d);
        QDesktopServices::openUrl(QUrl::fromLocalFile(d));
    });

    QObject::connect(&worker, &Worker::packDone, this, [this](bool ok, QString name, QString mc, int ld, QString lv) {
        formBox.setEnabled(true);
        play->setEnabled(true);
        if (!ok) { logLine("No se pudo importar el modpack."); return; }
        Profile np = store.list[store.current];
        QString n = name;
        for (int i = 2; store.nameTaken(n); ++i) n = name + " (" + QString::number(i) + ")";
        np.name = n;
        np.playSeconds = 0;
        np.lastPlayed = 0;
        np.version = mc;
        np.loader = ld;
        np.loaderVersion = lv;
        np.dir = pendingDir;
        np.ramMb = std::max(np.ramMb, std::min(4096, maxRam));
        store.list << np;
        store.current = int(store.list.size()) - 1;
        store.save();
        refreshProfiles();
        loadProfile(store.current);
        logLine("Modpack instalado como perfil '" + n + "'. Ya podés tocar Jugar.");
        notifier->show("Modpack listo", "'" + n + "' ya se puede jugar.");
    });
    QObject::connect(modpackBtn, &QPushButton::clicked, [this] {
        QDir().mkpath(worker.root + "/tmp");
        const QString f = modpackDialog(this, worker.root + "/tmp");
        if (!f.isEmpty()) startImport(f);
    });

    QObject::connect(perfBtn, &QPushButton::clicked, [this] {
        if (loader->currentIndex() != 1) { logLine("El pack de rendimiento es para Fabric: elegí Loader = Fabric."); return; }
        if (ver->currentText().isEmpty()) return;
        if (QMessageBox::question(this, "Pack de rendimiento",
                "Se van a instalar en este perfil (Minecraft " + ver->currentText() + "):\n\nFabric API, Sodium, Lithium, FerriteCore, ModernFix, ImmediatelyFast y EntityCulling.\n\n"
                "Conviene hacerlo en un perfil sin mods propios para evitar duplicados. ¿Continuar?") != QMessageBox::Yes)
            return;
        formBox.setEnabled(false);
        play->setEnabled(false);
        logLine("Instalando el pack de rendimiento...");
        const QStringList rep = installPerformancePack(ver->currentText(), store.dirOf(store.list[store.current]) + "/mods");
        for (const QString &l : rep) logLine("  " + l);
        logLine("Pack de rendimiento terminado.");
        play->setEnabled(true);
        formBox.setEnabled(true);
    });

    QObject::connect(skinsBtn, &QPushButton::clicked, [this] {
        const QString u = user->text().trimmed();
        if (u.isEmpty()) { logLine("Poné un usuario primero."); return; }
        skinsDialog(this, store.dirOf(store.list[store.current]), u, loader->currentIndex(), ver->currentText(), worker.root + "/tmp");
    });

    QObject::connect(shadersBtn, &QPushButton::clicked, [this] {
        shadersDialog(this, store.dirOf(store.list[store.current]), ver->currentText(), loader->currentIndex());
    });

    QObject::connect(chkMods, &QCheckBox::toggled, [this](bool on) { cfg.setValue("checkmods", on); });
    QObject::connect(chkBackup, &QCheckBox::toggled, [this](bool on) { cfg.setValue("autobackup", on); });
    QObject::connect(exportBtn, &QPushButton::clicked, [this] {
        storeCurrent();
        const Profile pr = store.list[store.current];
        if (pr.version.isEmpty()) { logLine("Elegí una versión primero."); return; }
        QDialog od(this);
        od.setWindowTitle("Exportar perfil");
        auto *ol = new QVBoxLayout(&od);
        auto *info = new QLabel("Se exporta '" + pr.name + "' (Minecraft " + pr.version + ") como modpack .mrpack.\n"
                                "Los mods y packs que están en Modrinth se enlazan; el resto va dentro del archivo.");
        info->setWordWrap(true);
        auto *cConfig = new QCheckBox("Incluir configuración (config/, options.txt)");
        cConfig->setChecked(true);
        auto *cUnknown = new QCheckBox("Incluir mods y packs que NO están en Modrinth (respetá sus licencias si lo compartís)");
        cUnknown->setChecked(true);
        auto *cSkins = new QCheckBox("Incluir mis skins (CustomSkinLoader)");
        auto *cServers = new QCheckBox("Incluir la lista de servidores guardada en el juego (servers.dat)");
        auto *cSaves = new QCheckBox("Incluir mundos (saves/): puede pesar mucho");
        auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        QObject::connect(bb, &QDialogButtonBox::accepted, &od, &QDialog::accept);
        QObject::connect(bb, &QDialogButtonBox::rejected, &od, &QDialog::reject);
        ol->addWidget(info);
        for (QCheckBox *c : {cConfig, cUnknown, cSkins, cServers, cSaves}) ol->addWidget(c);
        ol->addWidget(bb);
        if (od.exec() != QDialog::Accepted) return;
        QString out = QFileDialog::getSaveFileName(this, "Guardar modpack", QDir::homePath() + "/" + slugify(pr.name) + ".mrpack",
                                                   "Modpack de Modrinth (*.mrpack)");
        if (out.isEmpty()) return;
        if (!out.endsWith(".mrpack")) out += ".mrpack";
        ExportOpts opt;
        opt.config = cConfig->isChecked();
        opt.unknown = cUnknown->isChecked();
        opt.skins = cSkins->isChecked();
        opt.servers = cServers->isChecked();
        opt.saves = cSaves->isChecked();
        formBox.setEnabled(false);
        play->setEnabled(false);
        logLine("Exportando el perfil (consulta Modrinth y arma el archivo)...");
        QStringList report;
        bool ok = false;
        runInThread([&] { ok = exportMrpack(store.root, store.dirOf(pr), pr.name, pr.version, pr.loader, pr.loaderVersion, out, opt, report); });
        formBox.setEnabled(true);
        play->setEnabled(true);
        for (const QString &l : report) logLine(l);
        if (ok) logLine("Listo. Para probarlo: Modpacks (.mrpack) > Elegir un archivo del disco.");
    });
    QObject::connect(serversBtn, &QPushButton::clicked, [this] {
        const QString addr = serversDialog(this, worker.root + "/servers.json");
        if (addr.isEmpty()) return;
        serverEdit->setText(addr);
        logLine("Servidor de entrada del perfil: " + addr);
    });
    QObject::connect(localServerBtn, &QPushButton::clicked, this, [this] {
        if (!serverDlg) {
            serverDlg = new LocalServerDialog(this, worker.root, maxRam,
                [this](const QString &addr) {
                    serverEdit->setText(addr);
                    logLine("Servidor de entrada del perfil: " + addr);
                },
                [this](bool on, int port) {
                    localServerBtn->setText(on ? QString("Servidor local\nEn marcha (puerto %1)").arg(port)
                                               : QString("Servidor local\nUn servidor no premium en tu PC"));
                });
        }
        serverDlg->refresh(versions, ver->currentText(), user->text().trimmed());
        serverDlg->show();
        serverDlg->raise();
        serverDlg->activateWindow();
    });
    QObject::connect(lowBtn, &QPushButton::clicked, [this] {
        if (QMessageBox::question(this, "Ajustes para PC modesta",
                "Se va a editar el options.txt de este perfil:\n\n"
                "distancia de renderizado 6, simulación 5, gráficos rápidos, partículas mínimas, nubes apagadas, "
                "mezcla de biomas 1, sombras de entidades y oclusión ambiental desactivadas, mipmaps 2.\n\n"
                "Se guarda una copia como options.txt.bak. Cerrá Minecraft antes de aplicar. ¿Continuar?") != QMessageBox::Yes)
            return;
        const bool ok = applyLowSpecOptions(store.dirOf(store.list[store.current]));
        logLine(ok ? "Opciones livianas aplicadas al perfil (copia anterior: options.txt.bak)." : "No se pudo escribir options.txt.");
    });

    QObject::connect(darkChk, &QCheckBox::toggled, [this](bool on) { cfg.setValue("dark", on); applyTheme(cfg); });
}

void MainWindow::connectPlay() {
    QObject::connect(&worker, &Worker::done, play, [this](bool) {
        running = false;
        formBox.setEnabled(true);
        play->setEnabled(true);
        play->setText("Jugar");
        markRunning(false);
        if (logFile.isOpen()) logFile.close();
    });
    QObject::connect(play, &QPushButton::clicked, [this] {
        if (running) {
            play->setEnabled(false);
            play->setText("Deteniendo...");
            worker.requestStop();
            return;
        }
        storeCurrent();
        const Profile pr = store.list[store.current];
        Params p{ver->currentText(), ver->currentData().toString(), pr.user, pr.java, pr.ramMb,
                 pr.preset, pr.extra, pr.loader, pr.autoJava, store.dirOf(pr),
                 pr.width, pr.height, pr.fullscreen, pr.server, pr.wrapper, pr.envVars, pr.customJar, pr.loaderVersion};
        if (!bridge) bridge = new GameBridge(this);
        p.envVars += bridge->env();
        bridge->onStatus = [this](const QJsonObject &s) {
            const QString st = s["state"].toString();
            const QString donde = st == "server" ? "En " + s["server"].toString()
                                : st == "singleplayer" ? QString("Un jugador") : QString("En el menú");
            playInfo->setText(donde + "\n" + QString::number(s["fps"].toInt()) + " FPS");
        };
        static const QRegularExpression nameRx("^[A-Za-z0-9_]{3,16}$");
        if (p.version.isEmpty()) { logLine("Elegí una versión."); return; }
        if (!nameRx.match(p.user).hasMatch()) {
            logLine("El usuario debe tener 3-16 caracteres (letras, números o _)."); return;
        }
        if (chkMods->isChecked() && pr.loader >= 1) {
            const QStringList probs = checkMods(store.dirOf(pr) + "/mods");
            if (!probs.isEmpty() &&
                QMessageBox::warning(this, "Revisión de mods",
                    "Encontré posibles problemas:\n\n- " + probs.join("\n- ") + "\n\n¿Jugar de todos modos?",
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
                return;
        }
        const QString logDir = worker.root + "/logs";
        QDir().mkpath(logDir);
        const QFileInfoList olds = QDir(logDir).entryInfoList({"*.log"}, QDir::Files, QDir::Name);
        for (int i = 0; i < int(olds.size()) - 19; ++i) QFile::remove(olds[i].absoluteFilePath());
        logFile.setFileName(logDir + "/" + QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss") + "_" + slugify(pr.name) + ".log");
        if (!logFile.open(QIODevice::WriteOnly | QIODevice::Append)) {
            logLine("AVISO: no se pudo abrir el archivo de log: " + QDir::toNativeSeparators(logFile.fileName()));
        }
        logLine("Perfil '" + pr.name + "' - log: " + QDir::toNativeSeparators(logFile.fileName()));
        plugins->manager().emitEvent("before_play", pluginProfile(pr));

        if (chkBackup->isChecked()) {
            formBox.setEnabled(false);
            play->setEnabled(false);
            play->setText("Haciendo backup...");
            for (const QString &l : autoBackupWorlds(store.dirOf(pr), 5)) logLine(l);
            play->setEnabled(true);
        }

        running = true;
        formBox.setEnabled(false);
        play->setText("Detener");
        markRunning(true);
        tabs->setCurrentIndex(tabs->count() - 1);
        QThread *t = QThread::create([wk = &worker, p] { wk->run(p); });
        QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
        t->start();
    });

    QObject::connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { recordSession(); if (serverDlg) serverDlg->shutdown(); storeCurrent(); });
}

QWidget *MainWindow::buildAppearancePage() {
    // No entra en formBox: se puede cambiar el tema con el juego abierto.
    auto *page = new QWidget;
    auto *l = new QVBoxLayout(page);
    l->setContentsMargins(4, 14, 4, 4);
    l->setSpacing(14);

    auto *gAccent = new QGroupBox("Color de acento");
    auto *ha = new QHBoxLayout(gAccent);
    auto *pick = new QPushButton("Elegir color...");
    auto *reset = new QPushButton("Restablecer");
    ha->addWidget(pick);
    ha->addWidget(reset);
    ha->addStretch(1);
    QObject::connect(pick, &QPushButton::clicked, this, [this] {
        QColor cur(cfg.value("accent").toString());
        if (!cur.isValid()) cur = defaultAccent();
        const QColor c = QColorDialog::getColor(cur, this, "Color de acento");
        if (!c.isValid()) return;
        cfg.setValue("accent", c.name());
        applyTheme(cfg);
    });
    QObject::connect(reset, &QPushButton::clicked, this, [this] {
        cfg.remove("accent");
        applyTheme(cfg);
    });
    l->addWidget(gAccent);

    auto *gCss = new QGroupBox("Hoja de estilo externa (.qss / .css)");
    auto *vc = new QVBoxLayout(gCss);
    auto *path = new QLineEdit(cfg.value("qss").toString());
    path->setReadOnly(true);
    path->setPlaceholderText("ninguna");
    auto *hc = new QHBoxLayout;
    auto *choose = new QPushButton("Elegir...");
    auto *reload = new QPushButton("Recargar");
    auto *remove = new QPushButton("Quitar");
    hc->addWidget(choose);
    hc->addWidget(reload);
    hc->addWidget(remove);
    hc->addStretch(1);
    auto *hint = new QLabel("Usa sintaxis de Qt Style Sheets y se aplica encima del tema. Ej: QPushButton#play { border-radius: 0; }");
    hint->setObjectName("muted");
    hint->setWordWrap(true);
    vc->addWidget(path);
    vc->addLayout(hc);
    vc->addWidget(hint);
    QObject::connect(choose, &QPushButton::clicked, this, [this, path] {
        const QString f = QFileDialog::getOpenFileName(this, "Elegir hoja de estilo", QString(), "Hojas de estilo (*.qss *.css)");
        if (f.isEmpty()) return;
        cfg.setValue("qss", f);
        path->setText(f);
        applyTheme(cfg);
    });
    QObject::connect(reload, &QPushButton::clicked, this, [this] { applyTheme(cfg); });
    QObject::connect(remove, &QPushButton::clicked, this, [this, path] {
        cfg.remove("qss");
        path->clear();
        applyTheme(cfg);
    });
    l->addWidget(gCss);

    auto *gNotify = new QGroupBox("Avisos");
    auto *vn = new QVBoxLayout(gNotify);
    auto *upd = new QCheckBox("Buscar actualizaciones de mods al abrir el launcher");
    upd->setChecked(cfg.value("notifyupdates", true).toBool());
    QObject::connect(upd, &QCheckBox::toggled, this, [this](bool on) { cfg.setValue("notifyupdates", on); });
    vn->addWidget(upd);
    l->addWidget(gNotify);

    auto *gLaunch = new QGroupBox("Actualizaciones del launcher");
    auto *vl = new QVBoxLayout(gLaunch);
    const QString instCh = installedChannel(), instCommit = installedCommit();
    auto *installed = new QLabel(instCommit.isEmpty()
        ? QString("Instalado: compilación manual (sin información de versión, no se puede avisar de actualizaciones).")
        : QString("Instalado: canal %1, commit %2.").arg(instCh, instCommit.left(7)));
    installed->setObjectName("muted");
    installed->setWordWrap(true);
    auto *chRow = new QHBoxLayout;
    auto *channel = new QComboBox;
    channel->addItem("Stable (probada, recomendada)", "stable");
    channel->addItem("Nightly (pruebas, puede fallar)", "nightly");
    channel->setCurrentIndex(channel->findData(currentChannel()));
    chRow->addWidget(new QLabel("Canal:"));
    chRow->addWidget(channel, 1);
    auto *notifyLauncher = new QCheckBox("Avisar si hay una versión nueva del launcher al abrirlo");
    notifyLauncher->setChecked(cfg.value("notifylauncher", true).toBool());
    auto *btnRow = new QHBoxLayout;
    auto *checkNow = new QPushButton("Buscar ahora");
    updNow = new QPushButton("Actualizar ahora");
    updNow->setEnabled(false);
    btnRow->addWidget(checkNow);
    btnRow->addWidget(updNow);
    btnRow->addStretch(1);
    updStatus = new QLabel;
    updStatus->setObjectName("muted");
    updStatus->setWordWrap(true);
    vl->addWidget(installed);
    vl->addLayout(chRow);
    vl->addWidget(notifyLauncher);
    vl->addLayout(btnRow);
    vl->addWidget(updStatus);
    l->addWidget(gLaunch);

    QObject::connect(channel, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, channel](int) {
        cfg.setValue("channel", channel->currentData().toString());
        updNow->setEnabled(false);
        checkLauncherUpdate(true);
    });
    QObject::connect(notifyLauncher, &QCheckBox::toggled, this, [this](bool on) { cfg.setValue("notifylauncher", on); });
    QObject::connect(checkNow, &QPushButton::clicked, this, [this] { checkLauncherUpdate(true); });
    QObject::connect(updNow, &QPushButton::clicked, this, [this] {
        const QString ch = currentChannel();
#ifdef Q_OS_LINUX
        if (runUpdateInTerminal(ch)) {
            logLine("Actualizando el launcher (canal " + ch + ") en una terminal. Al terminar, cerralo y volvelo a abrir.");
            return;
        }
        QMessageBox::information(this, "Actualizar", "No encontré una terminal para abrir. Corré esto a mano:\n\n" + updateShellCommand(ch));
#else
        QDesktopServices::openUrl(QUrl("https://github.com/nach0-bit/QtMClauncher"));
#endif
    });

    l->addStretch(1);
    return page;
}

QString MainWindow::currentChannel() const {
    const QString saved = cfg.value("channel").toString();
    if (!saved.isEmpty()) return normalizeChannel(saved);
    const QString inst = installedChannel();
    return inst.isEmpty() ? QStringLiteral("stable") : inst;
}

void MainWindow::checkLauncherUpdate(bool manual) {
    if (!manual && !cfg.value("notifylauncher", true).toBool()) return;
    if (!manual && installedCommit().isEmpty()) return;   // compilación manual: nada con qué comparar
    if (updChecking) return;
    updChecking = true;
    const QString ch = currentChannel();
    if (manual && updStatus) updStatus->setText("Buscando...");
    auto res = std::make_shared<LauncherUpdate>();
    QThread *t = QThread::create([res, ch] {
        Http http;
        *res = fetchLauncherUpdate(http, ch);
    });
    QObject::connect(t, &QThread::finished, this, [this, res, manual] {
        updChecking = false;
        QString text;
        if (!res->ok) {
            text = "No pude consultar GitHub (¿sin conexión?).";
        } else if (res->noBuildInfo) {
            text = "Esta es una compilación manual: no sé de qué commit salió, así que no puedo comparar. Último en " + res->branch + ": " + res->latestSha.left(7) + ".";
        } else if (!res->available) {
            text = "Estás al día en el canal " + res->branch + ".";
        } else if (res->channelChange) {
            text = "Cambiar al canal " + res->branch + " reinstala desde esa rama (" + res->latestSha.left(7) + "). Tocá \"Actualizar ahora\".";
        } else {
            text = "Hay una versión nueva en " + res->branch + " (" + res->latestSha.left(7) + "): " + res->latestMsg;
        }
        if (updStatus) updStatus->setText(text);
        if (updNow) updNow->setEnabled(res->ok && res->available);
        if (!manual && res->ok && res->available) {
            logLine(text + " Podés actualizar desde Apariencia > Actualizaciones del launcher.");
            notifier->show("QtMC Launcher", res->channelChange ? "Hay una versión disponible en otro canal." : "Hay una versión nueva del launcher.");
        }
    });
    QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

void MainWindow::startImport(const QString &f) {
    storeCurrent();
    pendingDir = store.uniqueDir(QFileInfo(f).completeBaseName());
    formBox.setEnabled(false);
    play->setEnabled(false);
    const QString root = worker.root;
    const QString instDir = root + "/" + pendingDir;
    QThread *t = QThread::create([wk = &worker, f, instDir, root] {
        wk->importPack(f, instDir);
        if (f.startsWith(root + "/tmp/")) QFile::remove(f);
    });
    QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

// Se filtra a nivel de aplicación porque los QLineEdit y el log aceptan drops
// por su cuenta y se quedarían con el archivo.
bool MainWindow::eventFilter(QObject *obj, QEvent *ev) {
    const QEvent::Type type = ev->type();
    if (type != QEvent::DragEnter && type != QEvent::DragMove && type != QEvent::Drop)
        return QWidget::eventFilter(obj, ev);
    auto *target = qobject_cast<QWidget *>(obj);
    if (!target || target->window() != this || QApplication::activeModalWidget())
        return QWidget::eventFilter(obj, ev);

    auto *de = static_cast<QDropEvent *>(ev);
    QStringList paths;
    for (const QUrl &u : de->mimeData()->urls())
        if (u.isLocalFile()) paths << u.toLocalFile();
    if (paths.isEmpty()) return QWidget::eventFilter(obj, ev);

    de->setDropAction(Qt::CopyAction);
    de->accept();
    if (type == QEvent::Drop)
        QTimer::singleShot(0, this, [this, paths] { handleDrop(paths); });
    return true;
}

void MainWindow::handleDrop(const QStringList &paths) {
    if (running || formBox.ws.isEmpty() || !formBox.ws.first()->isEnabled()) {
        logLine("Aviso: esperá a que termine la operación en curso antes de arrastrar archivos.");
        return;
    }
    QStringList packs, rest;
    for (const QString &p : paths) {
        if (QFileInfo(p).isFile() && p.endsWith(".mrpack", Qt::CaseInsensitive)) packs << p;
        else rest << p;
    }
    if (!rest.isEmpty()) {
        const QStringList report = installLocalMods(rest, store.dirOf(store.list[store.current]) + "/mods");
        for (const QString &l : report) logLine(l);
        const int n = int(report.filter(QRegularExpression("^Mod instalado: ")).size());
        if (n > 0) {
            notifier->show("Mods instalados", QString("%1 mod(s) en el perfil '%2'.").arg(n).arg(store.list[store.current].name));
            if (loader->currentIndex() == 0) logLine("Aviso: este perfil es Vanilla. Elegí un loader (Fabric, Quilt, Forge o NeoForge) para que carguen los mods.");
        }
    }
    if (!packs.isEmpty()) {
        if (packs.size() > 1) logLine("Aviso: los modpacks se importan de a uno. Importo " + QFileInfo(packs.first()).fileName());
        startImport(packs.first());
    }
}

void MainWindow::checkUpdatesInBackground() {
    if (!cfg.value("notifyupdates", true).toBool()) return;
    const Profile p = store.list[store.current];
    if (p.loader == 0 || p.version.isEmpty()) return;
    const QString modsDir = store.dirOf(p) + "/mods";
    if (!QDir(modsDir).exists()) return;
    auto count = std::make_shared<int>(0);
    QThread *t = QThread::create([count, modsDir, p] {
        Http http;
        QList<ModUpdate> updates;
        int recognized = 0;
        if (findModUpdates(http, modsDir, p.version, p.loader, updates, recognized)) *count = int(updates.size());
    });
    QObject::connect(t, &QThread::finished, this, [this, count, p] {
        if (*count <= 0) return;
        const QString msg = QString("Hay %1 actualización(es) de mods en '%2'.").arg(*count).arg(p.name);
        logLine(msg + " Aplicalas desde Contenido > Gestionar mods.");
        notifier->show("Actualizaciones de mods", msg);
    });
    QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

void MainWindow::updatePlayInfo() {
    if (!playInfo || store.list.isEmpty()) return;
    const Profile &p = store.list[store.current];
    playInfo->setText(p.playSeconds <= 0 && p.lastPlayed <= 0
        ? QString("Sin partidas todavía.")
        : "Jugado: " + formatPlayTime(p.playSeconds) + "\nÚltima partida: " + formatLastPlayed(p.lastPlayed));
}

// Suma la partida en curso (si hay una) al perfil con el que se jugó. Se puede llamar más de una vez: no cuenta doble.
void MainWindow::recordSession() {
    if (sessionStart <= 0) return;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const qint64 secs = qMax<qint64>(0, now - sessionStart);
    sessionStart = 0;
    for (Profile &p : store.list) {
        if (p.dir != sessionDir) continue;
        p.playSeconds += secs;
        p.lastPlayed = now;
    }
    store.save();
    updatePlayInfo();
    if (secs >= 60) logLine("Partida terminada: " + formatPlayTime(secs) + " de juego.");
}

void MainWindow::uploadLogToMclogs() {
    if (uploadingLog) return;
    QString text = logBox->plainText();
    if (text.trimmed().isEmpty()) {
        QMessageBox::information(this, "Subir a mclo.gs", "El registro está vacío.");
        return;
    }
    const int nLines = int(text.count('\n')) + 1;
    if (QMessageBox::question(this, "Subir a mclo.gs",
            QString("Se van a subir %1 líneas del registro a mclo.gs, un sitio público de terceros: "
                    "cualquiera que tenga el link puede leerlo.\n\n"
                    "Antes de subir se ocultan tu carpeta personal, tus nombres de jugador, los servidores y las IPs, "
                    "pero el log puede tener otros datos. Revisalo si tenés dudas.\n\n¿Subir?").arg(nLines),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;

    for (const Profile &p : store.list) text = sanitizeForSharing(text, p);
    const int maxBytes = 8 * 1024 * 1024;   // mclo.gs acepta hasta 10 MiB y 25k líneas; si se pasa, lo acorta él
    if (text.toUtf8().size() > maxBytes) text = text.right(maxBytes / 4);

    struct Result { bool ok = false; QString url, error; };
    auto res = std::make_shared<Result>();
    uploadingLog = true;
    logBox->uploadButton()->setEnabled(false);
    logBox->uploadButton()->setText("Subiendo...");
    QThread *t = QThread::create([res, text] {
        Http http;
        QJsonObject body;
        body["content"] = text;
        QByteArray resp;
        if (!http.post("https://api.mclo.gs/1/log", QJsonDocument(body).toJson(QJsonDocument::Compact), resp)) {
            res->error = "No pude subir el log (¿sin conexión, o mclo.gs lo rechazó?).";
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(resp).object();
        if (!o["success"].toBool()) { res->error = "mclo.gs respondió con un error: " + o["error"].toString(QStringLiteral("sin detalle")); return; }
        const QString url = o["url"].toString();
        if (!url.startsWith("https://mclo.gs/") || url.contains(' ')) { res->error = "mclo.gs devolvió una respuesta inesperada."; return; }
        res->url = url;
        res->ok = true;
    });
    QObject::connect(t, &QThread::finished, this, [this, res] {
        uploadingLog = false;
        logBox->uploadButton()->setEnabled(true);
        logBox->uploadButton()->setText("Subir a mclo.gs");
        if (!res->ok) { logLine(res->error); QMessageBox::warning(this, "Subir a mclo.gs", res->error); return; }
        QGuiApplication::clipboard()->setText(res->url);
        logLine("Log subido: " + res->url + " (link copiado al portapapeles)");
        QMessageBox box(QMessageBox::Information, "Log subido",
                        "Listo: " + res->url + "\n\nEl link ya está copiado al portapapeles.", QMessageBox::Ok, this);
        auto *openBtn = box.addButton("Abrir en el navegador", QMessageBox::ActionRole);
        box.exec();
        if (box.clickedButton() == openBtn) QDesktopServices::openUrl(QUrl(res->url));
    });
    QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}

QVariantMap MainWindow::pluginProfile(const Profile &p) const {
    return {{"profile", p.name}, {"version", p.version}, {"loader", loaderLabel(p.loader)}, {"user", p.user}};
}
