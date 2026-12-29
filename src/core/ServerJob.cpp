#include "ServerJob.h"

#include "Ssh.h"

#include <QRandomGenerator>

namespace core::job {

namespace {

QString sh(const QString& script) { return QStringLiteral("sh -c ") + shellQuote(script); }
QString folder(const QString& id) { return QStringLiteral("d=/tmp/packrat-%1\n").arg(id); }

// Runs $j by itself, in a session of its own where the server has setsid (so that it can be ended with all it started),
// and writes down how it ended. "mv": the file "end" is there only when it's complete.
const QLatin1String kRun(R"(: >"$d/out"
export PACKRAT_JOB="$d"
s=
command -v setsid >/dev/null 2>&1 && s=setsid
$s sh -c 'trap "" HUP
echo $$ >"$PACKRAT_JOB/pid"
sh -c "$1"
echo $? >"$PACKRAT_JOB/code"
mv "$PACKRAT_JOB/code" "$PACKRAT_JOB/end"' sh "$j" >>"$d/out" 2>&1 </dev/null &
)");

// Reads along until it has ended. %1: what to do when nobody listens any more. One that vanished without a word (the
// server ran out of memory, say) counts as failed.
const QLatin1String kRead(R"(n=0
exec 3<"$d/out" || exit 1
while [ ! -f "$d/end" ]; do
cat <&3 || %1
p=$(cat "$d/pid" 2>/dev/null)
if [ -n "$p" ] && ! kill -0 "$p" 2>/dev/null; then
n=$((n+1))
[ $n -lt 5 ] || { echo 'It ended without saying why.' >>"$d/out"; echo 1 >"$d/end"; }
fi
sleep 0.3 2>/dev/null || sleep 1
done
cat <&3
c=$(cat "$d/end")
)");

// Only what was made here, each by its name.
const QLatin1String kForget(R"(rm -f "$d/out" "$d/pid" "$d/code" "$d/end" "$d/hold"
rmdir "$d"
)");

}  // namespace

QString newId()
{
    return QString::number(QRandomGenerator::system()->generate64(), 16).rightJustified(16, QLatin1Char('0'));
}

QString startCommand(const QString& id, const QString& command)
{
    // Without a place to write to, it runs the plain way.
    return sh(folder(id) + QStringLiteral("j=%1\necho @@job\nmkdir -m 700 \"$d\" 2>/dev/null || exec sh -c \"$j\"\n").arg(shellQuote(command)) + kRun +
              QString(kRead).replace(QLatin1String("%1"), QLatin1String("exit 1")) + QStringLiteral("exit $c"));
}

QString followCommand(const QString& id)
{
    return sh(folder(id) + QStringLiteral("[ -f \"$d/out\" ] || { echo @@gone; exit 1; }\necho @@job\n") + QString(kRead).replace(QLatin1String("%1"), QLatin1String("exit 1")) + QStringLiteral("exit $c"));
}

QString stopCommand(const QString& id, bool sudo)
{
    // (no "--" before the group's number: dash takes it for one)
    const QString kill = sudo ? QStringLiteral("sudo -n kill -TERM -$p 2>/dev/null || { echo @@late; exit 0; }\nkill -TERM -$p 2>/dev/null\n")
                              : QStringLiteral("kill -TERM -$p 2>/dev/null || kill -TERM $p 2>/dev/null\n");
    return sh(folder(id) + QStringLiteral("p=$(cat \"$d/pid\" 2>/dev/null)\nif [ -z \"$p\" ] || [ -f \"$d/end\" ]; then echo @@gone; exit 0; fi\n"
                                          "if [ -f \"$d/hold\" ]; then echo @@late; exit 0; fi\n") + kill +
              QStringLiteral("echo %1 >\"$d/end\"\necho @@stopped").arg(kStopped));
}

QString forgetCommand(const QString& id) { return sh(folder(id) + QStringLiteral("[ -d \"$d\" ] || exit 0\n") + kForget); }

QString toTheEnd(const QString& command)
{
    return sh(QStringLiteral("j=%1\nd=$(mktemp -d 2>/dev/null) || exec sh -c \"$j\"\n").arg(shellQuote(command)) + kRun +
              QString(kRead).replace(QLatin1String("%1"), QLatin1String(":")) + kForget + QStringLiteral("exit $c"));
}

QString noStopFromHere() { return QStringLiteral("[ -z \"$PACKRAT_JOB\" ] || : >\"$PACKRAT_JOB/hold\"; "); }

bool began(const QByteArray& output) { return output.startsWith("@@job\n"); }
bool isGone(const QByteArray& output) { return output.startsWith("@@gone"); }
QByteArray text(const QByteArray& output) { return began(output) ? output.mid(6) : output; }

Stop stopAnswer(const QByteArray& output)
{
    return output.contains("@@stopped") ? Stop::Stopped : output.contains("@@late") ? Stop::TooLate : Stop::Gone;
}

}  // namespace core::job
