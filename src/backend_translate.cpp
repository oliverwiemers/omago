// Translations by Google Translate's keyless endpoint: the root's card for a
// query that names a language ("hello in german"), and the translate view
// for a text from the text view. The text goes to curl on its standard
// input, as a POST body; the address holds only the two languages. What
// was translated stays in memory, never on disk.
#include "backend.h"

#include <QLocale>
#include <QPointer>

#include "platform.h"
#include "textactions.h"

const QString Backend::TranslationId = QStringLiteral("translation");
const QString Backend::TranslatePrefix = QStringLiteral("translate:");

namespace {

const QString ResultId = QStringLiteral("translate:result");
const QString ToPrefix = QStringLiteral("translate:to:");
// A translation is shown in its row up to this long; the pane has it all.
constexpr int PreviewLength = 80;
const QString Service = QStringLiteral("Google Translate");
const QString Glyph = QStringLiteral(u"\uf1ab");

} // namespace

View Backend::translateView(const QString &text, const QString &language, bool fromSelection) {
    View view;
    view.kind = QStringLiteral("translate");
    view.title = tr("Translate");
    view.subject = text;
    view.subjectKind = QStringLiteral("text");
    view.fromSelection = fromSelection;
    view.language = language;
    return view;
}

QString Backend::translationTarget() const {
    if (!m_config.translateLanguage.trimmed().isEmpty())
        if (const auto code = Translation::find(m_config.translateLanguage, true))
            return *code;
    return Translation::codeFor(QLocale());
}

QString Backend::translationKey(const Translation::Request &request) const {
    // A request without a language follows the user's, which may change.
    const QString target = request.target.isEmpty() ? '*' + translationTarget() : request.target;
    return target + QChar(0x1f) + request.text;
}

const Backend::TranslationEntry *Backend::translation(const Translation::Request &request) const {
    const QString key = translationKey(request);
    for (const TranslationEntry &entry : m_translations)
        if (entry.key == key)
            return &entry;
    return nullptr;
}

Backend::TranslationEntry *Backend::translationByKey(const QString &key) {
    for (TranslationEntry &entry : m_translations)
        if (entry.key == key)
            return &entry;
    return nullptr;
}

std::optional<Translation::Request> Backend::rootTranslation(const QString &query) const {
    if (!m_config.translate || !m_config.translateInline)
        return std::nullopt;
    const auto request = Translation::parse(query);
    // What the calculator answers is its own ("10 usd in eur").
    if (!request || calculate(query))
        return std::nullopt;
    return request;
}

std::optional<Translation::Request> Backend::viewTranslation() const {
    if (!m_config.translate || !m_subject || !m_subject->translating)
        return std::nullopt;
    return Translation::Request{m_subject->text, m_subject->language};
}

void Backend::prepareTranslation(const View &view, const QString &query) {
    std::optional<Translation::Request> want;
    bool now = false;
    if (view.kind == "root") {
        want = rootTranslation(query);
    } else if (view.kind == "translate" && m_config.translate) {
        // Asked for on purpose: at once.
        want = Translation::Request{view.subject, view.language};
        now = true;
    }
    if (!want || want->text.trimmed().isEmpty() || translation(*want)) {
        m_translationTimer.stop();
        m_translationAsk.reset();
        return;
    }
    if (now) {
        m_translationTimer.stop();
        m_translationAsk.reset();
        fetchTranslation(*want);
        return;
    }
    // A pause after the last key, so only what was meant is sent.
    if (m_translationAsk && translationKey(*m_translationAsk) == translationKey(*want) && m_translationTimer.isActive())
        return;
    m_translationAsk = want;
    m_translationTimer.start(TranslateDebounceMs);
}

void Backend::fetchTranslation(const Translation::Request &request) {
    const QString key = translationKey(request);
    if (translationByKey(key))
        return;
    TranslationEntry entry;
    entry.key = key;
    entry.text = request.text;
    entry.automatic = request.target.isEmpty();
    entry.target = entry.automatic ? translationTarget() : request.target;
    if (request.text.size() > Translation::MaxLength) {
        entry.done = entry.failed = true;
        entry.error = tr("Google Translate takes up to %L1 characters").arg(Translation::MaxLength);
    }
    m_translations << entry;
    while (m_translations.size() > KeptTranslations)
        m_translations.removeFirst();
    if (entry.failed)
        emit changed();
    else
        runTranslation(key, entry.target);
}

void Backend::runTranslation(const QString &key, const QString &target) {
    TranslationEntry *entry = translationByKey(key);
    if (!entry || !m_platform)
        return;
    const QString url = Translation::url(target);
    if (url.isEmpty()) {
        entry->done = entry->failed = true;
        entry->error = tr("Google Translate doesn't know the language “%1”").arg(target);
        emit changed();
        return;
    }
    QPointer<Backend> self(this);
    m_platform->run(
        "curl",
        {"-fsS", "--max-time", "10", "--data-binary", "@-", "-H", "Content-Type: application/x-www-form-urlencoded;charset=UTF-8", url},
        Translation::body(entry->text), [self, key, target](int code, const QByteArray &output, const QByteArray &errors) {
            if (!self)
                return;
            TranslationEntry *entry = self->translationByKey(key);
            if (!entry || entry->target != target || entry->done)
                return;
            const auto result = code == 0 ? Translation::read(output) : std::nullopt;
            if (!result) {
                entry->done = entry->failed = true;
                // curl's exit codes: 6 and 7 no connection, 28 too slow, 22
                // an HTTP error (Google's 429 when asked too often).
                entry->error = code == -1                           ? tr("curl could not be started")
                               : code == 6 || code == 7 || code == 28 ? tr("Google Translate can't be reached")
                               : code == 22                         ? tr("Google Translate turned the request down")
                               : code != 0                          ? QString::fromUtf8(errors).trimmed()
                                                                    : tr("Google Translate's answer could not be read");
                emit self->changed();
                return;
            }
            // Text already in the language it would go to goes to the second
            // one instead: German to English for a German speaker.
            if (entry->automatic && result->source == entry->target) {
                const QString second = Translation::find(self->m_config.translateSecond, true).value_or(QString());
                if (!second.isEmpty() && second != entry->target) {
                    entry->target = second;
                    self->runTranslation(key, second);
                    return;
                }
            }
            entry->done = true;
            entry->result = result->text;
            entry->source = result->source;
            emit self->changed();
        });
}

RootSearch::Candidate Backend::translationCard(const Translation::Request &request) const {
    RootSearch::Candidate c;
    c.id = TranslationId;
    c.type = QStringLiteral("command");
    c.kind = QStringLiteral("translation");
    c.subtitle = request.text;
    c.typeLabel = tr("Translation");
    c.glyph = Glyph;
    c.when = RootSearch::When::Searching;
    const TranslationEntry *entry = translation(request);
    const QString target = entry ? entry->target : request.target.isEmpty() ? translationTarget() : request.target;
    c.answerCaption = Translation::name(target);
    if (entry && entry->done && !entry->failed) {
        c.title = entry->result;
        c.questionCaption = Translation::name(entry->source);
        c.copy = entry->result;
    } else if (entry && entry->failed) {
        c.title = tr("Not translated");
        c.answerCaption = entry->error;
    } else {
        c.title = QStringLiteral("…");
    }
    return c;
}

QList<RootSearch::Section> Backend::translateSections(const QString &query) const {
    QList<RootSearch::Section> out;
    const auto request = viewTranslation();
    if (!request)
        return out;
    if (query.trimmed().isEmpty())
        if (const auto row = translateCandidate(ResultId))
            out << RootSearch::Section{QStringLiteral("translation"), tr("Translation"), {*row}};
    const TranslationEntry *entry = translation(*request);
    const QString current = entry ? entry->target : request->target.isEmpty() ? translationTarget() : request->target;
    RootSearch::Section languages{QStringLiteral("languages"), tr("Translate To"), {}};
    for (const Translation::Language &language : Translation::matching(query))
        if (language.code != current)
            if (const auto row = translateCandidate(ToPrefix + language.code))
                languages.rows << *row;
    if (!languages.rows.isEmpty())
        out << languages;
    return out;
}

std::optional<RootSearch::Candidate> Backend::translateCandidate(const QString &id) const {
    const auto request = viewTranslation();
    if (!request)
        return std::nullopt;
    RootSearch::Candidate c;
    c.id = id;
    c.type = QStringLiteral("command");
    if (id.startsWith(ToPrefix)) {
        const QString code = id.mid(ToPrefix.size());
        if (!Translation::language(code))
            return std::nullopt;
        c.kind = QStringLiteral("translate-language");
        c.title = Translation::name(code);
        const QString native = Translation::nativeName(code);
        if (native.compare(c.title, Qt::CaseInsensitive) != 0)
            c.subtitle = native;
        c.glyph = QStringLiteral(u"\uf0ac");
        return c;
    }
    if (id != ResultId)
        return std::nullopt;
    c.kind = QStringLiteral("translation-result");
    c.glyph = Glyph;
    const TranslationEntry *entry = translation(*request);
    const QString target = entry ? entry->target : request->target.isEmpty() ? translationTarget() : request->target;
    if (!entry || !entry->done) {
        c.title = tr("Translating…");
        c.subtitle = tr("To %1").arg(Translation::name(target));
    } else if (entry->failed) {
        c.title = tr("Not translated");
        c.subtitle = entry->error;
    } else {
        c.title = TextActions::preview(entry->result, PreviewLength);
        c.subtitle = tr("%1 → %2").arg(Translation::name(entry->source), Translation::name(target));
    }
    return c;
}

QList<RootSearch::Action> Backend::translationActions(const RootSearch::Candidate &c) const {
    if (c.kind == "translate-language")
        return {RootSearch::Action{"open", tr("Translate to %1").arg(c.title), "↵", "primary", c.glyph}};
    const QString app = RootSearch::appName(appEntries(), m_activeClass);
    const RootSearch::Action copy{"copy", tr("Copy Translation"), "", "primary", QStringLiteral(u"\uf0c5")};
    const RootSearch::Action paste{"paste", app.isEmpty() ? tr("Paste to Active App") : tr("Paste to %1").arg(app), "", "primary",
                                   QStringLiteral(u"\uf0ea")};
    const RootSearch::Action more{"text-actions", tr("Text Actions"), "Tab", "primary", QStringLiteral(u"\uf246")};
    QList<RootSearch::Action> list;
    if (c.kind == "translation") {
        // As the calculator's answer: copied first.
        list << copy << paste << more;
    } else {
        // The selection is still selected in the window behind, so a paste
        // puts the translation in its place.
        if (m_subject && m_subject->fromSelection)
            list << RootSearch::Action{"paste", tr("Replace Selection"), "", "primary", QStringLiteral(u"\uf0ea")};
        else
            list << paste;
        list << copy << more;
    }
    list[0].shortcut = QStringLiteral("↵");
    list[1].shortcut = QStringLiteral("Ctrl ↵");
    return list;
}

Outcome Backend::translationAction(const RootSearch::Candidate &c, const QString &action, const QString &query) {
    if (c.kind == "translate-language") {
        if (!m_subject)
            return failure(tr("The text is gone"));
        // In place of this view, the same text in another language.
        Outcome next;
        next.back = true;
        next.push = translateView(m_subject->text, c.id.mid(ToPrefix.size()), m_subject->fromSelection);
        return next;
    }
    const auto request = c.kind == "translation" ? rootTranslation(query) : viewTranslation();
    const TranslationEntry *entry = request ? translation(*request) : nullptr;
    if (!entry || !entry->done)
        return failure(tr("The translation isn't there yet"));
    if (entry->failed)
        return failure(tr("Not translated"), entry->error);
    const QString result = entry->result;
    if (action == "text-actions") {
        Outcome next;
        View view = textView(result, c.kind == "translation-result" && m_subject && m_subject->fromSelection);
        view.title = tr("Translation");
        next.push = view;
        return next;
    }
    Outcome done;
    done.close = true;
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

std::optional<ClipboardHistory::Detail> Backend::translateDetail(const QString &id) const {
    const auto request = viewTranslation();
    if (!request || !translateCandidate(id))
        return std::nullopt;
    // Every row of the view shows the translation as it stands.
    const TranslationEntry *entry = translation(*request);
    const QString target = entry ? entry->target : request->target.isEmpty() ? translationTarget() : request->target;
    ClipboardHistory::Detail detail;
    detail.category = QStringLiteral("text");
    const QLocale locale;
    if (entry && entry->done && !entry->failed) {
        detail.text = entry->result;
        detail.info << qMakePair(tr("From"), Translation::name(entry->source));
    } else if (entry && entry->failed) {
        detail.text = entry->error;
    }
    detail.info << qMakePair(tr("To"), Translation::name(target));
    detail.info << qMakePair(tr("Service"), Service);
    if (entry && entry->done && !entry->failed)
        detail.info << qMakePair(tr("Characters"), locale.toString(TextActions::count(entry->result).characters));
    return detail;
}
