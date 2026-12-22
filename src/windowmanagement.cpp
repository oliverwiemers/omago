#include "windowmanagement.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace {

using WindowManagement::Dispatch;
using WindowManagement::Rect;

struct Text {
    Q_DECLARE_TR_FUNCTIONS(WindowManagement)
};

// The sizes a half cycles through when its command repeats on one window
// ("Cycle ½, ⅔, and ⅓").
const double cycle[] = {1.0 / 2, 2.0 / 3, 1.0 / 3};

// A shape is a part of the work area (left, top, width, height), or the name
// of a rule that depends on the window.
struct Row {
    const char *name;
    const char *title;
    const char *rule;
    double x, y, w, h;
    const char *keywords;
};

const Row table[] = {
    {"maximize", QT_TR_NOOP("Maximize"), nullptr, 0, 0, 1, 1, "full fill"},
    {"maximizeAlmost", QT_TR_NOOP("Almost Maximize"), "almost", 0, 0, 0, 0, ""},
    {"maximizeWidth", QT_TR_NOOP("Maximize Width"), "width", 0, 0, 0, 0, ""},
    {"maximizeHeight", QT_TR_NOOP("Maximize Height"), "height", 0, 0, 0, 0, ""},
    {"reasonableSize", QT_TR_NOOP("Reasonable Size"), "reasonable", 0, 0, 0, 0, ""},
    {"center", QT_TR_NOOP("Center"), "center", 0, 0, 0, 0, "middle"},
    {"centerHalf", QT_TR_NOOP("Center Half"), nullptr, 1.0 / 4, 0, 1.0 / 2, 1, ""},
    {"restore", QT_TR_NOOP("Restore"), "restore", 0, 0, 0, 0, "undo tile"},

    {"leftHalf", QT_TR_NOOP("Left Half"), "half-left", 0, 0, 0, 0, ""},
    {"rightHalf", QT_TR_NOOP("Right Half"), "half-right", 0, 0, 0, 0, ""},
    {"topHalf", QT_TR_NOOP("Top Half"), "half-top", 0, 0, 0, 0, ""},
    {"bottomHalf", QT_TR_NOOP("Bottom Half"), "half-bottom", 0, 0, 0, 0, ""},

    {"firstThird", QT_TR_NOOP("First Third"), nullptr, 0, 0, 1.0 / 3, 1, "left"},
    {"centerThird", QT_TR_NOOP("Center Third"), nullptr, 1.0 / 3, 0, 1.0 / 3, 1, ""},
    {"lastThird", QT_TR_NOOP("Last Third"), nullptr, 2.0 / 3, 0, 1.0 / 3, 1, "right"},
    {"firstTwoThird", QT_TR_NOOP("First Two Thirds"), nullptr, 0, 0, 2.0 / 3, 1, "left"},
    {"centerTwoThird", QT_TR_NOOP("Center Two Thirds"), nullptr, 1.0 / 6, 0, 2.0 / 3, 1, ""},
    {"lastTwoThird", QT_TR_NOOP("Last Two Thirds"), nullptr, 1.0 / 3, 0, 2.0 / 3, 1, "right"},
    {"topThird", QT_TR_NOOP("Top Third"), nullptr, 0, 0, 1, 1.0 / 3, ""},
    {"middleThird", QT_TR_NOOP("Middle Third"), nullptr, 0, 1.0 / 3, 1, 1.0 / 3, ""},
    {"bottomThird", QT_TR_NOOP("Bottom Third"), nullptr, 0, 2.0 / 3, 1, 1.0 / 3, ""},
    {"topTwoThird", QT_TR_NOOP("Top Two Thirds"), nullptr, 0, 0, 1, 2.0 / 3, ""},
    {"bottomTwoThird", QT_TR_NOOP("Bottom Two Thirds"), nullptr, 0, 1.0 / 3, 1, 2.0 / 3, ""},
    {"topCenterTwoThird", QT_TR_NOOP("Top Center Two Thirds"), nullptr, 1.0 / 6, 0, 2.0 / 3, 1.0 / 2, ""},
    {"bottomCenterTwoThird", QT_TR_NOOP("Bottom Center Two Thirds"), nullptr, 1.0 / 6, 1.0 / 2, 2.0 / 3, 1.0 / 2, ""},

    {"firstFourth", QT_TR_NOOP("First Fourth"), nullptr, 0, 0, 1.0 / 4, 1, "left"},
    {"secondFourth", QT_TR_NOOP("Second Fourth"), nullptr, 1.0 / 4, 0, 1.0 / 4, 1, ""},
    {"thirdFourth", QT_TR_NOOP("Third Fourth"), nullptr, 1.0 / 2, 0, 1.0 / 4, 1, ""},
    {"lastFourth", QT_TR_NOOP("Last Fourth"), nullptr, 3.0 / 4, 0, 1.0 / 4, 1, "right"},
    {"firstThreeFourth", QT_TR_NOOP("First Three Fourths"), nullptr, 0, 0, 3.0 / 4, 1, "left"},
    {"centerThreeFourth", QT_TR_NOOP("Center Three Fourths"), nullptr, 1.0 / 8, 0, 3.0 / 4, 1, ""},
    {"lastThreeFourth", QT_TR_NOOP("Last Three Fourths"), nullptr, 1.0 / 4, 0, 3.0 / 4, 1, "right"},
    // The "Top … Fourth" commands are rows, as Top, Middle and Bottom Third are.
    {"topFirstFourth", QT_TR_NOOP("Top First Fourth"), nullptr, 0, 0, 1, 1.0 / 4, ""},
    {"topSecondFourth", QT_TR_NOOP("Top Second Fourth"), nullptr, 0, 1.0 / 4, 1, 1.0 / 4, ""},
    {"topThirdFourth", QT_TR_NOOP("Top Third Fourth"), nullptr, 0, 1.0 / 2, 1, 1.0 / 4, ""},
    {"topLastFourth", QT_TR_NOOP("Top Last Fourth"), nullptr, 0, 3.0 / 4, 1, 1.0 / 4, ""},
    {"topThreeFourth", QT_TR_NOOP("Top Three Fourths"), nullptr, 0, 0, 1, 3.0 / 4, ""},
    {"bottomThreeFourth", QT_TR_NOOP("Bottom Three Fourths"), nullptr, 0, 1.0 / 4, 1, 3.0 / 4, ""},

    {"topLeftQuarter", QT_TR_NOOP("Top Left Quarter"), nullptr, 0, 0, 1.0 / 2, 1.0 / 2, ""},
    {"topRightQuarter", QT_TR_NOOP("Top Right Quarter"), nullptr, 1.0 / 2, 0, 1.0 / 2, 1.0 / 2, ""},
    {"bottomLeftQuarter", QT_TR_NOOP("Bottom Left Quarter"), nullptr, 0, 1.0 / 2, 1.0 / 2, 1.0 / 2, ""},
    {"bottomRightQuarter", QT_TR_NOOP("Bottom Right Quarter"), nullptr, 1.0 / 2, 1.0 / 2, 1.0 / 2, 1.0 / 2, ""},

    {"topLeftSixth", QT_TR_NOOP("Top Left Sixth"), nullptr, 0, 0, 1.0 / 3, 1.0 / 2, ""},
    {"topCenterSixth", QT_TR_NOOP("Top Center Sixth"), nullptr, 1.0 / 3, 0, 1.0 / 3, 1.0 / 2, ""},
    {"topRightSixth", QT_TR_NOOP("Top Right Sixth"), nullptr, 2.0 / 3, 0, 1.0 / 3, 1.0 / 2, ""},
    {"bottomLeftSixth", QT_TR_NOOP("Bottom Left Sixth"), nullptr, 0, 1.0 / 2, 1.0 / 3, 1.0 / 2, ""},
    {"bottomCenterSixth", QT_TR_NOOP("Bottom Center Sixth"), nullptr, 1.0 / 3, 1.0 / 2, 1.0 / 3, 1.0 / 2, ""},
    {"bottomRightSixth", QT_TR_NOOP("Bottom Right Sixth"), nullptr, 2.0 / 3, 1.0 / 2, 1.0 / 3, 1.0 / 2, ""},

    // Move keeps the size and centres the other axis.
    {"moveLeft", QT_TR_NOOP("Move Left"), "move-left", 0, 0, 0, 0, ""},
    {"moveRight", QT_TR_NOOP("Move Right"), "move-right", 0, 0, 0, 0, ""},
    {"moveTop", QT_TR_NOOP("Move Top"), "move-top", 0, 0, 0, 0, "up"},
    {"moveBottom", QT_TR_NOOP("Move Bottom"), "move-bottom", 0, 0, 0, 0, "down"},

    // Omago's own, without a shape.
    {"nextMonitor", QT_TR_NOOP("Next Monitor"), "monitor", 0, 0, 0, 0, "display screen"},
    {"previousMonitor", QT_TR_NOOP("Previous Monitor"), "monitor", 0, 0, 0, 0, "display screen"},
    {"minimize", QT_TR_NOOP("Minimize"), "minimize", 0, 0, 0, 0, "hide dock"},
    {"toggleFullscreen", QT_TR_NOOP("Toggle Fullscreen"), "fullscreen", 0, 0, 0, 0, "fullscreen"},
    {"alwaysOnTop", QT_TR_NOOP("Always on Top"), "pin", 0, 0, 0, 0, "pin float sticky"},
};

constexpr int Workspaces = 10;

const Row *row(const QString &name) {
    for (const Row &candidate : table)
        if (name == QLatin1String(candidate.name))
            return &candidate;
    return nullptr;
}

bool rule(const Row *row, const char *name) { return row && row->rule && qstrcmp(row->rule, name) == 0; }

// As JavaScript rounds, half up, so the arithmetic matches omacast's on
// either side of zero (a monitor left of the first one sits at negative x).
int rounded(double value) { return int(std::floor(value + 0.5)); }

Rect centered(const Rect &area, double width, double height) {
    const int w = std::min(rounded(width), area.w);
    const int h = std::min(rounded(height), area.h);
    return {area.x + rounded((area.w - w) / 2.0), area.y + rounded((area.h - h) / 2.0), w, h};
}

// Where a command puts a window, given its frame and, for the halves, how
// many times in a row the command has been given.
std::optional<Rect> target(const Row &shape, const Rect &area, const Rect &win, int step, double windowGap) {
    if (!shape.rule)
        return WindowManagement::fractionRect(area, shape.x, shape.y, shape.w, shape.h, windowGap);
    const QLatin1String name(shape.rule);
    const double size = cycle[step % 3];
    const int w = std::min(win.w, area.w), h = std::min(win.h, area.h);
    const int midX = area.x + rounded((area.w - w) / 2.0), midY = area.y + rounded((area.h - h) / 2.0);
    if (name == QLatin1String("half-left"))
        return WindowManagement::fractionRect(area, 0, 0, size, 1, windowGap);
    if (name == QLatin1String("half-right"))
        return WindowManagement::fractionRect(area, 1 - size, 0, size, 1, windowGap);
    if (name == QLatin1String("half-top"))
        return WindowManagement::fractionRect(area, 0, 0, 1, size, windowGap);
    if (name == QLatin1String("half-bottom"))
        return WindowManagement::fractionRect(area, 0, 1 - size, 1, size, windowGap);
    if (name == QLatin1String("almost"))
        return centered(area, area.w * 0.9, area.h * 0.9);
    if (name == QLatin1String("reasonable"))
        return centered(area, std::min(area.w * 0.6, 1024.0), std::min(area.h * 0.6, 900.0));
    if (name == QLatin1String("center"))
        return centered(area, win.w, win.h);
    if (name == QLatin1String("width"))
        return Rect{area.x, win.y, area.w, win.h};
    if (name == QLatin1String("height"))
        return Rect{win.x, area.y, win.w, area.h};
    if (name == QLatin1String("move-left"))
        return Rect{area.x, midY, w, h};
    if (name == QLatin1String("move-right"))
        return Rect{area.x + area.w - w, midY, w, h};
    if (name == QLatin1String("move-top"))
        return Rect{midX, area.y, w, h};
    if (name == QLatin1String("move-bottom"))
        return Rect{midX, area.y + area.h - h, w, h};
    return std::nullopt;
}

// Hyprland's `fullscreen` field: 1 is maximized, 2 is fullscreen.
QString fullscreenMode(int mode) { return mode == 1 ? QStringLiteral("maximized") : QStringLiteral("fullscreen"); }

// The dispatches carry only numbers, names Omarchy or Hyprland made, and the
// window's address, which has been checked to be one.
struct Steps {
    QString address;
    QList<Dispatch> list;

    QString window() const { return QStringLiteral("window = \"address:%1\"").arg(address); }
    QString target() const { return "address:" + address; }

    // The mode is named: "unset" alone leaves a maximized window maximized.
    void unfullscreen(int mode) {
        list << Dispatch{QStringLiteral("hl.dsp.window.fullscreen({ mode = \"%1\", action = \"unset\", %2 })").arg(fullscreenMode(mode), window()),
                         "fullscreenstate", "0 0"};
    }
    void fullscreen(int mode) {
        list << Dispatch{QStringLiteral("hl.dsp.window.fullscreen({ mode = \"%1\", action = \"set\", %2 })").arg(fullscreenMode(mode), window()),
                         "fullscreenstate", mode == 1 ? "1 1" : "2 2"};
    }
    // Set, never toggled: what `floating` said is stale once fullscreen ends,
    // where a floating workspace floats the window by itself.
    void floating(bool on) {
        list << Dispatch{QStringLiteral("hl.dsp.window.float({ action = \"%1\", %2 })").arg(on ? "on" : "off", window()),
                         on ? "setfloating" : "settiled", target()};
    }
    void resize(int w, int h) {
        list << Dispatch{QStringLiteral("hl.dsp.window.resize({ x = %1, y = %2, %3 })").arg(w).arg(h).arg(window()),
                         "resizewindowpixel", QStringLiteral("exact %1 %2,%3").arg(w).arg(h).arg(target())};
    }
    void move(int x, int y) {
        list << Dispatch{QStringLiteral("hl.dsp.window.move({ x = %1, y = %2, %3 })").arg(x).arg(y).arg(window()),
                         "movewindowpixel", QStringLiteral("exact %1 %2,%3").arg(x).arg(y).arg(target())};
    }
    // Resize, then move. Hyprland resizes about the window's centre and
    // rounds the size up when that puts a corner on a half pixel, which an
    // odd change in size does; a second resize from the placed corner lands
    // exactly. `from` is the window's size now, unknown when it leaves
    // fullscreen or tiling.
    void place(const Rect &rect, const std::optional<Rect> &from) {
        const int passes = from && (rect.w - from->w) % 2 == 0 && (rect.h - from->h) % 2 == 0 ? 1 : 2;
        for (int pass = 0; pass < passes; ++pass) {
            resize(rect.w, rect.h);
            move(rect.x, rect.y);
        }
    }
};

bool pair(const QJsonValue &value) {
    const QJsonArray array = value.toArray();
    return array.size() == 2 && array.at(0).isDouble() && array.at(1).isDouble() && std::isfinite(array.at(0).toDouble())
           && std::isfinite(array.at(1).toDouble());
}

WindowManagement::Plan failed(const QString &error) {
    WindowManagement::Plan plan;
    plan.error = error;
    return plan;
}

// The outer frame: the bar and the border are drawn outside the bounds
// Hyprland reports, and placement keeps them inside the target rather than
// on a neighbour or the next monitor.
Rect outerFrame(const Rect &bounds, int bar, int border) {
    return {bounds.x - border, bounds.y - bar - border, bounds.w + 2 * border, bounds.h + bar + 2 * border};
}

Rect innerBounds(const Rect &frame, int bar, int border) {
    return {frame.x + border, frame.y + bar + border, frame.w - 2 * border, frame.h - bar - 2 * border};
}

} // namespace

const QList<WindowManagement::Command> &WindowManagement::commands() {
    static const QList<Command> list = [] {
        QList<Command> out;
        for (const Row &row : table) {
            const QString title = QString::fromLatin1(row.title);
            out << Command{row.name, title, QString::fromLatin1(row.keywords).split(' ', Qt::SkipEmptyParts), shortcutName(title)};
        }
        for (int slot = 1; slot <= Workspaces; ++slot) {
            const QString title = QStringLiteral("Move to Workspace %1").arg(slot);
            out << Command{workspace(slot), title, {"workspace", "move"}, shortcutName(title)};
        }
        return out;
    }();
    return list;
}

std::optional<WindowManagement::Command> WindowManagement::command(const QString &name) {
    for (const Command &candidate : commands())
        if (candidate.name == name)
            return candidate;
    return std::nullopt;
}

QString WindowManagement::title(const QString &name) {
    if (const Row *found = row(name))
        return QCoreApplication::translate("WindowManagement", found->title);
    if (const int slot = workspaceSlot(name))
        return Text::tr("Move to Workspace %1").arg(slot);
    return name;
}

QString WindowManagement::shortcutName(const QString &title) {
    static const QRegularExpression other("[^a-z0-9]+");
    return "window-" + title.toLower().replace(other, "-");
}

QString WindowManagement::workspace(int slot) { return QStringLiteral("workspace%1").arg(slot); }

int WindowManagement::workspaceSlot(const QString &name) {
    static const QRegularExpression pattern("^workspace([1-9]|10)$");
    const QRegularExpressionMatch match = pattern.match(name);
    return match.hasMatch() ? match.captured(1).toInt() : 0;
}

Rect WindowManagement::monitorRect(const QJsonObject &monitor) {
    const double scale = monitor.value("scale").toDouble(1) > 0 ? monitor.value("scale").toDouble(1) : 1;
    double width = monitor.value("width").toDouble() / scale;
    double height = monitor.value("height").toDouble() / scale;
    if (monitor.value("transform").toInt() % 2 == 1)
        std::swap(width, height);
    return {rounded(monitor.value("x").toDouble()), rounded(monitor.value("y").toDouble()), rounded(width), rounded(height)};
}

WindowManagement::Spot WindowManagement::spotAt(const QJsonArray &clients, const QJsonArray &monitors, double x, double y) {
    auto inside = [x, y](double left, double top, double width, double height) {
        return x >= left && x < left + width && y >= top && y < top + height;
    };
    Spot spot;
    QJsonObject monitor;
    for (const QJsonValue &value : monitors) {
        const Rect rect = monitorRect(value.toObject());
        if (inside(rect.x, rect.y, rect.w, rect.h)) {
            monitor = value.toObject();
            break;
        }
    }
    if (monitor.isEmpty())
        return spot;
    spot.monitor = monitor.value("name").toString();
    const int id = monitor.value("id").toInt();
    const int active = monitor.value("activeWorkspace").toObject().value("id").toInt();
    // Hyprland says id 0 when no special workspace is shown.
    const int special = monitor.value("specialWorkspace").toObject().value("id").toInt();

    int best = -1;
    for (const QJsonValue &value : clients) {
        const QJsonObject client = value.toObject();
        if (!client.value("mapped").toBool(true) || client.value("hidden").toBool() || client.value("monitor").toInt() != id)
            continue;
        const int workspace = client.value("workspace").toObject().value("id").toInt();
        const bool pinned = client.value("pinned").toBool();
        const bool onSpecial = special != 0 && workspace == special;
        if (!onSpecial && workspace != active && !pinned)
            continue;
        const QJsonArray at = client.value("at").toArray(), size = client.value("size").toArray();
        if (!inside(at.at(0).toDouble(), at.at(1).toDouble(), size.at(0).toDouble(), size.at(1).toDouble()))
            continue;
        const int layer = onSpecial                                       ? 3
                          : client.value("fullscreen").toInt() > 0        ? 2
                          : client.value("floating").toBool() || pinned ? 1
                                                                          : 0;
        // Later ones are above earlier ones in the same layer.
        if (layer >= best) {
            best = layer;
            spot.address = client.value("address").toString();
        }
    }
    return spot;
}

Rect WindowManagement::workArea(const QJsonObject &monitor, int screenGap) {
    const double scale = monitor.value("scale").toDouble(1) > 0 ? monitor.value("scale").toDouble(1) : 1;
    double width = monitor.value("width").toDouble() / scale;
    double height = monitor.value("height").toDouble() / scale;
    if (monitor.value("transform").toInt() % 2 == 1)
        std::swap(width, height);
    const QJsonArray reserved = monitor.value("reserved").toArray();
    const double left = reserved.at(0).toDouble(), top = reserved.at(1).toDouble();
    const double right = reserved.at(2).toDouble(), bottom = reserved.at(3).toDouble();
    return {rounded(monitor.value("x").toDouble() + left + screenGap), rounded(monitor.value("y").toDouble() + top + screenGap),
            rounded(width - left - right - 2 * screenGap), rounded(height - top - bottom - 2 * screenGap)};
}

Rect WindowManagement::fractionRect(const Rect &area, double fx, double fy, double fw, double fh, double windowGap) {
    const double half = windowGap / 2;
    auto inner = [](double fraction) { return fraction > 0.0001 && fraction < 0.9999; };
    const int x0 = rounded(area.x + fx * area.w + (inner(fx) ? half : 0));
    const int x1 = rounded(area.x + (fx + fw) * area.w - (inner(fx + fw) ? half : 0));
    const int y0 = rounded(area.y + fy * area.h + (inner(fy) ? half : 0));
    const int y1 = rounded(area.y + (fy + fh) * area.h - (inner(fy + fh) ? half : 0));
    return {x0, y0, x1 - x0, y1 - y0};
}

bool WindowManagement::sameRect(const Rect &a, const Rect &b) {
    return std::abs(a.x - b.x) <= 2 && std::abs(a.y - b.y) <= 2 && std::abs(a.w - b.w) <= 2 && std::abs(a.h - b.h) <= 2;
}

QHash<QString, int> WindowManagement::blocks(const QByteArray &state) {
    QHash<QString, int> out;
    for (const QByteArray &line : state.split('\n')) {
        const QList<QByteArray> fields = line.split('\t');
        bool number = false;
        const int block = fields.value(0).toInt(&number);
        // An unplugged monitor keeps its block with no connector.
        if (fields.size() >= 3 && number && block >= 0 && !fields[1].isEmpty())
            out[QString::fromUtf8(fields[1])] = block;
    }
    return out;
}

int WindowManagement::optionNumber(const QJsonObject &option) {
    if (option.contains("int"))
        return option.value("int").toInt();
    if (option.contains("bool"))
        return option.value("bool").toBool() ? 1 : 0;
    return 0;
}

int WindowManagement::titlebar(const QJsonObject &enabled, const QJsonObject &height, const QJsonObject &tag, const QJsonArray &tags) {
    if (!optionNumber(enabled))
        return 0;
    const QString wanted = tag.value("str").toString();
    bool tagged = wanted.isEmpty();
    static const QRegularExpression dynamic("\\*$");
    for (const QJsonValue &value : tags)
        if (value.toString().remove(dynamic) == wanted)
            tagged = true;
    return tagged ? std::max(0, optionNumber(height)) : 0;
}

WindowManagement::Plan WindowManagement::plan(const QString &name, const QJsonObject &window, const QJsonArray &monitors,
                                              const std::optional<Memory> &memory, const Options &options) {
    const Row *command = row(name);
    const int slot = workspaceSlot(name);
    if (!command && !slot)
        return failed(Text::tr("Unknown window command %1").arg(name));
    static const QRegularExpression addressPattern("^0x[0-9a-fA-F]+$");
    const QString address = window.value("address").toString();
    if (!addressPattern.match(address).hasMatch() || !pair(window.value("at")) || !pair(window.value("size")))
        return failed(Text::tr("No focused window"));

    Plan result;
    result.address = address;
    const QJsonArray at = window.value("at").toArray(), size = window.value("size").toArray();
    const Rect current{at.at(0).toInt(), at.at(1).toInt(), size.at(0).toInt(), size.at(1).toInt()};
    const bool floating = window.value("floating").toBool();
    const int mode = window.value("fullscreen").toInt();
    const bool fullscreen = mode > 0;
    const std::optional<Rect> known = floating && !fullscreen ? std::optional<Rect>(current) : std::nullopt;
    Steps steps{address, {}};
    result.rect = current;

    if (rule(command, "restore")) {
        if (!memory)
            return failed(Text::tr("Nothing to restore"));
        const bool stays = memory->fullscreen && memory->fullscreen == mode;
        if (fullscreen && !stays)
            steps.unfullscreen(mode);
        if (!stays && (fullscreen || floating != memory->floating))
            steps.floating(memory->floating);
        if (memory->fullscreen) {
            if (!stays)
                steps.fullscreen(memory->fullscreen);
        } else if (memory->floating) {
            steps.place(memory->restore, known);
        }
        result.rect = memory->restore;
        result.dispatches = steps.list;
        return result; // and forgets the window
    }

    // These change a state rather than a place, and leave the memory as it
    // is, so Restore still knows where the window was.
    if (rule(command, "fullscreen")) {
        if (mode == 2)
            steps.unfullscreen(mode);
        else
            steps.fullscreen(2);
        result.dispatches = steps.list;
        result.memory = memory;
        return result;
    }
    if (rule(command, "pin")) {
        // Pinned floats above every workspace; a tiled window floats first,
        // since Hyprland pins only floating ones. Pinning again lets go.
        const QString pin = QStringLiteral("hl.dsp.window.pin({ %1 })").arg(steps.window());
        if (!window.value("pinned").toBool()) {
            if (fullscreen)
                steps.unfullscreen(mode);
            if (fullscreen || !floating)
                steps.floating(true);
            steps.list << Dispatch{pin, "pin", steps.target()};
            steps.list << Dispatch{QStringLiteral("hl.dsp.window.alter_zorder({ mode = \"top\", %1 })").arg(steps.window()),
                                   "alterzorder", "top," + steps.target()};
        } else {
            steps.list << Dispatch{pin, "pin", steps.target()};
        }
        result.dispatches = steps.list;
        result.memory = memory;
        return result;
    }
    if (rule(command, "minimize")) {
        // As Omarchy's omarchy-hyprland-window-minimize does it, so its dock
        // can bring the window back where it came from: a tag says which
        // workspace that was, and the window waits on special:minimized.
        // Switch Windows brings it back too, dock or not.
        const int from = window.value("workspace").toObject().value("id").toInt();
        if (from <= 0)
            return failed(Text::tr("Only a window on a workspace can be minimized"));
        const QString wanted = QStringLiteral("omarchy-minimized-from-%1").arg(from);
        static const QRegularExpression stale("^omarchy-minimized-from-[0-9]+$");
        for (const QJsonValue &value : window.value("tags").toArray()) {
            const QString tag = value.toString();
            if (stale.match(tag).hasMatch() && tag != wanted)
                steps.list << Dispatch{QStringLiteral("hl.dsp.window.tag({ tag = \"-%1\", %2 })").arg(tag, steps.window()), "tagwindow",
                                       "-" + tag + " " + steps.target()};
        }
        steps.list << Dispatch{QStringLiteral("hl.dsp.window.tag({ tag = \"+%1\", %2 })").arg(wanted, steps.window()), "tagwindow",
                               "+" + wanted + " " + steps.target()};
        steps.list << Dispatch{QStringLiteral("hl.dsp.window.move({ workspace = \"special:minimized\", follow = false, %1 })").arg(steps.window()),
                               "movetoworkspacesilent", "special:minimized," + steps.target()};
        // Focus would stay with the minimized window otherwise, and the next
        // window opened would join it there.
        steps.list << Dispatch{QStringLiteral("hl.dsp.focus({ workspace = \"%1\" })").arg(from), "workspace", QString::number(from)};
        result.dispatches = steps.list;
        result.memory = memory;
        return result;
    }

    QJsonObject monitor;
    for (const QJsonValue &value : monitors)
        if (value.toObject().value("id").toInt(-1) == window.value("monitor").toInt(-2))
            monitor = value.toObject();
    for (const QJsonValue &value : monitors)
        if (monitor.isEmpty() && value.toObject().value("focused").toBool())
            monitor = value.toObject();
    if (monitor.isEmpty())
        return failed(Text::tr("No monitor for the focused window"));
    const Rect area = workArea(monitor, options.screenGap);
    const QString noRoom = Text::tr("No room on the monitor");
    const int bar = std::max(0, options.titlebar), border = std::max(0, options.border);

    // Another workspace of the same monitor, as Omarchy numbers them. The
    // window keeps its place there, and Restore still knows where it was.
    if (slot) {
        const int id = options.blocks.value(monitor.value("name").toString(), 0) * Workspaces + slot;
        steps.list << Dispatch{QStringLiteral("hl.dsp.window.move({ workspace = \"%1\", %2 })").arg(id).arg(steps.window()),
                               "movetoworkspace", QStringLiteral("%1,%2").arg(id).arg(steps.target())};
        result.dispatches = steps.list;
        result.memory = memory;
        return result;
    }

    // The next monitor from left to right, or the one before, round in a
    // ring. A floating window keeps its place and size in proportion; a tiled
    // one is tiled there. Restore forgets it: its old place is elsewhere.
    if (rule(command, "monitor")) {
        const int direction = name == "nextMonitor" ? 1 : -1;
        QList<QJsonObject> ring;
        for (const QJsonValue &value : monitors)
            ring << value.toObject();
        if (ring.size() < 2)
            return failed(Text::tr("There is no other monitor"));
        std::stable_sort(ring.begin(), ring.end(), [](const QJsonObject &a, const QJsonObject &b) {
            return a.value("x").toInt() != b.value("x").toInt() ? a.value("x").toInt() < b.value("x").toInt()
                                                                : a.value("y").toInt() < b.value("y").toInt();
        });
        int here = 0;
        for (int i = 0; i < ring.size(); ++i)
            if (ring[i].value("id").toInt(-1) == monitor.value("id").toInt(-2))
                here = i;
        const QJsonObject next = ring[(here + direction + ring.size()) % ring.size()];
        static const QRegularExpression namePattern("^[A-Za-z0-9._-]+$");
        const QString monitorName = next.value("name").toString();
        if (!namePattern.match(monitorName).hasMatch())
            return failed(Text::tr("No monitor for the focused window"));
        const int workspaceId = next.value("activeWorkspace").toObject().value("id").toInt();
        steps.list << Dispatch{QStringLiteral("hl.dsp.window.move({ monitor = \"%1\", %2 })").arg(monitorName, steps.window()),
                               "movetoworkspace", QStringLiteral("%1,%2").arg(workspaceId).arg(steps.target())};
        const Rect there = workArea(next, options.screenGap);
        if (floating && !fullscreen && area.w > 0 && area.h > 0 && there.w > 0 && there.h > 0) {
            const Rect outer = outerFrame(current, bar, border);
            auto scaled = [](int value, int from, int to) { return rounded(double(value) * to / from); };
            Rect frame{there.x + scaled(outer.x - area.x, area.w, there.w), there.y + scaled(outer.y - area.y, area.h, there.h),
                       scaled(outer.w, area.w, there.w), scaled(outer.h, area.h, there.h)};
            frame.w = std::min(frame.w, there.w);
            frame.h = std::min(frame.h, there.h);
            frame.x = std::clamp(frame.x, there.x, there.x + there.w - frame.w);
            frame.y = std::clamp(frame.y, there.y, there.y + there.h - frame.h);
            const Rect rect = innerBounds(frame, bar, border);
            if (rect.w > 0 && rect.h > 0) {
                steps.place(rect, std::nullopt);
                result.rect = rect;
            }
        }
        result.dispatches = steps.list;
        return result;
    }

    if (area.w <= 0 || area.h <= 0)
        return failed(noRoom);
    // Untouched since Omago last placed it: the same command again cycles,
    // and Restore still goes back to where it was before the first.
    const bool untouched = memory && floating && !fullscreen && sameRect(current, memory->applied);
    const int step = untouched && memory->command == name ? memory->step + 1 : 0;
    const std::optional<Rect> frame = target(*command, area, outerFrame(current, bar, border), step, options.windowGap);
    if (!frame)
        return failed(noRoom);
    const Rect rect = innerBounds(*frame, bar, border);
    if (rect.w <= 0 || rect.h <= 0)
        return failed(noRoom);

    if (fullscreen)
        steps.unfullscreen(mode);
    if (fullscreen || !floating)
        steps.floating(true);
    steps.place(rect, known);

    Memory remembered;
    if (untouched) {
        remembered = *memory;
    } else {
        remembered.restore = current;
        remembered.floating = floating;
        // A fullscreen window's bounds are the screen's, so Restore returns
        // it to fullscreen rather than to a floating window that size.
        remembered.fullscreen = mode;
    }
    remembered.applied = rect;
    remembered.command = name;
    remembered.step = step;
    result.rect = rect;
    result.dispatches = steps.list;
    result.memory = remembered;
    return result;
}
