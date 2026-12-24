#include "devices.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QXmlStreamReader>
#include <algorithm>

QList<Devices::Bluetooth> Devices::readBluetooth(const QByteArray &json) {
    QList<Bluetooth> devices;
    for (const QJsonValue &value : QJsonDocument::fromJson(json).array()) {
        const QJsonObject o = value.toObject();
        Bluetooth device;
        device.address = o.value("address").toString();
        if (device.address.isEmpty())
            continue;
        device.name = o.value("label").toString();
        if (device.name.isEmpty())
            device.name = o.value("alias").toString(o.value("name").toString(device.address));
        device.icon = o.value("icon").toString();
        device.connected = o.value("connected").toBool();
        device.paired = o.value("paired").toBool();
        device.trusted = o.value("trusted").toBool();
        device.battery = o.value("battery").isDouble() ? o.value("battery").toInt() : -1;
        devices << device;
    }
    return devices;
}

QString Devices::bluetoothGlyph(const QString &icon) {
    if (icon.startsWith("audio-head"))
        return QStringLiteral(u"\uf025");
    if (icon.startsWith("audio") || icon.contains("speaker"))
        return QStringLiteral(u"\uf028");
    if (icon == "input-keyboard")
        return QStringLiteral(u"\uf11c");
    if (icon == "input-mouse" || icon == "input-tablet")
        return QStringLiteral(u"\uf8cc");
    if (icon == "input-gaming")
        return QStringLiteral(u"\uf11b");
    if (icon == "phone")
        return QStringLiteral(u"\uf10b");
    if (icon == "computer")
        return QStringLiteral(u"\uf109");
    return QStringLiteral(u"\uf293");
}

bool Devices::Network::needsPassword() const {
    const QString s = security.toUpper();
    return !known && !connected && !(s.isEmpty() || s == "OPEN" || s == "OWE");
}

QList<Devices::Network> Devices::readNetworks(const QByteArray &json) {
    QList<Network> networks;
    for (const QJsonValue &value : QJsonDocument::fromJson(json).array()) {
        const QJsonObject o = value.toObject();
        Network network;
        network.ssid = o.value("ssid").toString();
        // A hidden network has no name to show or connect to here.
        if (network.ssid.isEmpty())
            continue;
        network.signal = o.value("signal").toInt();
        network.security = o.value("security").toString();
        for (const QJsonValue &band : o.value("bands").toArray())
            network.bands << band.toString();
        network.connected = o.value("connected").toBool();
        network.known = o.value("known").toBool();
        networks << network;
    }
    return networks;
}

QList<Devices::Layout> Devices::readLayouts(const QByteArray &devices, const QHash<QString, QString> &names) {
    const QJsonArray keyboards = QJsonDocument::fromJson(devices).object().value("keyboards").toArray();
    // The main keyboard's, else the first's that has more than one.
    QJsonObject keyboard;
    for (const QJsonValue &value : keyboards)
        if (value.toObject().value("main").toBool())
            keyboard = value.toObject();
    if (keyboard.isEmpty())
        for (const QJsonValue &value : keyboards)
            if (value.toObject().value("layout").toString().contains(',')) {
                keyboard = value.toObject();
                break;
            }
    if (keyboard.isEmpty() && !keyboards.isEmpty())
        keyboard = keyboards.first().toObject();
    const QStringList codes = keyboard.value("layout").toString().split(',');
    const QStringList variants = keyboard.value("variant").toString().split(',');
    const QString active = keyboard.value("active_keymap").toString();
    QList<Layout> layouts;
    for (int i = 0; i < codes.size(); ++i) {
        Layout layout;
        layout.index = i;
        layout.code = codes[i].trimmed();
        if (layout.code.isEmpty())
            continue;
        layout.variant = variants.value(i).trimmed();
        const QString key = layout.variant.isEmpty() ? layout.code : layout.code + '(' + layout.variant + ')';
        layout.name = names.value(key, names.value(layout.code, key.toUpper()));
        layout.active = !active.isEmpty() && layout.name == active;
        layouts << layout;
    }
    // A name xkb doesn't know: the first is in use, as Hyprland starts.
    if (!layouts.isEmpty() && std::none_of(layouts.begin(), layouts.end(), [](const Layout &l) { return l.active; }) && codes.size() == 1)
        layouts.first().active = true;
    return layouts;
}

QHash<QString, QString> Devices::layoutNames(const QByteArray &xml) {
    // <layoutList><layout><configItem><name>de</name><description>German…
    // and, inside the layout, <variantList><variant><configItem>…
    QHash<QString, QString> names;
    QXmlStreamReader reader(xml);
    QStringList path;
    QString layout;
    QString name;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isEndElement()) {
            if (!path.isEmpty())
                path.removeLast();
            continue;
        }
        if (!reader.isStartElement())
            continue;
        const QString element = reader.name().toString();
        const bool inItem = path.value(path.size() - 1) == "configItem" && path.contains("layoutList");
        if (inItem && element == "name") {
            name = reader.readElementText().trimmed();
            continue; // readElementText() has read its end too
        }
        if (inItem && element == "description" && !name.isEmpty()) {
            const QString description = reader.readElementText().trimmed();
            if (path.contains("variant") && !layout.isEmpty()) {
                names.insert(layout + '(' + name + ')', description);
            } else if (!path.contains("variant")) {
                layout = name;
                names.insert(layout, description);
            }
            name.clear();
            continue;
        }
        path << element;
    }
    return names;
}
