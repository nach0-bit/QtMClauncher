#include "ui/LogView.h"

static const int MAX_LINES = 20000;

LogView::LogView(QWidget *parent) : QWidget(parent) {
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    auto *row = new QHBoxLayout;
    const char *names[] = {"Info", "Avisos", "Errores"};
    for (int i = 0; i < 3; ++i) {
        levelBox[i] = new QCheckBox(names[i]);
        levelBox[i]->setChecked(true);
        connect(levelBox[i], &QCheckBox::toggled, this, [this] { rebuild(); });
        row->addWidget(levelBox[i]);
    }
    row->addStretch(1);
    uploadBtn = new QPushButton("Subir a mclo.gs");
    uploadBtn->setProperty("small", true);
    uploadBtn->setToolTip("Sube el registro a mclo.gs y te da un link para compartirlo (te pide confirmación)");
    auto *copy = new QPushButton("Copiar");
    auto *clear = new QPushButton("Limpiar");
    copy->setProperty("small", true);
    clear->setProperty("small", true);
    row->addWidget(uploadBtn);
    row->addWidget(copy);
    row->addWidget(clear);
    lay->addLayout(row);

    view = new QPlainTextEdit;
    view->setObjectName("log");
    view->setReadOnly(true);
    view->setUndoRedoEnabled(false);
    lay->addWidget(view, 1);

    connect(copy, &QPushButton::clicked, this, [this] { QGuiApplication::clipboard()->setText(view->toPlainText()); });
    connect(clear, &QPushButton::clicked, this, [this] { lines.clear(); last = Info; view->clear(); });
}

LogView::Level LogView::classify(const QString &line) const {
    // Las líneas de un stack trace heredan el nivel de la línea que las originó.
    static const QRegularExpression trace("^(\\s+at\\s|\\s*\\.\\.\\. \\d+ more|\\s*Caused by:|\\s*Suppressed:)");
    if (trace.match(line).hasMatch()) return last;
    static const QRegularExpression error(
        "\\b(ERROR|FATAL|SEVERE)\\b|Exception\\b|\\b\\w+Error\\b|^Fall|^No se pudo|código -?[1-9]");
    static const QRegularExpression warn("\\b(WARN|WARNING)\\b|^Aviso|^Falta|^Ignorado");
    if (error.match(line).hasMatch()) return Error;
    if (warn.match(line).hasMatch()) return Warn;
    return Info;
}

void LogView::write(const Line &l) {
    if (!levelBox[l.level]->isChecked()) return;
    QTextCharFormat fmt;
    if (l.level == Error) fmt.setForeground(QColor(0xe5, 0x48, 0x4d));
    else if (l.level == Warn) fmt.setForeground(QColor(0xd2, 0x99, 0x22));
    QTextCursor c(view->document());
    c.movePosition(QTextCursor::End);
    if (!view->document()->isEmpty()) c.insertBlock();
    c.insertText(l.text, fmt);
}

void LogView::append(const QString &text) {
    QScrollBar *sb = view->verticalScrollBar();
    const bool atBottom = sb->value() >= sb->maximum() - 4;
    for (QString raw : text.split('\n')) {
        if (raw.endsWith('\r')) raw.chop(1);
        if (raw.isEmpty()) continue;
        last = classify(raw);
        lines.append({last, raw});
        write(lines.last());
    }
    if (lines.size() > MAX_LINES) {
        lines.remove(0, lines.size() - MAX_LINES * 3 / 4);
        rebuild();
    }
    if (atBottom) sb->setValue(sb->maximum());
}

QString LogView::plainText() const {
    QStringList out;
    out.reserve(int(lines.size()));
    for (const Line &l : lines) out << l.text;
    return out.join('\n');
}

void LogView::rebuild() {
    view->setUpdatesEnabled(false);
    view->clear();
    for (const Line &l : lines) write(l);
    view->setUpdatesEnabled(true);
    view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum());
}
