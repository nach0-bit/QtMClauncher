#pragma once
#include "ipc/GameBridge.h"
#include "core/Worker.h"
#include "models/Profile.h"
#include "ui/LogView.h"
#include "utils/Notifier.h"
#include <QtWidgets>
#include <memory>

class LocalServerDialog;
class PluginsPage;

QIcon makeAppIcon();

struct WidgetGroup {
    QList<QWidget *> ws;
    void setEnabled(bool v) { for (QWidget *w : ws) w->setEnabled(v); }
};

class MainWindow : public QWidget {
public:
    MainWindow(QSettings &cfg, Worker &worker, Store &store);

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override;

private:
    std::unique_ptr<Notifier> notifier;
    QString lastJava;
    QSettings &cfg;
    Worker &worker;
    Store &store;

    int maxRam = 0;
    WidgetGroup formBox;
    QFile logFile;
    QJsonArray versions;
    QString wanted;
    QString pendingDir;
    bool running = false;

    QComboBox *profCombo = nullptr;
    QPushButton *newBtn = nullptr;
    QPushButton *renBtn = nullptr;
    QPushButton *cloneBtn = nullptr;
    QPushButton *delBtn = nullptr;
    QLineEdit *user = nullptr;
    QComboBox *ver = nullptr;
    QCheckBox *snap = nullptr;
    QComboBox *loader = nullptr;
    QSlider *ram = nullptr;
    QLabel *ramLbl = nullptr;
    QCheckBox *autoJava = nullptr;
    QLineEdit *java = nullptr;
    QComboBox *preset = nullptr;
    QLineEdit *extra = nullptr;
    QLineEdit *customJarEdit = nullptr;
    QPushButton *customJarBrowseBtn = nullptr;
    QPushButton *customJarClearBtn = nullptr;
    QSpinBox *resW = nullptr;
    QSpinBox *resH = nullptr;
    QCheckBox *fullChk = nullptr;
    QLineEdit *serverEdit = nullptr;
    QLineEdit *wrapperEdit = nullptr;
    QLineEdit *envEdit = nullptr;
    QPushButton *manageBtn = nullptr;
    QPushButton *worldsBtn = nullptr;
    QPushButton *logsBtn = nullptr;
    QPushButton *modpackBtn = nullptr;
    QPushButton *perfBtn = nullptr;
    QPushButton *skinsBtn = nullptr;
    QPushButton *shadersBtn = nullptr;
    QPushButton *lowBtn = nullptr;
    QPushButton *serversBtn = nullptr;
    QPushButton *exportBtn = nullptr;
    QPushButton *modsBtn = nullptr;
    QPushButton *jarmodsBtn = nullptr;
    QPushButton *modrinthBtn = nullptr;
    QPushButton *play = nullptr;
    QProgressBar *bar = nullptr;
    LogView *logBox = nullptr;
    QCheckBox *chkMods = nullptr;
    QCheckBox *chkBackup = nullptr;
    QCheckBox *darkChk = nullptr;
    QTabWidget *tabs = nullptr;
    QLabel *updStatus = nullptr;
    LocalServerDialog *serverDlg = nullptr;
    PluginsPage *plugins = nullptr;
    QVariantMap pluginProfile(const Profile &p) const;   // lo que los plugins pueden ver del perfil
    QPushButton *localServerBtn = nullptr;
    GameBridge *bridge = nullptr;
    QLabel *playInfo = nullptr;
    QLineEdit *loaderVer = nullptr;   // Forge/NeoForge: versión elegida (vacía = automática)
    qint64 sessionStart = 0;   // inicio de la partida en curso (epoch en segundos), 0 = ninguna
    QString sessionDir;        // carpeta del perfil con el que se está jugando
    bool uploadingLog = false;
    QPushButton *updNow = nullptr;
    bool updChecking = false;

    void buildUi();
    void connectWorker();
    void connectProfiles();
    void connectContent();
    void connectPlay();
    QWidget *buildAppearancePage();
    void startImport(const QString &f);
    void handleDrop(const QStringList &paths);
    void checkUpdatesInBackground();
    void checkLauncherUpdate(bool manual);
    void updatePlayInfo();
    void recordSession();
    void uploadLogToMclogs();
    QString currentChannel() const;

    void updRam();
    void markRunning(bool on);
    void logLine(const QString &m);
    void fillVersions();
    void ensureVisible();
    void loadProfile(int idx);
    void storeCurrent();
    void refreshProfiles();
};
