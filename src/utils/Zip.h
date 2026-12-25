#pragma once
#include <QtCore>

// Lector de .zip/.jar propio (sobre miniz), para no depender de programas externos como "tar" o "unzip".
// Se usa en Windows (no todos los sistemas traen "tar": por ejemplo Wine/Winlator).

// Extrae el zip dentro de dir. Rechaza rutas absolutas o con "..". Con skipMetaInf no extrae META-INF/.
bool unzipTo(const QString &zip, const QString &dir, bool skipMetaInf);

// Contenido de un archivo del zip ("" si no está o falla).
QByteArray unzipEntry(const QString &zip, const QString &entry);
