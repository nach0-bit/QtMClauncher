#pragma once
#include <QtWidgets>

// Registro con colores por nivel y filtros.
class LogView : public QWidget {
public:
    explicit LogView(QWidget *parent = nullptr);
    void append(const QString &text);
    QString plainText() const;                       // todo el registro, sin filtros de nivel
    QPushButton *uploadButton() const { return uploadBtn; }

private:
    enum Level { Info, Warn, Error };
    struct Line { Level level; QString text; };

    QList<Line> lines;
    Level last = Info;
    QPlainTextEdit *view;
    QCheckBox *levelBox[3];
    QPushButton *uploadBtn = nullptr;

    Level classify(const QString &line) const;
    void write(const Line &l);
    void rebuild();
};
