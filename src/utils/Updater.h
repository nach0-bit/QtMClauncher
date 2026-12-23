#pragma once
#include "core/Http.h"
#include <QtCore>

// Canales de actualización del launcher: cada canal es una rama del repo en GitHub.
//   stable  -> versión probada (rama "stable")
//   nightly -> versión de pruebas (rama "nightly")
// Install.sh compila el launcher pasando el commit y el canal (QTMC_COMMIT / QTMC_CHANNEL).
// En una compilación manual esos datos quedan vacíos y no se avisa de nada.

QString normalizeChannel(const QString &c);   // devuelve "stable" o "nightly" (por defecto "stable")
QString installedCommit();                    // "" si es una compilación manual
QString installedChannel();                   // "stable" / "nightly" / "" si es manual
// Cómo se instaló: "binary" (paquete precompilado) o "source" (compilado en la PC). Lo escribe Install.sh en
// install-method, junto al ejecutable. "" si no está (compilación manual).
QString installMethod();

struct LauncherUpdate {
    bool ok = false;            // se pudo consultar GitHub
    bool noBuildInfo = false;   // compilación manual: no hay con qué comparar
    bool available = false;     // hay algo para instalar
    bool channelChange = false; // el canal elegido no es el instalado
    QString branch, latestSha, latestMsg;
};

// Bloquea mientras consulta la API pública de GitHub: llamar desde un hilo aparte.
LauncherUpdate fetchLauncherUpdate(Http &http, const QString &channel);

QString updateShellCommand(const QString &channel);   // curl ... | bash -s -- --branch <canal>
bool runUpdateInTerminal(const QString &channel);     // Linux: abre una terminal y corre el instalador
