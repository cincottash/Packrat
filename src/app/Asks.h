// The small windows that ask for one thing: a name (of a file, a folder...), a password. What's wrong with it is said inside
// while the window is open, so nothing typed is lost and nothing has to be guessed.
#pragma once

#include <QString>

#include <functional>
#include <optional>

class QWidget;

namespace asks {

struct Name {
    QString title;                                        // "Rename"
    QString label;                                        // "New Name"
    QString start;                                        // in the field at first, chosen, so typing replaces it
    QString okText;                                       // "Rename"
    QString about;                                        // a muted line under the field, e.g. where it is made
    bool keepEnding = false;                              // a file: its ending (".mkv") isn't chosen, so it stays
    bool changed = false;                                 // only another name than the first is one
    std::function<QString(const QString&)> problem;       // why not that one; empty: fine
};
std::optional<QString> name(QWidget* parent, const Name& n);

// Why a name can't be one on a Linux server; empty: it can.
QString nameProblem(const QString& name);
// How many letters of a file's name are before its ending: "Film.tar.gz" 4, ".bashrc" 7, "README" 6.
int stemLength(const QString& name);

struct Secret {
    QString title;                                        // "Sign In to Media Server"
    QString label;                                        // "Password"
    QString about;                                        // whose: "sam at 192.168.1.20"
    QString error;                                        // what was wrong with the last one
    bool keep = false;                                    // the box is ticked at first
};
struct Typed {
    QString text;
    bool keep = false;                                    // in the system's password store, once it has worked
};
std::optional<Typed> secret(QWidget* parent, const Secret& s);

}  // namespace asks
