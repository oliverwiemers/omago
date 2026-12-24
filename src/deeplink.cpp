#include "deeplink.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>

namespace {

QString encoded(const QString &text) { return QString::fromLatin1(QUrl::toPercentEncoding(text)); }

// A query's value, with + as a space, as a browser's form writes it.
QString value(const QUrlQuery &query, const QString &key) {
    QString text = query.queryItemValue(key, QUrl::FullyEncoded);
    text.replace('+', ' ');
    return QUrl::fromPercentEncoding(text.toUtf8());
}

} // namespace

std::optional<Deeplink::Link> Deeplink::parse(const QString &text, QString *error) {
    if (text.size() > MaxLength) {
        *error = QStringLiteral("the link is too long");
        return std::nullopt;
    }
    const QUrl url(text.trimmed());
    if (!url.isValid() || url.scheme().compare(Scheme, Qt::CaseInsensitive) != 0) {
        *error = QStringLiteral("'%1' is no omago:// link").arg(text.left(200));
        return std::nullopt;
    }
    const QString what = url.host().toLower();
    const QUrlQuery query(url);
    Link link;
    if (what == "search") {
        link.kind = Link::Kind::Search;
        link.query = value(query, QStringLiteral("query"));
        if (link.query.isEmpty()) {
            // omago://search/some%20text
            QString path = url.path(QUrl::FullyDecoded);
            if (path.startsWith('/'))
                path.remove(0, 1);
            link.query = path;
        }
        return link;
    }
    if (what == "run") {
        link.kind = Link::Kind::Run;
        QString path = url.path(QUrl::FullyDecoded);
        if (path.startsWith('/'))
            path.remove(0, 1);
        link.id = path;
        if (link.id.isEmpty()) {
            *error = QStringLiteral("the link names no command: omago://run/<command id>");
            return std::nullopt;
        }
        const QString arguments = value(query, QStringLiteral("arguments"));
        if (!arguments.isEmpty()) {
            QJsonParseError parsed;
            const QJsonDocument document = QJsonDocument::fromJson(arguments.toUtf8(), &parsed);
            if (parsed.error != QJsonParseError::NoError || !document.isObject()) {
                *error = QStringLiteral("the link's arguments should be a JSON object, as {\"name\": \"value\"}");
                return std::nullopt;
            }
            const QJsonObject object = document.object();
            for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
                if (!it->isString() && !it->isDouble() && !it->isBool()) {
                    *error = QStringLiteral("the link's argument %1 should be a text").arg(it.key());
                    return std::nullopt;
                }
                link.arguments.insert(it.key(), it->isString() ? it->toString() : it->toVariant().toString());
            }
        }
        return link;
    }
    *error = QStringLiteral("omago://%1 is no link Omago knows; there are omago://search and omago://run").arg(what);
    return std::nullopt;
}

QString Deeplink::forCommand(const QString &id, const QHash<QString, QString> &arguments) {
    QString url = Scheme + QStringLiteral("://run/") + encoded(id);
    if (!arguments.isEmpty()) {
        QJsonObject object;
        QStringList names = arguments.keys();
        std::sort(names.begin(), names.end());
        for (const QString &name : names)
            object.insert(name, arguments.value(name));
        url += QStringLiteral("?arguments=")
               + encoded(QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)));
    }
    return url;
}

QString Deeplink::forSearch(const QString &query) { return Scheme + QStringLiteral("://search?query=") + encoded(query); }
