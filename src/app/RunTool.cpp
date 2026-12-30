#include "RunTool.h"

#include <QDir>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#endif

bool runElevated(const QString& program, const QStringList& args)
{
#ifdef Q_OS_WIN
    QStringList quoted;
    for (const QString& a : args) quoted << (a.contains(QLatin1Char(' ')) ? QLatin1Char('"') + a + QLatin1Char('"') : a);
    const std::wstring prog = QDir::toNativeSeparators(program).toStdWString();
    const std::wstring params = quoted.join(QLatin1Char(' ')).toStdWString();
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof info;
    info.fMask = SEE_MASK_NOASYNC;
    info.lpVerb = L"runas";
    info.lpFile = prog.c_str();
    info.lpParameters = params.c_str();
    info.nShow = SW_HIDE;
    return ShellExecuteExW(&info);
#else
    Q_UNUSED(program);
    Q_UNUSED(args);
    return false;
#endif
}
