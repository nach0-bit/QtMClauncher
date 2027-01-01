#pragma once
#include <QtCore>
#include <functional>
#include <memory>
#include <vector>

// Plugins en Lua. Cada uno vive en <raíz>/plugins/<id>/ con plugin.json y main.lua, y corre en su propio intérprete.
//
// Aislamiento (básico, no es una frontera de seguridad auditada):
//   - sin acceso a archivos, procesos ni red (no existen io, os, require, load, dofile);
//   - límite de memoria por plugin y de tiempo por cada llamada;
//   - un plugin nuevo viene desactivado: lo activa el usuario.
// Este archivo no usa widgets, así se puede probar sin interfaz. Todo corre en el hilo de quien lo llama.

struct PluginInfo {
    QString id, dir, name, version, author, description, error;
    bool enabled = false;
    QStringList buttons;
};

class PluginManager : public QObject {
public:
    static constexpr int ApiVersion = 1;

    PluginManager(const QString &pluginsDir, QSettings &cfg, QObject *parent = nullptr);
    ~PluginManager() override;

    std::function<void(const QString &)> onLog;        // línea para el Registro
    std::function<void(const QString &)> onMessage;    // qtmc.ui.message (se entrega después de que Lua termina)
    std::function<void()> onChanged;                   // cambió la lista, un botón o un error
    std::function<QVariantMap()> profileInfo;          // lo que devuelve qtmc.profile()

    QString dir() const { return root; }
    void reload();                                     // vuelve a leer la carpeta y carga los activados
    QList<PluginInfo> infos() const;
    void setEnabled(const QString &id, bool on);
    void emitEvent(const QString &event, const QVariantMap &data);   // "before_play", "game_exit", "crash"
    void pressButton(const QString &id, int index);

    static bool writeExample(const QString &pluginsDir);   // crea plugins/ejemplo si no existe

    struct Plugin;   // detalle interno (lo usan las funciones de Lua)
    void log(const Plugin &p, const QString &line);
    void message(const QString &text);

private:
    QString root;
    QSettings &cfg;
    std::vector<std::unique_ptr<Plugin>> plugins;
    int pendingMessages = 0;

    Plugin *find(const QString &id) const;
    void load(Plugin &p);
    void unload(Plugin &p);
    bool protectedCall(Plugin &p, int (*fn)(struct lua_State *), void *arg);
    void changed();
};
