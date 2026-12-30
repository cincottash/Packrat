// What is wrong with something typed, said beside it: a red line under the fields and a red edge around the one that is
// meant, with the cursor in it. The edge goes with the next letter typed.
#pragma once

#include <QLabel>
#include <QLineEdit>
#include <QStyle>
#include <QTimer>

namespace fields {

inline void repolish(QWidget* w)
{
    w->style()->unpolish(w);
    w->style()->polish(w);
}

// A line under a field or a button: muted, or in the color of a tone ("ok", "warn", "err").
inline void say(QLabel* line, const QString& text, const QString& tone = {})
{
    line->setText(text);
    const QString name = tone.isEmpty() ? QStringLiteral("muted") : QString();
    if (line->objectName() == name && line->property("tone").toString() == tone) return;
    line->setObjectName(name);
    line->setProperty("tone", tone);
    repolish(line);
}

inline void mark(QLineEdit* field, bool wrong)
{
    if (!field || (field->property("tone").toString() == QLatin1String("err")) == wrong) return;
    field->setProperty("tone", wrong ? QStringLiteral("err") : QString());
    repolish(field);
}

// Said anew also when it is the same as before: the line is empty for a moment, so that a second try can be seen.
inline void wrong(QLabel* line, const QString& text, QLineEdit* field)
{
    say(line, QString(), QStringLiteral("err"));
    line->setProperty("next", text);
    QTimer::singleShot(120, line, [line] {
        const QString next = line->property("next").toString();
        line->setProperty("next", QString());
        if (!next.isEmpty()) say(line, next, QStringLiteral("err"));
    });
    if (!field) return;
    mark(field, true);
    if (!field->property("watched").toBool()) {
        field->setProperty("watched", true);
        QObject::connect(field, &QLineEdit::textChanged, line, [field, line] {
            if (field->property("tone").toString() != QLatin1String("err")) return;
            mark(field, false);
            line->setProperty("next", QString());
            say(line, QString());
        });
    }
    field->setFocus();
    field->selectAll();
}

}  // namespace fields
