#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

// Bluetooth devices, Wi-Fi networks and keyboard layouts, as Omarchy's
// commands and Hyprland list them. Connecting and switching go through
// those same commands.
namespace Devices {

// `omarchy bluetooth list --json`: known devices, connected first.
struct Bluetooth {
    QString address;
    QString name;
    QString icon = {}; // BlueZ's: audio-headset, input-keyboard, phone
    bool connected = false;
    bool paired = false;
    bool trusted = false;
    int battery = -1;
};
QList<Bluetooth> readBluetooth(const QByteArray &json);
// A Nerd Font glyph for BlueZ's icon name.
QString bluetoothGlyph(const QString &icon);

// `omarchy network wifi list --json`: the networks in reach, the one in
// use first, then those saved, then by signal.
struct Network {
    QString ssid;
    int signal = 0; // percent
    QString security = {}; // "open", "WPA2", "WPA1 WPA2", "OWE"
    QStringList bands = {};
    bool connected = false;
    bool known = false;
    // Needs a password Omago must ask for: secured, and not saved.
    bool needsPassword() const;
};
QList<Network> readNetworks(const QByteArray &json);

// The main keyboard's layouts in `hyprctl -j devices`, named from xkb's
// list, with the one in use marked by Hyprland's name for it.
struct Layout {
    int index = 0;
    QString code;          // us, de
    QString variant = {};  // nodeadkeys
    QString name = {};     // German (no dead keys)
    bool active = false;
};
QList<Layout> readLayouts(const QByteArray &devices, const QHash<QString, QString> &names);
// xkb's layout and variant names from evdev.xml: "us" and "de(nodeadkeys)".
QHash<QString, QString> layoutNames(const QByteArray &xml);
inline const QString LayoutList = QStringLiteral("/usr/share/X11/xkb/rules/evdev.xml");

} // namespace Devices
