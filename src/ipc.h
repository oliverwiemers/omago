#pragma once

#include <QLocalServer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

// One Bonito stays running so the window is there the moment its key is
// pressed. Every later `bonito …` only passes its words on to that one over a
// socket in the runtime directory and prints the answer.
class Ipc : public QObject {
    Q_OBJECT

public:
    struct Reply {
        bool ok = true;
        QString message;
    };
    using Handler = std::function<Reply(const QStringList &words)>;
    // For an answer that comes later, such as what the user picks: the
    // asker waits until `respond` is called.
    using Respond = std::function<void(const Reply &reply)>;
    using Deferred = std::function<void(const QStringList &words, const Respond &respond)>;

    explicit Ipc(const QString &path = defaultPath(), QObject *parent = nullptr);

    // $XDG_RUNTIME_DIR/bonito.sock
    static QString defaultPath();

    // Starts answering. False when the socket can't be had.
    bool listen(Handler handler);
    bool serve(Deferred handler);

    // Passes the words to the running Bonito. False when none is running. It
    // uses the socket directly, with no Qt application behind it, so a key
    // binding costs as little as it can. A negative timeout waits as long as
    // it takes.
    static bool send(const QString &path, const QStringList &words, Reply *reply, int timeoutMs = 3000);

private:
    QString m_path;
    QLocalServer m_server;
    Deferred m_handler;
};
