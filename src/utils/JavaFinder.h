#pragma once
#include "core/Http.h"
#include <QtCore>
#include <functional>

QList<QPair<int, QString>> findJavas(const QString &extraRoot = QString());
QString pickJava(int required, int &foundMajor, const QString &extraRoot = QString());
bool downloadJava(Http &http, int req, const QString &root,
                  const std::function<void(const QString &)> &log,
                  const std::function<void(int, int)> &progress);
