#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <functional>

#include "catalogs.h"
#include "item.h"
#include "platform.h"
#include "windowlayout.h"

// What can be done with a subject. Some actions are whole on their own
// (Open), others need one more thing, the target (Open With… an app).
struct Action {
    enum Target { None, TextInput, ItemTarget };

    QString id;
    QString title;
    Target target = None;
    QList<Item::Kind> accepts; // the kinds of item a target may be
    QString prompt;            // what the empty target slot asks for

    bool isValid() const { return !id.isEmpty(); }
};

// How a command ended. With nothing set it went well and the launcher goes.
struct Outcome {
    QString error;        // it didn't work; the launcher stays and says why
    QList<Item> subjects; // the result is something to go on with
    QString largeType;    // text to show across the window
    QString internal;     // something for the launcher itself: rescan, shortcuts, quit
    bool enter = false;   // go into the subject, a folder or a source
    QString text;         // Text Mode holding this, to go on typing
};

class Actions {
public:
    using Done = std::function<void(const Outcome &)>;

    Actions(Platform *platform, Catalogs *catalogs, const QString &configPath = QString());

    // The actions that fit every one of these subjects, the usual one first.
    QList<Action> available(const QList<Item> &subjects) const;
    Action byId(const QString &id) const;
    // Runs the command. `done` is called once, now or when a script that has
    // to finish first has finished.
    void perform(const Action &action, const QList<Item> &subjects, const Item &target, Done done);

    // A Smart Link's template with the text in it: {{input}} percent-encoded,
    // {{input|plusify}} with spaces as plus signs.
    static QString filled(const QString &urlTemplate, const QString &input, const QString &clipboard = QString());
    static QString transformed(const QString &id, const QString &text);
    // A colour picked anywhere on the screen with hyprpicker, handed back as
    // its hex code. Asked for once the launcher is off the screen, or it
    // would be in the picture.
    void pickColor(Done done);

private:
    void runScript(const Item &script, const QStringList &input, Done done);
    // Puts a window, by its address or the active one, in a layout.
    void placeWindow(const QString &address, const QString &layout, Done done);
    void openConfiguration(Outcome *outcome);

    Platform *m_platform;
    Catalogs *m_catalogs;
    QString m_configPath;
    QHash<QString, WindowLayout::Memory> m_placed; // by window address
    QStringList m_placedOrder;
};
