#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QLocalServer>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

class QLocalSocket;

// A made-up Hyprland on the two sockets the real one listens on, in a folder
// of its own. The tests talk to it instead of the desktop, and so does the
// demo, so neither ever asks the user's Hyprland anything or moves a window.
class FakeHyprland : public QObject {
    Q_OBJECT

public:
    explicit FakeHyprland(const QString &directory, QObject *parent = nullptr);

    bool listening() const { return m_requests.isListening() && m_events.isListening(); }
    QString directory() const { return m_directory; }

    // What a request gets, by the command without its flags ("monitors",
    // "activewindow"). A dispatch answers `dispatchAnswer`; anything else
    // "unknown request".
    QHash<QString, QByteArray> answers;
    QByteArray dispatchAnswer = "ok";
    // Every request as it arrived, flags and all.
    QStringList received;
    // Dispatches whose text contains one of these answer that it failed, as
    // Hyprland does for a form it doesn't understand.
    QStringList refused;

    // Sends "name>>data" to everyone listening for events.
    void emitEvent(const QString &name, const QString &data);
    int listeners() const;

signals:
    void requestReceived(const QString &request);

private:
    QString m_directory;
    QLocalServer m_requests;
    QLocalServer m_events;
    QList<QPointer<QLocalSocket>> m_listeners;
};
