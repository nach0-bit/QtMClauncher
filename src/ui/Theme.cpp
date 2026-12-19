#include "ui/Theme.h"

QColor defaultAccent() { return QColor(0x3f, 0xb9, 0x50); }

static QString modernStyle(bool dark, const QColor &accent) {
    const QString BG = dark ? "#16181d" : "#f3f4f7";
    const QString SIDE = dark ? "#1d2027" : "#ffffff";
    const QString SURFACE = dark ? "#22252d" : "#ffffff";
    const QString BORDER = dark ? "#2f333d" : "#dcdfe5";
    const QString TEXT = dark ? "#e8eaed" : "#1c1f26";
    const QString MUTED = dark ? "#8b93a1" : "#6b7280";
    const QString HOVER = dark ? "#2c303a" : "#eceef2";
    QString s = QString::fromUtf8(R"QSS(
QWidget { color: @TEXT@; font-size: 10pt; }
QWidget#root, QDialog { background: @BG@; }
QWidget#sidebar { background: @SIDE@; border-right: 1px solid @BORDER@; }
QLabel#brand { font-size: 24pt; font-weight: 800; color: @ACCENT@; }
QLabel#muted { color: @MUTED@; }
QLabel#section { color: @MUTED@; font-size: 8pt; font-weight: 700; margin-top: 8px; }
QLineEdit, QComboBox, QSpinBox, QPlainTextEdit, QListWidget, QTableWidget {
    background: @SURFACE@; border: 1px solid @BORDER@; border-radius: 8px; padding: 6px 8px;
    selection-background-color: @ACCENT@; selection-color: #ffffff;
}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QPlainTextEdit:focus { border: 1px solid @ACCENT@; }
QComboBox::drop-down { border: none; width: 24px; }
QComboBox QAbstractItemView { background: @SURFACE@; border: 1px solid @BORDER@; selection-background-color: @ACCENT@; outline: 0; }
QPushButton { background: @SURFACE@; border: 1px solid @BORDER@; border-radius: 8px; padding: 8px 14px; }
QPushButton:hover { background: @HOVER@; border-color: @MUTED@; }
QPushButton:pressed { background: @BORDER@; }
QPushButton:disabled { color: @MUTED@; background: @BG@; }
QPushButton[small="true"] { padding: 5px 8px; font-size: 9pt; }
QPushButton#card { text-align: left; padding: 14px 16px; border-radius: 10px; }
QPushButton#card:hover { border-color: @ACCENT@; }
QPushButton#play { background: @ACCENT@; color: #ffffff; border: none; border-radius: 10px; font-size: 15pt; font-weight: 800; }
QPushButton#play:hover { background: @ACCENTH@; }
QPushButton#play:pressed { background: @ACCENTP@; }
QPushButton#play:disabled { background: @BORDER@; color: @MUTED@; }
QPushButton#play[running="true"] { background: #e5484d; }
QPushButton#play[running="true"]:hover { background: #ee5a5f; }
QCheckBox { spacing: 8px; }
QCheckBox::indicator { width: 16px; height: 16px; border-radius: 4px; border: 1px solid @MUTED@; background: @SURFACE@; }
QCheckBox::indicator:checked { background: @ACCENT@; border-color: @ACCENT@; }
QGroupBox { border: 1px solid @BORDER@; border-radius: 10px; margin-top: 14px; padding: 16px 12px 10px 12px; background: @SURFACE@; font-weight: 600; }
QGroupBox::title { subcontrol-origin: margin; left: 14px; padding: 0 6px; color: @MUTED@; background: @BG@; }
QTabWidget::pane { border: none; }
QTabBar::tab { background: transparent; color: @MUTED@; padding: 10px 16px; margin-right: 4px; border-bottom: 2px solid transparent; font-weight: 600; }
QTabBar::tab:selected { color: @TEXT@; border-bottom: 2px solid @ACCENT@; }
QTabBar::tab:hover { color: @TEXT@; }
QProgressBar { background: @BORDER@; border: none; border-radius: 3px; }
QProgressBar::chunk { background: @ACCENT@; border-radius: 3px; }
QSlider::groove:horizontal { height: 6px; background: @BORDER@; border-radius: 3px; }
QSlider::sub-page:horizontal { background: @ACCENT@; border-radius: 3px; }
QSlider::handle:horizontal { background: #ffffff; border: 2px solid @ACCENT@; width: 14px; height: 14px; margin: -6px 0; border-radius: 9px; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: @BORDER@; border-radius: 5px; min-height: 28px; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }
QScrollBar::handle:horizontal { background: @BORDER@; border-radius: 5px; min-width: 28px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QPlainTextEdit#log { font-family: monospace; font-size: 9pt; }
QHeaderView::section { background: @SURFACE@; border: none; border-bottom: 1px solid @BORDER@; padding: 6px; color: @MUTED@; }
QToolTip { background: @SURFACE@; color: @TEXT@; border: 1px solid @BORDER@; padding: 4px; }
)QSS");
    s.replace("@ACCENTH@", accent.lighter(115).name());
    s.replace("@ACCENTP@", accent.darker(118).name());
    s.replace("@ACCENT@", accent.name());
    s.replace("@SURFACE@", SURFACE);
    s.replace("@BORDER@", BORDER);
    s.replace("@SIDE@", SIDE);
    s.replace("@TEXT@", TEXT);
    s.replace("@MUTED@", MUTED);
    s.replace("@HOVER@", HOVER);
    s.replace("@BG@", BG);
    return s;
}

void applyTheme(const QSettings &cfg) {
    const bool dark = cfg.value("dark", true).toBool();
    QColor accent(cfg.value("accent").toString());
    if (!accent.isValid()) accent = defaultAccent();

    qApp->setStyle(QStyleFactory::create("Fusion"));
    QPalette p;
    if (dark) {
        p.setColor(QPalette::Window, QColor(22, 24, 29));
        p.setColor(QPalette::WindowText, QColor(232, 234, 237));
        p.setColor(QPalette::Base, QColor(34, 37, 45));
        p.setColor(QPalette::AlternateBase, QColor(29, 32, 39));
        p.setColor(QPalette::ToolTipBase, QColor(34, 37, 45));
        p.setColor(QPalette::ToolTipText, QColor(232, 234, 237));
        p.setColor(QPalette::Text, QColor(232, 234, 237));
        p.setColor(QPalette::Button, QColor(34, 37, 45));
        p.setColor(QPalette::ButtonText, QColor(232, 234, 237));
        p.setColor(QPalette::BrightText, Qt::red);
        p.setColor(QPalette::Link, QColor(80, 160, 255));
        p.setColor(QPalette::HighlightedText, Qt::white);
        p.setColor(QPalette::PlaceholderText, QColor(120, 127, 140));
        p.setColor(QPalette::Disabled, QPalette::Text, QColor(120, 127, 140));
        p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(120, 127, 140));
        p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(120, 127, 140));
    } else {
        p = qApp->style()->standardPalette();
    }
    p.setColor(QPalette::Highlight, accent);
    qApp->setPalette(p);

    // La hoja externa va al final: sus reglas pisan a las de fábrica.
    QString sheet = modernStyle(dark, accent);
    QFile ext(cfg.value("qss").toString());
    if (!ext.fileName().isEmpty() && ext.open(QIODevice::ReadOnly))
        sheet += "\n" + QString::fromUtf8(ext.readAll());
    qApp->setStyleSheet(sheet);
}
