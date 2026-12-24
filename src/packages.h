#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

// Arch's packages as pacman lists them, and the AUR's as its RPC answers.
// The list is read whole (`pacman -Ss` with no pattern) and searched in
// Omago, so a query never goes into pacman's arguments; the AUR is asked
// only from its own row, with the query on curl's standard input.
namespace Packages {

struct Package {
    QString repository; // core, extra, omarchy; "aur" for the AUR's
    QString name;
    QString version;
    QString description;
    bool installed = false;
    int votes = 0; // the AUR's
};

// `pacman -Ss`: "repo/name version (groups) [installed]", then the
// description indented on the next line.
QList<Package> readSync(const QByteArray &output);
// The AUR RPC's search answer, most votes first.
QList<Package> readAur(const QByteArray &json);
// What Arch allows in a package's name: lower case letters, digits and
// @ . _ + -, not starting with - or a dot. Only such a name is ever handed
// to a command.
bool validName(const QString &name);

// The AUR's search, by name and description; the query goes in through
// curl's --data-urlencode arg@-.
inline const QString AurSearch = QStringLiteral("https://aur.archlinux.org/rpc/?v=5&type=search&by=name-desc");

} // namespace Packages

// The hosts in ~/.ssh/config and the files it includes.
namespace Ssh {

struct Host {
    QString alias;
    QString hostName = {};
    QString user = {};
    QString port = {};
};

// The named hosts, in the order the files give them; patterns (*, ?, !)
// are left out. `folder` is ~/.ssh, where relative Includes are found.
QList<Host> read(const QString &config, const QString &folder);
// An alias ssh can be given as its argument: no space, not an option.
bool validAlias(const QString &alias);

} // namespace Ssh
