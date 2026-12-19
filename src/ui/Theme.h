#pragma once
#include <QtWidgets>

QColor defaultAccent();
// Lee "dark", "accent" y "qss" de la configuración y aplica el tema a toda la app.
void applyTheme(const QSettings &cfg);
