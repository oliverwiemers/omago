#pragma once

#include <QLocalServer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

#include "client.h"

// The daemon's end of the socket every `omago …` talks to (client.h has the
// other end). One JSON object per line each way: the words and the client's
// clock in, {"ok", "message"} out.
class Ipc : public QObject {
    Q_OBJECT

public:
    struct Request {
        QStringList words;
        // When the client started, in nanoseconds on the wall clock; 0 when
        // the asker didn't say.
        qint64 clock = 0;
        // The asker's connection, destroyed when it hangs up: an answer
        // that waits (a pick) can be called off then.
        QObject *asker = nullptr;
    };
    using Reply = Client::Reply;
    using Respond = std::function<void(const Reply &reply)>;
    // The answer may come later (a pick waits for the user); the asker waits
    // until `respond` is called.
    using Handler = std::function<void(const Request &request, const Respond &respond)>;

    explicit Ipc(const QString &path, QObject *parent = nullptr);

    // Starts answering. False when the socket can't be had. Only call it
    // while holding the daemon's lock: a socket already there is taken over.
    bool serve(Handler handler);
    QString path() const { return m_path; }

private:
    QString m_path;
    QLocalServer m_server;
    Handler m_handler;
};
