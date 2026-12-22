#include "clipboardhistory.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <algorithm>
#include <limits>

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(ClipboardHistory)
};

const QHash<QString, int> &durations() {
    static const QHash<QString, int> days{{"P1D", 1},   {"P1W", 7},   {"P1M", 30},      {"P3M", 91},
                                          {"P6M", 182}, {"P1Y", 365}, {"unlimited", 0}};
    return days;
}

int words(const QString &text) {
    static const QRegularExpression word("\\S+");
    int count = 0;
    for (auto it = word.globalMatch(text); it.hasNext(); it.next())
        ++count;
    return count;
}

QString formatBytes(qint64 bytes) { return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat); }

QString formatDate(qint64 ms) { return QLocale().toString(QDateTime::fromMSecsSinceEpoch(ms), QLocale::ShortFormat); }

} // namespace

QStringList ClipboardHistory::filters() { return {"all", "text", "image", "file", "link", "color"}; }

QString ClipboardHistory::filterTitle(const QString &filter) {
    if (filter == "text")
        return Text::tr("Text");
    if (filter == "image")
        return Text::tr("Images");
    if (filter == "file")
        return Text::tr("Files");
    if (filter == "link")
        return Text::tr("Links");
    if (filter == "color")
        return Text::tr("Colors");
    return Text::tr("All Types");
}

QStringList ClipboardHistory::filePaths(const QString &text) {
    static const QRegularExpression line("\\r?\\n");
    static const QRegularExpression file("^file://(?:localhost)?(/.*)$");
    QStringList paths;
    for (const QString &raw : text.split(line)) {
        const QString trimmed = raw.trimmed();
        if (trimmed.isEmpty())
            continue;
        const QRegularExpressionMatch m = file.match(trimmed);
        if (!m.hasMatch())
            return {};
        paths << QUrl::fromPercentEncoding(m.captured(1).toUtf8());
    }
    return paths;
}

bool ClipboardHistory::isImagePath(const QString &path) {
    static const QRegularExpression image("\\.(png|jpe?g|webp|gif|bmp|tiff?|svg)$",
                                          QRegularExpression::CaseInsensitiveOption);
    return image.match(path).hasMatch();
}

QString ClipboardHistory::colorHex(const QString &text) {
    const QString s = text.trimmed();
    static const QRegularExpression hex("^#([0-9a-f]{3,4}|[0-9a-f]{6}|[0-9a-f]{8})$", QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch m = hex.match(s);
    if (m.hasMatch()) {
        QString h = m.captured(1).toLower();
        if (h.size() <= 4) {
            QString doubled;
            for (const QChar c : h) {
                doubled += c;
                doubled += c;
            }
            h = doubled;
        }
        return "#" + h;
    }
    static const QRegularExpression rgb(
        "^rgba?\\(\\s*(\\d{1,3})\\s*,\\s*(\\d{1,3})\\s*,\\s*(\\d{1,3})\\s*(?:,\\s*([\\d.]+%?)\\s*)?\\)$",
        QRegularExpression::CaseInsensitiveOption);
    m = rgb.match(s);
    if (!m.hasMatch())
        return {};
    QString out = "#";
    for (int i = 1; i <= 3; ++i) {
        const int n = m.captured(i).toInt();
        if (n > 255)
            return {};
        out += QStringLiteral("%1").arg(n, 2, 16, QChar('0'));
    }
    if (m.lastCapturedIndex() >= 4 && !m.captured(4).isEmpty()) {
        const QString alpha = m.captured(4);
        bool ok = false;
        const double a = alpha.endsWith('%') ? alpha.chopped(1).toDouble(&ok) / 100 : alpha.toDouble(&ok);
        if (!ok || !(a >= 0 && a <= 1))
            return {};
        out += QStringLiteral("%1").arg(qRound(a * 255), 2, 16, QChar('0'));
    }
    return out;
}

QStringList ClipboardHistory::categorize(const Observation &observation) {
    if (observation.type == "image")
        return {"image"};
    const QStringList files = filePaths(observation.text);
    if (!files.isEmpty())
        return files.size() == 1 && isImagePath(files.first()) ? QStringList{"file", "image"} : QStringList{"file"};
    const QString t = observation.text.trimmed();
    static const QRegularExpression mail("^mailto:\\S+$", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression link("^[a-z][a-z0-9+.-]*://\\S+$", QRegularExpression::CaseInsensitiveOption);
    if (mail.match(t).hasMatch())
        return {"link", "email"};
    if (link.match(t).hasMatch())
        return {"link"};
    if (!colorHex(t).isEmpty())
        return {"color"};
    return {"text"};
}

QString ClipboardHistory::primaryCategory(const Entry &entry) {
    for (const char *category : {"email", "color", "image", "file", "link", "text"})
        if (entry.categories.contains(QLatin1String(category)))
            return QString::fromLatin1(category);
    return "text";
}

ClipboardHistory::Added ClipboardHistory::add(const QList<Entry> &entries, const Observation &observation, qint64 nowMs,
                                              const QString &id, bool self) {
    Added out{entries, std::nullopt, false};
    if (observation.type == "text" && observation.text.trimmed().isEmpty())
        return out;
    for (int i = 0; i < out.entries.size(); ++i) {
        if (out.entries[i].hash != observation.hash)
            continue;
        Entry e = out.entries.takeAt(i);
        e.updatedAt = nowMs;
        if (!self) {
            e.copyCount = std::max(1, e.copyCount) + 1;
            if (observation.source)
                e.source = observation.source;
        }
        out.entries.prepend(e);
        out.entry = e;
        return out;
    }
    Entry entry;
    entry.id = id;
    entry.type = observation.type;
    entry.hash = observation.hash;
    entry.mime = !observation.mime.isEmpty() ? observation.mime
                 : observation.type == "image" ? QStringLiteral("image/png")
                                               : QStringLiteral("text/plain");
    entry.bytes = observation.bytes;
    entry.categories = categorize(observation);
    entry.source = observation.source;
    entry.createdAt = nowMs;
    entry.updatedAt = nowMs;
    entry.text = observation.text;
    entry.path = observation.path;
    out.entries.prepend(entry);
    out.entry = entry;
    out.added = true;
    return out;
}

int ClipboardHistory::durationDays(const QString &duration) { return durations().value(duration, 7); }

ClipboardHistory::Pruned ClipboardHistory::prune(const QList<Entry> &entries, qint64 nowMs, const QString &duration) {
    const int days = durationDays(duration);
    const qint64 cutoff = days ? nowMs - qint64(days) * 86400000 : std::numeric_limits<qint64>::min();
    Pruned out;
    int unpinned = 0;
    for (const Entry &e : entries) {
        const bool keep = e.pinned.has_value() || (e.updatedAt >= cutoff && unpinned < MaxEntries);
        if (keep && !e.pinned)
            ++unpinned;
        (keep ? out.entries : out.removed) << e;
    }
    return out;
}

QStringList ClipboardHistory::orphanedPaths(const QList<Entry> &removed, const QList<Entry> &kept) {
    QSet<QString> used;
    for (const Entry &e : kept)
        if (!e.path.isEmpty())
            used.insert(e.path);
    QStringList out;
    for (const Entry &e : removed)
        if (!e.path.isEmpty() && !used.contains(e.path) && !out.contains(e.path))
            out << e.path;
    return out;
}

QString ClipboardHistory::title(const Entry &entry) {
    if (entry.type == "image")
        return Text::tr("Image");
    const QStringList files = filePaths(entry.text);
    if (files.size() == 1) {
        const QString name = QFileInfo(files.first()).fileName();
        return name.isEmpty() ? files.first() : name;
    }
    if (files.size() > 1)
        return Text::tr("%n Files", "", int(files.size()));
    static const QRegularExpression space("\\s+");
    const QString line = entry.text.left(400).replace(space, " ").trimmed();
    return line.size() > 200 ? line.left(200) + QStringLiteral("…") : line;
}

bool ClipboardHistory::matches(const Entry &entry, const QString &needle, const QString &filter) {
    if (!filter.isEmpty() && filter != "all" && !entry.categories.contains(filter))
        return false;
    if (needle.isEmpty())
        return true;
    const QString hay = (entry.type == "image" ? QStringLiteral("image ") + Text::tr("Image") + " "
                                               : entry.text.left(SearchLimit) + " ")
                        + (entry.source ? entry.source->name : QString());
    return hay.contains(needle, Qt::CaseInsensitive);
}

QList<ClipboardHistory::Entry> ClipboardHistory::setPinned(const QList<Entry> &entries, const QString &id, bool pin) {
    int max = -1;
    for (const Entry &e : entries)
        if (e.pinned)
            max = std::max(max, *e.pinned);
    QList<Entry> out = entries;
    for (Entry &e : out)
        if (e.id == id)
            e.pinned = pin ? std::optional<int>(max + 1) : std::nullopt;
    return out;
}

bool ClipboardHistory::isIgnoredSource(const std::optional<Source> &source, const QStringList &ignored) {
    if (!source || source->appId.isEmpty())
        return false;
    return std::any_of(ignored.begin(), ignored.end(),
                       [&](const QString &app) { return app.compare(source->appId, Qt::CaseInsensitive) == 0; });
}

QString ClipboardHistory::glyph(const QString &category) {
    if (category == "link")
        return QStringLiteral(u"\uf0c1");
    if (category == "email")
        return QStringLiteral(u"\uf0e0");
    if (category == "image")
        return QStringLiteral(u"\uf03e");
    if (category == "file")
        return QStringLiteral(u"\uf15b");
    if (category == "color")
        return QStringLiteral(u"\uf1fc");
    return QStringLiteral(u"\uf15c");
}

QString ClipboardHistory::typeLabel(const QString &category) {
    if (category == "link")
        return Text::tr("Link");
    if (category == "email")
        return Text::tr("Email");
    if (category == "image")
        return Text::tr("Image");
    if (category == "file")
        return Text::tr("File");
    if (category == "color")
        return Text::tr("Color");
    return Text::tr("Text");
}

ClipboardHistory::Detail ClipboardHistory::detail(const Entry &entry) {
    Detail d;
    d.category = primaryCategory(entry);
    auto add = [&](const QString &label, const QString &value) {
        if (!value.isEmpty())
            d.info << qMakePair(label, value);
    };
    add(Text::tr("Source"), entry.source ? (entry.source->name.isEmpty() ? entry.source->appId : entry.source->name) : QString());
    add(Text::tr("Content type"), typeLabel(d.category));
    if (entry.type == "text") {
        const bool truncated = entry.bytes >= InlineTextLimit;
        add(Text::tr("Characters"), truncated ? formatBytes(entry.bytes) : QLocale().toString(entry.text.size()));
        if (!truncated)
            add(Text::tr("Words"), QLocale().toString(words(entry.text)));
    } else {
        add(Text::tr("Image size"), formatBytes(entry.bytes));
    }
    add(Text::tr("Times copied"), QLocale().toString(std::max(1, entry.copyCount)));
    add(Text::tr("Last copied"), formatDate(entry.updatedAt));
    add(Text::tr("First copied"), formatDate(entry.createdAt));
    const QStringList files = entry.type == "text" ? filePaths(entry.text) : QStringList();
    if (entry.type == "text")
        d.text = files.isEmpty() ? entry.text.left(SearchLimit) : files.join('\n');
    d.image = entry.type == "image" ? entry.path : files.size() == 1 && isImagePath(files.first()) ? files.first() : QString();
    if (d.category == "color")
        d.color = colorHex(entry.text);
    return d;
}

QJsonObject ClipboardHistory::toJson(const Entry &entry) {
    QJsonObject o{{"id", entry.id},
                  {"type", entry.type},
                  {"hash", entry.hash},
                  {"mime", entry.mime},
                  {"bytes", double(entry.bytes)},
                  {"categories", QJsonArray::fromStringList(entry.categories)},
                  {"source", entry.source ? QJsonValue(QJsonObject{{"appId", entry.source->appId}, {"name", entry.source->name}})
                                          : QJsonValue(QJsonValue::Null)},
                  {"copyCount", entry.copyCount},
                  {"createdAt", double(entry.createdAt)},
                  {"updatedAt", double(entry.updatedAt)},
                  {"pinned", entry.pinned ? QJsonValue(*entry.pinned) : QJsonValue(QJsonValue::Null)}};
    if (entry.type == "text")
        o.insert("text", entry.text);
    if (!entry.path.isEmpty())
        o.insert("path", entry.path);
    return o;
}

std::optional<ClipboardHistory::Entry> ClipboardHistory::fromJson(const QJsonObject &o) {
    const QString type = o.value("type").toString();
    if (!o.value("id").isString() || !o.value("hash").isString() || (type != "text" && type != "image"))
        return std::nullopt;
    if (type == "image" && o.value("path").toString().isEmpty())
        return std::nullopt;
    Entry e;
    e.id = o.value("id").toString();
    e.type = type;
    e.text = o.value("text").toString();
    e.path = o.value("path").toString();
    e.mime = o.value("mime").toString();
    e.hash = o.value("hash").toString();
    e.bytes = qint64(o.value("bytes").toDouble());
    for (const QJsonValue &c : o.value("categories").toArray())
        e.categories << c.toString();
    if (e.categories.isEmpty())
        e.categories = categorize(Observation{e.type, e.text, e.path, e.mime, e.hash, e.bytes});
    const QJsonObject source = o.value("source").toObject();
    if (!source.isEmpty())
        e.source = Source{source.value("appId").toString(), source.value("name").toString()};
    e.copyCount = std::max(1, o.value("copyCount").toInt(1));
    e.createdAt = qint64(o.value("createdAt").toDouble());
    e.updatedAt = o.value("updatedAt").isDouble() ? qint64(o.value("updatedAt").toDouble()) : e.createdAt;
    if (o.value("pinned").isDouble())
        e.pinned = o.value("pinned").toInt();
    return e;
}

std::optional<ClipboardHistory::Observation> ClipboardHistory::parseObservation(const QByteArray &line) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(line, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return std::nullopt;
    const QJsonObject o = document.object();
    Observation obs;
    obs.type = o.value("type").toString();
    obs.text = o.value("text").toString();
    obs.path = o.value("path").toString();
    obs.mime = o.value("mime").toString();
    obs.hash = o.value("hash").toString();
    obs.bytes = qint64(o.value("bytes").toDouble());
    if ((obs.type != "text" && obs.type != "image") || obs.hash.isEmpty() || (obs.type == "image" && obs.path.isEmpty()))
        return std::nullopt;
    return obs;
}
