#include "submap.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>

#include "hyprland.h"

Submap::Submap(Hyprland *hyprland, const QString &name, QObject *parent)
    : QObject(parent), m_hyprland(hyprland), m_name(name) {
    if (!m_hyprland)
        return;
    connect(m_hyprland, &Hyprland::configReloaded, this, &Submap::check);
    connect(m_hyprland, &Hyprland::connectedChanged, this, &Submap::check);
    check();
}

Submap::~Submap() {
    // Quitting while shown would otherwise leave Hyprland in the submap,
    // with every other binding dead. No event loop is left to wait for an
    // answer, so both forms go out at once; the one Hyprland doesn't
    // understand changes nothing.
    if (m_entered && m_hyprland) {
        m_hyprland->requestNow("/dispatch hl.dsp.submap(\"reset\")");
        m_hyprland->requestNow("/dispatch submap reset");
    }
}

void Submap::check() {
    if (!m_hyprland || !m_hyprland->available())
        return;
    QPointer<Submap> self(this);
    m_hyprland->request("j/binds", [self](bool ok, const QByteArray &reply) {
        if (!self || !ok)
            return;
        bool found = false;
        for (const QJsonValue &bind : QJsonDocument::fromJson(reply).array())
            found = found || bind.toObject().value("submap").toString() == self->m_name;
        if (found == self->m_available)
            return;
        self->m_available = found;
        // Gone from the config while entered: out of it at once.
        if (!found)
            self->leave();
        emit self->availableChanged();
    });
}

void Submap::enter() {
    if (!m_available || m_entered || !m_hyprland)
        return;
    m_entered = true;
    m_hyprland->dispatch("hl.dsp.submap(\"" + m_name + "\")", "submap " + m_name);
}

void Submap::leave() {
    if (!m_entered || !m_hyprland)
        return;
    m_entered = false;
    m_hyprland->dispatch("hl.dsp.submap(\"reset\")", "submap reset");
}
