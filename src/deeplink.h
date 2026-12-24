#pragma once

#include <QHash>
#include <QString>
#include <optional>

// omago:// links, which a browser, a note or another app opens through
// `omago deeplink <url>` (the omago-deeplink.desktop handler):
//
//   omago://search?query=<text>                 the search, with the text typed
//   omago://run/<command id>[?arguments=<json>] a command, with its arguments
//                                               by name ({"city": "Oslo"})
//
// A link may come from any web page, so the launcher asks before running
// anything but opening an app, a view or a link.
namespace Deeplink {

constexpr qsizetype MaxLength = 32 * 1024;
const QString Scheme = QStringLiteral("omago");

struct Link {
    enum class Kind { Search, Run };
    Kind kind = Kind::Search;
    QString id;                          // a run's command
    QString query;                       // a search's text
    QHash<QString, QString> arguments = {}; // a run's, by name
};

// What a link asks for, or nothing, with what is wrong with it in `error`.
std::optional<Link> parse(const QString &url, QString *error);

// The link that runs a command, as Copy Deeplink copies it.
QString forCommand(const QString &id, const QHash<QString, QString> &arguments = {});
QString forSearch(const QString &query);

} // namespace Deeplink
