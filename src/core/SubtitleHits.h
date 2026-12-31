// Subtitles for a film, as Jellyfin's own search finds them: its answer read, how well each one fits this very file, and what
// the file beside the film is called. Nothing here asks anybody or writes anything.
#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace core::subtitles {

struct Film {
    QString file;                             // its name: "Battleship.Potemkin.1925.1080p.BluRay.mkv"
    int year = 0, season = -1, episode = -1;
    double rate = 0;                          // pictures a second; 0: not known
};

struct Hit {
    QString id, name, by, format, about;      // by: who has it, "Open Subtitles"; about: what its author says
    bool same = false;                        // made for this very file: its fingerprint is the same
    double rate = 0;                          // of the film it was made for; 0: not known
    int downloads = -1;                       // -1: not known
    bool sounds = false, forced = false, machine = false;
    // how well it fits
    int dots = 0;                             // 5: the same file ... 1: another one
    QString fits, why;                        // "Same Version"; in a sentence
};

// Read and rated, the best first.
QList<Hit> parseHits(const QJsonArray& a, const Film& f);
void rate(Hit& h, const Film& f);
// The one that can be taken without a look: it fits this version of the film. -1: none of them for sure.
int sure(const QList<Hit>& l);
QString kindText(const Hit& h);               // "Normal", "With Sounds", "Only Foreign Parts", "By a Machine"
bool hasWords(const Hit& h, const QString& words);   // all of them are in its name

QStringList languages();                      // the ones to choose from, by their names
// "English": "eng" for Jellyfin, "en" in a file's name. Empty: no such language.
QString code(const QString& language);
QString shortCode(const QString& language);

// "Battleship Potemkin (1925).en.srt", with "sdh" or "forced" in it; number: from 2 on, when there is one already.
QString fileName(const QString& film, const QString& language, const Hit& h, int number = 1);
QString formatOf(const Hit& h);               // "srt"
// Whether that can be subtitles at all, and not a page that says what went wrong.
bool isSubtitles(const QByteArray& data, const QString& format);
// Where in the film to look whether they fit: a moment before something is said, a few minutes in. 0: not known.
double tryAt(const QByteArray& data);

}  // namespace core::subtitles
