// One place decides how every file and folder dialog opens. Below 100 % Window Opacity that is Qt's own dialog
// (themed, and it follows the opacity); at 100 % the system's dialog is kept. Windows draws its own dialog, so it
// can't be see-through.
#pragma once

#include <QDir>
#include <QFileDialog>

namespace filedialogs {
inline int& opacityPercent() { static int pct = 100; return pct; }   // set by MainWindow::applyOpacity()
inline QFileDialog::Options options(QFileDialog::Options base = {})
{
    if (opacityPercent() < 100) base |= QFileDialog::DontUseNativeDialog;
    return base;
}
// Where choosing a folder starts: one that isn't there (yet) gives way to the one it would be in, as Qt's own dialog can't
// choose anything in it.
inline QString nearest(const QString& start)
{
    if (start.isEmpty()) return {};
    QString from = QDir::cleanPath(QDir::fromNativeSeparators(start));
    if (QDir::isRelativePath(from)) return QDir::homePath();
    while (!QDir(from).exists()) {
        const QString up = QDir::cleanPath(from + QStringLiteral("/.."));
        if (up == from || up.endsWith(QLatin1String(".."))) return QDir::homePath();
        from = up;
    }
    return from;
}
inline QString folder(QWidget* parent, const QString& title, const QString& start, QFileDialog::Options more)
{
    return QFileDialog::getExistingDirectory(parent, title, nearest(start), more);
}
}  // namespace filedialogs
