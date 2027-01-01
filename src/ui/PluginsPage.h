#pragma once
#include <QtWidgets>
#include "plugins/PluginManager.h"

// Pestaña "Plugins": lista, activar o desactivar, botones que registran los plugins y errores.
class PluginsPage : public QWidget {
public:
    PluginsPage(const QString &pluginsDir, QSettings &cfg, QWidget *parent = nullptr);
    PluginManager &manager() { return mgr; }

private:
    PluginManager mgr;
    QWidget *list = nullptr;
    QVBoxLayout *listLay = nullptr;
    void rebuild();
    void toggle(const QString &id, const QString &name, bool on);
};
