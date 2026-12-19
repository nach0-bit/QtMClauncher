#pragma once
#include <QtCore>

// Tipos de loader de un perfil (se guardan como número en profiles.json: no cambiar el orden).
enum LoaderKind { LoaderVanilla = 0, LoaderFabric = 1, LoaderQuilt = 2, LoaderForge = 3, LoaderNeoForge = 4 };

inline bool isForgeLike(int l) { return l == LoaderForge || l == LoaderNeoForge; }

inline QString loaderLabel(int l) {
    switch (l) {
        case LoaderFabric: return QStringLiteral("Fabric");
        case LoaderQuilt: return QStringLiteral("Quilt");
        case LoaderForge: return QStringLiteral("Forge");
        case LoaderNeoForge: return QStringLiteral("NeoForge");
        default: return QStringLiteral("Vanilla");
    }
}

// Nombres de loader que entiende Modrinth para filtrar mods (Quilt también acepta mods de Fabric).
inline QStringList modrinthLoaders(int l) {
    switch (l) {
        case LoaderQuilt: return {"quilt", "fabric"};
        case LoaderForge: return {"forge"};
        case LoaderNeoForge: return {"neoforge"};
        default: return {"fabric"};
    }
}

// ["quilt","fabric"] como texto JSON, para los filtros de la API.
inline QString modrinthLoadersJson(int l) {
    QStringList q;
    for (const QString &s : modrinthLoaders(l)) q << "\"" + s + "\"";
    return "[" + q.join(",") + "]";
}

// "categories:quilt","categories:fabric" para las facetas de búsqueda.
inline QString modrinthCategoryFacets(int l) {
    QStringList q;
    for (const QString &s : modrinthLoaders(l)) q << "\"categories:" + s + "\"";
    return q.join(",");
}
