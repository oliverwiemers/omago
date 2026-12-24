// The desktop's own things: audio outputs and inputs, the volume, and the
// media players. Every change goes through Omarchy's commands where it has
// one, so its OSD shows it and its rules (a DSP sink, the mic's LED) hold.
#include "backend.h"

#include <QPointer>
#include <cstdlib>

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
