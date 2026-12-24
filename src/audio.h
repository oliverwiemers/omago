#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <optional>

// Audio outputs and inputs as PulseAudio's pactl lists them (PipeWire
// answers it), and what a query asks of the volume. Switching and the
// volume itself go through Omarchy's own commands, which move the running
// streams and show its OSD.
namespace Audio {

struct Device {
    int index = -1;
    QString name;
    QString description;
    int volume = -1; // percent, of the first channel; -1 unknown
    bool muted = false;
    bool isDefault = false;
};

// `pactl -f json list sinks` (or sources): the devices that can be used,
// those whose every port is unplugged left out, and a source that only
// listens to an output (a monitor) too. `defaultName` is pactl
// get-default-sink's answer.
QList<Device> read(const QByteArray &json, const QString &defaultName, bool sources);

// The first percentage in `pactl get-sink-volume`, whose labels it
// translates: "Volume: front-left: 26214 /  40% / …".
std::optional<int> readVolume(const QByteArray &output);

// "vol 40", "volume 40%", "vol +10", "vol -5": set it, or move it by so
// much; up to 100 % (or by 100).
struct Change {
    int amount = 0;
    bool relative = false; // amount is a step, up or down
};
std::optional<Change> parseVolume(const QString &query);

} // namespace Audio
