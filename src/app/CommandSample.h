// A made-up session and schedule for pictures of the Console page. Its films are in the public domain.
#pragma once

#include <QByteArray>

class CommandHost;
struct Settings;

QByteArray sampleSession();
// "Free Up Space" is on the schedule of the first server, with its last three runs.
void sampleCommands(Settings& s, CommandHost& host);
