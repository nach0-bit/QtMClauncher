#include "core/Worker.h"
#include "models/Profile.h"
#include "ui/MainWindow.h"
#include "ui/Theme.h"
#include "utils/FileManager.h"
#include "utils/Updater.h"
#include <QSslSocket>
#include <QtWidgets>

int main(int argc, char **argv) {
    // "--version": imprime de qué compilación es y sale, sin abrir ninguna ventana. Lo usa Install.sh para comprobar
    // que el binario descargado arranca en esta distribución. Todo en ASCII para que no dependa del idioma del sistema.
    for (int i = 1; i < argc; ++i) {
        const QByteArray a = argv[i];
        if (a != "--version" && a != "-v") continue;
        QCoreApplication core(argc, argv);
        QTextStream out(stdout);
        out << "QtMC Launcher\n"
            << "  canal:  " << (installedChannel().isEmpty() ? QString("(compilacion manual)") : installedChannel()) << "\n"
            << "  commit: " << (installedCommit().isEmpty() ? QString("(sin datos)") : installedCommit()) << "\n"
            << "  metodo: " << (installMethod().isEmpty() ? QString("(desconocido)") : installMethod()) << "\n"
            << "  Qt:     " << qVersion() << "\n"
            << "  SSL:    " << (QSslSocket::supportsSsl() ? "yes" : "no") << "\n";
        return 0;
    }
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
