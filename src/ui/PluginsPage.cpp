#include "ui/PluginsPage.h"

PluginsPage::PluginsPage(const QString &pluginsDir, QSettings &cfg, QWidget *parent)
    : QWidget(parent), mgr(pluginsDir, cfg) {
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);

    auto *intro = new QLabel("Extensiones en Lua para el launcher. Vienen desactivadas: activá solo las de gente en la que confíes.");
    intro->setObjectName("muted");
    intro->setWordWrap(true);
    lay->addWidget(intro);

    auto *row = new QHBoxLayout;
    auto *example = new QPushButton("Crear ejemplo");
    auto *reload = new QPushButton("Recargar");
    auto *folder = new QPushButton("Abrir carpeta");
    row->addWidget(example);
    row->addWidget(reload);
    row->addWidget(folder);
    row->addStretch(1);
    lay->addLayout(row);

    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->viewport()->setAutoFillBackground(false);
    list = new QWidget;
    list->setAutoFillBackground(false);
    listLay = new QVBoxLayout(list);
    listLay->setContentsMargins(0, 0, 0, 0);
    scroll->setWidget(list);
    lay->addWidget(scroll, 1);

    QObject::connect(example, &QPushButton::clicked, this, [this] {
        if (!PluginManager::writeExample(mgr.dir())) QMessageBox::warning(this, "Plugins", "No pude crear el ejemplo.");
        mgr.reload();
    });
    QObject::connect(reload, &QPushButton::clicked, this, [this] { mgr.reload(); });
    QObject::connect(folder, &QPushButton::clicked, this, [this] {
        QDir().mkpath(mgr.dir());
        QDesktopServices::openUrl(QUrl::fromLocalFile(mgr.dir()));
    });
    mgr.onChanged = [this] { rebuild(); };
}

void PluginsPage::toggle(const QString &id, const QString &name, bool on) {
    if (on && QMessageBox::question(this, "Activar plugin",
            "¿Activar \"" + name + "\"?\n\nUn plugin puede mostrar mensajes y botones y ver tu perfil (nombre, versión, usuario). "
            "No tiene acceso a tus archivos ni a internet.", QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        rebuild();
        return;
    }
    mgr.setEnabled(id, on);
}

void PluginsPage::rebuild() {
    // Los widgets viejos se borran después: puede que uno de ellos sea el que disparó este rebuild.
    while (QLayoutItem *it = listLay->takeAt(0)) {
        if (QWidget *w = it->widget()) { w->hide(); w->deleteLater(); }
        delete it;
    }
    const QList<PluginInfo> all = mgr.infos();
    if (all.isEmpty()) {
        auto *none = new QLabel("Todavía no hay plugins. Tocá \"Crear ejemplo\" para ver uno.");
        none->setObjectName("muted");
        listLay->addWidget(none);
    }
    for (const PluginInfo &p : all) {
        auto *box = new QGroupBox(p.name + (p.version.isEmpty() ? QString() : "  " + p.version));
        auto *v = new QVBoxLayout(box);
        const QString about = p.description + (p.author.isEmpty() ? QString() : "  (por " + p.author + ")");
        if (!about.trimmed().isEmpty()) {
            auto *d = new QLabel(about.trimmed());
            d->setTextFormat(Qt::PlainText);   // texto de terceros: nunca como HTML
            d->setWordWrap(true);
            v->addWidget(d);
        }
        auto *on = new QCheckBox("Activado");
        on->setChecked(p.enabled);
        v->addWidget(on);
        QObject::connect(on, &QCheckBox::toggled, this, [this, id = p.id, name = p.name](bool checked) { toggle(id, name, checked); });
        if (!p.buttons.isEmpty()) {
            auto *btns = new QHBoxLayout;
            for (int i = 0; i < p.buttons.size(); ++i) {
                auto *b = new QPushButton(QString(p.buttons[i]).replace('&', "&&"));
                btns->addWidget(b);
                QObject::connect(b, &QPushButton::clicked, this, [this, id = p.id, i] { mgr.pressButton(id, i); });
            }
            btns->addStretch(1);
            v->addLayout(btns);
        }
        if (!p.error.isEmpty()) {
            auto *e = new QLabel(p.error);
            e->setTextFormat(Qt::PlainText);
            e->setWordWrap(true);
            e->setStyleSheet("color: #e5534b;");
            v->addWidget(e);
        }
        listLay->addWidget(box);
    }
    listLay->addStretch(1);
}
