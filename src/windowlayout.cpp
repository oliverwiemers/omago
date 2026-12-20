#include "windowlayout.h"

#include <QObject>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace {

using WindowLayout::Dispatch;
using WindowLayout::Rect;

// The sizes a half cycles through when its command repeats on one window.
const double cycle[] = {1.0 / 2, 2.0 / 3, 1.0 / 3};

// A shape is a part of the work area (left, top, width, height), or a rule
// that depends on the window's own size.
struct Shape {
    const char *name;
    double x, y, w, h;
    const char *rule;
};

const Shape shapes[] = {
    {"maximize", 0, 0, 1, 1, nullptr},
    {"maximizeAlmost", 0, 0, 0, 0, "almost"},
    {"maximizeWidth", 0, 0, 0, 0, "width"},
    {"maximizeHeight", 0, 0, 0, 0, "height"},
    {"reasonableSize", 0, 0, 0, 0, "reasonable"},
    {"center", 0, 0, 0, 0, "center"},
    {"centerHalf", 1.0 / 4, 0, 1.0 / 2, 1, nullptr},
    {"restore", 0, 0, 0, 0, "restore"},
    {"leftHalf", 0, 0, 0, 0, "half-left"},
    {"rightHalf", 0, 0, 0, 0, "half-right"},
    {"topHalf", 0, 0, 0, 0, "half-top"},
    {"bottomHalf", 0, 0, 0, 0, "half-bottom"},
    {"firstThird", 0, 0, 1.0 / 3, 1, nullptr},
    {"centerThird", 1.0 / 3, 0, 1.0 / 3, 1, nullptr},
    {"lastThird", 2.0 / 3, 0, 1.0 / 3, 1, nullptr},
    {"firstTwoThirds", 0, 0, 2.0 / 3, 1, nullptr},
    {"centerTwoThirds", 1.0 / 6, 0, 2.0 / 3, 1, nullptr},
    {"lastTwoThirds", 1.0 / 3, 0, 2.0 / 3, 1, nullptr},
    {"firstFourth", 0, 0, 1.0 / 4, 1, nullptr},
    {"secondFourth", 1.0 / 4, 0, 1.0 / 4, 1, nullptr},
    {"thirdFourth", 1.0 / 2, 0, 1.0 / 4, 1, nullptr},
    {"lastFourth", 3.0 / 4, 0, 1.0 / 4, 1, nullptr},
    {"firstThreeFourths", 0, 0, 3.0 / 4, 1, nullptr},
    {"lastThreeFourths", 1.0 / 4, 0, 3.0 / 4, 1, nullptr},
    {"topLeftQuarter", 0, 0, 1.0 / 2, 1.0 / 2, nullptr},
    {"topRightQuarter", 1.0 / 2, 0, 1.0 / 2, 1.0 / 2, nullptr},
    {"bottomLeftQuarter", 0, 1.0 / 2, 1.0 / 2, 1.0 / 2, nullptr},
    {"bottomRightQuarter", 1.0 / 2, 1.0 / 2, 1.0 / 2, 1.0 / 2, nullptr},
    {"moveLeft", 0, 0, 0, 0, "move-left"},
    {"moveRight", 0, 0, 0, 0, "move-right"},
    {"moveTop", 0, 0, 0, 0, "move-top"},
    {"moveBottom", 0, 0, 0, 0, "move-bottom"},
};

const Shape *shape(const QString &name) {
    for (const Shape &candidate : shapes)
        if (name == QLatin1String(candidate.name))
            return &candidate;
    return nullptr;
}

// As JavaScript rounds, half up, so the arithmetic matches oma-cast's on
// either side of zero (monitors left of the first one sit at negative x).
int rounded(double value) { return int(std::floor(value + 0.5)); }

struct Area {
    int x, y, w, h;
};

// A monitor's usable rectangle in layout coordinates: its logical size (the
// mode's over the scale, turned for a rotated output), less what bars reserve
// and the screen's gaps.
Area workArea(const QJsonObject &monitor, const WindowLayout::Options &options) {
    const double scale = monitor.value("scale").toDouble(1) > 0 ? monitor.value("scale").toDouble(1) : 1;
    double width = monitor.value("width").toDouble() / scale;
    double height = monitor.value("height").toDouble() / scale;
    if (monitor.value("transform").toInt() % 2 == 1)
        std::swap(width, height);
    const QJsonArray reserved = monitor.value("reserved").toArray();
    const double left = reserved.at(0).toDouble(), top = reserved.at(1).toDouble();
    const double right = reserved.at(2).toDouble(), bottom = reserved.at(3).toDouble();
    return {rounded(monitor.value("x").toDouble() + left + options.left), rounded(monitor.value("y").toDouble() + top + options.top),
            rounded(width - left - right - options.left - options.right), rounded(height - top - bottom - options.top - options.bottom)};
}

// Edges are rounded rather than sizes, so neighbours (two halves, three
// thirds) meet exactly. An edge inside the work area gives up half the gap
// between windows.
Rect fractionRect(const Area &area, double fx, double fy, double fw, double fh, int windowGap) {
    const double half = windowGap / 2.0;
    auto inner = [](double fraction) { return fraction > 0.0001 && fraction < 0.9999; };
    const int x0 = rounded(area.x + fx * area.w + (inner(fx) ? half : 0));
    const int x1 = rounded(area.x + (fx + fw) * area.w - (inner(fx + fw) ? half : 0));
    const int y0 = rounded(area.y + fy * area.h + (inner(fy) ? half : 0));
    const int y1 = rounded(area.y + (fy + fh) * area.h - (inner(fy + fh) ? half : 0));
    return {x0, y0, x1 - x0, y1 - y0};
}

Rect centered(const Area &area, double width, double height) {
    const int w = std::min(rounded(width), area.w);
    const int h = std::min(rounded(height), area.h);
    return {area.x + rounded((area.w - w) / 2.0), area.y + rounded((area.h - h) / 2.0), w, h};
}

// Where a command puts a window, given its frame (`win`) and, for the
// halves, how many times in a row the command has been given.
std::optional<Rect> target(const Shape &shape, const Area &area, const Rect &win, int step, int windowGap) {
    if (!shape.rule)
        return fractionRect(area, shape.x, shape.y, shape.w, shape.h, windowGap);
    const QString rule = shape.rule;
    const double size = cycle[step % 3];
    const int w = std::min(win.w, area.w), h = std::min(win.h, area.h);
    const int midX = area.x + rounded((area.w - w) / 2.0), midY = area.y + rounded((area.h - h) / 2.0);
    if (rule == "half-left")
        return fractionRect(area, 0, 0, size, 1, windowGap);
    if (rule == "half-right")
        return fractionRect(area, 1 - size, 0, size, 1, windowGap);
    if (rule == "half-top")
        return fractionRect(area, 0, 0, 1, size, windowGap);
    if (rule == "half-bottom")
        return fractionRect(area, 0, 1 - size, 1, size, windowGap);
    if (rule == "almost")
        return centered(area, area.w * 0.9, area.h * 0.9);
    if (rule == "reasonable")
        return centered(area, std::min(area.w * 0.6, 1024.0), std::min(area.h * 0.6, 900.0));
    if (rule == "center")
        return centered(area, win.w, win.h);
    if (rule == "width")
        return Rect{area.x, win.y, area.w, win.h};
    if (rule == "height")
        return Rect{win.x, area.y, win.w, area.h};
    // A move keeps the size and centres the other way.
    if (rule == "move-left")
        return Rect{area.x, midY, w, h};
    if (rule == "move-right")
        return Rect{area.x + area.w - w, midY, w, h};
    if (rule == "move-top")
        return Rect{midX, area.y, w, h};
    if (rule == "move-bottom")
        return Rect{midX, area.y + area.h - h, w, h};
    return std::nullopt;
}

bool sameRect(const Rect &a, const Rect &b) {
    return std::abs(a.x - b.x) <= 2 && std::abs(a.y - b.y) <= 2 && std::abs(a.w - b.w) <= 2 && std::abs(a.h - b.h) <= 2;
}

QString fullscreenMode(int mode) { return mode == 1 ? "maximized" : "fullscreen"; }

// The dispatches carry only numbers and the window's address, which has
// been checked to be one.
struct Steps {
    QString address;
    QList<Dispatch> list;

    QString window() const { return QString("window = \"address:%1\"").arg(address); }

    void unfullscreen(int mode) {
        list << Dispatch{QString("hl.dsp.window.fullscreen({ mode = \"%1\", action = \"unset\", %2 })").arg(fullscreenMode(mode), window()),
                         "fullscreenstate", "0 0"};
    }
    void fullscreen(int mode) {
        list << Dispatch{QString("hl.dsp.window.fullscreen({ mode = \"%1\", action = \"set\", %2 })").arg(fullscreenMode(mode), window()),
                         "fullscreenstate", mode == 1 ? "1 1" : "2 2"};
    }
    // Set, never toggled: what `floating` said is stale once fullscreen ends.
    void floating(bool on) {
        list << Dispatch{QString("hl.dsp.window.float({ action = \"%1\", %2 })").arg(on ? "on" : "off", window()),
                         on ? "setfloating" : "settiled", "address:" + address};
    }
    void resize(int w, int h) {
        list << Dispatch{QString("hl.dsp.window.resize({ x = %1, y = %2, %3 })").arg(w).arg(h).arg(window()), "resizewindowpixel",
                         QString("exact %1 %2,address:%3").arg(w).arg(h).arg(address)};
    }
    void move(int x, int y) {
        list << Dispatch{QString("hl.dsp.window.move({ x = %1, y = %2, %3 })").arg(x).arg(y).arg(window()), "movewindowpixel",
                         QString("exact %1 %2,address:%3").arg(x).arg(y).arg(address)};
    }
    // Resize, then move. Hyprland resizes about the window's centre and rounds
    // the size up when that puts a corner on a half pixel, which an odd change
    // in size does; a second resize from the placed corner lands exactly.
    // `from` is the window's size now, unknown when it leaves fullscreen or
    // tiling.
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
    return array.size() == 2 && array.at(0).isDouble() && array.at(1).isDouble();
}

int number(const QJsonObject &option) {
    if (option.contains("int"))
        return option.value("int").toInt();
    if (option.contains("bool"))
        return option.value("bool").toBool() ? 1 : 0;
    return 0;
}

} // namespace

QList<WindowLayout::Command> WindowLayout::commands() {
    return {
        {"maximize", QObject::tr("Maximize")},
        {"maximizeAlmost", QObject::tr("Almost Maximize")},
        {"maximizeWidth", QObject::tr("Maximize Width")},
        {"maximizeHeight", QObject::tr("Maximize Height")},
        {"reasonableSize", QObject::tr("Reasonable Size")},
        {"center", QObject::tr("Center")},
        {"centerHalf", QObject::tr("Center Half")},
        {"restore", QObject::tr("Restore")},
        {"leftHalf", QObject::tr("Left Half")},
        {"rightHalf", QObject::tr("Right Half")},
        {"topHalf", QObject::tr("Top Half")},
        {"bottomHalf", QObject::tr("Bottom Half")},
        {"firstThird", QObject::tr("First Third")},
        {"centerThird", QObject::tr("Center Third")},
        {"lastThird", QObject::tr("Last Third")},
        {"firstTwoThirds", QObject::tr("First Two Thirds")},
        {"centerTwoThirds", QObject::tr("Center Two Thirds")},
        {"lastTwoThirds", QObject::tr("Last Two Thirds")},
        {"firstFourth", QObject::tr("First Fourth")},
        {"secondFourth", QObject::tr("Second Fourth")},
        {"thirdFourth", QObject::tr("Third Fourth")},
        {"lastFourth", QObject::tr("Last Fourth")},
        {"firstThreeFourths", QObject::tr("First Three Fourths")},
        {"lastThreeFourths", QObject::tr("Last Three Fourths")},
        {"topLeftQuarter", QObject::tr("Top Left Quarter")},
        {"topRightQuarter", QObject::tr("Top Right Quarter")},
        {"bottomLeftQuarter", QObject::tr("Bottom Left Quarter")},
        {"bottomRightQuarter", QObject::tr("Bottom Right Quarter")},
        {"moveLeft", QObject::tr("Move Left")},
        {"moveRight", QObject::tr("Move Right")},
        {"moveTop", QObject::tr("Move Up")},
        {"moveBottom", QObject::tr("Move Down")},
        {"nextMonitor", QObject::tr("Next Monitor")},
        {"previousMonitor", QObject::tr("Previous Monitor")},
    };
}

namespace {

int monitorStep(const QString &name) { return name == "nextMonitor" ? 1 : name == "previousMonitor" ? -1 : 0; }

// 1 to 10 for "workspace1" to "workspace10", 0 for anything else.
int workspaceSlot(const QString &name) {
    static const QRegularExpression pattern("^workspace([1-9]|10)$");
    const QRegularExpressionMatch match = pattern.match(name);
    return match.hasMatch() ? match.captured(1).toInt() : 0;
}

} // namespace

bool WindowLayout::exists(const QString &name) { return shape(name) != nullptr || monitorStep(name) || workspaceSlot(name); }

QString WindowLayout::workspace(int slot) { return QString("workspace%1").arg(slot); }

QHash<QString, int> WindowLayout::blocks(const QByteArray &state) {
    QHash<QString, int> blocks;
    for (const QByteArray &line : state.split('\n')) {
        const QList<QByteArray> fields = line.split('\t');
        bool number = false;
        const int block = fields.value(0).toInt(&number);
        if (fields.size() >= 3 && number && block >= 0 && !fields[1].isEmpty())
            blocks[QString::fromUtf8(fields[1])] = block;
    }
    return blocks;
}

WindowLayout::Options WindowLayout::options(const QJsonObject &gapsOut, const QJsonObject &gapsIn, const QJsonObject &border,
                                            const QJsonObject &barsEnabled, const QJsonObject &barHeight, const QJsonObject &barTag,
                                            const QJsonArray &tags) {
    Options options;
    // Gaps come as CSS does them: one to four numbers, top first, clockwise.
    auto sides = [](const QJsonObject &option) {
        QList<int> values;
        for (const QString &part : option.value("css").toString().split(' ', Qt::SkipEmptyParts))
            values << part.toInt();
        if (values.isEmpty() && option.contains("int"))
            values << option.value("int").toInt();
        while (values.size() < 4)
            values << (values.isEmpty() ? 0 : values.size() == 3 ? values[1] : values[0]);
        return values;
    };
    const QList<int> out = sides(gapsOut);
    options.top = out[0];
    options.right = out[1];
    options.bottom = out[2];
    options.left = out[3];
    options.windowGap = 2 * sides(gapsIn)[0];
    options.border = std::max(0, number(border));
    // hyprbars draws on every window, or with a tag set only on windows
    // that carry it ("omarchy-titlebar*", where * marks a dynamic tag).
    if (number(barsEnabled)) {
        const QString tag = barTag.value("str").toString();
        bool tagged = tag.isEmpty();
        for (const QJsonValue &value : tags)
            if (value.toString().remove(QRegularExpression("\\*$")) == tag)
                tagged = true;
        options.titlebar = tagged ? std::max(0, number(barHeight)) : 0;
    }
    return options;
}

WindowLayout::Plan WindowLayout::plan(const QString &name, const QJsonObject &window, const QJsonArray &monitors,
                                      const std::optional<Memory> &memory, const Options &options) {
    Plan result;
    const Shape *command = shape(name);
    if (!command && !monitorStep(name) && !workspaceSlot(name)) {
        result.error = QObject::tr("There is no window layout %1").arg(name);
        return result;
    }
    static const QRegularExpression addressPattern("^0x[0-9a-fA-F]+$");
    const QString address = window.value("address").toString();
    if (!addressPattern.match(address).hasMatch() || !pair(window.value("at")) || !pair(window.value("size"))) {
        result.error = QObject::tr("There is no window to place");
        return result;
    }
    result.address = address;
    const QJsonArray at = window.value("at").toArray(), size = window.value("size").toArray();
    const Rect current{at.at(0).toInt(), at.at(1).toInt(), size.at(0).toInt(), size.at(1).toInt()};
    const bool floating = window.value("floating").toBool();
    const int mode = window.value("fullscreen").toInt();
    const bool fullscreen = mode > 0;
    const std::optional<Rect> known = floating && !fullscreen ? std::optional<Rect>(current) : std::nullopt;
    Steps steps{address, {}};

    // Moving to a monitor or a workspace has no shape, only a destination.
    if (command && QLatin1String(command->rule ? command->rule : "") == QLatin1String("restore")) {
        if (!memory) {
            result.error = QObject::tr("Bonito hasn't moved this window");
            return result;
        }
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

    QJsonObject monitor;
    for (const QJsonValue &value : monitors)
        if (value.toObject().value("id").toInt(-1) == window.value("monitor").toInt(-2))
            monitor = value.toObject();
    for (const QJsonValue &value : monitors)
        if (monitor.isEmpty() && value.toObject().value("focused").toBool())
            monitor = value.toObject();
    if (monitor.isEmpty()) {
        result.error = QObject::tr("The window's monitor can't be found");
        return result;
    }
    const Area area = workArea(monitor, options);
    const QString noRoom = QObject::tr("There is no room on the monitor");

    // Another workspace of the same monitor, as Omarchy numbers them. The
    // window keeps its place there, and Restore still knows where it was.
    if (const int slot = workspaceSlot(name)) {
        const int block = options.blocks.value(monitor.value("name").toString(), 0);
        const int id = block * 10 + slot;
        result.dispatches << Dispatch{QString("hl.dsp.window.move({ workspace = \"%1\", %2 })").arg(id).arg(steps.window()),
                                      "movetoworkspace", QString("%1,address:%2").arg(id).arg(address)};
        result.rect = current;
        result.memory = memory;
        return result;
    }

    // The next monitor from left to right, or the one before, round in a
    // ring. A floating window keeps its place and size in proportion; a tiled
    // one is tiled there. Restore forgets it: its old place is elsewhere.
    if (const int direction = monitorStep(name)) {
        QList<QJsonObject> ring;
        for (const QJsonValue &value : monitors)
            ring << value.toObject();
        std::stable_sort(ring.begin(), ring.end(), [](const QJsonObject &a, const QJsonObject &b) {
            return a.value("x").toInt() != b.value("x").toInt() ? a.value("x").toInt() < b.value("x").toInt()
                                                                : a.value("y").toInt() < b.value("y").toInt();
        });
        int here = 0;
        for (int i = 0; i < ring.size(); ++i)
            if (ring[i].value("id").toInt(-1) == monitor.value("id").toInt(-2))
                here = i;
        if (ring.size() < 2) {
            result.error = QObject::tr("There is no other monitor");
            return result;
        }
        const QJsonObject next = ring[(here + direction + ring.size()) % ring.size()];
        static const QRegularExpression namePattern("^[A-Za-z0-9._-]+$");
        const QString monitorName = next.value("name").toString();
        const int workspaceId = next.value("activeWorkspace").toObject().value("id").toInt();
        if (!namePattern.match(monitorName).hasMatch()) {
            result.error = QObject::tr("The window's monitor can't be found");
            return result;
        }
        steps.list << Dispatch{QString("hl.dsp.window.move({ monitor = \"%1\", %2 })").arg(monitorName, steps.window()),
                               "movetoworkspace", QString("%1,address:%2").arg(workspaceId).arg(address)};
        result.rect = current;
        const Area there = workArea(next, options);
        if (floating && !fullscreen && area.w > 0 && area.h > 0 && there.w > 0 && there.h > 0) {
            const int bar = std::max(0, options.titlebar), b = std::max(0, options.border);
            const Rect outer{current.x - b, current.y - bar - b, current.w + 2 * b, current.h + bar + 2 * b};
            auto scaled = [](int value, int from, int to) { return int(std::floor(double(value) * to / from + 0.5)); };
            Rect frame{there.x + scaled(outer.x - area.x, area.w, there.w), there.y + scaled(outer.y - area.y, area.h, there.h),
                       scaled(outer.w, area.w, there.w), scaled(outer.h, area.h, there.h)};
            frame.w = std::min(frame.w, there.w);
            frame.h = std::min(frame.h, there.h);
            frame.x = std::clamp(frame.x, there.x, there.x + there.w - frame.w);
            frame.y = std::clamp(frame.y, there.y, there.y + there.h - frame.h);
            const Rect rect{frame.x + b, frame.y + bar + b, frame.w - 2 * b, frame.h - bar - 2 * b};
            if (rect.w > 0 && rect.h > 0) {
                steps.place(rect, std::nullopt);
                result.rect = rect;
            }
        }
        result.dispatches = steps.list;
        return result;
    }
    if (area.w <= 0 || area.h <= 0) {
        result.error = noRoom;
        return result;
    }

    // Untouched since Bonito last placed it: the same command again cycles,
    // and Restore still goes back to where it was before the first.
    const bool untouched = memory && floating && !fullscreen && sameRect(current, memory->applied);
    const int step = untouched && memory->command == name ? memory->step + 1 : 0;
    // Placement works on the outer frame, the bar and border included, so
    // they stay inside the target rather than on a neighbour or the next
    // monitor.
    const int bar = std::max(0, options.titlebar), b = std::max(0, options.border);
    const Rect outer{current.x - b, current.y - bar - b, current.w + 2 * b, current.h + bar + 2 * b};
    const std::optional<Rect> frame = target(*command, area, outer, step, options.windowGap);
    if (!frame) {
        result.error = noRoom;
        return result;
    }
    const Rect rect{frame->x + b, frame->y + bar + b, frame->w - 2 * b, frame->h - bar - 2 * b};
    if (rect.w <= 0 || rect.h <= 0) {
        result.error = noRoom;
        return result;
    }

    // Hyprland places floating windows only, so a tiled one floats first,
    // and Restore tiles it again.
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
