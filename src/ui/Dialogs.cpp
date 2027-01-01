#include "ui/Dialogs.h"
#include "models/Loader.h"
#include "core/Http.h"
#include "mods/ModManager.h"
#include "mods/Modrinth.h"
#include "utils/FileManager.h"
#include <QtNetwork>
#include <vector>

void modrinthDialog(QWidget *parent, const QString &version, const QString &instDir, int loader, int startType) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Modrinth - Minecraft " + version);
    dlg.resize(620, 500);
    auto *lay = new QVBoxLayout(&dlg);
    auto *row = new QHBoxLayout;
    auto *type = new QComboBox;
    if (loader != 0) { type->addItem("Mods", 0); if (loader == LoaderFabric || loader == LoaderQuilt) type->addItem("Shaders", 1); }
    type->addItem("Resource packs", 2);
    { const int si = type->findData(startType); if (si >= 0) type->setCurrentIndex(si); }
    auto *q = new QLineEdit;
    q->setPlaceholderText("Buscar (ej: sodium)");
    auto *searchBtn = new QPushButton("Buscar");
    row->addWidget(type);
    row->addWidget(q, 1);
    row->addWidget(searchBtn);
    auto *list = new QListWidget;
    auto *installBtn = new QPushButton("Instalar seleccionado (con dependencias)");
    auto *status = new QLabel;
    status->setWordWrap(true);
    lay->addLayout(row);
    lay->addWidget(list, 1);
    lay->addWidget(installBtn);
    lay->addWidget(status);

    Http http;
    auto enc = [](const QString &s) { return QString::fromLatin1(QUrl::toPercentEncoding(s)); };
    auto kind = [&] { return type->currentData().toInt(); };
    auto facetsFor = [&](int t) {
        const QString v = QString("[\"versions:%1\"]").arg(version);
        if (t == 0) return "[" + v + ",[" + modrinthCategoryFacets(loader) + "],[\"project_type:mod\"]]";
        if (t == 1) return "[" + v + ",[\"categories:iris\"],[\"project_type:shader\"]]";
        return "[" + v + ",[\"project_type:resourcepack\"]]";
    };
    auto loadersFor = [&](int t) {
        if (t == 0) return modrinthLoadersJson(loader);
        if (t == 1) return QString("[\"iris\"]");
        return QString("[\"minecraft\"]");
    };
    auto folderFor = [&](int t) { return QString(t == 0 ? "mods" : t == 1 ? "shaderpacks" : "resourcepacks"); };

    auto doSearch = [&] {
        dlg.setEnabled(false);
        status->setText("Buscando...");
        QByteArray d;
        const bool ok = http.get("https://api.modrinth.com/v2/search?limit=20&query=" + enc(q->text()) + "&facets=" + enc(facetsFor(kind())), d);
        dlg.setEnabled(true);
        list->clear();
        if (!ok) { status->setText("Error de red."); return; }
        for (const auto &h : QJsonDocument::fromJson(d).object()["hits"].toArray()) {
            const QJsonObject o = h.toObject();
            auto *it = new QListWidgetItem(o["title"].toString() + " - " + o["description"].toString());
            it->setData(Qt::UserRole, o["project_id"].toString());
            list->addItem(it);
        }
        status->setText(QString("%1 resultados para Minecraft %2").arg(list->count()).arg(version));
    };
    QObject::connect(searchBtn, &QPushButton::clicked, doSearch);
    QObject::connect(q, &QLineEdit::returnPressed, doSearch);
    QObject::connect(type, &QComboBox::currentIndexChanged, [&](int) { list->clear(); status->clear(); });

    QObject::connect(installBtn, &QPushButton::clicked, [&] {
        auto *it = list->currentItem();
        if (!it) { status->setText("Elegí un elemento de la lista."); return; }
        const int t = kind();
        dlg.setEnabled(false);
        status->setText("Instalando...");
        ModrinthInstaller inst{http, version, loadersFor(t), instDir + "/" + folderFor(t)};
        inst.install(it->data(Qt::UserRole).toString());
        dlg.setEnabled(true);
        QString msg = inst.report.join("\n");
        if (t == 1) msg += "\n\nLos shaders necesitan el mod Iris (buscalo en 'Mods'). Se activan en Opciones > Video > Shaders.";
        status->setText(msg);
    });
    dlg.exec();
}

static QImage skinFront(const QImage &src, bool &slim) {
    slim = false;
    const QImage img = src.convertToFormat(QImage::Format_ARGB32);
    const int k = img.width() / 64;
    if (k < 1 || img.width() != 64 * k || (img.height() != 64 * k && img.height() != 32 * k)) return QImage();
    const bool legacy = img.height() == 32 * k;
    if (!legacy) {
        slim = true;
        for (int y = 20; y < 32 && slim; ++y)
            for (int dx = 0; dx < k; ++dx)
                if (qAlpha(img.pixel(47 * k + dx, y * k)) != 0) slim = false;
    }
    const int aw = slim ? 3 : 4;
    QImage out(16 * k, 32 * k, QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter p(&out);
    auto draw = [&](int sx, int sy, int w, int h, int dx, int dy, bool mirror = false) {
        QImage part = img.copy(sx * k, sy * k, w * k, h * k);
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        if (mirror) part = part.flipped(Qt::Horizontal);
#else
        if (mirror) part = part.mirrored(true, false);   // flipped() no existe antes de Qt 6.9
#endif
        p.drawImage(dx * k, dy * k, part);
    };
    draw(8, 8, 8, 8, 4, 0);
    draw(20, 20, 8, 12, 4, 8);
    draw(44, 20, aw, 12, 4 - aw, 8);
    draw(4, 20, 4, 12, 4, 20);
    if (legacy) {
        draw(44, 20, aw, 12, 12, 8, true);
        draw(4, 20, 4, 12, 8, 20, true);
    } else {
        draw(36, 52, aw, 12, 12, 8);
        draw(20, 52, 4, 12, 8, 20);
    }
    draw(40, 8, 8, 8, 4, 0);
    if (!legacy) {
        draw(20, 36, 8, 12, 4, 8);
        draw(44, 36, aw, 12, 4 - aw, 8);
        draw(52, 52, aw, 12, 12, 8);
        draw(4, 36, 4, 12, 4, 20);
        draw(4, 52, 4, 12, 8, 20);
    }
    p.end();
    return out;
}

static QString fetchPremiumSkin(Http &http, const QString &name, const QString &tmpDir, QString &err) {
    static const QRegularExpression nameRx("^[A-Za-z0-9_]{1,16}$");
    if (!nameRx.match(name).hasMatch()) { err = "Nombre inválido."; return {}; }
    QByteArray d;
    QString id;
    if (http.get("https://api.minecraftservices.com/minecraft/profile/lookup/name/" + name, d))
        id = QJsonDocument::fromJson(d).object()["id"].toString();
    if (id.isEmpty() && http.get("https://api.mojang.com/users/profiles/minecraft/" + name, d))
        id = QJsonDocument::fromJson(d).object()["id"].toString();
    if (id.isEmpty()) { err = "No encontré a ese jugador (o no hay conexión)."; return {}; }
    if (!http.get("https://sessionserver.mojang.com/session/minecraft/profile/" + id, d)) {
        err = "No se pudo leer el perfil (Mojang limita las consultas repetidas: esperá un minuto)."; return {};
    }
    QString url;
    for (const auto &pr : QJsonDocument::fromJson(d).object()["properties"].toArray()) {
        if (pr.toObject()["name"].toString() != "textures") continue;
        const QJsonObject tex = QJsonDocument::fromJson(QByteArray::fromBase64(pr.toObject()["value"].toString().toUtf8())).object();
        url = tex["textures"].toObject()["SKIN"].toObject()["url"].toString();
    }
    if (url.startsWith("http://textures.minecraft.net/")) url.replace(0, 4, QStringLiteral("https"));
    if (!url.startsWith("https://textures.minecraft.net/")) { err = "Ese jugador no tiene un skin personalizado."; return {}; }
    QByteArray png;
    if (!http.get(url, png)) { err = "No se pudo descargar el skin."; return {}; }
    QDir().mkpath(tmpDir);
    const QString path = tmpDir + "/skin-" + name + ".png";
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) { err = "No se pudo guardar el skin."; return {}; }
    f.write(png);
    f.close();
    return path;
}


void skinsDialog(QWidget *parent, const QString &instDir, const QString &userName, int loader,
                        const QString &version, const QString &tmpDir) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Skins - " + userName);
    dlg.resize(600, 560);
    const QString skinDest = instDir + "/CustomSkinLoader/LocalSkin/skins/" + userName + ".png";
    const QString capeDest = instDir + "/CustomSkinLoader/LocalSkin/capes/" + userName + ".png";
    const QString modsDir = instDir + "/mods";
    QString pendingSkin = QFile::exists(skinDest) ? skinDest : QString();
    QString pendingCape;

    auto *lay = new QHBoxLayout(&dlg);
    auto *preview = new QLabel("Sin skin");
    preview->setFixedSize(180, 360);
    preview->setAlignment(Qt::AlignCenter);
    preview->setFrameShape(QFrame::StyledPanel);
    auto *side = new QVBoxLayout;
    auto *note = new QLabel("Los skins propios los carga el mod CustomSkinLoader (Fabric o Quilt). "
                            "Si tu nombre coincide con el de una cuenta premium real, el mod puede mostrar el skin de esa cuenta: usá un nombre que no exista.");
    note->setWordWrap(true);
    auto *info = new QLabel;
    info->setWordWrap(true);
    auto *pickBtn = new QPushButton("Elegir archivo PNG...");
    auto *premiumBtn = new QPushButton("Bajar el skin de un jugador premium...");
    auto *capeBtn = new QPushButton("Elegir capa (opcional)...");
    auto *applyBtn = new QPushButton("Aplicar a '" + userName + "'");
    auto *removeBtn = new QPushButton("Quitar skin y capa");
    auto *cslBtn = new QPushButton("Instalar CustomSkinLoader");
    auto *openBtn = new QPushButton("Abrir carpeta de skins");
    auto *status = new QLabel;
    status->setWordWrap(true);
    side->addWidget(note);
    side->addWidget(info);
    side->addWidget(pickBtn);
    side->addWidget(premiumBtn);
    side->addWidget(capeBtn);
    side->addWidget(applyBtn);
    side->addWidget(removeBtn);
    side->addSpacing(8);
    side->addWidget(cslBtn);
    side->addWidget(openBtn);
    side->addWidget(status);
    side->addStretch(1);
    lay->addWidget(preview);
    lay->addLayout(side, 1);

    Http http;
    auto hasCsl = [&] {
        for (const QString &f : QDir(modsDir).entryList({"*.jar"}, QDir::Files))
            if (f.contains("customskinloader", Qt::CaseInsensitive)) return true;
        return false;
    };
    auto refreshCsl = [&] {
        const bool ok = hasCsl();
        cslBtn->setEnabled(!ok && (loader == LoaderFabric || loader == LoaderQuilt) && !version.isEmpty());
        status->setText(loader == 0 ? "Con Loader Vanilla no se pueden usar skins propios: elegí Fabric o Quilt."
                        : loader >= LoaderForge ? "Los skins propios con Forge/NeoForge todavía no están soportados (por ahora solo Fabric o Quilt)."
                        : ok ? "CustomSkinLoader está instalado: los skins locales se cargan solos."
                             : "Falta el mod CustomSkinLoader. Instalalo con el botón.");
    };
    auto showSkin = [&](const QString &path) -> bool {
        const QImage img(path);
        bool slim = false;
        const QImage front = img.isNull() ? QImage() : skinFront(img, slim);
        if (front.isNull()) {
            preview->setPixmap(QPixmap());
            preview->setText("PNG inválido\n(debe ser 64x64 o 64x32)");
            return false;
        }
        preview->setPixmap(QPixmap::fromImage(front.scaled(preview->width() - 10, preview->height() - 10,
                                                           Qt::KeepAspectRatio, Qt::FastTransformation)));
        info->setText(QString("Modelo detectado: %1 | %2x%3 px")
                          .arg(QString(slim ? "slim (Alex)" : "clásico (Steve)")).arg(img.width()).arg(img.height()));
        return true;
    };

    QObject::connect(pickBtn, &QPushButton::clicked, [&] {
        const QString f = QFileDialog::getOpenFileName(&dlg, "Elegir skin", QString(), "Imágenes PNG (*.png)");
        if (f.isEmpty()) return;
        if (showSkin(f)) { pendingSkin = f; status->setText("Skin cargado. Tocá Aplicar para usarlo."); }
    });
    QObject::connect(premiumBtn, &QPushButton::clicked, [&] {
        bool ok = false;
        const QString name = QInputDialog::getText(&dlg, "Skin de un jugador", "Nombre del jugador (cuenta premium):",
                                                   QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        dlg.setEnabled(false);
        status->setText("Buscando a " + name + "...");
        QString err;
        const QString path = fetchPremiumSkin(http, name, tmpDir, err);
        dlg.setEnabled(true);
        if (path.isEmpty()) { status->setText(err); return; }
        if (showSkin(path)) { pendingSkin = path; status->setText("Skin de " + name + " listo. Tocá Aplicar para usarlo."); }
    });
    QObject::connect(capeBtn, &QPushButton::clicked, [&] {
        const QString f = QFileDialog::getOpenFileName(&dlg, "Elegir capa", QString(), "Imágenes PNG (*.png)");
        if (f.isEmpty()) return;
        pendingCape = f;
        status->setText("Capa elegida. Tocá Aplicar para usarla.");
    });
    QObject::connect(applyBtn, &QPushButton::clicked, [&] {
        static const QRegularExpression nameRx("^[A-Za-z0-9_]{1,16}$");
        if (!nameRx.match(userName).hasMatch()) { status->setText("El usuario del perfil no es válido."); return; }
        if (pendingSkin.isEmpty() && pendingCape.isEmpty()) { status->setText("Elegí un skin o una capa primero."); return; }
        QStringList done;
        bool fail = false;
        auto put = [&](const QString &from, const QString &to, const QString &what) {
            if (from.isEmpty() || from == to) return;
            QDir().mkpath(QFileInfo(to).absolutePath());
            QFile::remove(to);
            if (QFile::copy(from, to)) done << what; else fail = true;
        };
        put(pendingSkin, skinDest, "skin");
        put(pendingCape, capeDest, "capa");
        QString msg = fail ? "No se pudo copiar algún archivo." : (done.isEmpty() ? "Ya estaba aplicado." : "Aplicado: " + done.join(" y ") + ".");
        if (loader == 0) msg += " Ojo: con Loader Vanilla no se cargan skins propios.";
        else if (!hasCsl()) msg += " Falta instalar CustomSkinLoader.";
        else msg += " Se ve al abrir el juego.";
        status->setText(msg);
    });
    QObject::connect(removeBtn, &QPushButton::clicked, [&] {
        QFile::remove(skinDest);
        QFile::remove(capeDest);
        pendingSkin.clear();
        pendingCape.clear();
        preview->setPixmap(QPixmap());
        preview->setText("Sin skin");
        info->clear();
        status->setText("Skin y capa quitados.");
    });
    QObject::connect(cslBtn, &QPushButton::clicked, [&] {
        dlg.setEnabled(false);
        status->setText("Instalando CustomSkinLoader...");
        ModrinthInstaller inst{http, version, QString(loader == 2 ? "[\"quilt\",\"fabric\"]" : "[\"fabric\"]"), modsDir};
        inst.install("idMHQ4n2");
        dlg.setEnabled(true);
        refreshCsl();
        status->setText(inst.report.join("\n") + "\n\n" + status->text());
    });
    QObject::connect(openBtn, &QPushButton::clicked, [&] {
        const QString d = QFileInfo(skinDest).absolutePath();
        QDir().mkpath(d);
        QDesktopServices::openUrl(QUrl::fromLocalFile(d));
    });

    if (!pendingSkin.isEmpty()) showSkin(pendingSkin);
    refreshCsl();
    dlg.exec();
}


void shadersDialog(QWidget *parent, const QString &instDir, const QString &version, int loader) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Shaders");
    dlg.resize(580, 560);
    const QString packsDir = instDir + "/shaderpacks";
    const QString modsDir = instDir + "/mods";
    const QString irisCfg = instDir + "/config/iris.properties";

    auto *lay = new QVBoxLayout(&dlg);
    auto *irisLbl = new QLabel;
    irisLbl->setWordWrap(true);
    auto *irisBtn = new QPushButton("Instalar Iris + Sodium");
    auto *list = new QListWidget;
    auto *searchBtn = new QPushButton("Buscar shaders en Modrinth...");
    auto *actBtn = new QPushButton("Activar seleccionado");
    auto *offBtn = new QPushButton("Desactivar shaders");
    auto *delBtn = new QPushButton("Eliminar");
    auto *openBtn = new QPushButton("Abrir carpeta");
    auto *status = new QLabel;
    status->setWordWrap(true);
    auto *row = new QHBoxLayout;
    row->addWidget(actBtn);
    row->addWidget(offBtn);
    row->addWidget(delBtn);
    row->addWidget(openBtn);
    lay->addWidget(irisLbl);
    lay->addWidget(irisBtn);
    lay->addWidget(new QLabel("Shader packs instalados (★ = activo):"));
    lay->addWidget(list, 1);
    lay->addWidget(searchBtn);
    lay->addLayout(row);
    lay->addWidget(status);

    Http http;
    auto hasMod = [&](const QString &part) {
        for (const QString &f : QDir(modsDir).entryList({"*.jar"}, QDir::Files))
            if (f.contains(part, Qt::CaseInsensitive)) return true;
        return false;
    };
    auto reload = [&] {
        const bool iris = hasMod("iris");
        irisLbl->setText(loader >= LoaderForge ? "Iris es para Fabric y Quilt. Con Forge/NeoForge usá Oculus: buscalo en Modrinth > Mods."
                      : loader == 0 ? "Los shaders necesitan Fabric o Quilt (con los mods Iris y Sodium). Elegí uno de esos loaders en el perfil."
                         : iris ? "Iris está instalado: los shader packs se pueden activar."
                                : "Falta el mod Iris (y Sodium). Instalalos con el botón de abajo.");
        irisBtn->setEnabled((loader == LoaderFabric || loader == LoaderQuilt) && !iris && !version.isEmpty());
        searchBtn->setEnabled(loader != 0 && !version.isEmpty());
        const bool on = readProp(irisCfg, "enableShaders") == "true";
        const QString active = readProp(irisCfg, "shaderPack");
        list->clear();
        const QStringList names = QDir(packsDir).entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase);
        for (const QString &n : names) {
            if (n.endsWith(".txt")) continue;
            auto *it = new QListWidgetItem(QString(on && n == active ? "★ " : "") + n);
            it->setData(Qt::UserRole, n);
            list->addItem(it);
        }
    };

    QObject::connect(irisBtn, &QPushButton::clicked, [&] {
        dlg.setEnabled(false);
        status->setText("Instalando Iris...");
        ModrinthInstaller inst{http, version, QString(loader == 2 ? "[\"quilt\",\"fabric\"]" : "[\"fabric\"]"), modsDir};
        inst.install("iris");
        if (!hasMod("sodium")) inst.install("sodium");
        dlg.setEnabled(true);
        reload();
        status->setText(inst.report.join("\n"));
    });
    QObject::connect(searchBtn, &QPushButton::clicked, [&] {
        modrinthDialog(&dlg, version, instDir, loader, 1);
        reload();
    });
    QObject::connect(actBtn, &QPushButton::clicked, [&] {
        auto *it = list->currentItem();
        if (!it) { status->setText("Elegí un shader pack de la lista."); return; }
        const QString name = it->data(Qt::UserRole).toString();
        writeProp(irisCfg, "shaderPack", name);
        writeProp(irisCfg, "enableShaders", "true");
        reload();
        status->setText("Activado: " + name + ". Se aplica al abrir el juego (también se cambia en Opciones > Video > Shaders).");
    });
    QObject::connect(offBtn, &QPushButton::clicked, [&] {
        writeProp(irisCfg, "enableShaders", "false");
        reload();
        status->setText("Shaders desactivados.");
    });
    QObject::connect(delBtn, &QPushButton::clicked, [&] {
        auto *it = list->currentItem();
        if (!it) { status->setText("Elegí un shader pack de la lista."); return; }
        const QString name = it->data(Qt::UserRole).toString();
        if (QMessageBox::question(&dlg, "Eliminar shader", "¿Borrar " + name + " del disco?") != QMessageBox::Yes) return;
        const QString path = packsDir + "/" + name;
        if (QFileInfo(path).isDir()) QDir(path).removeRecursively(); else QFile::remove(path);
        QFile::remove(path + ".txt");
        if (readProp(irisCfg, "shaderPack") == name) writeProp(irisCfg, "enableShaders", "false");
        reload();
        status->setText("Eliminado: " + name);
    });
    QObject::connect(openBtn, &QPushButton::clicked, [&] {
        QDir().mkpath(packsDir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(packsDir));
    });

    status->setText("Los shaders consumen mucha GPU: si ves pocos FPS, bajá la distancia de renderizado o probá un pack liviano.");
    reload();
    dlg.exec();
}


QString modpackDialog(QWidget *parent, const QString &tmpDir) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Modpacks");
    dlg.resize(600, 500);
    QString result;
    auto *lay = new QVBoxLayout(&dlg);
    auto *row = new QHBoxLayout;
    auto *q = new QLineEdit;
    q->setPlaceholderText("Buscar modpack (ej: fabulously optimized)");
    auto *searchBtn = new QPushButton("Buscar");
    row->addWidget(q, 1);
    row->addWidget(searchBtn);
    auto *list = new QListWidget;
    auto *installBtn = new QPushButton("Instalar seleccionado como perfil nuevo");
    auto *fileBtn = new QPushButton("Elegir un archivo .mrpack del disco...");
    auto *status = new QLabel("Buscá un modpack de Modrinth. Se instala en un perfil nuevo, sin tocar los que ya tenés.");
    status->setWordWrap(true);
    lay->addLayout(row);
    lay->addWidget(list, 1);
    lay->addWidget(installBtn);
    lay->addWidget(fileBtn);
    lay->addWidget(status);

    Http http;
    auto enc = [](const QString &s) { return QString::fromLatin1(QUrl::toPercentEncoding(s)); };

    auto doSearch = [&] {
        dlg.setEnabled(false);
        status->setText("Buscando...");
        QByteArray d;
        const bool ok = http.get("https://api.modrinth.com/v2/search?limit=20&query=" + enc(q->text())
                                     + "&facets=" + enc(QStringLiteral("[[\"project_type:modpack\"]]")), d);
        dlg.setEnabled(true);
        list->clear();
        if (!ok) { status->setText("Error de red."); return; }
        for (const auto &h : QJsonDocument::fromJson(d).object()["hits"].toArray()) {
            const QJsonObject o = h.toObject();
            auto *it = new QListWidgetItem(o["title"].toString() + " - " + o["description"].toString());
            it->setData(Qt::UserRole, o["project_id"].toString());
            list->addItem(it);
        }
        status->setText(QString("%1 resultados").arg(list->count()));
    };
    QObject::connect(searchBtn, &QPushButton::clicked, doSearch);
    QObject::connect(q, &QLineEdit::returnPressed, doSearch);

    QObject::connect(installBtn, &QPushButton::clicked, [&] {
        auto *it = list->currentItem();
        if (!it) { status->setText("Elegí un modpack de la lista."); return; }
        dlg.setEnabled(false);
        status->setText("Buscando la última versión...");
        QByteArray d;
        QString url, fname;
        if (http.get("https://api.modrinth.com/v2/project/" + it->data(Qt::UserRole).toString() + "/version", d)) {
            for (const auto &v : QJsonDocument::fromJson(d).array()) {
                for (const auto &f : v.toObject()["files"].toArray()) {
                    const QJsonObject fo = f.toObject();
                    const QString n = QFileInfo(fo["filename"].toString()).fileName();
                    if (n.endsWith(".mrpack")) { url = fo["url"].toString(); fname = n; break; }
                }
                if (!url.isEmpty()) break;
            }
        }
        if (url.isEmpty() || !url.startsWith("https://cdn.modrinth.com/")) {
            dlg.setEnabled(true);
            status->setText("No encontré un .mrpack descargable para ese modpack.");
            return;
        }
        const QString dest = tmpDir + "/" + fname;
        const bool ok = http.getToFile(url, dest, [&](qint64 a, qint64 b) {
            status->setText(QString("Descargando... %1 / %2 MB").arg(a / 1048576).arg(b / 1048576));
        });
        dlg.setEnabled(true);
        if (!ok) { status->setText("Falló la descarga."); return; }
        result = dest;
        dlg.accept();
    });
    QObject::connect(fileBtn, &QPushButton::clicked, [&] {
        const QString f = QFileDialog::getOpenFileName(&dlg, "Elegir modpack", QString(), "Modpack de Modrinth (*.mrpack)");
        if (f.isEmpty()) return;
        result = f;
        dlg.accept();
    });
    dlg.exec();
    return result;
}


void worldsDialog(QWidget *parent, const QString &instDir) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Mundos y backups");
    dlg.resize(600, 580);
    const QString savesDir = instDir + "/saves";
    const QString backDir = instDir + "/backups";
    auto *lay = new QVBoxLayout(&dlg);
    auto *worlds = new QListWidget;
    auto *backups = new QListWidget;
    auto *mkBtn = new QPushButton("Crear backup del mundo seleccionado");
    auto *restBtn = new QPushButton("Restaurar seleccionado");
    auto *delBtn = new QPushButton("Eliminar backup");
    auto *openBtn = new QPushButton("Abrir carpeta de backups");
    auto *status = new QLabel;
    status->setWordWrap(true);
    lay->addWidget(new QLabel("Mundos de este perfil:"));
    lay->addWidget(worlds, 1);
    lay->addWidget(mkBtn);
    lay->addWidget(new QLabel("Backups guardados:"));
    lay->addWidget(backups, 1);
    auto *row = new QHBoxLayout;
    row->addWidget(restBtn);
    row->addWidget(delBtn);
    row->addWidget(openBtn);
    lay->addLayout(row);
    lay->addWidget(status);

    auto reload = [&] {
        worlds->clear();
        const QStringList names = QDir(savesDir).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase);
        for (const QString &n : names) worlds->addItem(n);
        backups->clear();
        const QFileInfoList bs = QDir(backDir).entryInfoList({"*.tar.gz"}, QDir::Files, QDir::Name | QDir::Reversed);
        for (const QFileInfo &fi : bs) {
            auto *it = new QListWidgetItem(QString("%1   (%2 MB)").arg(fi.fileName()).arg(fi.size() / (1024 * 1024)));
            it->setData(Qt::UserRole, fi.absoluteFilePath());
            backups->addItem(it);
        }
        if (names.isEmpty()) status->setText("Este perfil todavía no tiene mundos (se crean al jugar).");
    };

    QObject::connect(mkBtn, &QPushButton::clicked, [&] {
        auto *it = worlds->currentItem();
        if (!it) { status->setText("Elegí un mundo de la lista."); return; }
        const QString world = it->text();
        QDir().mkpath(backDir);
        const QString out = backDir + "/" + world + "__" + QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss") + ".tar.gz";
        dlg.setEnabled(false);
        status->setText("Creando backup (puede tardar con mundos grandes)...");
        const bool ok = runTool("tar", {"-czf", out, "-C", savesDir, world});
        dlg.setEnabled(true);
        if (!ok) QFile::remove(out);
        reload();
        status->setText(ok ? "Backup creado: " + QFileInfo(out).fileName() : "Falló el backup (¿está instalado `tar`?).");
    });
    QObject::connect(restBtn, &QPushButton::clicked, [&] {
        auto *it = backups->currentItem();
        if (!it) { status->setText("Elegí un backup de la lista."); return; }
        const QString file = it->data(Qt::UserRole).toString();
        QString base = QFileInfo(file).fileName();
        base.chop(7);
        const int k = base.lastIndexOf("__");
        const QString world = k > 0 ? base.left(k) : base;
        if (QMessageBox::question(&dlg, "Restaurar backup",
                QString("¿Restaurar el mundo '%1'?\nSi ya existe, la versión actual se guarda aparte en la carpeta de backups.").arg(world))
            != QMessageBox::Yes)
            return;
        const QString ts = QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss");
        if (QDir(savesDir + "/" + world).exists()) {
            QDir().mkpath(backDir);
            QDir().rename(savesDir + "/" + world, backDir + "/" + world + ".antes-de-restaurar-" + ts);
        }
        QDir().mkpath(savesDir);
        dlg.setEnabled(false);
        status->setText("Restaurando...");
        const bool ok = runTool("tar", {"-xf", file, "-C", savesDir});
        dlg.setEnabled(true);
        reload();
        status->setText(ok ? "Mundo restaurado: " + world : "Falló la restauración.");
    });
    QObject::connect(delBtn, &QPushButton::clicked, [&] {
        auto *it = backups->currentItem();
        if (!it) { status->setText("Elegí un backup de la lista."); return; }
        const QString file = it->data(Qt::UserRole).toString();
        if (QMessageBox::question(&dlg, "Eliminar backup", "¿Borrar " + QFileInfo(file).fileName() + "?") != QMessageBox::Yes) return;
        QFile::remove(file);
        reload();
    });
    QObject::connect(openBtn, &QPushButton::clicked, [&] {
        QDir().mkpath(backDir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(backDir));
    });
    reload();
    dlg.exec();
}


struct ServerInfo {
    QString name, address, motd, version, error, access;
    bool ok = false;
    int online = 0, max = 0, ping = -1, protocol = 0;
};

static void writeVarInt(QByteArray &b, int v) {
    quint32 u = quint32(v);
    do {
        char c = char(u & 0x7F);
        u >>= 7;
        if (u) c = char(c | 0x80);
        b.append(c);
    } while (u);
}

static bool readVarInt(QTcpSocket &s, int &out, int timeoutMs) {
    quint32 r = 0;
    for (int i = 0, shift = 0; i < 5; ++i, shift += 7) {
        if (s.bytesAvailable() < 1 && !s.waitForReadyRead(timeoutMs)) return false;
        char c = 0;
        if (s.read(&c, 1) != 1) return false;
        r |= quint32(c & 0x7F) << shift;
        if (!(c & 0x80)) { out = int(r); return true; }
    }
    return false;
}

static bool readBytes(QTcpSocket &s, QByteArray &out, int n, int timeoutMs) {
    while (out.size() < n) {
        if (s.bytesAvailable() == 0 && !s.waitForReadyRead(timeoutMs)) return false;
        out.append(s.read(n - out.size()));
    }
    return true;
}

static QString flattenMotd(const QJsonValue &v) {
    if (v.isString()) return v.toString();
    const QJsonObject o = v.toObject();
    QString out = o["text"].toString();
    for (const auto &e : o["extra"].toArray()) out += flattenMotd(e);
    return out;
}

static void pingServer(ServerInfo &s) {
    QString host = s.address;
    quint16 port = 25565;
    const int c = host.lastIndexOf(':');
    if (c > 0 && host.mid(c + 1).toInt() > 0) { port = quint16(host.mid(c + 1).toInt()); host = host.left(c); }
    QTcpSocket sock;
    sock.connectToHost(host, port);
    if (!sock.waitForConnected(2500)) { s.error = "sin conexión"; return; }

    QByteArray hs;
    writeVarInt(hs, 0x00);
    writeVarInt(hs, -1);
    const QByteArray hb = host.toUtf8();
    writeVarInt(hs, hb.size());
    hs.append(hb);
    hs.append(char(port >> 8));
    hs.append(char(port & 0xFF));
    writeVarInt(hs, 1);
    QByteArray pkt;
    writeVarInt(pkt, hs.size());
    pkt.append(hs);
    sock.write(pkt);
    sock.write(QByteArray("\x01\x00", 2));
    sock.flush();

    int len = 0, id = 0, jlen = 0;
    if (!readVarInt(sock, len, 2500) || !readVarInt(sock, id, 2500) || id != 0 || !readVarInt(sock, jlen, 2500)
        || jlen <= 0 || jlen > (1 << 20)) { s.error = "respuesta inválida"; return; }
    QByteArray json;
    if (!readBytes(sock, json, jlen, 2500)) { s.error = "respuesta incompleta"; return; }
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    s.motd = flattenMotd(o["description"]);
    s.motd.remove(QRegularExpression(QString(QChar(0x00A7)) + "."));
    s.motd.replace('\n', ' ');
    s.motd = s.motd.simplified();
    s.online = o["players"].toObject()["online"].toInt();
    s.max = o["players"].toObject()["max"].toInt();
    s.version = o["version"].toObject()["name"].toString();
    s.protocol = o["version"].toObject()["protocol"].toInt();
    s.ok = true;

    QByteArray ping;
    ping.append(char(9));
    ping.append(char(1));
    const qint64 stamp = QDateTime::currentMSecsSinceEpoch();
    for (int i = 7; i >= 0; --i) ping.append(char((stamp >> (8 * i)) & 0xFF));
    QElapsedTimer tm;
    tm.start();
    sock.write(ping);
    sock.flush();
    int pl = 0, pid = 0;
    QByteArray pong;
    if (readVarInt(sock, pl, 2500) && readVarInt(sock, pid, 2500) && pid == 1 && readBytes(sock, pong, 8, 2500))
        s.ping = int(tm.elapsed());
}

static void probeAccess(ServerInfo &s) {
    if (!s.ok || s.protocol <= 0) { s.access = "actualizá la lista primero"; return; }
    QString host = s.address;
    quint16 port = 25565;
    const int c = host.lastIndexOf(':');
    if (c > 0 && host.mid(c + 1).toInt() > 0) { port = quint16(host.mid(c + 1).toInt()); host = host.left(c); }
    QTcpSocket sock;
    sock.connectToHost(host, port);
    if (!sock.waitForConnected(2500)) { s.access = "sin conexión"; return; }

    QByteArray hs;
    writeVarInt(hs, 0x00);
    writeVarInt(hs, s.protocol);
    const QByteArray hb = host.toUtf8();
    writeVarInt(hs, hb.size());
    hs.append(hb);
    hs.append(char(port >> 8));
    hs.append(char(port & 0xFF));
    writeVarInt(hs, 2);
    QByteArray pkt;
    writeVarInt(pkt, hs.size());
    pkt.append(hs);

    QByteArray ls;
    writeVarInt(ls, 0x00);
    const QByteArray name = QByteArrayLiteral("QtMC_Check");
    writeVarInt(ls, name.size());
    ls.append(name);
    if (s.protocol >= 764) ls.append(QByteArray(16, '\0'));
    else if (s.protocol == 760) ls.append(QByteArray(2, '\0'));
    else if (s.protocol >= 759 && s.protocol <= 763) ls.append(QByteArray(1, '\0'));
    QByteArray lp;
    writeVarInt(lp, ls.size());
    lp.append(ls);
    sock.write(pkt);
    sock.write(lp);
    sock.flush();

    int len = 0, id = 0;
    if (!readVarInt(sock, len, 3000) || !readVarInt(sock, id, 3000)) { s.access = "sin respuesta"; return; }
    if (id == 0x01) { s.access = "solo premium"; }
    else if (id == 0x02 || id == 0x03) { s.access = "acepta no premium"; }
    else if (id == 0x04) { s.access = "indeterminado (proxy/mod)"; }
    else if (id == 0x00) {
        int jl = 0;
        QByteArray js;
        QString why;
        if (readVarInt(sock, jl, 2000) && jl > 0 && jl < 65536 && readBytes(sock, js, jl, 2000))
            why = js.trimmed().startsWith('{') ? flattenMotd(QJsonDocument::fromJson(js).object()) : QString::fromUtf8(js).remove('"');
        why.remove(QRegularExpression(QString(QChar(0x00A7)) + "."));
        const QString low = why.toLower();
        if (low.contains("whitelist") || low.contains("white-list") || low.contains("lista blanca"))
            s.access = "no premium + whitelist (necesitás permiso)";
        else if (low.contains("outdated") || low.contains("incompatible") || low.contains("versi"))
            s.access = "versión incompatible";
        else
            s.access = "rechazó: " + why.simplified().left(50);
    } else {
        s.access = "indeterminado";
    }
    sock.disconnectFromHost();
}


QString serversDialog(QWidget *parent, const QString &file) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Servidores");
    dlg.resize(940, 460);
    QString result;
    std::vector<ServerInfo> servers;
    {
        QFile f(file);
        if (f.open(QIODevice::ReadOnly))
            for (const auto &v : QJsonDocument::fromJson(f.readAll()).array()) {
                ServerInfo s;
                s.name = v.toObject()["name"].toString();
                s.address = v.toObject()["address"].toString();
                if (!s.address.isEmpty()) servers.push_back(s);
            }
    }
    auto save = [&] {
        QJsonArray a;
        for (const ServerInfo &s : servers) {
            QJsonObject o;
            o["name"] = s.name;
            o["address"] = s.address;
            a.append(o);
        }
        QDir().mkpath(QFileInfo(file).absolutePath());
        QFile f(file);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QJsonDocument(a).toJson());
    };

    auto *lay = new QVBoxLayout(&dlg);
    auto *table = new QTableWidget(0, 7);
    table->setHorizontalHeaderLabels(QStringList{"Nombre", "Dirección", "Jugadores", "Versión", "Ping", "Acceso", "MOTD"});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setStretchLastSection(true);
    auto *addBtn = new QPushButton("Agregar");
    auto *delBtn = new QPushButton("Quitar");
    auto *refBtn = new QPushButton("Actualizar");
    auto *useBtn = new QPushButton("Usar en el perfil");
    auto *probeBtn = new QPushButton("Probar acceso (¿no premium?)");
    auto *importBtn = new QPushButton("Importar lista...");
    auto *seedBtn = new QPushButton("Agregar mi lista");
    auto *row = new QHBoxLayout;
    row->addWidget(addBtn);
    row->addWidget(delBtn);
    row->addWidget(refBtn);
    row->addWidget(importBtn);
    row->addWidget(seedBtn);
    row->addWidget(probeBtn);
    row->addStretch(1);
    row->addWidget(useBtn);
    auto *status = new QLabel("Poné host o host:puerto. No resuelve registros SRV: si el servidor usa uno, escribí el puerto.");
    status->setWordWrap(true);
    lay->addWidget(table, 1);
    lay->addLayout(row);
    lay->addWidget(status);

    auto fillTable = [&] {
        table->setRowCount(int(servers.size()));
        for (int r = 0; r < int(servers.size()); ++r) {
            const ServerInfo &s = servers[r];
            auto put = [&](int col, const QString &text) { table->setItem(r, col, new QTableWidgetItem(text)); };
            put(0, s.name);
            put(1, s.address);
            put(2, s.ok ? QString("%1/%2").arg(s.online).arg(s.max) : QString("-"));
            put(3, s.ok ? s.version : QString("-"));
            put(4, s.ok && s.ping >= 0 ? QString::number(s.ping) + " ms" : (s.error.isEmpty() ? QString("-") : s.error));
            put(5, s.access.isEmpty() ? QString("-") : s.access);
            put(6, s.ok ? s.motd : QString());
        }
        table->resizeColumnsToContents();
        table->horizontalHeader()->setStretchLastSection(true);
    };
    auto refresh = [&] {
        if (servers.empty()) { fillTable(); return; }
        dlg.setEnabled(false);
        status->setText("Consultando servidores...");
        QList<QThread *> ths;
        for (ServerInfo &s : servers) {
            const QString prevAccess = s.access;
            s = ServerInfo{s.name, s.address};
            s.access = prevAccess;
            ServerInfo *p = &s;
            QThread *t = QThread::create([p] { pingServer(*p); });
            t->start();
            ths << t;
        }
        for (QThread *t : ths) { t->wait(); delete t; }
        dlg.setEnabled(true);
        fillTable();
        status->setText("Listo.");
    };

    QObject::connect(addBtn, &QPushButton::clicked, [&] {
        bool ok = false;
        const QString addr = QInputDialog::getText(&dlg, "Agregar servidor", "Dirección (host o host:puerto):", QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || addr.isEmpty()) return;
        QString name = QInputDialog::getText(&dlg, "Agregar servidor", "Nombre (opcional):", QLineEdit::Normal, addr, &ok).trimmed();
        if (!ok) return;
        ServerInfo s;
        s.name = name.isEmpty() ? addr : name;
        s.address = addr;
        servers.push_back(s);
        save();
        refresh();
    });
    QObject::connect(delBtn, &QPushButton::clicked, [&] {
        const int r = table->currentRow();
        if (r < 0 || r >= int(servers.size())) { status->setText("Elegí un servidor de la lista."); return; }
        servers.erase(servers.begin() + r);
        save();
        fillTable();
    });
    QObject::connect(seedBtn, &QPushButton::clicked, [&] {
        static const QStringList seed{
            "UniversoCraft,mc.universocraft.com", "LibreCraft,librecraft.com", "MineLatino,jugar.minelatino.net",
            "MineArg,MINEARG.NET", "SurviArg,survi.ar", "PikaNetwork,pika.host", "JartexNetwork,jartex.fun",
            "ComuGamers,mc.comugamers.com", "Minebox,mc.minebox.es", "ZoneCraft,play.zonecraft.es"};
        int added = 0;
        for (const QString &line : seed) {
            const int comma = line.indexOf(',');
            const QString nm = line.left(comma), addr = line.mid(comma + 1);
            bool dup = false;
            for (const ServerInfo &e : servers) if (e.address.compare(addr, Qt::CaseInsensitive) == 0) dup = true;
            if (dup) continue;
            ServerInfo ns;
            ns.name = nm;
            ns.address = addr;
            servers.push_back(ns);
            ++added;
        }
        save();
        status->setText(QString("Agregados: %1. Usá 'Probar acceso' para ver cuáles aceptan no premium.").arg(added));
        refresh();
    });
    QObject::connect(importBtn, &QPushButton::clicked, [&] {
        bool ok = false;
        const QString text = QInputDialog::getMultiLineText(&dlg, "Importar servidores",
                "Pegá una dirección por línea (o  nombre,dirección):", QString(), &ok);
        if (!ok) return;
        static const QRegularExpression addrRx("^[A-Za-z0-9._-]+(:\\d{1,5})?$");
        int added = 0;
        for (QString line : text.split('\n', Qt::SkipEmptyParts)) {
            line = line.trimmed();
            if (line.isEmpty() || line.startsWith('#')) continue;
            QString nm, addr = line;
            const int comma = line.indexOf(',');
            if (comma > 0) { nm = line.left(comma).trimmed(); addr = line.mid(comma + 1).trimmed(); }
            if (!addrRx.match(addr).hasMatch()) continue;
            bool dup = false;
            for (const ServerInfo &e : servers) if (e.address.compare(addr, Qt::CaseInsensitive) == 0) dup = true;
            if (dup) continue;
            ServerInfo ns;
            ns.name = nm.isEmpty() ? addr : nm;
            ns.address = addr;
            servers.push_back(ns);
            ++added;
        }
        save();
        status->setText(QString("Agregados: %1.").arg(added));
        refresh();
    });
    QObject::connect(probeBtn, &QPushButton::clicked, [&] {
        const int r = table->currentRow();
        if (r < 0 || r >= int(servers.size())) { status->setText("Elegí un servidor de la lista."); return; }
        dlg.setEnabled(false);
        status->setText("Probando el acceso a " + servers[r].address + "...");
        runInThread([&] { probeAccess(servers[r]); });
        dlg.setEnabled(true);
        fillTable();
        table->selectRow(r);
        status->setText("Resultado: " + servers[r].access + ". (Probar acceso intenta un inicio de sesión sin completarlo.)");
    });
    QObject::connect(refBtn, &QPushButton::clicked, refresh);
    QObject::connect(useBtn, &QPushButton::clicked, [&] {
        const int r = table->currentRow();
        if (r < 0 || r >= int(servers.size())) { status->setText("Elegí un servidor de la lista."); return; }
        result = servers[r].address;
        dlg.accept();
    });

    fillTable();
    QTimer::singleShot(0, &dlg, refresh);
    dlg.exec();
    return result;
}


void modsManagerDialog(QWidget *parent, const QString &modsDir, const QString &version, int loader) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Mods instalados");
    dlg.resize(580, 480);
    auto *lay = new QVBoxLayout(&dlg);
    auto *info = new QLabel("Tildado = activo. Destildá un mod para desactivarlo sin borrarlo (se renombra a .jar.disabled).");
    info->setWordWrap(true);
    auto *list = new QListWidget;
    auto *btns = new QHBoxLayout;
    auto *refreshBtn = new QPushButton("Actualizar");
    auto *openBtn = new QPushButton("Abrir carpeta");
    auto *delBtn = new QPushButton("Eliminar seleccionado");
    auto *updBtn = new QPushButton("Buscar actualizaciones");
    btns->addWidget(refreshBtn);
    btns->addWidget(openBtn);
    btns->addWidget(updBtn);
    btns->addStretch(1);
    btns->addWidget(delBtn);
    auto *status = new QLabel;
    status->setWordWrap(true);
    lay->addWidget(info);
    lay->addWidget(list, 1);
    lay->addLayout(btns);
    lay->addWidget(status);

    auto reload = [&] {
        QSignalBlocker blk(list);
        list->clear();
        const QFileInfoList files = QDir(modsDir).entryInfoList({"*.jar", "*.jar.disabled"}, QDir::Files, QDir::Name | QDir::IgnoreCase);
        for (const QFileInfo &fi : files) {
            const bool off = fi.fileName().endsWith(".disabled");
            auto *it = new QListWidgetItem(QString("%1   (%2 KB)").arg(fi.fileName()).arg(fi.size() / 1024));
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(off ? Qt::Unchecked : Qt::Checked);
            it->setData(Qt::UserRole, fi.absoluteFilePath());
            list->addItem(it);
        }
        status->setText(QString("%1 mods en %2").arg(list->count()).arg(modsDir));
    };

    QObject::connect(list, &QListWidget::itemChanged, [&](QListWidgetItem *it) {
        const QString path = it->data(Qt::UserRole).toString();
        const bool wantOn = it->checkState() == Qt::Checked;
        const bool isOff = path.endsWith(".disabled");
        if (wantOn != isOff) return;
        QString np;
        QSignalBlocker blk(list);
        if (setModEnabled(path, wantOn, np)) {
            it->setData(Qt::UserRole, np);
            it->setText(QString("%1   (%2 KB)").arg(QFileInfo(np).fileName()).arg(QFileInfo(np).size() / 1024));
            status->setText(wantOn ? "Activado: " + QFileInfo(np).fileName() : "Desactivado: " + QFileInfo(path).fileName());
        } else {
            it->setCheckState(wantOn ? Qt::Unchecked : Qt::Checked);
            status->setText("No se pudo renombrar " + QFileInfo(path).fileName());
        }
    });
    QObject::connect(updBtn, &QPushButton::clicked, [&] {
        if (loader == 0 || version.isEmpty()) { status->setText("Las actualizaciones necesitan un perfil con Fabric o Quilt."); return; }
        const QStringList jars = QDir(modsDir).entryList({"*.jar"}, QDir::Files);
        if (jars.isEmpty()) { status->setText("No hay mods activos para revisar."); return; }
        dlg.setEnabled(false);
        status->setText("Consultando Modrinth...");
        Http http;
        QList<ModUpdate> upds;
        int recognized = 0;
        const bool ok = findModUpdates(http, modsDir, version, loader, upds, recognized);
        dlg.setEnabled(true);
        if (!ok) { status->setText("Error de red al consultar Modrinth."); return; }
        if (upds.isEmpty()) { status->setText(QString("Todo al día (%1 mods reconocidos en Modrinth).").arg(recognized)); return; }
        QStringList lines;
        for (const ModUpdate &u : upds) lines << u.oldFile + "  ->  " + u.newName;
        if (QMessageBox::question(&dlg, "Actualizaciones disponibles",
                QString("Hay %1 actualizaciones:\n\n%2\n\nLos archivos viejos se mueven a la carpeta mods_old. ¿Aplicar?")
                    .arg(upds.size()).arg(lines.join("\n"))) != QMessageBox::Yes) {
            status->setText(QString("%1 actualizaciones disponibles (sin aplicar).").arg(upds.size()));
            return;
        }
        dlg.setEnabled(false);
        int done = 0, failed = 0;
        for (const ModUpdate &u : upds) {
            status->setText("Descargando " + u.newName + "...");
            if (applyModUpdate(http, modsDir, u)) ++done; else ++failed;
        }
        dlg.setEnabled(true);
        reload();
        status->setText(QString("Actualizados: %1. Fallaron: %2. Los .jar viejos están en mods_old.").arg(done).arg(failed));
    });
    QObject::connect(refreshBtn, &QPushButton::clicked, reload);
    QObject::connect(openBtn, &QPushButton::clicked, [&] {
        QDir().mkpath(modsDir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(modsDir));
    });
    QObject::connect(delBtn, &QPushButton::clicked, [&] {
        auto *it = list->currentItem();
        if (!it) { status->setText("Elegí un mod de la lista."); return; }
        const QString path = it->data(Qt::UserRole).toString();
        if (QMessageBox::question(&dlg, "Eliminar mod", "¿Borrar " + QFileInfo(path).fileName() + " del disco?") != QMessageBox::Yes)
            return;
        QFile::remove(path);
        reload();
    });
    reload();
    dlg.exec();
}
