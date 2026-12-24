#pragma once

#include <QDBusConnection>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <optional>

// The media players on the session bus (MPRIS: org.mpris.MediaPlayer2.*),
// what each plays, and play, pause and skip on the one that matters. Their
// state is read when a player appears and again when it says something
// changed (PropertiesChanged, NameOwnerChanged), never on a timer. Without
// a bus (the demo, tests) the players are what setPlayers() says, and the
// commands are only recorded.
class MediaPlayers : public QObject {
    Q_OBJECT

public:
    struct Player {
        QString service; // org.mpris.MediaPlayer2.spotify
        QString identity = {}; // "Spotify"
        QString status = {};   // Playing, Paused or Stopped
        QString title = {};
        QString artist = {};
        QString album = {};
        qint64 changed = 0; // when its state last changed, in ms
    };

    explicit MediaPlayers(QObject *parent = nullptr);

    // Follows the players on `bus`.
    void watch(const QDBusConnection &bus);
    // Players made up, with no bus.
    void setPlayers(const QList<Player> &players);
    QList<Player> players() const { return m_players.values(); }
    // The one a key means: a playing one, the last to change first, else
    // the last to change.
    std::optional<Player> current() const;
    // PlayPause, Next, Previous or Stop on the current player; false with
    // none.
    bool send(const QString &method);
    // What send() did without a bus.
    QStringList sent() const { return m_sent; }

    static const QString Prefix;
    // A player's Metadata, as MPRIS gives it.
    static void readMetadata(const QVariantMap &metadata, Player *player);
    // "Title · Artist", or what there is of it.
    static QString nowPlaying(const Player &player);

signals:
    void changed();

private slots:
    void nameOwnerChanged(const QString &name, const QString &oldOwner, const QString &newOwner);
    void propertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);

private:
    void read(const QString &service);

    std::optional<QDBusConnection> m_bus;
    QHash<QString, Player> m_players;
    QStringList m_sent;
};
