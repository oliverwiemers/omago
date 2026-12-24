#include "media.h"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QDateTime>
#include <algorithm>

const QString MediaPlayers::Prefix = QStringLiteral("org.mpris.MediaPlayer2.");

namespace {

const QString Path = QStringLiteral("/org/mpris/MediaPlayer2");
const QString Root = QStringLiteral("org.mpris.MediaPlayer2");
const QString PlayerInterface = QStringLiteral("org.mpris.MediaPlayer2.Player");
const QString Properties = QStringLiteral("org.freedesktop.DBus.Properties");
const QString Bus = QStringLiteral("org.freedesktop.DBus");

// What D-Bus hands over inside a variant: a map or a list comes as an
// argument still to be read.
QVariantMap toMap(const QVariant &value) {
    if (value.canConvert<QDBusArgument>())
        return qdbus_cast<QVariantMap>(value.value<QDBusArgument>());
    return value.toMap();
}

QStringList toStrings(const QVariant &value) {
    if (value.canConvert<QDBusArgument>())
        return qdbus_cast<QStringList>(value.value<QDBusArgument>());
    if (value.typeId() == QMetaType::QString)
        return {value.toString()};
    return value.toStringList();
}

// "org.mpris.MediaPlayer2.spotify" is Spotify until it says its name;
// "…chromium.instance1234" is Chromium.
QString nameFromService(const QString &service) {
    QString name = service.mid(MediaPlayers::Prefix.size()).section('.', 0, 0);
    if (!name.isEmpty())
        name[0] = name[0].toUpper();
    return name;
}

} // namespace

MediaPlayers::MediaPlayers(QObject *parent) : QObject(parent) {}

void MediaPlayers::watch(const QDBusConnection &bus) {
    if (!bus.isConnected())
        return;
    m_bus = bus;
    m_bus->connect(Bus, "/org/freedesktop/DBus", Bus, "NameOwnerChanged", this,
                   SLOT(nameOwnerChanged(QString, QString, QString)));
    // From any sender: the players are read again, as the signal comes
    // from a player's unique name, not the one it is known by.
    m_bus->connect(QString(), Path, Properties, "PropertiesChanged", this,
                   SLOT(propertiesChanged(QString, QVariantMap, QStringList)));
    const QDBusMessage list = QDBusMessage::createMethodCall(Bus, "/org/freedesktop/DBus", Bus, "ListNames");
    auto *watcher = new QDBusPendingCallWatcher(m_bus->asyncCall(list), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *call) {
        call->deleteLater();
        const QDBusPendingReply<QStringList> reply = *call;
        if (reply.isError())
            return;
        for (const QString &name : reply.value())
            if (name.startsWith(Prefix))
                read(name);
    });
}

void MediaPlayers::setPlayers(const QList<Player> &players) {
    m_players.clear();
    for (const Player &player : players)
        m_players.insert(player.service, player);
    emit changed();
}

std::optional<MediaPlayers::Player> MediaPlayers::current() const {
    if (m_players.isEmpty())
        return std::nullopt;
    QList<Player> all = m_players.values();
    std::sort(all.begin(), all.end(), [](const Player &a, const Player &b) {
        const bool aPlaying = a.status == "Playing", bPlaying = b.status == "Playing";
        if (aPlaying != bPlaying)
            return aPlaying;
        if (a.changed != b.changed)
            return a.changed > b.changed;
        return a.service < b.service;
    });
    return all.constFirst();
}

bool MediaPlayers::send(const QString &method) {
    const auto player = current();
    if (!player)
        return false;
    if (!m_bus) {
        m_sent << player->service + ' ' + method;
        return true;
    }
    m_bus->asyncCall(QDBusMessage::createMethodCall(player->service, Path, PlayerInterface, method));
    return true;
}

void MediaPlayers::readMetadata(const QVariantMap &metadata, Player *player) {
    player->title = metadata.value("xesam:title").toString().simplified();
    player->artist = toStrings(metadata.value("xesam:artist")).join(", ").simplified();
    player->album = metadata.value("xesam:album").toString().simplified();
}

QString MediaPlayers::nowPlaying(const Player &player) {
    if (!player.title.isEmpty() && !player.artist.isEmpty())
        return player.title + QStringLiteral(" · ") + player.artist;
    if (!player.title.isEmpty())
        return player.title;
    return player.identity.isEmpty() ? nameFromService(player.service) : player.identity;
}

void MediaPlayers::nameOwnerChanged(const QString &name, const QString &, const QString &newOwner) {
    if (!name.startsWith(Prefix))
        return;
    if (newOwner.isEmpty()) {
        if (m_players.remove(name))
            emit changed();
        return;
    }
    read(name);
}

void MediaPlayers::propertiesChanged(const QString &interface, const QVariantMap &, const QStringList &) {
    if (interface != PlayerInterface && interface != Root)
        return;
    for (const QString &service : m_players.keys())
        read(service);
}

void MediaPlayers::read(const QString &service) {
    if (!m_bus)
        return;
    QDBusMessage all = QDBusMessage::createMethodCall(service, Path, Properties, "GetAll");
    all << PlayerInterface;
    auto *watcher = new QDBusPendingCallWatcher(m_bus->asyncCall(all, 2000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, service](QDBusPendingCallWatcher *call) {
        call->deleteLater();
        const QDBusPendingReply<QVariantMap> reply = *call;
        if (reply.isError())
            return;
        const bool known = m_players.contains(service);
        Player &player = m_players[service];
        const Player before = player;
        player.service = service;
        const QVariantMap values = reply.value();
        player.status = values.value("PlaybackStatus").toString();
        readMetadata(toMap(values.value("Metadata")), &player);
        // Every player is read again when one changes: only one that did
        // counts as the last to change.
        if (!known || player.status != before.status || player.title != before.title || player.artist != before.artist)
            player.changed = QDateTime::currentMSecsSinceEpoch();
        if (player.identity.isEmpty()) {
            player.identity = nameFromService(service);
            QDBusMessage identity = QDBusMessage::createMethodCall(service, Path, Properties, "Get");
            identity << Root << QStringLiteral("Identity");
            auto *named = new QDBusPendingCallWatcher(m_bus->asyncCall(identity, 2000), this);
            connect(named, &QDBusPendingCallWatcher::finished, this, [this, service](QDBusPendingCallWatcher *call) {
                call->deleteLater();
                const QDBusPendingReply<QDBusVariant> reply = *call;
                if (reply.isError() || !m_players.contains(service))
                    return;
                const QString name = reply.value().variant().toString().simplified();
                if (!name.isEmpty() && name != m_players[service].identity) {
                    m_players[service].identity = name;
                    emit changed();
                }
            });
        }
        emit changed();
    });
}
