#pragma once
#include <QtWidgets>
#include <functional>

// Servidor local de Minecraft: server.jar oficial de Mojang, modo no premium (online-mode=false) y lista blanca.
// La ventana vive mientras viva la ventana principal: cerrarla solo la oculta y el servidor sigue corriendo
// (el launcher lo detiene al cerrarse, ver shutdown()).
class LocalServerDialog : public QDialog {
public:
    LocalServerDialog(QWidget *parent, const QString &root, int maxRamMb,
                      std::function<void(const QString &)> useAddress,
                      std::function<void(bool, int)> stateChanged);

    // Actualiza la lista de versiones (releases del manifest + versiones ya descargadas).
    void refresh(const QJsonArray &versions, const QString &wantedVersion, const QString &userName);
    bool isRunning() const { return proc && proc->state() != QProcess::NotRunning; }
    void shutdown();   // detiene el servidor guardando el mundo; bloquea hasta ~25 s

private:
    QString rootDir;
    std::function<void(const QString &)> useAddress;
    std::function<void(bool, int)> stateChanged;

    QComboBox *verBox = nullptr;
    QSpinBox *ramBox = nullptr, *portBox = nullptr;
    QCheckBox *lanChk = nullptr;
    QLabel *lanNote = nullptr, *status = nullptr;
    QPlainTextEdit *wlEdit = nullptr, *console = nullptr;
    QLineEdit *cmdEdit = nullptr;
    QPushButton *startBtn = nullptr, *applyBtn = nullptr, *useBtn = nullptr, *folderBtn = nullptr;
    QProgressBar *busyBar = nullptr;

    QMap<QString, QString> urlOf;   // id de versión -> URL del JSON (vacía si solo está en disco)
    QProcess *proc = nullptr;
    QString defaultUser, lineBuf;
    bool busy = false, stopping = false, loadingCfg = false, portBusy = false;
    int runningPort = 0;
    bool runningLan = false;

    QString serverDir(const QString &ver) const;
    QString cfgPath() const;
    void loadCfg();
    void saveCfg();
    bool parseNames(QStringList &names, QString &error) const;
    void writeServerFiles(const QString &dir, const QStringList &names, const QString &ver);
    bool acceptEula(const QString &dir);
    void startFlow();
    void launchProcess(const QString &java, const QString &dir);
    void stopServer();
    void onOutput(const QString &text);
    void onFinished(int code);
    void updateUi();
    void say(const QString &s);
    QString lanAddress() const;
};
