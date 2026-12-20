#include "launcher.h"

#include <QDateTime>
#include <QFileInfo>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>

#include "calc.h"
#include "matcher.h"
#include "sources.h"

namespace {

// How long a full read of the sources stays good. Opening the launcher after
// that reads them again, so a newly installed app turns up without a restart
// and without a timer running in between.
constexpr qint64 ScanAge = 5 * 60 * 1000;
constexpr int BrowseLimit = 500;
constexpr int FavoriteCount = 8;

bool isNumeric(const QString &text) {
    static const QRegularExpression number("^[0-9][0-9.,\\s]*$");
    return number.match(text).hasMatch();
}

QVariantList asVariants(const QList<int> &positions) {
    QVariantList list;
    for (int position : positions)
        list << position;
    return list;
}

// What an item is as text: what ' puts into Text Mode.
QString textOf(const Item &item) {
    switch (item.kind) {
    case Item::App:
    case Item::Window:
    case Item::Command:
    case Item::Catalog:
    case Item::Meta:
    case Item::Script:
    case Item::Theme:
        return item.title;
    default:
        return item.value;
    }
}

// Typed and passing things have nothing to learn: only what a source lists
// under a lasting id does.
bool learnable(const Item &item) {
    return !item.source.isEmpty() && item.source != "clipboard" && item.source != "windows";
}

} // namespace

int ResultsModel::rowCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : m_rows.size(); }

QVariant ResultsModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows[index.row()];
    switch (role) {
    case Title: return row.title;
    case Subtitle: return row.key.isEmpty() ? row.subtitle : row.key;
    case Icon: return row.icon;
    case Positions: return asVariants(row.positions);
    case Key: return row.key;
    case Badge: return row.badge;
    }
    return {};
}

QHash<int, QByteArray> ResultsModel::roleNames() const {
    return {{Title, "title"}, {Subtitle, "subtitle"}, {Icon, "icon"}, {Positions, "positions"}, {Key, "key"}, {Badge, "badge"}};
}

void ResultsModel::set(const QList<Row> &rows) {
    beginResetModel();
    m_rows = rows;
    endResetModel();
}

Launcher::Launcher(Catalogs *catalogs, Actions *actions, Learning *learning, QObject *parent)
    : QObject(parent), m_catalogs(catalogs), m_actions(actions), m_learning(learning) {
    m_clock = [] { return QDateTime::currentMSecsSinceEpoch(); };
    m_reveal.setSingleShot(true);
    connect(&m_reveal, &QTimer::timeout, this, [this] {
        m_revealed = true;
        emit changed();
    });
    // Rates fetched for a conversion being typed answer it when they come.
    // Queued, as asking for them can bring them while the text is read.
    connect(m_catalogs, &Catalogs::ratesChanged, this, [this] {
        if (!m_shown || !m_panes[Subject].editing)
            return;
        refreshSubjects();
        publish();
    }, Qt::QueuedConnection);
    connect(m_catalogs, &Catalogs::changed, this, [this] {
        // A source that has just been read shows up at once, and the
        // selection stays on what it was on.
        const Slot &slot = m_panes[Subject];
        if (!m_shown || m_combo || m_pane != Subject || slot.editing || slot.held)
            return;
        const QString id = current(Subject).id;
        refreshSubjects();
        select(Subject, id);
        publish();
    });
}

void Launcher::setConfig(const Config &config, const QString &error) {
    m_config = config;
    m_configError = error;
    // The sources depend on it too, and read themselves again.
    m_catalogs->setConfig(config);
    m_scanned = m_clock();
    if (m_shown && !m_combo) {
        refreshSubjects();
        publish();
    } else {
        emit changed();
    }
}

QString Launcher::mode() const {
    if (m_combo)
        return "combo";
    return m_panes[m_pane].editing ? "text" : "fuzzy";
}

QVariantList Launcher::panes() const {
    QVariantList shown;
    const Action verb = action();
    for (int pane = 0; pane < 3; ++pane) {
        const Slot &slot = m_panes[pane];
        const Row *row = slot.index >= 0 && slot.index < slot.rows.size() ? &slot.rows[slot.index] : nullptr;
        QVariantMap map;
        map["title"] = row ? row->title : QString();
        map["subtitle"] = row ? (row->key.isEmpty() ? row->subtitle : row->key) : QString();
        map["icon"] = row ? row->icon : QString();
        map["positions"] = row ? asVariants(row->positions) : QVariantList();
        map["query"] = slot.query;
        map["editing"] = slot.editing;
        map["text"] = slot.text;
        // What typed text works out to, beside the text itself.
        map["result"] = slot.editing && row && row->item.kind != Item::Text ? row->title : QString();
        map["count"] = pane == Subject ? int(m_staged.size()) : 0;
        // Combo Mode is one key after another, so there is one slot to say so.
        map["shown"] = m_combo ? pane == Subject : pane != Target || verb.target != Action::None;
        if (m_combo)
            map["placeholder"] = tr("Press a key");
        else if (pane == Subject)
            map["placeholder"] = slot.editing ? tr("Type text") : slot.query.isEmpty() ? tr("Type to search") : tr("No matches");
        else if (pane == Verb)
            map["placeholder"] = slot.query.isEmpty() ? tr("Action") : tr("No matches");
        else {
            // A script may say what it wants to be given.
            const QString asked = verb.id == "run-with-input" ? current(Subject).extra.value("placeholder").toString() : QString();
            map["placeholder"] = !slot.query.isEmpty() ? tr("No matches") : asked.isEmpty() ? verb.prompt : asked;
        }
        shown << map;
    }
    return shown;
}

int Launcher::index() const { return m_combo ? m_comboIndex : m_panes[m_pane].index; }

bool Launcher::listShown() const {
    if (m_combo)
        return !m_comboRows.isEmpty();
    const Slot &slot = m_panes[m_pane];
    if (slot.rows.isEmpty())
        return false;
    // One reading of a text, or the one thing that was handed over, is
    // already in the slot: a list of one would only repeat it.
    if (slot.editing || slot.held)
        return slot.rows.size() > 1;
    return m_revealed;
}

QString Launcher::status() const { return m_status.isEmpty() ? m_configError : m_status; }

QString Launcher::crumbs() const {
    if (m_combo)
        return m_trail.join(" › ");
    if (m_recalled >= 0)
        return tr("Recent %1 of %2").arg(m_recalled + 1).arg(m_learning->sentences().size());
    const Slot &slot = m_panes[m_pane];
    if (slot.frames.isEmpty())
        return {};
    const Item &parent = slot.frames.constLast().parent;
    return parent.kind == Item::Folder ? Sources::shortened(parent.value) : parent.title;
}

Item Launcher::current(int pane) const {
    const Slot &slot = m_panes[pane];
    return slot.index >= 0 && slot.index < slot.rows.size() ? slot.rows[slot.index].item : Item();
}

QList<Item> Launcher::subjects() const {
    QList<Item> items = m_staged;
    const Item item = current(Subject);
    const bool staged = std::any_of(items.begin(), items.end(), [&](const Item &other) { return other.id == item.id; });
    if (item.isValid() && !staged)
        items << item;
    return items;
}

Action Launcher::action() const {
    const Slot &slot = m_panes[Verb];
    return slot.index >= 0 && slot.index < slot.rows.size() ? slot.rows[slot.index].action : Action();
}

bool Launcher::key(int key, int modifiers, const QString &text) {
    bool control = modifiers & Qt::ControlModifier;
    const bool shift = modifiers & Qt::ShiftModifier;
    const bool alt = modifiers & Qt::AltModifier;

    if (!m_largeType.isEmpty()) {
        dismiss();
        return true;
    }
    if (m_busy) {
        // A script is still running. Escape leaves it to finish alone.
        if (key == Qt::Key_Escape)
            dismiss();
        return true;
    }

    // Emacs and vim hands move the selection without leaving the home row.
    if (control && !alt) {
        int arrow = 0;
        if (m_config.navigation == "emacs")
            arrow = key == Qt::Key_N ? Qt::Key_Down : key == Qt::Key_P ? Qt::Key_Up : key == Qt::Key_F ? Qt::Key_Right : key == Qt::Key_B ? Qt::Key_Left : 0;
        else if (m_config.navigation == "vim")
            arrow = key == Qt::Key_J ? Qt::Key_Down : key == Qt::Key_K ? Qt::Key_Up : key == Qt::Key_L ? Qt::Key_Right : key == Qt::Key_H ? Qt::Key_Left : 0;
        if (arrow) {
            key = arrow;
            control = false;
        }
    }

    const bool typing = editing();
    const Slot &slot = m_panes[m_pane];
    if (m_failed || !m_status.isEmpty()) {
        m_status.clear();
        m_failed = false;
        emit changed();
    }

    // ↑ with nothing typed brings back the commands run lately, as a shell
    // does; ↓ goes the other way, and any other key keeps what is there.
    const int recalled = m_recalled;
    m_recalled = -1;
    if ((key == Qt::Key_Up || key == Qt::Key_Down) && !control && !alt && !m_combo) {
        const bool fresh = !m_picked && m_pane == Subject && !typing && slot.query.isEmpty() && !slot.held && slot.frames.isEmpty() &&
                           m_staged.isEmpty() && slot.index <= 0;
        if (recalled >= 0) {
            if (key == Qt::Key_Up) {
                if (!recall(recalled + 1, 1))
                    m_recalled = recalled;
            } else if (!recall(recalled - 1, -1)) {
                // Past the newest: back to an empty launcher.
                reset();
                refreshSubjects();
                publish();
                emit textReset();
            }
            return true;
        }
        if (fresh && key == Qt::Key_Up && recall(0, 1))
            return true;
    }

    switch (key) {
    case Qt::Key_Escape:
        escape();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        // Shift+Return is a new line in the text.
        if (typing && shift)
            return false;
        control ? commitAlternative() : commit();
        return true;
    case Qt::Key_Tab:
        shift ? previousPane() : nextPane();
        return true;
    case Qt::Key_Backtab:
        previousPane();
        return true;
    case Qt::Key_Down:
    case Qt::Key_Up:
        // In a text with one reading the arrows are the editor's.
        if (typing && slot.rows.size() < 2)
            return false;
        if (key == Qt::Key_Down && !m_revealed) {
            m_reveal.stop();
            m_revealed = true;
            emit changed();
            return true;
        }
        move(key == Qt::Key_Down ? 1 : -1);
        return true;
    case Qt::Key_PageDown:
    case Qt::Key_PageUp:
        move(key == Qt::Key_PageDown ? 8 : -8);
        return true;
    case Qt::Key_Right:
    case Qt::Key_Left:
        if (typing)
            return false;
        key == Qt::Key_Right ? enter() : leave();
        return true;
    case Qt::Key_Backspace:
        if (typing) {
            if (!slot.text.isEmpty())
                return false;
            // Nothing left to delete: out of Text Mode, or back a slot.
            m_pane == Subject ? stopText() : previousPane();
            return true;
        }
        backspace(control);
        return true;
    }

    if (control) {
        switch (key) {
        case Qt::Key_1: setMode("fuzzy"); return true;
        case Qt::Key_2: setMode("text"); return true;
        case Qt::Key_4: setMode("combo"); return true;
        case Qt::Key_K: focusPane(Verb); return true;
        case Qt::Key_G: grabSelection(); return true;
        case Qt::Key_R: rescan(); return true;
        case Qt::Key_U:
            if (typing)
                return false;
            backspace(true);
            return true;
        case Qt::Key_V:
            if (typing)
                return false;
            pasteClipboard();
            return true;
        case Qt::Key_C:
            if (shift) {
                copyCommand();
                return true;
            }
            if (typing)
                return false;
            copySelected();
            return true;
        }
        return false;
    }
    if (alt) {
        if (key == Qt::Key_Period) {
            repeatLast();
            return true;
        }
        // Alt+1 to Alt+9 run the result in that place in the list, as a
        // click on it does. Ctrl and a number is already the modes'.
        if (!control && key >= Qt::Key_1 && key <= Qt::Key_9) {
            activate(key - Qt::Key_1);
            return true;
        }
        return false;
    }
    if (typing || text.isEmpty() || !text.at(0).isPrint())
        return false;
    type(text);
    return true;
}

void Launcher::type(const QString &typed) {
    m_recalled = -1;
    for (const QChar c : typed) {
        if (m_combo) {
            comboKey(QString(c));
            continue;
        }
        Slot &slot = m_panes[m_pane];
        if (slot.editing) {
            setText(slot.text + c);
            emit textReset();
            continue;
        }
        // After a pause, typing starts a new search rather than adding to
        // the old one.
        const qint64 now = m_clock();
        if (m_config.typingTimeout > 0 && !slot.query.isEmpty() && now - slot.lastKey > qint64(m_config.typingTimeout * 1000))
            slot.query.clear();
        slot.lastKey = now;

        if (m_pane == Subject) {
            const bool root = slot.frames.isEmpty();
            if (slot.query.isEmpty() && (c == '.' || c == '=')) {
                // Text already picked, such as a clipboard entry or what an
                // action handed back, is there to be changed.
                const Item picked = current(Subject);
                const bool textual = picked.kind == Item::Text || picked.kind == Item::Url || picked.kind == Item::Number;
                const bool chosen = slot.index >= 0 && (slot.held || !slot.frames.isEmpty());
                startText(textual && chosen ? picked.value : QString());
                continue;
            }
            if (slot.query.isEmpty() && c == '\'') {
                startText(textOf(current(Subject)));
                continue;
            }
            if (c == ',') {
                stageCurrent();
                continue;
            }
            // A number followed by an operator is a sum, not a search.
            if (root && isNumeric(slot.query) && QString("+-*/^%(").contains(c)) {
                startText(slot.query + c);
                continue;
            }
            if (c == ' ' && m_config.space == "text") {
                startText(slot.query.isEmpty() ? QString() : slot.query + c);
                continue;
            }
        }
        if (c == ' ' && (m_config.space == "target" || slot.query.isEmpty())) {
            if (m_config.space == "target")
                nextPane();
            continue;
        }

        if (slot.query.isEmpty() && m_config.resultsDelay > 0) {
            m_revealed = false;
            m_reveal.start(int(m_config.resultsDelay * 1000));
        }
        slot.held = false;
        slot.query += c;
        slot.index = 0;
        if (m_pane == Subject) {
            refreshSubjects();
            // What finds nothing and starts with a digit is most likely
            // something to work out: "5 km in mi".
            const bool sum = slot.query.at(0).isDigit() && slot.query.size() > 1;
            if ((slot.rows.isEmpty() || slot.fallback) && slot.frames.isEmpty() && (m_config.textWhenNoResults || sum)) {
                startText(slot.query);
                continue;
            }
        } else if (m_pane == Verb) {
            refreshActions();
        } else {
            refreshTarget();
        }
        publish();
    }
}

void Launcher::setText(const QString &text) {
    m_recalled = -1;
    Slot &slot = m_panes[m_pane];
    if (!slot.editing || slot.text == text)
        return;
    slot.text = text;
    if (m_pane == Subject) {
        slot.index = 0;
        refreshSubjects();
    }
    publish();
}

void Launcher::startText(QString text) {
    Slot &slot = m_panes[Subject];
    slot = Slot();
    slot.editing = true;
    slot.text = text;
    m_pane = Subject;
    refreshSubjects();
    publish();
    emit textReset();
}

void Launcher::stopText() {
    m_panes[Subject] = Slot();
    refreshSubjects();
    publish();
    emit textReset();
}

void Launcher::setMode(const QString &mode) {
    if (mode == "combo") {
        m_combo = true;
        m_trail.clear();
        m_bindings = m_config.combo;
        m_comboIndex = 0;
        refreshCombo();
        publish();
        return;
    }
    m_combo = false;
    if (mode == "text") {
        // Text Mode starts with what the search was about to say.
        if (!m_panes[Subject].editing)
            startText(m_panes[Subject].query);
        else
            publish();
    } else if (m_panes[Subject].editing) {
        stopText();
    } else {
        publish();
    }
}

void Launcher::backspace(bool whole) {
    if (m_combo) {
        // Up to the top; with nothing above, out of Combo Mode.
        if (m_trail.isEmpty())
            setMode("fuzzy");
        else
            setMode("combo");
        return;
    }
    Slot &slot = m_panes[m_pane];
    if (!slot.query.isEmpty()) {
        const bool clears = whole || (m_pane == Subject && slot.frames.isEmpty() && m_config.backspace == "clear");
        if (clears)
            slot.query.clear();
        else
            slot.query.chop(1);
        slot.index = 0;
        slot.lastKey = m_clock();
    } else if (slot.held && m_pane != Verb) {
        slot.held = false;
    } else if (!slot.frames.isEmpty()) {
        leave();
        return;
    } else if (m_pane == Subject && !m_staged.isEmpty()) {
        m_staged.removeLast();
    } else {
        if (m_pane != Subject)
            previousPane();
        return;
    }
    if (m_pane == Subject)
        refreshSubjects();
    else if (m_pane == Verb)
        refreshActions();
    else
        refreshTarget();
    publish();
}

void Launcher::move(int delta) {
    if (m_combo) {
        m_comboIndex = qBound(0, m_comboIndex + delta, qMax(0, int(m_comboRows.size()) - 1));
        emit changed();
        return;
    }
    Slot &slot = m_panes[m_pane];
    const int index = qBound(0, slot.index + delta, qMax(0, int(slot.rows.size()) - 1));
    if (index == slot.index)
        return;
    slot.index = index;
    // What comes after depends on what is picked here.
    if (m_pane == Subject) {
        m_panes[Verb] = Slot();
        refreshActions();
    } else if (m_pane == Verb) {
        m_panes[Target] = Slot();
        refreshTarget();
    }
    emit changed();
}

void Launcher::activate(int row) {
    if (m_combo) {
        if (row < 0 || row >= m_comboRows.size())
            return;
        m_comboIndex = row;
    } else {
        if (row < 0 || row >= m_panes[m_pane].rows.size())
            return;
        move(row - m_panes[m_pane].index);
    }
    commit();
}

void Launcher::stageCurrent() {
    Slot &slot = m_panes[Subject];
    const Item item = current(Subject);
    if (!item.isValid())
        return;
    const bool staged = std::any_of(m_staged.begin(), m_staged.end(), [&](const Item &other) { return other.id == item.id; });
    if (!staged)
        m_staged << item;
    // The next one is searched for where this one was found.
    const QList<Frame> frames = slot.frames;
    slot = Slot();
    slot.frames = frames;
    m_pane = Subject;
    refreshSubjects();
    publish();
    emit textReset();
}

void Launcher::enter() {
    if (m_combo || m_pane == Verb)
        return;
    Slot &slot = m_panes[m_pane];
    const Item item = current(m_pane);
    if (item.kind != Item::Folder && item.kind != Item::Catalog)
        return;
    slot.frames << Frame{item, slot.query, slot.index, false};
    slot.query.clear();
    slot.index = 0;
    slot.held = false;
    m_pane == Subject ? refreshSubjects() : refreshTarget();
    publish();
}

void Launcher::leave() {
    if (m_combo || m_pane == Verb)
        return;
    Slot &slot = m_panes[m_pane];
    auto refresh = [&] { m_pane == Subject ? refreshSubjects() : refreshTarget(); };

    if (slot.frames.isEmpty() || slot.frames.constLast().upward) {
        // Up from here: the folder this is in, with this still selected.
        const Item child = slot.frames.isEmpty() ? current(m_pane) : slot.frames.constLast().parent;
        if (!child.isPath())
            return;
        const QString above = QFileInfo(child.value).absolutePath();
        if (above == child.value) {
            // The top of the disk: back to where the climb started.
            const Frame frame = slot.frames.takeLast();
            slot.query = frame.query;
            refresh();
            slot.index = qBound(0, frame.index, qMax(0, int(slot.rows.size()) - 1));
        } else {
            if (slot.frames.isEmpty())
                slot.frames << Frame{Sources::path(above), slot.query, slot.index, true};
            else
                slot.frames.last().parent = Sources::path(above);
            slot.query.clear();
            slot.held = false;
            refresh();
            select(m_pane, child.id);
        }
    } else {
        const Frame frame = slot.frames.takeLast();
        slot.query = frame.query;
        refresh();
        slot.index = qBound(0, frame.index, qMax(0, int(slot.rows.size()) - 1));
        select(m_pane, frame.parent.id);
    }
    if (m_pane == Subject) {
        m_panes[Verb] = Slot();
        refreshActions();
    }
    publish();
}

void Launcher::focusPane(int pane) {
    if (m_combo || pane < Subject || pane > Target || pane == m_pane)
        return;
    if (pane != Subject && subjects().isEmpty())
        return;
    if (pane == Target && action().target == Action::None)
        return;
    m_pane = pane;
    publish();
    emit textReset();
}

void Launcher::nextPane() {
    const int last = action().target == Action::None ? Verb : Target;
    focusPane(m_pane >= last ? Subject : m_pane + 1);
}

void Launcher::previousPane() {
    const int last = action().target == Action::None ? Verb : Target;
    focusPane(m_pane == Subject ? last : m_pane - 1);
}

void Launcher::escape() {
    if (m_combo && !m_trail.isEmpty()) {
        setMode("combo");
    } else if (!m_combo && m_pane == Subject && m_panes[Subject].editing) {
        stopText();
    } else {
        dismiss();
    }
}

void Launcher::commit() {
    if (m_combo) {
        if (m_comboIndex >= 0 && m_comboIndex < m_bindings.size())
            runBinding(m_bindings[m_comboIndex]);
        return;
    }
    const QList<Item> items = subjects();
    if (items.isEmpty())
        return;
    if (m_picked) {
        QStringList values;
        for (const Item &item : items)
            values << item.value;
        finishPick(true, values);
        dismiss();
        return;
    }
    const Action verb = action();
    if (!verb.isValid()) {
        fail(tr("Nothing can be done with this"));
        return;
    }
    // The text a search was offered with is there already, so Return runs it.
    const bool given = verb.target == Action::TextInput && !current(Subject).extra.value("input").toString().isEmpty() &&
                       !m_panes[Target].text.trimmed().isEmpty();
    if (verb.target != Action::None && m_pane != Target && !given) {
        focusPane(Target);
        return;
    }
    Item target;
    if (verb.target == Action::TextInput) {
        if (m_panes[Target].text.trimmed().isEmpty()) {
            fail(tr("Type the text first"));
            return;
        }
        target = Item::text(m_panes[Target].text);
    } else if (verb.target == Action::ItemTarget) {
        target = current(Target);
        if (!target.isValid()) {
            fail(tr("Choose a target first"));
            return;
        }
        if (!verb.accepts.contains(target.kind)) {
            // A folder on the way to a file is gone into, not picked.
            if (target.kind == Item::Folder)
                enter();
            else
                fail(tr("%1 can't take %2").arg(verb.title, target.title));
            return;
        }
    }
    perform(verb, items, target, true);
}

int Launcher::alternativeRow() const {
    // The action listed second: a new window rather than the one open, Copy
    // rather than Open for a file. Once an action has been picked by hand, or
    // a target is being chosen, there is no other to offer; nor is copying
    // an item's ID, which is for scripts and not worth a key of its own.
    const Slot &verbs = m_panes[Verb];
    if (m_combo || m_pane == Target || verbs.index != 0 || !verbs.query.isEmpty() || verbs.rows.size() < 2)
        return -1;
    if (verbs.rows[1].action.id == "copy-id")
        return -1;
    return subjects().isEmpty() ? -1 : 1;
}

void Launcher::commitAlternative() {
    const int row = alternativeRow();
    if (row >= 0) {
        m_panes[Verb].index = row;
        m_panes[Target] = Slot();
        refreshTarget();
    }
    commit();
}

QString Launcher::returnHint() const {
    if (m_combo || m_busy || subjects().isEmpty())
        return {};
    return action().title;
}

QString Launcher::alternativeHint() const {
    const int row = alternativeRow();
    return row < 0 ? QString() : m_panes[Verb].rows[row].action.title;
}

void Launcher::perform(const Action &action, const QList<Item> &items, const Item &target, bool learn) {
    const Slot &slot = m_panes[Subject];
    const QString query = slot.editing || slot.held || !slot.frames.isEmpty() ? QString() : slot.query;
    m_busy = true;
    m_status.clear();
    m_failed = false;
    emit changed();
    // A script can take its time, and the launcher may be gone or onto
    // something else when it is done.
    m_actions->perform(action, items, target, [this, guard = QPointer<Launcher>(this), action, items, target, query, learn](const Outcome &outcome) {
        if (guard)
            finished(action, items, target, query, learn, outcome);
    });
}

void Launcher::finished(const Action &action, const QList<Item> &items, const Item &target, const QString &query, bool learn,
                        const Outcome &outcome) {
    if (!m_busy)
        return; // dismissed while it ran
    m_busy = false;
    if (!outcome.error.isEmpty()) {
        if (!m_shown)
            summon();
        fail(outcome.error);
        return;
    }
    if (learn) {
        for (const Item &item : items)
            if (learnable(item))
                m_learning->recordChoice(query, item.id);
        // What was done with an item is what Return does with it next time,
        // unless that would lose something.
        static const QStringList unusual{"trash", "close", "move-to", "copy-to", "browse", "resolve"};
        if (items.size() == 1 && learnable(items.constFirst()) && action.target == Action::None && !unusual.contains(action.id))
            m_learning->recordAction(items.constFirst().id, action.id);
        if (action.id != "browse" && action.id != "resolve") {
            m_lastAction = action.id;
            m_lastTarget = target;
            // The command, for ↑ to bring back. Text typed for a target is
            // left out: it may be anything, and is quickly typed again.
            const bool kept = std::all_of(items.begin(), items.end(), learnable);
            const bool aimed = !target.isValid() || learnable(target) || action.target == Action::TextInput;
            if (kept && aimed) {
                Learning::Sentence sentence;
                for (const Item &item : items)
                    sentence.subjects << item.id;
                sentence.action = action.id;
                if (learnable(target))
                    sentence.target = target.id;
                m_learning->recordSentence(sentence);
            }
        }
    }
    if (outcome.enter) {
        // Into the source or folder, wherever the command came from.
        if (!m_shown)
            summon();
        if (m_combo || current(Subject).id != items.constFirst().id)
            hold({items.constFirst()});
        m_pane = Subject;
        enter();
        return;
    }
    if (!outcome.text.isNull()) {
        if (!m_shown)
            summon();
        startText(outcome.text);
        return;
    }
    if (!outcome.subjects.isEmpty() || !outcome.largeType.isEmpty() || outcome.internal == "shortcuts") {
        if (!m_shown) {
            reset();
            m_shown = true;
            emit shownChanged();
        }
        if (!outcome.subjects.isEmpty())
            hold(outcome.subjects);
        m_largeType = outcome.largeType;
        publish();
        if (outcome.internal == "shortcuts")
            emit helpRequested();
        return;
    }
    if (outcome.internal == "quit") {
        emit quitRequested();
        return;
    }
    if (outcome.internal == "color") {
        // Off the screen first, then the picked colour comes back as the
        // subject, to copy, paste, or convert.
        dismiss();
        m_actions->pickColor([this, guard = QPointer<Launcher>(this)](const Outcome &picked) {
            if (!guard)
                return;
            if (!picked.error.isEmpty()) {
                summon();
                fail(picked.error);
            } else if (!picked.subjects.isEmpty()) {
                summon();
                hold(picked.subjects);
            }
        });
        return;
    }
    if (outcome.internal.startsWith("combo:")) {
        // A Combo key found by name: pressed as if typed in Combo Mode, so a
        // group opens there and a key runs what it is bound to.
        if (!m_shown)
            summon();
        setMode("combo");
        for (const QString &key : outcome.internal.mid(6).split(' ', Qt::SkipEmptyParts))
            if (m_combo && !m_failed)
                comboKey(key);
        return;
    }
    if (outcome.internal == "rescan")
        rescan();
    dismiss();
}

void Launcher::fail(const QString &message) {
    m_status = message;
    m_failed = true;
    emit changed();
}

void Launcher::hold(const QList<Item> &items) {
    for (Slot &slot : m_panes)
        slot = Slot();
    m_combo = false;
    m_recalled = -1;
    m_pane = Subject;
    m_staged = items.mid(0, items.size() - 1);
    Slot &slot = m_panes[Subject];
    slot.rows = {row(items.constLast())};
    slot.held = true;
    refreshActions();
    publish();
    emit textReset();
}

void Launcher::select(int pane, const QString &id) {
    Slot &slot = m_panes[pane];
    for (int i = 0; i < slot.rows.size(); ++i) {
        if (slot.rows[i].item.id != id)
            continue;
        if (slot.index != i) {
            slot.index = i;
            if (pane == Subject) {
                m_panes[Verb] = Slot();
                refreshActions();
            }
        }
        return;
    }
}

void Launcher::grabSelection() {
    for (const Item &item : Sources::context())
        if (item.id == "meta:selection")
            perform(m_actions->byId("resolve"), {item}, Item(), false);
}

void Launcher::pasteClipboard() {
    for (const Item &item : Sources::context())
        if (item.id == "meta:clipboard")
            perform(m_actions->byId("resolve"), {item}, Item(), false);
}

void Launcher::copySelected() {
    const Item item = current(m_pane == Verb ? Subject : m_pane);
    if (!item.isValid())
        return;
    for (const Action &fitting : m_actions->available({item}))
        if (fitting.id == "copy")
            perform(fitting, {item}, Item(), false);
}

QString Launcher::commandLine() const {
    const QList<Item> items = subjects();
    const Action verb = action();
    if (m_combo || m_picked || items.size() != 1 || !verb.isValid())
        return {};
    // Quoted for the shell, which a key binding hands it to.
    auto quoted = [](const QString &word) {
        static const QRegularExpression plain("^[A-Za-z0-9_@%+=:,./-]+$");
        return plain.match(word).hasMatch() ? word : "'" + QString(word).replace("'", "'\\''") + "'";
    };
    QString target;
    if (verb.target == Action::TextInput)
        target = m_panes[Target].text;
    else if (verb.target == Action::ItemTarget && (m_pane == Target || m_panes[Target].held))
        // Offered is not chosen: Return would go there first.
        target = current(Target).id;
    const bool complete = verb.target == Action::None || !target.trimmed().isEmpty();
    QStringList words{"bonito", complete ? "run" : "stage", quoted(items.constFirst().id), verb.id};
    if (complete && !target.isEmpty())
        words << quoted(target);
    return words.join(' ');
}

void Launcher::copyCommand() {
    const QString line = commandLine();
    if (line.isEmpty()) {
        fail(tr("This can't be written as one command"));
        return;
    }
    for (const Action &fitting : m_actions->available({Item::text(line)}))
        if (fitting.id == "copy")
            perform(fitting, {Item::text(line)}, Item(), false);
}

void Launcher::repeatLast() {
    const QList<Item> items = subjects();
    if (m_lastAction.isEmpty() || items.isEmpty()) {
        fail(tr("There is nothing to repeat"));
        return;
    }
    for (const Action &fitting : m_actions->available(items)) {
        if (fitting.id == m_lastAction) {
            perform(fitting, items, m_lastTarget, true);
            return;
        }
    }
    fail(tr("%1 doesn't fit this").arg(m_actions->byId(m_lastAction).title));
}

void Launcher::rescan() {
    m_catalogs->rescan();
    m_scanned = m_clock();
    m_status = tr("Reading the sources again");
    m_failed = false;
    emit changed();
}

void Launcher::summon() {
    reset();
    m_shown = true;
    if (m_scanned == 0 || m_clock() - m_scanned > ScanAge) {
        m_catalogs->rescan();
        m_scanned = m_clock();
    } else {
        m_catalogs->refresh();
    }
    refreshSubjects();
    publish();
    emit shownChanged();
    emit textReset();
}

void Launcher::dismiss() {
    if (!m_shown)
        return;
    m_shown = false;
    reset();
    m_results.set({});
    emit shownChanged();
    emit changed();
    emit textReset();
}

void Launcher::toggle() { m_shown ? dismiss() : summon(); }

void Launcher::reset() {
    // Whatever closes or starts the launcher over ends a pick unanswered.
    if (m_picked)
        finishPick(false, {});
    for (Slot &slot : m_panes)
        slot = Slot();
    m_pane = Subject;
    m_staged.clear();
    m_combo = false;
    m_trail.clear();
    m_comboRows.clear();
    m_status.clear();
    m_failed = false;
    m_largeType.clear();
    m_busy = false;
    m_recalled = -1;
    m_reveal.stop();
    m_revealed = m_config.resultsDelay <= 0;
}

void Launcher::publish() {
    m_results.set(m_combo ? m_comboRows : m_panes[m_pane].rows);
    emit changed();
}

Launcher::Row Launcher::row(const Item &item) {
    Row row;
    row.item = item;
    row.title = item.title;
    row.subtitle = item.subtitle;
    row.icon = item.icon;
    return row;
}

QList<Launcher::Row> Launcher::ranked(const QString &query, const QList<Item> &pool, bool learned) const {
    struct Scored {
        int score;
        Row row;
    };
    QList<Scored> scored;
    // An alias names its item outright, whatever the letters say.
    QString alias = learned ? m_config.aliases.value(query.trimmed().toLower()) : QString();
    if (alias.startsWith("file:"))
        alias = "file:" + Config::expand(alias.mid(5));
    bool aliased = false;
    const QDateTime now = QDateTime::currentDateTime();
    // Window layouts share their words with everything ("ff" is First Fourth
    // as much as Firefox), so they wait for a few letters and give way to
    // an equally good match from another source.
    const bool layoutsToo = query.trimmed().size() >= 3;
    for (const Item &item : pool) {
        const bool layout = item.source == "layouts";
        if (layout && !layoutsToo && learned)
            continue;
        const Match match = Matcher::match(query, item);
        int score = match.score;
        if (layout && score > 0 && learned)
            score = qMax(1, score - 30);
        if (!alias.isEmpty() && item.id == alias) {
            score = qMax(score, 1) + 1000;
            aliased = true;
        }
        if (score <= 0)
            continue;
        if (learned)
            score += m_learning->queryBoost(query, item.id) + m_learning->usageBoost(item.id, now);
        Row found = row(item);
        if (match.key < 0)
            found.positions = match.positions;
        else if (match.key < item.keys.size())
            found.key = item.keys[match.key];
        scored.append({score, found});
    }
    if (!alias.isEmpty() && !aliased) {
        const Item item = m_catalogs->find(alias);
        if (item.isValid())
            scored.append({2000, row(item)});
    }
    std::stable_sort(scored.begin(), scored.end(), [](const Scored &a, const Scored &b) { return a.score > b.score; });
    QList<Row> rows;
    for (int i = 0; i < scored.size() && i < m_config.maxResults; ++i)
        rows << scored[i].row;
    return rows;
}

QList<Launcher::Row> Launcher::interpretations(const QString &text) const {
    QList<Row> rows;
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return rows;
    if (Calc::wantsRates(trimmed))
        m_catalogs->wantRates();
    if (const auto result = Calc::evaluate(trimmed)) {
        Item number;
        number.kind = Item::Number;
        number.id = "number:" + result->plain;
        number.title = result->display;
        number.subtitle = result->label;
        number.value = result->plain;
        number.icon = result->color.isEmpty() ? QString("glyph:calc") : "color:" + result->color;
        rows << row(number);
    }
    static const QRegularExpression explicitAddress("^(https?://|www\\.)\\S+$", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression bareAddress("^[\\w-]+(\\.[\\w-]+)*\\.[a-z]{2,}(/\\S*)?$", QRegularExpression::CaseInsensitiveOption);
    auto address = [&] {
        const QString url = trimmed.contains("://") ? trimmed : "https://" + trimmed;
        Item item = m_catalogs->find("url:" + url);
        item.title = trimmed;
        item.subtitle = tr("Web address");
        return row(item);
    };
    if (explicitAddress.match(trimmed).hasMatch())
        rows << address();
    if (trimmed.startsWith('/') || trimmed.startsWith('~')) {
        const Item file = Sources::path(Config::expand(trimmed));
        if (file.isValid())
            rows << row(file);
    }
    Row plain = row(Item::text(text));
    plain.subtitle = tr("Text");
    rows << plain;
    // A bare "name.tld" may as well be a file name, so it comes second.
    if (bareAddress.match(trimmed).hasMatch() && !explicitAddress.match(trimmed).hasMatch())
        rows << address();
    return rows;
}

QList<Launcher::Row> Launcher::opening() const {
    // Before anything is typed: what is used most, then the sources to
    // look around in.
    QList<Row> rows;
    for (const QString &id : m_learning->favorites(FavoriteCount)) {
        const Item item = m_catalogs->find(id);
        if (item.isValid())
            rows << row(item);
    }
    for (const Item &catalog : m_catalogs->catalogs())
        rows << row(catalog);
    return rows;
}

QList<Item> Launcher::targetPool(const Action &action) const {
    QList<Item> pool;
    QSet<QString> seen;
    for (const Item &subject : subjects())
        seen << subject.id; // nothing is its own target
    auto add = [&](const Item &item) {
        if (item.isValid() && action.accepts.contains(item.kind) && !seen.contains(item.id)) {
            seen << item.id;
            pool << item;
        }
    };
    if (action.accepts.contains(Item::App)) {
        QList<Item> apps = m_catalogs->items("applications");
        const QDateTime now = QDateTime::currentDateTime();
        std::stable_sort(apps.begin(), apps.end(), [&](const Item &a, const Item &b) {
            return m_learning->usageBoost(a.id, now) > m_learning->usageBoost(b.id, now);
        });
        for (const Item &app : apps)
            add(app);
    }
    for (const Item &link : m_catalogs->items("links"))
        add(link);
    for (const Item &script : m_catalogs->items("scripts"))
        add(script);
    if (action.accepts.contains(Item::Folder) || action.accepts.contains(Item::File)) {
        // The configured folders first: they are where things usually go.
        for (const Config::Folder &folder : m_config.folders)
            add(Sources::path(Config::expand(folder.path)));
        for (const Item &file : m_catalogs->items("files"))
            add(file);
    }
    return pool;
}

void Launcher::refreshSubjects() {
    Slot &slot = m_panes[Subject];
    slot.fallback = false;
    auto listed = [](const QList<Item> &items) {
        QList<Row> rows;
        for (int i = 0; i < items.size() && i < BrowseLimit; ++i)
            rows << row(items[i]);
        return rows;
    };
    if (slot.editing) {
        slot.rows = interpretations(slot.text);
    } else if (slot.held) {
        // Left as it was put.
    } else if (!slot.frames.isEmpty()) {
        const QList<Item> inside = m_catalogs->children(slot.frames.constLast().parent);
        slot.rows = slot.query.isEmpty() ? listed(inside) : ranked(slot.query, inside, false);
    } else if (m_picked) {
        // Only what was given, the first already picked.
        slot.rows = slot.query.isEmpty() ? listed(m_pickable) : ranked(slot.query, m_pickable, false);
        slot.index = qMax(0, slot.index);
    } else if (slot.query.isEmpty()) {
        // Offered, not picked: Return does nothing until something is
        // typed or the list is stepped into.
        slot.rows = opening();
        slot.index = -1;
    } else {
        slot.rows = ranked(slot.query, m_catalogs->searchable(), true);
        if (slot.rows.isEmpty() && m_config.reach("links") != Config::Off) {
            // Nothing by that name: search the web for it. The search used
            // most comes first.
            QList<Item> links = m_catalogs->items("links");
            const QDateTime now = QDateTime::currentDateTime();
            std::stable_sort(links.begin(), links.end(), [&](const Item &a, const Item &b) {
                return m_learning->usageBoost(a.id, now) > m_learning->usageBoost(b.id, now);
            });
            for (Item link : links) {
                link.extra["input"] = slot.query;
                Row found = row(link);
                found.subtitle = tr("Search for “%1”").arg(slot.query);
                slot.rows << found;
            }
            slot.fallback = !slot.rows.isEmpty();
        }
    }
    if (slot.index >= 0 || slot.editing || slot.held || !slot.frames.isEmpty() || !slot.query.isEmpty())
        slot.index = qBound(0, slot.index, qMax(0, int(slot.rows.size()) - 1));
    m_panes[Verb] = Slot();
    refreshActions();
}

void Launcher::refreshActions() {
    Slot &slot = m_panes[Verb];
    if (m_picked) {
        // Picking is the one thing to do.
        Row picked;
        // A prompt names what the pick is for: "Kill", "Check Out".
        picked.action = Action{"pick", m_pickPrompt.isEmpty() ? tr("Pick") : m_pickPrompt, Action::None, {}, QString()};
        picked.title = picked.action.title;
        picked.icon = "glyph:action";
        slot.rows = {picked};
        slot.index = 0;
        m_panes[Target] = Slot();
        refreshTarget();
        return;
    }
    const QList<Item> items = subjects();
    QList<Action> fitting = m_actions->available(items);
    // What was last done with this very item is what Return does now.
    if (items.size() == 1) {
        const QString usual = m_learning->preferredAction(items.constFirst().id);
        for (int i = 0; i < fitting.size(); ++i)
            if (fitting[i].id == usual)
                fitting.move(i, 0);
    }
    struct Scored {
        int score;
        Row row;
    };
    QList<Scored> scored;
    for (const Action &fit : fitting) {
        Row found;
        found.action = fit;
        found.title = fit.title;
        found.icon = "glyph:action";
        int score = 1;
        if (!slot.query.isEmpty()) {
            const Match match = Matcher::match(slot.query, fit.title);
            if (!match.matched())
                continue;
            found.positions = match.positions;
            score = match.score;
        }
        scored.append({score, found});
    }
    std::stable_sort(scored.begin(), scored.end(), [](const Scored &a, const Scored &b) { return a.score > b.score; });
    slot.rows.clear();
    for (const Scored &entry : scored)
        slot.rows << entry.row;
    slot.index = qBound(0, slot.index, qMax(0, int(slot.rows.size()) - 1));
    m_panes[Target] = Slot();
    refreshTarget();
}

void Launcher::refreshTarget() {
    Slot &slot = m_panes[Target];
    const Action verb = action();
    slot.editing = verb.target == Action::TextInput;
    // A search offered for what was typed searches for just that.
    const QString input = current(Subject).extra.value("input").toString();
    if (slot.editing && slot.text.isEmpty() && !input.isEmpty())
        slot.text = input;
    if (verb.target != Action::ItemTarget) {
        slot.rows.clear();
        slot.index = 0;
        return;
    }
    if (slot.held)
        return;
    if (!slot.frames.isEmpty()) {
        // Folders stay in view on the way to what the action takes.
        QList<Item> inside;
        for (const Item &item : m_catalogs->children(slot.frames.constLast().parent))
            if (verb.accepts.contains(item.kind) || item.kind == Item::Folder)
                inside << item;
        if (slot.query.isEmpty()) {
            slot.rows.clear();
            for (int i = 0; i < inside.size() && i < BrowseLimit; ++i)
                slot.rows << row(inside[i]);
        } else {
            slot.rows = ranked(slot.query, inside, false);
        }
    } else {
        const QList<Item> pool = targetPool(verb);
        if (slot.query.isEmpty()) {
            slot.rows.clear();
            for (int i = 0; i < pool.size() && i < m_config.maxResults; ++i)
                slot.rows << row(pool[i]);
        } else {
            slot.rows = ranked(slot.query, pool, true);
        }
    }
    slot.index = qBound(0, slot.index, qMax(0, int(slot.rows.size()) - 1));
}

void Launcher::refreshCombo() {
    m_comboRows.clear();
    for (const Config::Binding &binding : m_bindings) {
        Row found;
        found.title = binding.label.isEmpty() ? binding.key : binding.label;
        found.badge = binding.key;
        found.icon = binding.isGroup() ? "glyph:catalog" : "glyph:command";
        if (binding.isGroup())
            found.subtitle = tr("%Ln commands", "", int(binding.bindings.size()));
        else if (!binding.command.isEmpty())
            found.subtitle = binding.command;
        else if (!binding.url.isEmpty())
            found.subtitle = binding.url;
        else if (!binding.item.isEmpty())
            found.subtitle = binding.item;
        else if (!binding.text.isEmpty())
            found.subtitle = binding.text;
        else
            found.subtitle = binding.search;
        m_comboRows << found;
    }
    m_comboIndex = qBound(0, m_comboIndex, qMax(0, int(m_comboRows.size()) - 1));
}

void Launcher::comboKey(const QString &key) {
    for (const Config::Binding &binding : m_bindings) {
        if (binding.key == key) {
            runBinding(binding);
            return;
        }
    }
    fail(tr("No command is on %1").arg(key));
}

void Launcher::runBinding(const Config::Binding &binding) {
    if (binding.isGroup()) {
        m_trail << (binding.label.isEmpty() ? binding.key : binding.label);
        m_bindings = binding.bindings;
        m_comboIndex = 0;
        refreshCombo();
        publish();
        return;
    }
    if (!binding.text.isEmpty()) {
        m_combo = false;
        startText(binding.text);
        return;
    }
    if (!binding.search.isEmpty()) {
        m_combo = false;
        m_panes[Subject] = Slot();
        m_panes[Subject].query = binding.search;
        m_panes[Subject].lastKey = m_clock();
        m_pane = Subject;
        refreshSubjects();
        publish();
        return;
    }
    Item item;
    QString verb = binding.action;
    if (!binding.command.isEmpty()) {
        item.kind = Item::Command;
        item.id = "combo:" + binding.command;
        item.title = binding.label;
        item.value = binding.command;
        verb = "run";
    } else if (!binding.url.isEmpty()) {
        item = m_catalogs->find("url:" + binding.url);
        verb = "open";
    } else {
        item = resolve(binding.item);
        if (!item.isValid()) {
            fail(tr("There is no item %1").arg(binding.item));
            return;
        }
    }
    const QList<Action> fitting = m_actions->available({item});
    Action chosen = verb.isEmpty() && !fitting.isEmpty() ? fitting.constFirst() : Action();
    for (const Action &fit : fitting)
        if (fit.id == verb)
            chosen = fit;
    if (!chosen.isValid()) {
        fail(tr("%1 can't be done with %2").arg(verb, item.title));
        return;
    }
    if (chosen.target != Action::None) {
        // The sentence needs one more part, so it is finished by hand.
        stage(item.id, chosen.id);
        return;
    }
    perform(chosen, {item}, Item(), false);
}

Item Launcher::resolve(const QString &id) const {
    if (id.startsWith("file:"))
        return Sources::path(Config::expand(id.mid(5)));
    if (id.startsWith('/') || id.startsWith('~'))
        return Sources::path(Config::expand(id));
    return m_catalogs->find(id);
}

QString Launcher::prepare(const QString &subject, const QString &action, const QString &target, Action *chosen,
                          QList<Item> *items, Item *aim) const {
    const Item item = resolve(subject);
    if (!item.isValid())
        return tr("There is no item %1").arg(subject);
    *items = {item};
    const QList<Action> fitting = m_actions->available(*items);
    if (fitting.isEmpty())
        return tr("Nothing can be done with %1").arg(item.title);
    *chosen = fitting.constFirst();
    if (!action.isEmpty()) {
        *chosen = Action();
        for (const Action &fit : fitting)
            if (fit.id == action)
                *chosen = fit;
        if (!chosen->isValid())
            return tr("%1 can't be done with %2").arg(action, item.title);
    }
    if (target.isEmpty())
        return {};
    if (chosen->target == Action::TextInput) {
        *aim = Item::text(target.startsWith("text:") ? target.mid(5) : target);
    } else if (chosen->target == Action::ItemTarget) {
        *aim = resolve(target);
        if (!aim->isValid())
            return tr("There is no item %1").arg(target);
        if (!chosen->accepts.contains(aim->kind))
            return tr("%1 can't take %2").arg(chosen->title, aim->title);
    } else {
        return tr("%1 takes no target").arg(chosen->title);
    }
    return {};
}

void Launcher::pick(const QList<Item> &items, const QString &prompt, Picked done) {
    // summon() starts over, which ends any pick still waiting.
    m_shown ? reset() : summon();
    m_shown = true;
    m_pickable = items;
    m_pickPrompt = prompt;
    m_picked = std::move(done);
    refreshSubjects();
    publish();
    emit shownChanged();
    emit textReset();
}

void Launcher::finishPick(bool picked, const QStringList &values) {
    const Picked done = std::move(m_picked);
    m_picked = nullptr;
    m_pickable.clear();
    m_pickPrompt.clear();
    if (done)
        done(picked, values);
}

void Launcher::open(const QString &mode, const QString &text) {
    if (!m_shown)
        summon();
    else
        reset();
    if (mode == "combo")
        setMode("combo");
    else
        startText(text);
}

bool Launcher::recall(int steps, int direction) {
    const QList<Learning::Sentence> sentences = m_learning->sentences();
    // One whose file has gone, or whose action no longer fits, is passed by.
    for (; steps >= 0 && steps < sentences.size(); steps += direction) {
        const Learning::Sentence &sentence = sentences[steps];
        QList<Item> items;
        for (const QString &id : sentence.subjects) {
            const Item item = resolve(id);
            if (!item.isValid())
                break;
            items << item;
        }
        if (items.size() != sentence.subjects.size())
            continue;
        const Item aim = sentence.target.isEmpty() ? Item() : resolve(sentence.target);
        if (!sentence.target.isEmpty() && !aim.isValid())
            continue;
        Action chosen;
        for (const Action &fit : m_actions->available(items))
            if (fit.id == sentence.action)
                chosen = fit;
        if (!chosen.isValid() || (aim.isValid() && !chosen.accepts.contains(aim.kind)))
            continue;

        hold(items);
        Slot &verbs = m_panes[Verb];
        for (int i = 0; i < verbs.rows.size(); ++i)
            if (verbs.rows[i].action.id == chosen.id)
                verbs.index = i;
        m_panes[Target] = Slot();
        refreshTarget();
        m_pane = chosen.target == Action::None ? Verb : Target;
        if (aim.isValid()) {
            Slot &slot = m_panes[Target];
            slot.rows = {row(aim)};
            slot.held = true;
            slot.index = 0;
        }
        m_recalled = steps;
        publish();
        emit textReset();
        return true;
    }
    return false;
}

QString Launcher::stage(const QString &subject, const QString &action, const QString &target) {
    Action chosen;
    QList<Item> items;
    Item aim;
    const QString error = prepare(subject, action, target, &chosen, &items, &aim);
    if (!error.isEmpty())
        return error;
    if (!m_shown)
        summon();
    hold(items);
    if (!action.isEmpty()) {
        Slot &verbs = m_panes[Verb];
        for (int i = 0; i < verbs.rows.size(); ++i)
            if (verbs.rows[i].action.id == chosen.id)
                verbs.index = i;
        m_panes[Target] = Slot();
        refreshTarget();
        m_pane = chosen.target == Action::None ? Verb : Target;
    }
    if (aim.isValid()) {
        Slot &slot = m_panes[Target];
        if (chosen.target == Action::TextInput) {
            slot.text = aim.value;
        } else {
            slot.rows = {row(aim)};
            slot.held = true;
            slot.index = 0;
        }
        m_pane = Target;
    }
    publish();
    emit textReset();
    return {};
}

QString Launcher::run(const QString &subject, const QString &action, const QString &target) {
    Action chosen;
    QList<Item> items;
    Item aim;
    const QString error = prepare(subject, action, target, &chosen, &items, &aim);
    if (!error.isEmpty())
        return error;
    if (chosen.target != Action::None && !aim.isValid())
        return tr("%1 needs a target").arg(chosen.title);
    perform(chosen, items, aim, false);
    return {};
}

QString Launcher::highlighted(const QString &title, const QVariantList &positions, const QString &color) const {
    QSet<int> marked;
    for (const QVariant &position : positions)
        marked << position.toInt();
    QString markup;
    for (int i = 0; i < title.size(); ++i) {
        const QString letter = QString(title[i]).toHtmlEscaped();
        markup += marked.contains(i) ? "<font color=\"" + color + "\"><b>" + letter + "</b></font>" : letter;
    }
    return markup;
}
