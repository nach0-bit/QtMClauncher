#pragma once
#include <QtWidgets>

// Registro con colores por nivel y filtros.
class LogView : public QWidget {
public:
    explicit LogView(QWidget *parent = nullptr);
    void append(const QString &text);

private:
    enum Level { Info, Warn, Error };
    struct Line { Level level; QString text; };

    QList<Line> lines;
    Level last = Info;
    QPlainTextEdit *view;
    QCheckBox *levelBox[3];

    Level classify(const QString &line) const;
    void write(const Line &l);
    void rebuild();
};
