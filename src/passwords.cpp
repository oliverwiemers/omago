#include "passwords.h"

#include <QDir>
#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>

QString Passwords::managerId(Manager manager) {
    switch (manager) {
    case Manager::Pass:
        return QStringLiteral("pass");
    case Manager::Rbw:
        return QStringLiteral("rbw");
    case Manager::Bitwarden:
        return QStringLiteral("bw");
    case Manager::OnePassword:
        return QStringLiteral("op");
    case Manager::None:
        break;
    }
    return QString();
}

Passwords::Manager Passwords::managerFor(const QString &id) {
    for (Manager manager : {Manager::Pass, Manager::Rbw, Manager::Bitwarden, Manager::OnePassword})
        if (managerId(manager) == id)
            return manager;
    return Manager::None;
}

QString Passwords::managerTitle(Manager manager) {
    switch (manager) {
    case Manager::Pass:
        return QStringLiteral("pass");
    case Manager::Rbw:
    case Manager::Bitwarden:
        return QStringLiteral("Bitwarden");
    case Manager::OnePassword:
        return QStringLiteral("1Password");
    case Manager::None:
        break;
    }
    return QString();
}

QList<Passwords::Entry> Passwords::passEntries(const QString &store) {
    QList<Entry> out;
    const QDir root(store);
    if (store.isEmpty() || !root.exists())
        return out;
    // Not into hidden folders (the store's .git), and not along links,
    // which could lead round in a circle.
    QDirIterator it(root.absolutePath(), {QStringLiteral("*.gpg")}, QDir::Files | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QString relative = root.relativeFilePath(path);
        if (relative.startsWith('.') || relative.contains(QLatin1String("/.")))
            continue;
        Entry entry;
        entry.id = relative.chopped(4);
        entry.name = entry.id.section('/', -1);
        entry.folder = entry.id.contains('/') ? entry.id.section('/', 0, -2) : QString();
        out << entry;
    }
    std::sort(out.begin(), out.end(), [](const Entry &a, const Entry &b) { return a.id < b.id; });
    return out;
}

QList<Passwords::Entry> Passwords::rbwEntries(const QByteArray &tsv) {
    QList<Entry> out;
    for (const QString &line : QString::fromUtf8(tsv).split('\n', Qt::SkipEmptyParts)) {
        const QStringList fields = line.split('\t');
        if (fields.size() < 2 || fields[0].trimmed().isEmpty())
            continue;
        Entry entry;
        entry.id = fields[0].trimmed();
        entry.name = fields[1];
        entry.user = fields.value(2);
        entry.folder = fields.value(3).trimmed();
        out << entry;
    }
    return out;
}

QList<Passwords::Entry> Passwords::bwEntries(const QByteArray &json) {
    QList<Entry> out;
    const QJsonArray items = QJsonDocument::fromJson(json).array();
    for (const QJsonValue &value : items) {
        const QJsonObject item = value.toObject();
        // A login; cards, notes and identities have no password to copy.
        if (item.value("type").toInt() != 1)
            continue;
        const QJsonObject login = item.value("login").toObject();
        Entry entry;
        entry.id = item.value("id").toString();
        entry.name = item.value("name").toString();
        entry.user = login.value("username").toString();
        entry.url = login.value("uris").toArray().first().toObject().value("uri").toString();
        entry.totp = !login.value("totp").toString().isEmpty();
        if (!entry.id.isEmpty())
            out << entry;
    }
    return out;
}

QList<Passwords::Entry> Passwords::opEntries(const QByteArray &json) {
    QList<Entry> out;
    const QJsonArray items = QJsonDocument::fromJson(json).array();
    for (const QJsonValue &value : items) {
        const QJsonObject item = value.toObject();
        const QString category = item.value("category").toString();
        if (category != "LOGIN" && category != "PASSWORD")
            continue;
        Entry entry;
        entry.id = item.value("id").toString();
        entry.name = item.value("title").toString();
        // The list's line under the title: a login's username.
        if (category == "LOGIN")
            entry.user = item.value("additional_information").toString();
        entry.folder = item.value("vault").toObject().value("name").toString();
        for (const QJsonValue &url : item.value("urls").toArray())
            if (url.toObject().value("primary").toBool() || entry.url.isEmpty())
                entry.url = url.toObject().value("href").toString();
        if (!entry.id.isEmpty())
            out << entry;
    }
    return out;
}

QString Passwords::bwStatus(const QByteArray &json) {
    // Only the status: the rest names the account.
    return QJsonDocument::fromJson(json).object().value("status").toString();
}

Passwords::PassFile Passwords::parsePass(const QByteArray &plain) {
    PassFile file;
    const QStringList lines = QString::fromUtf8(plain).split('\n');
    file.password = lines.value(0);
    if (file.password.endsWith('\r'))
        file.password.chop(1);
    for (int i = 1; i < lines.size(); ++i) {
        const QString line = lines[i].trimmed();
        if (line.startsWith(QLatin1String("otpauth://"), Qt::CaseInsensitive)) {
            if (file.otpauth.isEmpty())
                file.otpauth = line;
            continue;
        }
        const qsizetype colon = line.indexOf(':');
        if (colon <= 0)
            continue;
        const QString key = line.left(colon).trimmed().toLower();
        const QString value = line.mid(colon + 1).trimmed();
        if ((key == "user" || key == "username" || key == "login" || key == "email") && file.user.isEmpty())
            file.user = value;
        else if ((key == "url" || key == "website" || key == "site") && file.url.isEmpty())
            file.url = value;
        else if ((key == "otp" || key == "totp") && file.otpauth.isEmpty())
            file.otpauth = value;
    }
    return file;
}

Passwords::PassFile Passwords::parseRbw(const QByteArray &json) {
    const QJsonObject data = QJsonDocument::fromJson(json).object().value("data").toObject();
    PassFile file;
    file.password = data.value("password").toString();
    file.user = data.value("username").toString();
    file.otpauth = data.value("totp").toString();
    file.url = data.value("uris").toArray().first().toObject().value("uri").toString();
    return file;
}

std::optional<QByteArray> Passwords::base32(const QString &text) {
    static const QString alphabet = QStringLiteral("ABCDEFGHIJKLMNOPQRSTUVWXYZ234567");
    QByteArray out;
    quint32 buffer = 0;
    int bits = 0;
    for (const QChar c : text) {
        if (c.isSpace() || c == '-' || c == '=')
            continue;
        const qsizetype value = alphabet.indexOf(c.toUpper());
        if (value < 0)
            return std::nullopt;
        buffer = (buffer << 5) | quint32(value);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            out += char((buffer >> bits) & 0xff);
        }
    }
    if (out.isEmpty())
        return std::nullopt;
    return out;
}

std::optional<Passwords::Code> Passwords::totp(const QString &uriOrSecret, qint64 nowSeconds, QString *error) {
    QString secret = uriOrSecret.trimmed();
    QString algorithm = QStringLiteral("SHA1");
    int digits = 6;
    int period = 30;
    if (secret.startsWith(QLatin1String("otpauth://"), Qt::CaseInsensitive)) {
        const QUrl url(secret);
        if (url.host().toLower() != "totp") {
            *error = QStringLiteral("only time-based codes (otpauth://totp) are supported");
            return std::nullopt;
        }
        const QUrlQuery query(url);
        secret = query.queryItemValue(QStringLiteral("secret"), QUrl::FullyDecoded);
        if (query.hasQueryItem(QStringLiteral("algorithm")))
            algorithm = query.queryItemValue(QStringLiteral("algorithm")).toUpper();
        if (query.hasQueryItem(QStringLiteral("digits")))
            digits = query.queryItemValue(QStringLiteral("digits")).toInt();
        if (query.hasQueryItem(QStringLiteral("period")))
            period = query.queryItemValue(QStringLiteral("period")).toInt();
    }
    const auto key = base32(secret);
    if (!key) {
        *error = QStringLiteral("the secret isn't base32");
        return std::nullopt;
    }
    if (digits < 6 || digits > 8 || period < 1 || period > 3600) {
        *error = QStringLiteral("the code's digits or period are out of range");
        return std::nullopt;
    }
    QCryptographicHash::Algorithm hash = QCryptographicHash::Sha1;
    if (algorithm == "SHA256")
        hash = QCryptographicHash::Sha256;
    else if (algorithm == "SHA512")
        hash = QCryptographicHash::Sha512;
    else if (algorithm != "SHA1") {
        *error = QStringLiteral("the algorithm %1 isn't supported").arg(algorithm);
        return std::nullopt;
    }
    const quint64 counter = quint64(std::max<qint64>(0, nowSeconds)) / quint64(period);
    QByteArray message(8, '\0');
    for (int i = 0; i < 8; ++i)
        message[7 - i] = char((counter >> (8 * i)) & 0xff);
    const QByteArray mac = QMessageAuthenticationCode::hash(message, *key, hash);
    const int offset = mac.at(mac.size() - 1) & 0x0f;
    const quint32 binary = (quint32(uchar(mac.at(offset)) & 0x7f) << 24) | (quint32(uchar(mac.at(offset + 1))) << 16)
                           | (quint32(uchar(mac.at(offset + 2))) << 8) | quint32(uchar(mac.at(offset + 3)));
    quint32 modulo = 1;
    for (int i = 0; i < digits; ++i)
        modulo *= 10;
    Code code;
    code.code = QStringLiteral("%1").arg(binary % modulo, digits, 10, QLatin1Char('0'));
    code.secondsLeft = period - int(quint64(std::max<qint64>(0, nowSeconds)) % quint64(period));
    return code;
}
