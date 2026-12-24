// The desktop's own things: audio outputs and inputs, the volume, and the
// media players. Every change goes through Omarchy's commands where it has
// one, so its OSD shows it and its rules (a DSP sink, the mic's LED) hold.
#include "backend.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <cstdlib>

#include "hyprland.h"
#include "media.h"
#include "platform.h"

const QString Backend::VolumeId = QStringLiteral("volume");
const QString Backend::AudioOutputPrefix = QStringLiteral("audio-output:");
const QString Backend::AudioInputPrefix = QStringLiteral("audio-input:");

namespace {

const QString MediaPrefix = QStringLiteral("builtin:media-");

} // namespace

void Backend::readAudio(bool inputs) {
    if (!m_platform)
        return;
    AudioState &state = inputs ? m_inputs : m_outputs;
    state.error.clear();
    QPointer<Backend> self(this);
    m_platform->run("pactl", {inputs ? "get-default-source" : "get-default-sink"}, QByteArray(),
                    [self, inputs](int, const QByteArray &defaultName, const QByteArray &) {
                        if (!self)
                            return;
                        self->m_platform->run(
                            "pactl", {"-f", "json", "list", inputs ? "sources" : "sinks"}, QByteArray(),
                            [self, inputs, defaultName](int code, const QByteArray &output, const QByteArray &errors) {
                                if (!self)
                                    return;
                                AudioState &state = inputs ? self->m_inputs : self->m_outputs;
                                state.read = true;
                                state.devices = code == 0 ? Audio::read(output, QString::fromUtf8(defaultName), inputs)
                                                          : QList<Audio::Device>();
                                state.error = code == -1 ? tr("pactl isn't installed")
                                              : code != 0 ? QString::fromUtf8(errors).trimmed()
                                                          : QString();
                                emit self->changed();
                            });
                    });
}

QList<RootSearch::Section> Backend::audioSections(bool inputs, const QString &query, const RootSearch::Context &ctx) const {
    const AudioState &state = inputs ? m_inputs : m_outputs;
    QList<RootSearch::Candidate> rows;
    for (const Audio::Device &device : state.devices)
        if (const auto c = audioCandidate((inputs ? AudioInputPrefix : AudioOutputPrefix) + device.name))
            rows << *c;
    return RootSearch::kindSections(rows, inputs ? QStringLiteral("audio-input") : QStringLiteral("audio-output"),
                                    QStringLiteral("devices"), query, ctx);
}

std::optional<RootSearch::Candidate> Backend::audioCandidate(const QString &id) const {
    const bool inputs = id.startsWith(AudioInputPrefix);
    const QString name = id.mid((inputs ? AudioInputPrefix : AudioOutputPrefix).size());
    for (const Audio::Device &device : (inputs ? m_inputs : m_outputs).devices) {
        if (device.name != name)
            continue;
        RootSearch::Candidate c;
        c.id = id;
        c.type = QStringLiteral("command");
        c.kind = inputs ? QStringLiteral("audio-input") : QStringLiteral("audio-output");
        c.title = device.description;
        c.subtitle = device.muted ? tr("Muted") : device.volume >= 0 ? QStringLiteral("%1%").arg(device.volume) : QString();
        c.typeLabel = device.isDefault ? tr("In Use") : QString();
        c.checked = device.isDefault;
        c.glyph = inputs ? QStringLiteral(u"\uf130") : QStringLiteral(u"\uf028");
        c.keywords = {inputs ? "microphone" : "speaker", device.name};
        return c;
    }
    return std::nullopt;
}

Outcome Backend::audioAction(const RootSearch::Candidate &c, const QString &action) {
    if (action != "open")
        return failure(tr("Unknown action %1").arg(action));
    const bool inputs = c.kind == "audio-input";
    const QString name = c.id.mid((inputs ? AudioInputPrefix : AudioOutputPrefix).size());
    for (const Audio::Device &device : (inputs ? m_inputs : m_outputs).devices) {
        if (device.name != name)
            continue;
        // Omarchy's command moves the streams that play along.
        const QString program = inputs ? QStringLiteral("omarchy-audio-input-set-default")
                                       : QStringLiteral("omarchy-audio-output-set-default");
        if (!start({program, QString::number(device.index), device.name}))
            return failure(tr("%1 could not be started").arg(program));
        Outcome done;
        done.close = true;
        done.hud = device.description;
        return done;
    }
    return failure(tr("The device is gone"));
}

std::optional<RootSearch::Candidate> Backend::volumeCandidate(const QString &query) const {
    const auto change = Audio::parseVolume(query);
    if (!change)
        return std::nullopt;
    RootSearch::Candidate c;
    c.id = VolumeId;
    c.type = QStringLiteral("command");
    c.kind = QStringLiteral("volume");
    c.title = !change->relative     ? tr("Set Volume to %1%").arg(change->amount)
              : change->amount >= 0 ? tr("Turn Volume Up by %1%").arg(change->amount)
                                    : tr("Turn Volume Down by %1%").arg(-change->amount);
    c.subtitle = tr("Audio");
    c.typeLabel = tr("Command");
    c.glyph = change->relative && change->amount < 0 ? QStringLiteral(u"\uf027") : QStringLiteral(u"\uf028");
    c.when = RootSearch::When::Searching;
    return c;
}

Outcome Backend::volumeAction(const QString &query) {
    const auto change = Audio::parseVolume(query);
    if (!change || !m_platform)
        return failure(tr("That isn't a volume"));
    Outcome done;
    done.close = true;
    auto step = [](int amount) { return (amount >= 0 ? QStringLiteral("+") : QStringLiteral("-")) + QString::number(std::abs(amount)); };
    if (change->relative) {
        if (!start({"omarchy-audio-output-volume", step(change->amount)}))
            return failure(tr("%1 could not be started").arg("omarchy-audio-output-volume"));
        return done;
    }
    // Omarchy's command moves the volume by a step, keeping the channels'
    // balance and the DSP sink in front, and shows its OSD: the step is
    // what lies between the volume now and the one asked for.
    QPointer<Backend> self(this);
    const int target = change->amount;
    m_platform->run("omarchy-audio-output-sink", {}, QByteArray(), [self, target, step](int code, const QByteArray &sink, const QByteArray &) {
        if (!self)
            return;
        const QString name = QString::fromUtf8(sink).trimmed();
        if (code != 0 || name.isEmpty()) {
            self->hud(tr("The volume could not be read"), true);
            return;
        }
        self->m_platform->run("pactl", {"get-sink-volume", name}, QByteArray(),
                              [self, target, step](int code, const QByteArray &output, const QByteArray &) {
                                  if (!self)
                                      return;
                                  const auto now = code == 0 ? Audio::readVolume(output) : std::nullopt;
                                  if (!now) {
                                      self->hud(tr("The volume could not be read"), true);
                                      return;
                                  }
                                  self->start({"omarchy-audio-output-volume", step(target - *now)});
                              });
    });
    return done;
}

void Backend::decorateSystem(RootSearch::Candidate *c) const {
    if (!c->id.startsWith(MediaPrefix))
        return;
    const auto player = m_sources.media ? m_sources.media->current() : std::nullopt;
    if (!player)
        return;
    c->subtitle = MediaPlayers::nowPlaying(*player);
    if (c->id == "builtin:media-play-pause") {
        const bool playing = player->status == "Playing";
        c->title = playing ? tr("Pause Media") : tr("Play Media");
        c->glyph = playing ? QStringLiteral(u"\uf04c") : QStringLiteral(u"\uf04b");
    }
}

Outcome Backend::mediaAction(const QString &id) {
    const QString what = id.mid(MediaPrefix.size());
    const auto player = m_sources.media ? m_sources.media->current() : std::nullopt;
    if (!player)
        return failure(tr("No media player is running"));
    const QString method = what == "play-pause" ? QStringLiteral("PlayPause")
                           : what == "next"     ? QStringLiteral("Next")
                                                : QStringLiteral("Previous");
    m_sources.media->send(method);
    Outcome done;
    done.close = true;
    done.hud = what == "play-pause" ? (player->status == "Playing" ? tr("Paused") : tr("Playing"))
               : what == "next"     ? tr("Next Track")
                                    : tr("Previous Track");
    return done;
}

// Bluetooth, Wi-Fi and keyboard layouts.

const QString Backend::BluetoothPrefix = QStringLiteral("bluetooth:");
const QString Backend::NetworkPrefix = QStringLiteral("wifi:");
const QString Backend::LayoutPrefix = QStringLiteral("layout:");

namespace {

const QString BluetoothScanId = QStringLiteral("bluetooth-scan");
const QString NetworkScanId = QStringLiteral("wifi-rescan");

} // namespace

void Backend::readBluetooth(bool scan) {
    if (!m_platform || (scan && m_bluetoothState.busy))
        return;
    m_bluetoothState.busy = scan;
    m_bluetoothState.error.clear();
    QPointer<Backend> self(this);
    // A scan listens for six seconds and lists what it heard too.
    const QStringList arguments = scan ? QStringList{"scan", "--json"} : QStringList{"list", "--json"};
    m_platform->run("omarchy-bluetooth", arguments, QByteArray(), [self, scan](int code, const QByteArray &output, const QByteArray &errors) {
        if (!self)
            return;
        self->m_bluetoothState.read = true;
        if (scan)
            self->m_bluetoothState.busy = false;
        if (code == 0) {
            self->m_bluetooth = Devices::readBluetooth(output);
        } else {
            self->m_bluetoothState.error = code == -1 ? tr("%1 could not be started").arg("omarchy-bluetooth")
                                                      : QString::fromUtf8(errors).trimmed().section('\n', -1);
            if (!scan)
                self->m_bluetooth.clear();
        }
        emit self->changed();
    });
}

void Backend::readNetworks(bool rescan) {
    if (!m_platform || (rescan && m_networkState.busy))
        return;
    m_networkState.busy = rescan;
    m_networkState.error.clear();
    QPointer<Backend> self(this);
    const QStringList arguments = rescan ? QStringList{"list", "--rescan", "--json"} : QStringList{"list", "--json"};
    m_platform->run("omarchy-network-wifi", arguments, QByteArray(), [self, rescan](int code, const QByteArray &output, const QByteArray &errors) {
        if (!self)
            return;
        self->m_networkState.read = true;
        if (rescan)
            self->m_networkState.busy = false;
        if (code == 0) {
            self->m_networks = Devices::readNetworks(output);
        } else {
            self->m_networkState.error = code == -1 ? tr("%1 could not be started").arg("omarchy-network-wifi")
                                                    : QString::fromUtf8(errors).trimmed().section('\n', -1);
            if (!rescan)
                self->m_networks.clear();
        }
        emit self->changed();
    });
}

void Backend::readLayouts() {
    if (!m_hyprland || !m_hyprland->available())
        return;
    if (!m_layoutNames) {
        QFile file(m_layoutList);
        m_layoutNames = file.open(QIODevice::ReadOnly) ? Devices::layoutNames(file.readAll()) : QHash<QString, QString>();
    }
    QPointer<Backend> self(this);
    m_hyprland->request("j/devices", [self](bool ok, const QByteArray &reply) {
        if (!self)
            return;
        self->m_layouts = ok ? Devices::readLayouts(reply, *self->m_layoutNames) : QList<Devices::Layout>();
        emit self->changed();
    });
}

QList<RootSearch::Section> Backend::deviceSections(const QString &kind, const QString &query, const RootSearch::Context &ctx) const {
    QList<RootSearch::Candidate> rows;
    QString rowKind;
    std::optional<RootSearch::Candidate> more;
    if (kind == "bluetooth") {
        rowKind = QStringLiteral("bluetooth");
        for (const Devices::Bluetooth &device : m_bluetooth)
            if (const auto c = deviceCandidate(BluetoothPrefix + device.address))
                rows << *c;
        more = deviceCandidate(BluetoothScanId);
    } else if (kind == "wifi") {
        rowKind = QStringLiteral("wifi");
        for (const Devices::Network &network : m_networks)
            if (const auto c = deviceCandidate(NetworkPrefix + network.ssid))
                rows << *c;
        more = deviceCandidate(NetworkScanId);
    } else {
        rowKind = QStringLiteral("layout");
        for (const Devices::Layout &layout : m_layouts)
            if (const auto c = deviceCandidate(LayoutPrefix + QString::number(layout.index)))
                rows << *c;
    }
    QList<RootSearch::Section> sections;
    if (query.trimmed().isEmpty()) {
        // As listed: the one in use first, as Omarchy orders them.
        if (!rows.isEmpty())
            sections << RootSearch::Section{QStringLiteral("devices"), QString(), rows};
    } else {
        sections = RootSearch::kindSections(rows, rowKind, QStringLiteral("devices"), query, ctx);
    }
    // Shown once the first list is in, or the selection would stay on it
    // when the devices arrive above it.
    const bool listed = kind == "bluetooth" ? m_bluetoothState.read : m_networkState.read;
    if (more && listed && query.trimmed().isEmpty())
        sections << RootSearch::Section{QStringLiteral("more"), QString(), {*more}};
    return sections;
}

std::optional<RootSearch::Candidate> Backend::deviceCandidate(const QString &id) const {
    RootSearch::Candidate c;
    c.id = id;
    c.type = QStringLiteral("command");
    if (id == BluetoothScanId || id == NetworkScanId) {
        const bool bluetooth = id == BluetoothScanId;
        const DeviceState &state = bluetooth ? m_bluetoothState : m_networkState;
        c.kind = QStringLiteral("device-scan");
        c.title = state.busy ? tr("Searching…") : bluetooth ? tr("Search for New Devices") : tr("Scan Again");
        c.subtitle = state.error;
        c.glyph = QStringLiteral(u"\uf021");
        return c;
    }
    if (id.startsWith(BluetoothPrefix)) {
        const QString address = id.mid(BluetoothPrefix.size());
        for (const Devices::Bluetooth &device : m_bluetooth) {
            if (device.address != address)
                continue;
            c.kind = QStringLiteral("bluetooth");
            c.title = device.name;
            c.subtitle = device.connected     ? (device.battery >= 0 ? tr("Connected · %1%").arg(device.battery) : tr("Connected"))
                         : device.paired      ? tr("Paired")
                         : device.trusted     ? tr("Trusted")
                                              : tr("Not paired");
            c.checked = device.connected;
            c.glyph = Devices::bluetoothGlyph(device.icon);
            c.keywords = {device.address};
            return c;
        }
        return std::nullopt;
    }
    if (id.startsWith(NetworkPrefix)) {
        const QString ssid = id.mid(NetworkPrefix.size());
        for (const Devices::Network &network : m_networks) {
            if (network.ssid != ssid)
                continue;
            c.kind = QStringLiteral("wifi");
            c.title = network.ssid;
            QStringList about{QStringLiteral("%1%").arg(network.signal)};
            const QString security = network.security.compare("open", Qt::CaseInsensitive) == 0 ? tr("No password") : network.security;
            if (!security.isEmpty())
                about << security;
            if (network.known && !network.connected)
                about << tr("Saved");
            c.subtitle = about.join(QStringLiteral(" · "));
            if (!network.bands.isEmpty())
                c.typeLabel = network.bands.join('/') + QStringLiteral(" GHz");
            c.checked = network.connected;
            c.glyph = network.needsPassword() ? QStringLiteral(u"\uf023") : QStringLiteral(u"\uf1eb");
            return c;
        }
        return std::nullopt;
    }
    if (id.startsWith(LayoutPrefix)) {
        const int index = id.mid(LayoutPrefix.size()).toInt();
        for (const Devices::Layout &layout : m_layouts) {
            if (layout.index != index)
                continue;
            c.kind = QStringLiteral("layout");
            c.title = layout.name;
            c.subtitle = layout.variant.isEmpty() ? layout.code : layout.code + QStringLiteral(" · ") + layout.variant;
            c.checked = layout.active;
            c.glyph = QStringLiteral(u"\uf11c");
            c.keywords = {layout.code};
            return c;
        }
    }
    return std::nullopt;
}

QList<RootSearch::Action> Backend::deviceActions(const RootSearch::Candidate &c) const {
    auto one = [&](const QString &id, const QString &title) {
        return QList<RootSearch::Action>{RootSearch::Action{id, title, QStringLiteral("↵"), "primary", c.glyph}};
    };
    if (c.kind == "device-scan")
        return one("open", c.title);
    if (c.kind == "layout")
        return one("open", tr("Switch to %1").arg(c.title));
    if (c.kind == "bluetooth") {
        for (const Devices::Bluetooth &device : m_bluetooth)
            if (BluetoothPrefix + device.address == c.id)
                return device.connected                     ? one("disconnect", tr("Disconnect"))
                       : device.paired || device.trusted    ? one("connect", tr("Connect"))
                                                            : one("pair", tr("Pair and Connect"));
        return {};
    }
    for (const Devices::Network &network : m_networks)
        if (NetworkPrefix + network.ssid == c.id)
            return network.connected        ? one("disconnect", tr("Disconnect"))
                   : network.needsPassword() ? one("password", tr("Connect with Password…"))
                                            : one("connect", tr("Connect"));
    return {};
}

void Backend::runDeviceCommand(const QStringList &command, const QByteArray &input, const QString &done, const QString &failed,
                               bool bluetooth) {
    QPointer<Backend> self(this);
    m_platform->run(command.first(), command.mid(1), input,
                    [self, done, failed, bluetooth](int code, const QByteArray &, const QByteArray &errors) {
                        if (!self)
                            return;
                        if (code == 0) {
                            self->hud(done);
                        } else {
                            const QString reason = code == -1 ? QString() : QString::fromUtf8(errors).trimmed().section('\n', -1);
                            self->hud(reason.isEmpty() ? failed : failed + QStringLiteral(": ") + reason, true);
                        }
                        // What is connected now, for the next time the list opens.
                        if (bluetooth)
                            self->readBluetooth(false);
                        else
                            self->readNetworks(false);
                    });
}

Outcome Backend::deviceAction(const RootSearch::Candidate &c, const QString &action, const QHash<QString, QString> &arguments) {
    if (!m_platform)
        return failure(tr("Unknown action %1").arg(action));
    Outcome done;
    done.close = true;
    if (c.id == BluetoothScanId || c.id == NetworkScanId) {
        if (c.id == BluetoothScanId)
            readBluetooth(true);
        else
            readNetworks(true);
        emit changed();
        return {};
    }
    if (c.kind == "layout") {
        if (!m_hyprland || !m_hyprland->available())
            return failure(tr("Hyprland isn't running"));
        const QString index = c.id.mid(LayoutPrefix.size());
        m_hyprland->request(("switchxkblayout all " + index).toUtf8(), [](bool, const QByteArray &) {});
        done.hud = c.title;
        return done;
    }
    if (c.kind == "bluetooth") {
        const QString address = c.id.mid(BluetoothPrefix.size());
        // Each takes a few seconds; the OSD says when it is done.
        if (action == "connect" || action == "pair") {
            runDeviceCommand({"omarchy-bluetooth", action, address}, QByteArray(), tr("Connected to %1").arg(c.title),
                             tr("%1 could not be connected").arg(c.title), true);
            done.hud = tr("Connecting to %1…").arg(c.title);
            return done;
        }
        if (action == "disconnect") {
            runDeviceCommand({"omarchy-bluetooth", "disconnect", address}, QByteArray(), tr("Disconnected from %1").arg(c.title),
                             tr("%1 could not be disconnected").arg(c.title), true);
            return done;
        }
        return failure(tr("Unknown action %1").arg(action));
    }
    if (c.kind == "wifi") {
        const QString ssid = c.id.mid(NetworkPrefix.size());
        if (action == "password") {
            // Asked in a masked field; it goes to Omarchy's command on its
            // standard input, and from there to NetworkManager's, never
            // into anyone's arguments, and Omago keeps it nowhere.
            View ask;
            ask.kind = QStringLiteral("input");
            ask.title = tr("Password for %1").arg(ssid);
            ask.commandId = c.id;
            ask.purpose = QStringLiteral("password");
            ask.argument = QStringLiteral("password");
            ask.action = QStringLiteral("connect-password");
            ask.placeholder = tr("Wi-Fi password");
            Outcome next;
            next.push = ask;
            return next;
        }
        if (action == "connect" || action == "connect-password") {
            QStringList command{"omarchy-network-wifi", "connect", ssid};
            QByteArray input;
            if (action == "connect-password") {
                command << "--password-stdin";
                input = arguments.value("password").toUtf8() + '\n';
            }
            runDeviceCommand(command, input, tr("Connected to %1").arg(ssid), tr("%1 could not be connected").arg(ssid), false);
            done.hud = tr("Connecting to %1…").arg(ssid);
            return done;
        }
        if (action == "disconnect") {
            runDeviceCommand({"omarchy-network-wifi", "disconnect"}, QByteArray(), tr("Disconnected from %1").arg(ssid),
                             tr("%1 could not be disconnected").arg(ssid), false);
            return done;
        }
    }
    return failure(tr("Unknown action %1").arg(action));
}

Outcome Backend::toggleRadio(const QString &id) {
    if (!m_platform)
        return failure(tr("Unknown action %1").arg("open"));
    QPointer<Backend> self(this);
    if (id == "builtin:next-keyboard-layout") {
        if (!m_hyprland || !m_hyprland->available())
            return failure(tr("Hyprland isn't running"));
        m_hyprland->request("switchxkblayout all next", [self](bool, const QByteArray &) {
            if (!self)
                return;
            // Hyprland names the layout it switched to.
            self->m_hyprland->request("j/devices", [self](bool ok, const QByteArray &reply) {
                if (!self || !ok)
                    return;
                for (const QJsonValue &keyboard : QJsonDocument::fromJson(reply).object().value("keyboards").toArray())
                    if (keyboard.toObject().value("main").toBool())
                        self->hud(keyboard.toObject().value("active_keymap").toString());
            });
        });
        Outcome done;
        done.close = true;
        return done;
    }
    const bool bluetooth = id == "builtin:toggle-bluetooth";
    const QString program = bluetooth ? QStringLiteral("omarchy-bluetooth") : QStringLiteral("omarchy-network-wifi");
    m_platform->run(program, {"toggle", "--json"}, QByteArray(), [self, bluetooth, program](int code, const QByteArray &output, const QByteArray &errors) {
        if (!self)
            return;
        if (code != 0) {
            const QString reason = code == -1 ? tr("%1 could not be started").arg(program) : QString::fromUtf8(errors).trimmed().section('\n', -1);
            self->hud(reason, true);
            return;
        }
        const QJsonObject status = QJsonDocument::fromJson(output).object();
        const bool on = bluetooth ? status.value("powered").toBool() : status.value("radio").toString() == "on";
        self->hud(bluetooth ? (on ? tr("Bluetooth On") : tr("Bluetooth Off")) : (on ? tr("Wi-Fi On") : tr("Wi-Fi Off")));
    });
    Outcome done;
    done.close = true;
    return done;
}
