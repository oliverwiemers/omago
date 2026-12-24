#include "audio.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

QList<Audio::Device> Audio::read(const QByteArray &json, const QString &defaultName, bool sources) {
    QList<Device> devices;
    const QJsonDocument document = QJsonDocument::fromJson(json);
    for (const QJsonValue &value : document.array()) {
        const QJsonObject o = value.toObject();
        const QString name = o.value("name").toString();
        if (name.isEmpty())
            continue;
        if (sources) {
            const QJsonValue monitorOf = o.value("monitor_of_sink");
            const QString of = monitorOf.isString() ? monitorOf.toString() : QString();
            const QString deviceClass = o.value("properties").toObject().value("device.class").toString();
            if ((!of.isEmpty() && of != "n/a") || deviceClass == "monitor" || name.endsWith(".monitor"))
                continue;
        }
        // A device whose ports are all unplugged (headphones not in) can't
        // be heard; one with no ports (Bluetooth, a virtual sink) can.
        const QJsonArray ports = o.value("ports").toArray();
        bool available = ports.isEmpty();
        for (const QJsonValue &port : ports)
            if (port.toObject().value("availability").toString() != "not available")
                available = true;
        if (!available)
            continue;
        Device device;
        device.index = o.value("index").toInt(-1);
        device.name = name;
        device.description = o.value("description").toString();
        if (device.description.isEmpty())
            device.description = o.value("properties").toObject().value("device.description").toString();
        if (device.description.isEmpty())
            device.description = name;
        device.description = device.description.simplified();
        const QJsonObject volume = o.value("volume").toObject();
        if (!volume.isEmpty()) {
            const QString percent = volume.begin()->toObject().value("value_percent").toString();
            bool ok = false;
            const int read = QString(percent).remove('%').trimmed().toInt(&ok);
            if (ok)
                device.volume = read;
        }
        device.muted = o.value("mute").toBool();
        device.isDefault = name == defaultName.trimmed();
        devices << device;
    }
    return devices;
}

std::optional<int> Audio::readVolume(const QByteArray &output) {
    static const QRegularExpression percent("(\\d+)%");
    const QRegularExpressionMatch m = percent.match(QString::fromUtf8(output));
    if (!m.hasMatch())
        return std::nullopt;
    return m.captured(1).toInt();
}

std::optional<Audio::Change> Audio::parseVolume(const QString &query) {
    static const QRegularExpression volume("^(?:vol|volume)\\s+([+-]?)\\s*(\\d{1,3})\\s*%?$",
                                           QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = volume.match(query.trimmed());
    if (!m.hasMatch())
        return std::nullopt;
    const int amount = m.captured(2).toInt();
    if (amount > 100)
        return std::nullopt;
    const QString sign = m.captured(1);
    return Change{sign == "-" ? -amount : amount, !sign.isEmpty()};
}
