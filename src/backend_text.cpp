// The text view: what can be done with a piece of text (the selection, a
// Clipboard History entry, what was typed), and `omago selection`, which
// reads what's selected in the window in front.
#include "backend.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QPointer>
#include <QRegularExpression>

#include "clipboardstore.h"
#include "hyprland.h"
#include "platform.h"
#include "quicklinks.h"
#include "textactions.h"

const QString Backend::TextPrefix = QStringLiteral("text:");
const QString Backend::TypedTextId = QStringLiteral("typed-text");

namespace {

// The text view lists a web search only for text short enough to be one.
constexpr int SearchableLength = 300;
// A transform's result is shown in its row's subtitle up to this long.
constexpr int PreviewLength = 80;

const QString SearchPrefix = QStringLiteral("search:");

// The types the clipboard watcher keeps, as its capture script picks them:
// a picture, else text. Put back as they were after the copy shortcut.
QString keptType(const QStringList &types) {
    for (const QString &type : types)
        if (type == "image/png" || type == "image/jpeg" || type == "image/webp" || type == "image/gif" || type == "image/bmp")
            return type;
    if (types.contains("text/uri-list"))
        return QStringLiteral("text/uri-list");
    for (const QString &type : types)
        if (type.startsWith("text/") || type == "UTF8_STRING" || type == "STRING" || type == "TEXT")
            return QStringLiteral("text/plain");
    return {};
}

bool offersText(const QStringList &types) {
    for (const QString &type : types)
        if (type.startsWith("text/") || type == "UTF8_STRING" || type == "STRING" || type == "TEXT")
            return true;
    return false;
}

} // namespace

View Backend::textView(const QString &text, bool fromSelection) {
    View view;
    view.kind = QStringLiteral("text");
    view.title = fromSelection ? tr("Selection") : tr("Text");
    view.subject = text;
    view.subjectKind = TextActions::kindOf(text);
    view.fromSelection = fromSelection;
    return view;
}

void Backend::setSubject(const View &view) {
    if (view.kind != "text" && view.kind != "translate") {
        m_subject.reset();
        return;
    }
    m_subject = TextSubject{view.subject, view.subjectKind.isEmpty() ? TextActions::kindOf(view.subject) : view.subjectKind,
                            view.fromSelection, view.language, view.kind == "translate"};
}

bool Backend::isTerminalClass(const QString &windowClass) {
    const QString c = windowClass.toLower();
    for (const char *name : {"alacritty", "kitty", "wezterm", "ghostty", "konsole", "gnome-terminal", "gnome.terminal",
                             "ptyxis", "herdr", "terminal", "xterm", "urxvt", "st-256color", "tilix", "terminator"})
        if (c.contains(QLatin1String(name)))
            return true;
    return c == "foot" || c == "footclient" || c == "st";
}

void Backend::readSelection(bool fallback, std::function<void(const Subject &subject)> done) {
    if (!m_platform) {
        done({});
        return;
    }
    QPointer<Backend> self(this);
    m_platform->run("wl-paste", {"--primary", "--list-types"}, QByteArray(),
                    [self, fallback, done](int code, const QByteArray &output, const QByteArray &) {
                        if (!self)
                            return;
                        const QStringList types =
                            code == 0 ? QString::fromUtf8(output).split('\n', Qt::SkipEmptyParts) : QStringList();
                        auto none = [self, fallback, done] {
                            if (fallback)
                                self->copyFallback(done);
                            else
                                done({});
                        };
                        if (!offersText(types))
                            return none();
                        const bool files = types.contains("text/uri-list");
                        self->m_platform->run(
                            "wl-paste", {"--primary", "--no-newline", "--type", files ? "text/uri-list" : "text"}, QByteArray(),
                            [self, files, none, done](int code, const QByteArray &output, const QByteArray &) {
                                if (!self)
                                    return;
                                const QString text = code == 0 ? QString::fromUtf8(output) : QString();
                                if (text.trimmed().isEmpty())
                                    return none();
                                done({text, TextActions::kindOf(text, files ? "text/uri-list" : "text/plain")});
                            });
                    });
}

void Backend::copyFallback(std::function<void(const Subject &subject)> done) {
    if (!m_hyprland || !m_hyprland->available() || !m_platform) {
        done({});
        return;
    }
    QPointer<Backend> self(this);
    m_hyprland->request("j/activewindow", [self, done](bool ok, const QByteArray &reply) {
        if (!self)
            return;
        const QString windowClass = ok ? QJsonDocument::fromJson(reply).object().value("class").toString() : QString();
        // Ctrl+C stops a terminal's program, and a window Omago can't name
        // might be one.
        if (windowClass.isEmpty() || isTerminalClass(windowClass)) {
            done({});
            return;
        }
        // What the clipboard holds now, to put back after the copy.
        self->m_platform->run("wl-paste", {"--list-types"}, QByteArray(), [self, done](int code, const QByteArray &output, const QByteArray &) {
            if (!self)
                return;
            const QString type = code == 0 ? keptType(QString::fromUtf8(output).split('\n', Qt::SkipEmptyParts)) : QString();
            auto copyNow = [self, done](const QString &type, const QByteArray &before) {
                if (!self)
                    return;
                const int number = ++self->m_copyNumber;
                auto finish = [self, number, type, before, done](const QString &text) {
                    if (!self || !self->m_awaitedCopy || self->m_awaitedCopy->number != number)
                        return;
                    self->m_awaitedCopy.reset();
                    // The clipboard as it was: an Omago copy, which the
                    // history counts as none.
                    if (!text.isEmpty()) {
                        if (!type.isEmpty() && !before.isEmpty())
                            self->copyData(before, type, false);
                        else
                            self->m_platform->run("wl-copy", {"--clear"}, QByteArray(), [](int, const QByteArray &, const QByteArray &) {});
                    }
                    done(text.trimmed().isEmpty() ? Subject{} : Subject{text, TextActions::kindOf(text)});
                };
                self->m_awaitedCopy = AwaitedCopy{number, finish};
                if (!self->start({"wtype", "-M", "ctrl", "-k", "c", "-m", "ctrl"})) {
                    finish(QString());
                    return;
                }
                // Nothing selected copies nothing, and no copy comes. With
                // Clipboard History off nothing watches for it either: the
                // clipboard is asked once whether it changed.
                QPointer<Backend> again(self);
                self->m_platform->later(CopyFallbackMs, [again, finish, type, before] {
                    if (!again)
                        return;
                    again->m_platform->run("wl-paste", {"--no-newline", "--type", "text"}, QByteArray(),
                                           [finish, type, before](int code, const QByteArray &output, const QByteArray &) {
                                               const bool changed = code == 0 && !output.isEmpty()
                                                                    && (output != before || type.isEmpty());
                                               finish(changed ? QString::fromUtf8(output) : QString());
                                           });
                });
            };
            if (type.isEmpty())
                return copyNow(QString(), QByteArray());
            self->m_platform->run("wl-paste", {"--no-newline", "--type", type}, QByteArray(),
                                  [copyNow, type](int code, const QByteArray &output, const QByteArray &) {
                                      copyNow(type, code == 0 ? output : QByteArray());
                                  });
        });
    });
}

bool Backend::takeAwaitedCopy(const ClipboardHistory::Observation &observation) {
    if (!m_awaitedCopy || observation.initial)
        return false;
    QString text = observation.type == "text" ? observation.text : QString();
    // A long copy arrives as a file of its own, which nothing keeps now.
    if (!observation.path.isEmpty() && m_sources.clipboard && m_sources.clipboard->owns(observation.path)) {
        QFile file(observation.path);
        if (observation.type == "text" && file.open(QIODevice::ReadOnly))
            text = QString::fromUtf8(file.readAll());
        file.close();
        bool kept = false;
        for (const ClipboardHistory::Entry &entry : m_sources.clipboard->entries())
            kept = kept || entry.path == observation.path;
        if (!kept)
            QFile::remove(observation.path);
    }
    const auto done = m_awaitedCopy->done;
    done(text);
    return true;
}

Outcome Backend::openSelection() {
    QPointer<Backend> self(this);
    readSelection(false, [self](const Subject &subject) {
        if (!self)
            return;
        if (subject.text.isEmpty()) {
            emit self->failed(tr("Nothing is selected"));
            return;
        }
        emit self->subjectReady(textView(subject.text, true));
    });
    return {};
}

Outcome Backend::openClipboardText() {
    if (!m_platform)
        return failure(tr("The clipboard can't be read"));
    QPointer<Backend> self(this);
    m_platform->run("wl-paste", {"--no-newline", "--type", "text"}, QByteArray(),
                    [self](int code, const QByteArray &output, const QByteArray &) {
                        if (!self)
                            return;
                        const QString text = code == 0 ? QString::fromUtf8(output) : QString();
                        if (text.trimmed().isEmpty()) {
                            emit self->failed(tr("The clipboard holds no text"));
                            return;
                        }
                        emit self->subjectReady(textView(text, false));
                    });
    return {};
}

QList<RootSearch::Candidate> Backend::textRows() const {
    QList<RootSearch::Candidate> rows;
    if (!m_subject)
        return rows;
    const QString &text = m_subject->text;
    auto row = [&](const QString &what, const QString &title, const QString &glyph, const QStringList &keywords = {}) {
        RootSearch::Candidate c;
        c.id = TextPrefix + what;
        c.type = QStringLiteral("command");
        c.kind = QStringLiteral("text");
        c.title = title;
        c.glyph = glyph;
        c.keywords = keywords;
        return c;
    };
    if (m_subject->kind == "files") {
        const QStringList paths = TextActions::paths(text);
        RootSearch::Candidate open = row("open-files", paths.size() == 1 ? tr("Open") : tr("Open %n Files", "", int(paths.size())),
                                         QStringLiteral(u"\uf08e"), {"open", "files"});
        open.subtitle = paths.size() == 1 ? Files::shortPath(paths.first(), fileHome()) : QString();
        rows << open;
        rows << row("show-files", tr("Show in File Manager"), QStringLiteral(u"\uf07c"), {"show", "folder", "reveal"});
        rows << row("copy-paths", paths.size() == 1 ? tr("Copy Path") : tr("Copy Paths"), QStringLiteral(u"\uf0c5"),
                    {"copy", "path"});
        return rows;
    }
    if (m_subject->kind == "link") {
        RootSearch::Candidate open = row("open-link", tr("Open Link"), QStringLiteral(u"\uf08e"), {"open", "link", "browser", "url"});
        open.subtitle = Quicklinks::typedUrl(text.trimmed()).value_or(text.trimmed());
        rows << open;
    }
    for (const TextActions::Transform &t : TextActions::transforms()) {
        if (!TextActions::applies(t.id, text))
            continue;
        QStringList keywords = t.keywords;
        if (t.english != t.title)
            keywords << t.english;
        RootSearch::Candidate c = row(t.id, t.title, t.glyph, keywords);
        c.subtitle = TextActions::preview(TextActions::apply(t.id, text), PreviewLength);
        rows << c;
    }
    // Into the user's language, unless it is code to decode.
    if (m_subject->kind == "text" && m_config.translate && text.size() <= Translation::MaxLength
        && !TextActions::applies("json", text) && !TextActions::applies("base64-decode", text)) {
        RootSearch::Candidate translate =
            row("translate", tr("Translate"), QStringLiteral(u"\uf1ab"), {"translate", "translation", "language", "google"});
        translate.subtitle = tr("To %1").arg(Translation::name(translationTarget()));
        rows << translate;
    }
    // What AI can do with it.
    rows += aiTextRows();
    if (m_subject->kind == "text") {
        rows << row("save-snippet", tr("Save as Snippet"), QStringLiteral(u"\uf036"), {"snippet", "save", "keep"});
        if (m_config.notes) {
            RootSearch::Candidate note = row("daily-note", tr("Add to Daily Note"), QStringLiteral(u"\uf249"),
                                             {"note", "notes", "daily", "journal", "capture"});
            note.subtitle = Files::shortPath(notePath(), fileHome());
            rows << note;
        }
        if (text.size() <= SearchableLength) {
            const QString query = text.simplified();
            QList<RootSearch::Candidate> searches = fallbackRows(query);
            if (searches.isEmpty())
                searches = RootSearch::fallbacks(query);
            for (const RootSearch::Candidate &search : searches) {
                RootSearch::Candidate c = row(SearchPrefix + search.id, search.title, search.glyph, search.keywords);
                c.icon = search.icon;
                c.subtitle = query;
                rows << c;
            }
        }
    }
    return rows;
}

QList<RootSearch::Section> Backend::textSections(const QString &query, const RootSearch::Context &ctx) const {
    const QList<RootSearch::Candidate> rows = textRows();
    if (rows.isEmpty())
        return {};
    if (!query.trimmed().isEmpty())
        return RootSearch::kindSections(rows, QStringLiteral("text"), QStringLiteral("results"), query, ctx);
    // What fits this text first: its link or files, a decoding that means
    // something only here, then the rest.
    static const QStringList fitting{"open-link", "open-files", "show-files", "copy-paths",
                                     "json",      "base64-decode", "url-decode", "translate"};
    RootSearch::Section suggestions{QStringLiteral("suggestions"), tr("Suggestions"), {}};
    RootSearch::Section ai{QStringLiteral("ai"), tr("AI"), {}};
    RootSearch::Section transforms{QStringLiteral("transform"), tr("Transform"), {}};
    RootSearch::Section searches{QStringLiteral("search"), tr("Search"), {}};
    // A sentence is offered for translation first; a word or an identifier
    // has it among the searches.
    const bool words = m_subject && m_subject->text.trimmed().contains(QRegularExpression("\\s"));
    for (const RootSearch::Candidate &c : rows) {
        const QString what = c.id.mid(TextPrefix.size());
        if (what == "translate" && !words)
            searches.rows.prepend(c);
        else if (what.startsWith(QLatin1String("ai:")))
            ai.rows << c;
        else if (fitting.contains(what))
            suggestions.rows << c;
        else if (what.startsWith(SearchPrefix) || what == "save-snippet" || what == "daily-note")
            searches.rows << c;
        else
            transforms.rows << c;
    }
    // Prose has AI first; a word, or code to decode, its transforms.
    const bool prose = words && std::all_of(suggestions.rows.cbegin(), suggestions.rows.cend(), [](const RootSearch::Candidate &c) {
                           return c.id == TextPrefix + "translate";
                       });
    QList<RootSearch::Section> out;
    for (const RootSearch::Section &section :
         prose ? QList<RootSearch::Section>{suggestions, ai, transforms, searches}
               : QList<RootSearch::Section>{suggestions, transforms, ai, searches})
        if (!section.rows.isEmpty())
            out << section;
    return out;
}

std::optional<RootSearch::Candidate> Backend::textCandidate(const QString &id) const {
    for (const RootSearch::Candidate &c : textRows())
        if (c.id == id)
            return c;
    return std::nullopt;
}

QString Backend::textResult(const QString &id) const {
    if (!m_subject)
        return {};
    const QString what = id.mid(TextPrefix.size());
    if (what == "copy-paths" || what == "open-files" || what == "show-files")
        return TextActions::paths(m_subject->text).join('\n');
    if (TextActions::transform(what))
        return TextActions::apply(what, m_subject->text);
    return m_subject->text;
}

QList<RootSearch::Action> Backend::textActions(const RootSearch::Candidate &c) const {
    if (!m_subject)
        return {};
    // An AI command's row.
    if (c.id.startsWith(TextPrefix + QLatin1String("ai:"))) {
        RootSearch::Candidate command = c;
        command.kind = QStringLiteral("ai-command");
        return aiActions(command);
    }
    const QString what = c.id.mid(TextPrefix.size());
    const QString app = RootSearch::appName(appEntries(), m_activeClass);
    const RootSearch::Action copy{"copy", tr("Copy to Clipboard"), "", "primary", QStringLiteral(u"\uf0c5")};
    const RootSearch::Action paste{"paste", app.isEmpty() ? tr("Paste to Active App") : tr("Paste to %1").arg(app), "", "primary",
                                   QStringLiteral(u"\uf0ea")};
    QList<RootSearch::Action> list;
    const auto transform = TextActions::transform(what);
    if (transform && transform->report) {
        list << copy << paste;
    } else if (transform) {
        // The selection is still selected in the window behind, so a paste
        // puts the result in its place.
        if (m_subject->fromSelection)
            list << RootSearch::Action{"paste", tr("Replace Selection"), "", "primary", QStringLiteral(u"\uf0ea")};
        else
            list << paste;
        list << copy;
        list << RootSearch::Action{"text-actions", tr("Keep Transforming"), "Tab", "primary", QStringLiteral(u"\uf0e2")};
    } else if (what == "open-link") {
        list << RootSearch::Action{"open", tr("Open Link"), "", "primary", QStringLiteral(u"\uf08e")};
        list << RootSearch::Action{"copy", tr("Copy Link"), "", "primary", QStringLiteral(u"\uf0c5")};
    } else if (what == "copy-paths") {
        list << copy << paste;
    } else {
        list << RootSearch::Action{"open", c.title, "", "primary", c.glyph};
    }
    if (!list.isEmpty())
        list[0].shortcut = QStringLiteral("↵");
    if (list.size() > 1 && list[1].shortcut.isEmpty())
        list[1].shortcut = QStringLiteral("Ctrl ↵");
    return list;
}

Outcome Backend::textAction(const RootSearch::Candidate &c, const QString &action) {
    if (!m_subject)
        return failure(tr("The text is gone"));
    const QString what = c.id.mid(TextPrefix.size());
    const QString text = m_subject->text;
    Outcome done;
    done.close = true;
    if (what.startsWith(SearchPrefix))
        return perform(what.mid(SearchPrefix.size()), QStringLiteral("open"), text.simplified());
    if (what.startsWith(QLatin1String("ai:"))) {
        RootSearch::Candidate command = c;
        command.kind = QStringLiteral("ai-command");
        return aiAction(command, action, QString(), {});
    }
    if (what == "translate") {
        Outcome next;
        next.push = translateView(text, QString(), m_subject->fromSelection);
        return next;
    }
    if (what == "daily-note")
        return addToNote(text);
    if (what == "save-snippet") {
        View form = snippetForm(tr("Create Snippet"), QStringLiteral("builtin:create-snippet"), QString());
        form.fields.insert(QStringLiteral("text"), text);
        Outcome ask;
        ask.push = form;
        return ask;
    }
    if (what == "open-link") {
        const QString url = Quicklinks::typedUrl(text.trimmed()).value_or(text.trimmed());
        if (action == "copy") {
            copy(url);
            done.hud = tr("Copied to Clipboard");
            return done;
        }
        QString error;
        if (!openPrivately(url, &error))
            return failure(tr("The browser could not be opened"), error);
        return done;
    }
    const QStringList paths = TextActions::paths(text);
    if (what == "open-files") {
        for (const QString &path : paths)
            if (!start({"xdg-open", path}))
                return failure(tr("%1 could not be started").arg("xdg-open"));
        return done;
    }
    if (what == "show-files") {
        if (paths.isEmpty() || !showInFileManager(paths.first()))
            return failure(tr("The file manager could not be opened"));
        return done;
    }
    const QString result = textResult(c.id);
    if (action == "text-actions") {
        Outcome next;
        View view = textView(result, m_subject->fromSelection);
        view.title = tr("Text");
        next.push = view;
        return next;
    }
    if (action == "copy") {
        copy(result);
        done.hud = tr("Copied to Clipboard");
        return done;
    }
    if (action == "paste" || action == "open") {
        paste(result);
        return done;
    }
    return failure(tr("Unknown action %1").arg(action));
}

std::optional<ClipboardHistory::Detail> Backend::textDetail(const QString &id) const {
    if (!m_subject || !textCandidate(id))
        return std::nullopt;
    const QString shown = textResult(id);
    ClipboardHistory::Detail detail;
    detail.category = QStringLiteral("text");
    detail.text = shown;
    const TextActions::Counts counts = TextActions::count(shown);
    const QLocale locale;
    detail.info << qMakePair(tr("Characters"), locale.toString(counts.characters));
    detail.info << qMakePair(tr("Words"), locale.toString(counts.words));
    detail.info << qMakePair(tr("Lines"), locale.toString(counts.lines));
    return detail;
}
