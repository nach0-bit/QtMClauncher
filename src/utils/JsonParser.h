#pragma once
#include <QtCore>

#ifdef Q_OS_WIN
inline const QString OS_NAME = QStringLiteral("windows");
#else
inline const QString OS_NAME = QStringLiteral("linux");
#endif

bool osMatch(const QJsonObject &os);
bool rulesAllow(const QJsonArray &rules);
void mergeVersionJson(QJsonObject &base, const QJsonObject &child);
