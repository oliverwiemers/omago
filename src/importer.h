#pragma once

#include <QString>
#include <QStringList>

class CalculatorStore;
class ClipboardStore;
class CommandStore;
class EmojiStore;
class FrecencyStore;

// `omago import omacast`: what the user set in omacast and what it learned,
// added to Omago's own. Nothing Omago has is replaced: an alias, a
// favourite or a pin here wins, a score is the greater of the two, and a
// copy Omago has already is skipped. omacast's files are only read.
namespace Import {

struct Stores {
    CommandStore *commands = nullptr;
    FrecencyStore *frecency = nullptr;
    CalculatorStore *calculator = nullptr;
    ClipboardStore *clipboard = nullptr;
    EmojiStore *emoji = nullptr;
};

struct Report {
    bool found = false; // any of omacast's files was there
    int commands = 0;   // aliases, favourites and disabled commands
    int visits = 0;     // commands whose score came over
    int calculations = 0;
    int clipboard = 0;
    int emoji = 0;      // emoji whose use came over, and pins
    QStringList problems;
};

// omacast's data folder: $XDG_DATA_HOME/omacast.
QString omacastFolder();
Report omacast(const QString &folder, const Stores &stores, qint64 nowMs);
// What it did, for the terminal.
QString summary(const Report &report, const QString &folder);

} // namespace Import
