#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <optional>

// Password manager lookup: the vault's entries are listed by the manager's
// own command-line tool, and a secret is asked for only when it is copied
// or typed, never kept. What is read here is a tool's output; the tools
// themselves run in backend_passwords.cpp.
namespace Passwords {

// pass (the password store, decrypted with gpg), rbw and bw (Bitwarden,
// unofficial and official) and op (1Password).
enum class Manager { None, Pass, Rbw, Bitwarden, OnePassword };

QString managerId(Manager manager);    // pass, rbw, bw, op
Manager managerFor(const QString &id); // None for anything else
QString managerTitle(Manager manager); // the vault's name, as the user knows it

// An entry of the vault, without its secrets.
struct Entry {
    QString id;     // pass: its path in the store, without .gpg; else the item's id
    QString name;
    QString user = {};
    QString folder = {};
    QString url = {};
    bool totp = false; // known to have a one-time code (bw, op)
};

// The store's *.gpg files, outside its hidden folders (.git), by path.
QList<Entry> passEntries(const QString &store);
// `rbw list --fields id,name,user,folder`.
QList<Entry> rbwEntries(const QByteArray &tsv);
// `bw list items`: logins only, with every secret left out as it is read.
QList<Entry> bwEntries(const QByteArray &json);
// `op item list --format json`.
QList<Entry> opEntries(const QByteArray &json);
// `bw status`: unauthenticated, locked or unlocked, or empty.
QString bwStatus(const QByteArray &json);

// What a decrypted pass file holds: the password on its first line, then
// lines such as "user: ann" and an otpauth:// URI (pass-otp's).
struct PassFile {
    QString password;
    QString user = {};
    QString url = {};
    QString otpauth = {};
};
PassFile parsePass(const QByteArray &plain);

// `rbw get --raw <id>`: the entry's username, password and TOTP secret.
PassFile parseRbw(const QByteArray &json);

// RFC 4648 base32, as TOTP secrets are written (any case, spaces and
// padding allowed). Nothing when it isn't.
std::optional<QByteArray> base32(const QString &text);

// A time-based one-time code (RFC 6238) from an otpauth://totp URI or a
// bare base32 secret: the code at `nowSeconds` and how long it is good for.
struct Code {
    QString code;
    int secondsLeft = 0;
};
std::optional<Code> totp(const QString &uriOrSecret, qint64 nowSeconds, QString *error);

} // namespace Passwords
