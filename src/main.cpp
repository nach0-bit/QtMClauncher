#include "core/Worker.h"
#include "models/Profile.h"
#include "ui/MainWindow.h"
#include "ui/Theme.h"
#include "utils/FileManager.h"
#include <QtWidgets>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QSettings cfg("qtmclauncher", "qtmclauncher");
    applyTheme(cfg);

    Worker worker;
    worker.root = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/qtmclauncher";
    QDir().mkpath(worker.root);
    loadHashCache(worker.root + "/hash-cache.json");
    Store store;
    store.root = worker.root;
    store.load(cfg);

    app.setWindowIcon(makeAppIcon());
    MainWindow w(cfg, worker, store);
    QThread::create([&worker] { worker.fetchManifest(); })->start();

    w.show();
    return app.exec();
}
