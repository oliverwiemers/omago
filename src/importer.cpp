#include "importer.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QStandardPaths>
#include <optional>

#include "clipboardstore.h"
#include "emojistore.h"
#include "stores.h"

namespace {

// The schema every one of omacast's files is at; a newer one may mean
// something this can't read.
constexpr int KnownVersion = 1;

std::optional<QJsonObject> document(const QString &folder, const QString &name, Import::Report *report) {
    QFile file(folder + "/db/" + name);
    if (!file.exists())
        return std::nullopt;
    report->found = true;
    if (!file.open(QIODevice::ReadOnly)) {
        report->problems << QStringLiteral("%1 could not be read").arg(name);
        return std::nullopt;
    }
    QJsonParseError error;
    const QJsonDocument json = QJsonDocument::fromJson(file.readAll(), &error);
    if (!json.isObject()) {
        report->problems << QStringLiteral("%1 is not valid JSON: %2").arg(name, error.errorString());
        return std::nullopt;
    }
    if (json.object().value("schemaVersion").toInt(KnownVersion) > KnownVersion) {
        report->problems << QStringLiteral("%1 is from a newer omacast").arg(name);
        return std::nullopt;
    }
    return json.object();
}

QHash<QString, Frecency::Entry> visits(const QJsonObject &items) {
    QHash<QString, Frecency::Entry> out;
    for (auto it = items.constBegin(); it != items.constEnd(); ++it)
        if (it.value().isObject())
            out.insert(it.key(), FrecencyStore::fromJson(it.value().toObject()));
    return out;
}

// A clipboard entry's file comes over when it is a plain file directly in
// omacast's clipboard folder; a link or anything elsewhere is left alone.
bool copyFile(ClipboardHistory::Entry *entry, const QString &from, ClipboardStore *store) {
    const QFileInfo source(entry->path);
    if (source.isSymLink() || !source.isFile() || source.absolutePath() != QDir(from).absolutePath())
        return false;
    const QString target = store->directory() + "/" + source.fileName();
    if (!QFileInfo::exists(target)) {
        if (!QFile::copy(source.absoluteFilePath(), target))
            return false;
        QFile::setPermissions(target, QFile::ReadOwner | QFile::WriteOwner);
    }
    entry->path = target;
    return true;
}

} // namespace

QString Import::omacastFolder() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/omacast";
}

Import::Report Import::omacast(const QString &folder, const Stores &stores, qint64 nowMs) {
    Report report;

    if (const auto settings = document(folder, "settings.json", &report); settings && stores.commands) {
        QHash<QString, RootSearch::Settings> commands;
        const QJsonObject all = settings->value("commands").toObject();
        for (auto it = all.constBegin(); it != all.constEnd(); ++it)
            commands.insert(it.key(), CommandStore::fromJson(it.value().toObject()));
        report.commands = stores.commands->merge(commands);
    }

    if (const auto frecency = document(folder, "frecency.json", &report); frecency && stores.frecency) {
        QStringList history;
        for (const QJsonValue &query : frecency->value("searchHistory").toArray())
            history << query.toString();
        report.visits = stores.frecency->merge(visits(frecency->value("items").toObject()), history);
    }

    if (const auto calculator = document(folder, "calculator.json", &report); calculator && stores.calculator) {
        QList<Calculator::HistoryEntry> entries;
        for (const QJsonValue &value : calculator->value("history").toArray())
            if (const auto entry = CalculatorStore::fromJson(value.toObject()))
                entries << *entry;
        report.calculations = stores.calculator->merge(entries, nowMs);
    }

    if (const auto clipboard = document(folder, "clipboard.json", &report); clipboard && stores.clipboard) {
        QSet<QString> known;
        for (const ClipboardHistory::Entry &entry : stores.clipboard->entries())
            known.insert(entry.hash);
        QList<ClipboardHistory::Entry> entries;
        int missing = 0;
        for (const QJsonValue &value : clipboard->value("entries").toArray()) {
            auto entry = ClipboardHistory::fromJson(value.toObject());
            if (!entry || known.contains(entry->hash))
                continue;
            if (!entry->path.isEmpty() && !copyFile(&*entry, folder + "/clipboard", stores.clipboard)) {
                ++missing;
                continue;
            }
            known.insert(entry->hash);
            entries << *entry;
        }
        report.clipboard = stores.clipboard->merge(entries, nowMs);
        if (missing)
            report.problems << QStringLiteral("%1 clipboard entries were left out: their files are missing").arg(missing);
    }

    if (const auto emoji = document(folder, "emoji.json", &report); emoji && stores.emoji) {
        const QHash<QString, Frecency::Entry> items = visits(emoji->value("items").toObject());
        QStringList pinned;
        for (const QJsonValue &symbol : emoji->value("pinned").toArray())
            if (symbol.isString())
                pinned << symbol.toString();
        const int before = int(stores.emoji->items().size() + stores.emoji->pinned().size());
        stores.emoji->merge(items, pinned, emoji->value("skinTone").toString());
        report.emoji = int(stores.emoji->items().size() + stores.emoji->pinned().size()) - before;
    }

    // Written now, so what the terminal is told is on disk.
    bool written = true;
    if (stores.commands)
        written = stores.commands->flush() && written;
    if (stores.frecency)
        written = stores.frecency->flush() && written;
    if (stores.calculator)
        written = stores.calculator->flush() && written;
    if (stores.clipboard)
        written = stores.clipboard->flush() && written;
    if (stores.emoji)
        written = stores.emoji->flush() && written;
    if (!written)
        report.problems << QStringLiteral("Omago's files could not all be written");
    report.problems.removeDuplicates();
    return report;
}

QString Import::summary(const Report &report, const QString &folder) {
    if (!report.found)
        return QStringLiteral("There is nothing of omacast's in %1").arg(folder);
    QStringList lines;
    lines << QStringLiteral("Imported from %1:").arg(folder);
    lines << QStringLiteral("  %1 command settings (aliases, favorites, disabled commands)").arg(report.commands);
    lines << QStringLiteral("  %1 commands' use").arg(report.visits);
    lines << QStringLiteral("  %1 calculations").arg(report.calculations);
    lines << QStringLiteral("  %1 clipboard entries").arg(report.clipboard);
    lines << QStringLiteral("  %1 emoji used or pinned").arg(report.emoji);
    for (const QString &problem : report.problems)
        lines << QStringLiteral("Note: %1").arg(problem);
    return lines.join('\n');
}
