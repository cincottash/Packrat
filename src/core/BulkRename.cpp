#include "BulkRename.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace core::bulkrename {

QString splitExtension(const QString& name, QString* ext)
{
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    // ".bashrc" has no extension; "a." neither.
    if (dot <= 0 || dot == name.size() - 1) {
        if (ext) ext->clear();
        return name;
    }
    if (ext) *ext = name.mid(dot);
    return name.left(dot);
}

namespace {
QString applyCase(const QString& s, CaseKind k)
{
    switch (k) {
    case CaseKind::Lower: return s.toLower();
    case CaseKind::Upper: return s.toUpper();
    case CaseKind::Sentence: {
        QString r = s.toLower();
        for (qsizetype i = 0; i < r.size(); ++i)
            if (r.at(i).isLetter()) {
                r[i] = r.at(i).toUpper();
                break;
            }
        return r;
    }
    case CaseKind::Title: {
        QString r = s.toLower();
        bool start = true;
        for (qsizetype i = 0; i < r.size(); ++i) {
            if (r.at(i).isLetterOrNumber()) {
                if (start) r[i] = r.at(i).toUpper();
                start = false;
            } else {
                start = r.at(i) != QLatin1Char('\'');   // "Don't", not "Don'T"
            }
        }
        return r;
    }
    }
    return s;
}
}  // namespace

QString patternProblem(const QString& pattern)
{
    const QRegularExpression re(pattern);
    if (re.isValid()) return {};
    QString why = re.errorString();
    if (!why.isEmpty()) why[0] = why.at(0).toUpper();
    return QStringLiteral("This pattern can't be used. %1, at character %2.").arg(why).arg(re.patternErrorOffset() + 1);
}

QList<Result> preview(const QStringList& names, const Rule& rule, const QStringList& others)
{
    QList<Result> out;
    QRegularExpression re;
    if (rule.mode == Mode::Replace && rule.regex) {
        re.setPattern(rule.find);
        if (!rule.matchCase) re.setPatternOptions(QRegularExpression::CaseInsensitiveOption);
    }
    const QString wrong = rule.mode == Mode::Replace && rule.regex ? patternProblem(rule.find) : QString();
    int number = rule.start;
    for (const QString& name : names) {
        Result r;
        r.oldName = name;
        QString ext;
        QString base = rule.includeExtension ? name : splitExtension(name, &ext);
        switch (rule.mode) {
        case Mode::Replace:
            if (rule.find.isEmpty()) break;
            if (rule.regex) {
                if (wrong.isEmpty()) base.replace(re, rule.replaceWith);
            } else {
                base.replace(rule.find, rule.replaceWith, rule.matchCase ? Qt::CaseSensitive : Qt::CaseInsensitive);
            }
            break;
        case Mode::Insert:
            base = rule.where == Where::Start ? rule.text + base : base + rule.text;
            break;
        case Mode::Number: {
            const QString n = QString::number(number).rightJustified(qMax(1, rule.digits), QLatin1Char('0'));
            // Number replaces the name: "<text><n>" (or "<n><text>"), as Thunar's "Numbering" with the old name left out
            // when text is given; with no text the number goes before or after the old name.
            if (rule.text.isEmpty()) base = rule.where == Where::Start ? n + QLatin1Char(' ') + base : base + QLatin1Char(' ') + n;
            else base = rule.where == Where::Start ? n + rule.text : rule.text + n;
            number += rule.step;
            break;
        }
        case Mode::Case:
            base = applyCase(base, rule.caseKind);
            break;
        case Mode::RemoveChars:
            if (rule.from >= 0 && rule.from < base.size()) base.remove(rule.from, qMax(0, rule.count));
            break;
        }
        r.newName = base + ext;
        if (r.problem.isEmpty()) {
            if (base.trimmed().isEmpty()) r.problem = QStringLiteral("Nothing of the name would be left.");
            else if (r.newName.contains(QLatin1Char('/'))) r.problem = QStringLiteral("A name can't contain /.");
            else if (r.newName == QLatin1String(".") || r.newName == QLatin1String("..")) r.problem = QStringLiteral("Not a name a file can have.");
        }
        out << r;
    }
    // Clashes: two new names alike, or a new name that's another file's in the folder (nothing is ever replaced).
    // One that is refused keeps its old name, which may be the one another would get: until nothing changes any more.
    QSet<QString> staying(others.begin(), others.end());
    for (const QString& n : names) staying.remove(n);
    for (bool again = true; again;) {
        again = false;
        QHash<QString, int> seen;
        for (const Result& r : std::as_const(out)) {
            if (r.problem.isEmpty()) ++seen[r.newName];
            else staying.insert(r.oldName);
        }
        for (Result& r : out) {
            if (!r.problem.isEmpty() || r.newName == r.oldName) continue;
            if (seen.value(r.newName) > 1) r.problem = QStringLiteral("Two files would get this name.");
            else if (staying.contains(r.newName)) r.problem = QStringLiteral("Another file in the folder has this name.");
            again = again || !r.problem.isEmpty();
        }
    }
    return out;
}

}  // namespace core::bulkrename
