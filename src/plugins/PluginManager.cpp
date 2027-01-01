#include "plugins/PluginManager.h"
// Lua se compila como C++ (ver CMakeLists): sus errores usan excepciones y los destructores se ejecutan bien.
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
#include <cstdlib>

namespace {
constexpr size_t kMemLimit = 32 * 1024 * 1024;   // por plugin
constexpr int kTimeLimitMs = 2000;               // por cada llamada
constexpr int kMaxLines = 200;                   // líneas de registro por llamada
constexpr int kMaxButtons = 8;
const QStringList kEvents{"before_play", "game_exit", "crash"};
}

struct PluginManager::Plugin {
    PluginInfo info;
    PluginManager *mgr = nullptr;
    lua_State *L = nullptr;
    size_t mem = 0;
    int lines = 0;
    bool timedOut = false;
    QElapsedTimer timer;
    QHash<QString, QList<int>> handlers;   // evento -> referencias a funciones de Lua
    QList<int> buttonRefs;
};

namespace {

PluginManager::Plugin *self(lua_State *L) { return *static_cast<PluginManager::Plugin **>(lua_getextraspace(L)); }

void *limitedAlloc(void *ud, void *ptr, size_t osize, size_t nsize) {
    auto *p = static_cast<PluginManager::Plugin *>(ud);
    const size_t old = ptr ? osize : 0;
    if (nsize == 0) { std::free(ptr); p->mem -= old; return nullptr; }
    if (p->mem - old + nsize > kMemLimit) return nullptr;
    void *n = std::realloc(ptr, nsize);
    if (n) p->mem = p->mem - old + nsize;
    return n;
}

void timeHook(lua_State *L, lua_Debug *) {
    if (self(L)->timer.elapsed() <= kTimeLimitMs) return;
    self(L)->timedOut = true;
    lua_sethook(L, timeHook, LUA_MASKCOUNT, 1);   // desde ahora en cada instrucción: un pcall no puede tapar el corte
    luaL_error(L, "el plugin tardó más de 2 segundos y se interrumpió");
}

int traceback(lua_State *L) {
    const char *msg = lua_tostring(L, 1);
    luaL_traceback(L, L, msg ? msg : "error sin mensaje", 1);
    return 1;
}

QString argText(lua_State *L, int i) {
    size_t n = 0;
    const char *s = luaL_tolstring(L, i, &n);
    const QString out = QString::fromUtf8(s, qsizetype(qMin<size_t>(n, 4000)));
    lua_pop(L, 1);
    return out;
}

int apiLog(lua_State *L) {
    QStringList parts;
    for (int i = 1, n = lua_gettop(L); i <= n; ++i) parts << argText(L, i);
    auto *p = self(L);
    p->mgr->log(*p, parts.join(' '));
    return 0;
}

int apiOn(lua_State *L) {
    const char *ev = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (!kEvents.contains(QString::fromUtf8(ev))) return luaL_error(L, "evento desconocido: %s (hay: before_play, game_exit, crash)", ev);
    lua_pushvalue(L, 2);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    self(L)->handlers[QString::fromUtf8(ev)].append(ref);
    return 0;
}

int apiButton(lua_State *L) {
    const char *text = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    auto *p = self(L);
    if (p->buttonRefs.size() >= kMaxButtons) return luaL_error(L, "un plugin puede tener hasta %d botones", kMaxButtons);
    lua_pushvalue(L, 2);
    p->buttonRefs.append(luaL_ref(L, LUA_REGISTRYINDEX));
    p->info.buttons.append(QString::fromUtf8(text).left(40));
    return 0;
}

int apiMessage(lua_State *L) {
    self(L)->mgr->message(self(L)->info.name + ":\n\n" + argText(L, 1));
    return 0;
}

void pushMap(lua_State *L, const QVariantMap &m) {
    lua_createtable(L, 0, int(m.size()));
    for (auto it = m.begin(); it != m.end(); ++it) {
        const QVariant &v = it.value();
        if (v.typeId() == QMetaType::Int || v.typeId() == QMetaType::LongLong) lua_pushinteger(L, v.toLongLong());
        else if (v.typeId() == QMetaType::Bool) lua_pushboolean(L, v.toBool());
        else { const QByteArray s = v.toString().toUtf8(); lua_pushlstring(L, s.constData(), size_t(s.size())); }
        lua_setfield(L, -2, it.key().toUtf8().constData());
    }
}

int apiProfile(lua_State *L) {
    auto *p = self(L);
    if (!p->mgr->profileInfo) { lua_pushnil(L); return 1; }
    pushMap(L, p->mgr->profileInfo());
    return 1;
}

// setmetatable sin __gc: los finalizadores corren sin límite de tiempo y podrían colgar el launcher.
int safeSetmetatable(lua_State *L) {
    lua_settop(L, 2);
    if (lua_istable(L, 2)) {
        lua_pushliteral(L, "__gc");
        if (lua_rawget(L, 2) != LUA_TNIL) return luaL_error(L, "__gc no está permitido en plugins");
        lua_pop(L, 1);
    }
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, 2, 1);
    return 1;
}

int setupState(lua_State *L) {
    const luaL_Reg libs[] = {{LUA_GNAME, luaopen_base}, {LUA_TABLIBNAME, luaopen_table}, {LUA_STRLIBNAME, luaopen_string},
                             {LUA_MATHLIBNAME, luaopen_math}, {LUA_UTF8LIBNAME, luaopen_utf8}, {LUA_COLIBNAME, luaopen_coroutine}};
    for (const luaL_Reg &l : libs) { luaL_requiref(L, l.name, l.func, 1); lua_pop(L, 1); }
    for (const char *name : {"dofile", "loadfile", "load", "require"}) { lua_pushnil(L); lua_setglobal(L, name); }
    lua_getglobal(L, "string"); lua_pushnil(L); lua_setfield(L, -2, "dump"); lua_pop(L, 1);
    lua_getglobal(L, "setmetatable"); lua_pushcclosure(L, safeSetmetatable, 1); lua_setglobal(L, "setmetatable");
    lua_pushcfunction(L, apiLog); lua_setglobal(L, "print");

    lua_newtable(L);
    lua_pushinteger(L, PluginManager::ApiVersion); lua_setfield(L, -2, "api");
    lua_pushcfunction(L, apiLog); lua_setfield(L, -2, "log");
    lua_pushcfunction(L, apiOn); lua_setfield(L, -2, "on");
    lua_pushcfunction(L, apiProfile); lua_setfield(L, -2, "profile");
    lua_newtable(L);
    lua_pushcfunction(L, apiButton); lua_setfield(L, -2, "button");
    lua_pushcfunction(L, apiMessage); lua_setfield(L, -2, "message");
    lua_setfield(L, -2, "ui");
    lua_setglobal(L, "qtmc");
    return 0;
}

struct LoadArg { const QByteArray *code; };
int runMain(lua_State *L) {
    const auto *a = static_cast<LoadArg *>(lua_touserdata(L, 1));
    // "t": solo texto. El bytecode de Lua puede romper el intérprete, así que no se acepta.
    if (luaL_loadbufferx(L, a->code->constData(), size_t(a->code->size()), "@main.lua", "t") != LUA_OK) return lua_error(L);
    lua_call(L, 0, 0);
    return 0;
}

struct CallArg { int ref; const QVariantMap *data; };
int runRef(lua_State *L) {
    const auto *a = static_cast<CallArg *>(lua_touserdata(L, 1));
    lua_rawgeti(L, LUA_REGISTRYINDEX, a->ref);
    if (a->data) pushMap(L, *a->data);
    lua_call(L, a->data ? 1 : 0, 0);
    return 0;
}

} // namespace

PluginManager::PluginManager(const QString &pluginsDir, QSettings &settings, QObject *parent)
    : QObject(parent), root(pluginsDir), cfg(settings) {}

PluginManager::~PluginManager() {
    for (auto &p : plugins) unload(*p);
}

void PluginManager::log(const Plugin &p, const QString &line) {
    auto &mp = const_cast<Plugin &>(p);
    if (mp.lines > kMaxLines) return;
    const bool last = ++mp.lines > kMaxLines;
    if (onLog) onLog("[plugin " + p.info.name + "] " + (last ? QString("(demasiados mensajes: se omiten los siguientes)") : line));
}

void PluginManager::message(const QString &text) {
    if (pendingMessages >= 3) return;
    ++pendingMessages;
    // Se muestra cuando Lua ya terminó: un diálogo abre su propio bucle de eventos y no conviene hacerlo a mitad de una llamada.
    QTimer::singleShot(0, this, [this, text] {
        if (onMessage) onMessage(text);
        --pendingMessages;
    });
}

void PluginManager::changed() {
    if (onChanged) QTimer::singleShot(0, this, [this] { if (onChanged) onChanged(); });
}

bool PluginManager::protectedCall(Plugin &p, int (*fn)(lua_State *), void *arg) {
    lua_State *L = p.L;
    p.lines = 0;
    p.timedOut = false;
    p.timer.start();
    lua_sethook(L, timeHook, LUA_MASKCOUNT, 1000);
    lua_settop(L, 0);
    lua_pushcfunction(L, traceback);
    lua_pushcfunction(L, fn);
    lua_pushlightuserdata(L, arg);
    const int rc = lua_pcall(L, 1, 0, 1);
    if (rc == LUA_OK) { lua_settop(L, 0); return true; }
    const char *msg = lua_tostring(L, -1);
    p.info.error = rc == LUA_ERRMEM ? QString("se quedó sin memoria (límite 32 MB)") : QString::fromUtf8(msg ? msg : "error desconocido");
    lua_settop(L, 0);
    p.lines = 0;
    // Un plugin que se colgó o se quedó sin memoria se detiene: si no, frenaría el launcher en cada evento.
    const bool stop = p.timedOut || rc == LUA_ERRMEM;
    if (stop) p.info.error += " (plugin detenido; desactivalo y activalo para reintentar)";
    log(p, "ERROR: " + p.info.error);
    if (stop) unload(p);
    changed();
    return false;
}

void PluginManager::unload(Plugin &p) {
    if (p.L) lua_close(p.L);
    p.L = nullptr;
    p.mem = 0;
    p.handlers.clear();
    p.buttonRefs.clear();
    p.info.buttons.clear();
}

void PluginManager::load(Plugin &p) {
    unload(p);
    p.info.error.clear();
    QFile f(p.info.dir + "/main.lua");
    if (!f.open(QIODevice::ReadOnly) || f.size() > 1024 * 1024) { p.info.error = "no se pudo leer main.lua (máximo 1 MB)"; return; }
    const QByteArray code = f.readAll();
    p.L = lua_newstate(limitedAlloc, &p);
    if (!p.L) { p.info.error = "no se pudo crear el intérprete"; return; }
    *static_cast<Plugin **>(lua_getextraspace(p.L)) = &p;
    LoadArg arg{&code};
    if (!protectedCall(p, setupState, nullptr) || !protectedCall(p, runMain, &arg)) {
        const QString err = p.info.error;
        unload(p);             // si falla al cargar, no queda nada a medias
        p.info.error = err;
    }
}

void PluginManager::reload() {
    for (auto &p : plugins) unload(*p);
    plugins.clear();
    static const QRegularExpression idRx("^[A-Za-z0-9_-][A-Za-z0-9._-]{0,39}$");
    const QDir base(root);
    for (const QString &id : base.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        auto p = std::make_unique<Plugin>();
        p->mgr = this;
        p->info.id = id;
        p->info.dir = base.filePath(id);
        p->info.name = id;
        QFile f(p->info.dir + "/plugin.json");
        QJsonObject o;
        if (f.open(QIODevice::ReadOnly) && f.size() < 64 * 1024) o = QJsonDocument::fromJson(f.readAll()).object();
        if (!o.isEmpty()) {
            p->info.name = o["name"].toString(id).left(60);
            p->info.version = o["version"].toString().left(20);
            p->info.author = o["author"].toString().left(60);
            p->info.description = o["description"].toString().left(300);
        }
        const bool valid = !o.isEmpty() && idRx.match(id).hasMatch() && QFile::exists(p->info.dir + "/main.lua");
        if (!valid) p->info.error = "falta plugin.json o main.lua, o el nombre de la carpeta tiene caracteres raros";
        p->info.enabled = valid && cfg.value("plugins/" + id, false).toBool();
        Plugin &ref = *p;
        plugins.push_back(std::move(p));
        if (ref.info.enabled) load(ref);
    }
    changed();
}

PluginManager::Plugin *PluginManager::find(const QString &id) const {
    for (const auto &p : plugins)
        if (p->info.id == id) return p.get();
    return nullptr;
}

QList<PluginInfo> PluginManager::infos() const {
    QList<PluginInfo> out;
    for (const auto &p : plugins) out << p->info;
    return out;
}

void PluginManager::setEnabled(const QString &id, bool on) {
    Plugin *p = find(id);
    if (!p) return;
    cfg.setValue("plugins/" + id, on);
    p->info.enabled = on;
    if (on) load(*p);
    else { unload(*p); p->info.error.clear(); }
    changed();
}

void PluginManager::emitEvent(const QString &event, const QVariantMap &data) {
    for (auto &p : plugins) {
        if (!p->L) continue;
        const QList<int> refs = p->handlers.value(event);
        for (int ref : refs) {
            if (!p->L) break;   // se detuvo en la llamada anterior
            CallArg a{ref, &data};
            protectedCall(*p, runRef, &a);
        }
    }
}

void PluginManager::pressButton(const QString &id, int index) {
    Plugin *p = find(id);
    if (!p || !p->L || index < 0 || index >= p->buttonRefs.size()) return;
    CallArg a{p->buttonRefs[index], nullptr};
    protectedCall(*p, runRef, &a);
}

bool PluginManager::writeExample(const QString &pluginsDir) {
    const QString dir = pluginsDir + "/ejemplo";
    if (QFile::exists(dir + "/main.lua")) return true;   // no pisar lo que el usuario haya editado
    if (!QDir().mkpath(dir)) return false;
    auto write = [&](const QString &name, const char *text) {
        QFile f(dir + "/" + name);
        return f.open(QIODevice::WriteOnly) && f.write(text) >= 0;
    };
    return write("plugin.json", R"EJ({
  "name": "Ejemplo",
  "version": "1.0",
  "author": "QtMC",
  "description": "Avisa qué vas a jugar, suma el tiempo de la sesión y agrega un botón."
}
)EJ") && write("main.lua", R"EJ(-- Plugin de ejemplo de QtMC Launcher. Documentación: docs/PLUGINS.md
local total = 0

qtmc.log("Cargado (API " .. qtmc.api .. ")")

qtmc.on("before_play", function(e)
  qtmc.log("Vas a jugar " .. e.version .. " con " .. e.loader)
end)

qtmc.on("game_exit", function(e)
  total = total + e.seconds
  qtmc.log("Jugaste " .. e.seconds .. " s. En esta sesión del launcher: " .. total .. " s")
end)

qtmc.on("crash", function(e)
  qtmc.ui.message("Minecraft cerró con error (código " .. e.code .. "). Mirá la pestaña Registro.")
end)

qtmc.ui.button("Ver perfil", function()
  local p = qtmc.profile()
  qtmc.ui.message(p.profile .. ": " .. p.version .. " (" .. p.loader .. ")")
end)
)EJ");
}
