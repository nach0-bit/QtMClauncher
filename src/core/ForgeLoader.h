#pragma once
#include <QtCore>

// Forge y NeoForge modernos (Minecraft 1.13 o superior). Se instalan con el instalador oficial en modo
// "--installClient", que deja una versión en versions/<id>/<id>.json con "inheritsFrom" hacia la de Minecraft;
// después el launcher la arranca como cualquier otra versión.
//
// Las funciones de este archivo no hacen red ni tocan la interfaz: reciben los datos ya descargados.

// Compara versiones con puntos ("47.2.0" < "47.10.1"); ignora sufijos como "-beta".
int compareDotted(const QString &a, const QString &b);

// "1.20.4" -> 20, 4; false si no es una versión 1.x.
bool parseMcVersion(const QString &mc, int &minor, int &patch);

// Forge/NeoForge con instalador sin ventana: Minecraft 1.13 o superior.
bool modernForgeSupported(const QString &mc);

// NeoForge (desde la 1.20.2) numera sus versiones así: "1.21.1" -> "21.1." , "1.21" -> "21.0.". "" si no aplica.
QString neoForgePrefix(const QString &mc);

// promotions_slim.json de Forge: devuelve la versión recomendada o, si no hay, la última ("" si no hay ninguna).
QString pickForgeVersion(const QByteArray &promotionsJson, const QString &mc);

// maven-metadata.xml de NeoForge: la última versión estable de esa versión de Minecraft (si solo hay beta, la última beta).
QString pickNeoForgeVersion(const QByteArray &metadataXml, const QString &mc);

QString loaderInstallerUrl(int loader, const QString &mc, const QString &ver);

// Id que el instalador crea normalmente: "1.20.1-forge-47.2.0" / "neoforge-21.1.77".
QString expectedVersionId(int loader, const QString &mc, const QString &ver);

// Versión ya instalada en versions/ (la más nueva) para ese Minecraft; "" si no hay.
QString installedLoaderVersion(const QString &root, int loader, const QString &mc);

// Id real de la versión que va a crear un instalador (lo lee de install_profile.json dentro del .jar).
QString readInstallerVersionId(const QString &installerJar);
