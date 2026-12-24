// Quick AI: a question asked from the search and answered by Claude, an
// OpenAI-compatible service or Omarchy's own local model, the answer shown
// as it is written. The key comes from the keyring (on secret-tool's
// output) or Omarchy's key file, and goes to curl only in the config curl
// reads on its standard input, with the question. A chat is kept in memory
// only, and only one at a time.
#include "backend.h"

#include <QDir>
#include <QFile>
#include <QLocale>
#include <QPointer>
#include <QStandardPaths>
#include <QUrl>

#include "hyprland.h"
#include "placeholders.h"
#include "platform.h"
#include "textactions.h"
#include "translation.h"

const QString Backend::AiPrefix = QStringLiteral("ai:");
const QString Backend::AiCommandPrefix = QStringLiteral("ai-command:");

namespace {

const QString NewId = QStringLiteral("ai:new");
const QString AskId = QStringLiteral("ai:ask");
const QString AnswerId = QStringLiteral("ai:answer");
const QString SetupPrefix = QStringLiteral("ai:setup:");
// An AI command's row in the text view: text:ai:<id>.
const QString TextCommandPrefix = QStringLiteral("ai:");
// Sparkles, Material Design's "creation".
const QString Glyph = QStringLiteral(u"\U000F0674");
constexpr int PreviewLength = 80;

QString serviceName(const QString &url) {
    const QString host = QUrl(url).host().toLower();
    if (host == "api.openai.com")
        return QStringLiteral("OpenAI");
    return host.isEmpty() ? QStringLiteral("OpenAI") : host;
}

} // namespace

View Backend::aiView(const QString &title, bool fromSelection) {
    View view;
    view.kind = QStringLiteral("ai");
    view.title = title.isEmpty() ? tr("Ask AI") : title;
    view.fromSelection = fromSelection;
    return view;
}

QString Backend::quickSystem() {
    // For the model, so in English whatever Omago is shown in.
    return QStringLiteral("You answer questions typed into a desktop launcher on Linux (Omarchy, with the Hyprland "
                          "compositor). Answer directly and briefly, in the language of the question. Use Markdown "
                          "only where it helps: a list, a table or a code block.");
}

void Backend::startChat(const QString &question, const QString &shown, const QString &system, bool fromSelection) {
    stopAi();
    m_ai = AiChat();
    m_ai.system = system;
    m_ai.fromSelection = fromSelection;
    AiTurn turn;
    turn.question = question;
    turn.shown = shown.isEmpty() ? question : shown;
    m_ai.turns << turn;
    askAi();
}

void Backend::stopAi() {
    if (!m_ai.running)
        return;
    m_ai.stopping = true;
    if (m_ai.job && m_platform) {
        // Its end comes, and says it was stopped.
        m_platform->stop(m_ai.job);
        return;
    }
    // Still finding who answers: what it finds is let be.
    ++m_aiRequest;
    m_ai.running = false;
    m_ai.stopping = false;
    if (!m_ai.turns.isEmpty()) {
        m_ai.turns.last().done = true;
        m_ai.turns.last().note = tr("Stopped");
    }
    emit changed();
    emit aiChanged();
}

void Backend::askAi() {
    if (m_ai.turns.isEmpty())
        return;
    const int request = ++m_aiRequest;
    m_ai.running = true;
    m_ai.stopping = false;
    m_ai.setup = false;
    m_ai.job = 0;
    AiTurn &turn = m_ai.turns.last();
    turn.answer.clear();
    turn.content = QJsonArray();
    turn.done = turn.failed = false;
    turn.error.clear();
    turn.note.clear();
    emit changed();
    emit aiChanged();
    if (turn.question.size() > Ai::MaxLength) {
        turn.done = turn.failed = true;
        turn.error = tr("Omago sends up to %L1 characters").arg(Ai::MaxLength);
        m_ai.running = false;
        emit changed();
        emit aiChanged();
        deliverAi(false);
        return;
    }
    QPointer<Backend> self(this);
    resolveAi([self, request](const std::optional<Ai::Provider> &provider, const QString &failed, bool setup) {
        if (!self || request != self->m_aiRequest || self->m_ai.turns.isEmpty())
            return;
        if (!provider) {
            AiTurn &turn = self->m_ai.turns.last();
            turn.done = turn.failed = true;
            turn.error = failed;
            self->m_ai.running = false;
            self->m_ai.setup = setup;
            emit self->changed();
            emit self->aiChanged();
            self->deliverAi(false);
            return;
        }
        self->streamAi(*provider);
    });
}

std::optional<Ai::Provider> Backend::localAi() const {
    const QString home = fileHome();
    QFile status(Ai::statusPath(home));
    if (!status.open(QIODevice::ReadOnly))
        return std::nullopt;
    const auto model = Ai::runningModel(status.readAll());
    if (!model)
        return std::nullopt;
    // The key Omarchy's models take, read where Omarchy keeps it.
    QFile key(Ai::keyPath(home));
    const QString secret = key.open(QIODevice::ReadOnly) ? QString::fromUtf8(key.readAll()).trimmed() : QString();
    return Ai::Provider{QStringLiteral("openai"), model->name, Ai::chatUrl(model->endpoint), model->recipe, secret,
                        QStringLiteral("omarchy")};
}

void Backend::lookupAiKey(const QString &provider, std::function<void(const QString &key, bool ran)> done) {
    if (!m_platform) {
        done(QString(), false);
        return;
    }
    // secret-tool prints the key on its output; only the attributes, which
    // say nothing of it, are arguments.
    m_platform->run("secret-tool", QStringList{QStringLiteral("lookup")} + Ai::keyAttributes(provider), QByteArray(),
                    [done](int code, const QByteArray &output, const QByteArray &) {
                        done(code == 0 ? QString::fromUtf8(output).trimmed() : QString(), code != -1);
                    });
}

void Backend::resolveAi(std::function<void(const std::optional<Ai::Provider> &, const QString &, bool)> done) {
    const QString want = m_config.aiProvider;
    if (want == "omarchy" || want == "auto") {
        if (const auto local = localAi()) {
            done(local, QString(), false);
            return;
        }
        if (want == "omarchy") {
            done(std::nullopt, tr("No local model is running: start one with omarchy models start"), true);
            return;
        }
    }
    QPointer<Backend> self(this);
    const QString url = Ai::chatUrl(m_config.aiUrl.isEmpty() ? Ai::OpenAiUrl : m_config.aiUrl);
    const QString model = m_config.aiModel;
    auto openai = [self, url, model, want, done] {
        if (!self)
            return;
        self->lookupAiKey(QStringLiteral("openai"), [url, model, want, done](const QString &key, bool ran) {
            if (!ran) {
                done(std::nullopt, tr("secret-tool could not be started"), false);
                return;
            }
            // A server on this machine (Ollama, llama.cpp) may take none.
            if (key.isEmpty() && !Ai::isLocal(url)) {
                done(std::nullopt, want == "openai" ? tr("No OpenAI API key is in your keyring") : tr("No AI is set up yet"),
                     true);
                return;
            }
            if (model.isEmpty()) {
                done(std::nullopt, tr("Name the model to ask as [ai] model in config.toml"), false);
                return;
            }
            done(Ai::Provider{QStringLiteral("openai"), serviceName(url), url, model, key, QStringLiteral("openai")},
                 QString(), false);
        });
    };
    if (want == "openai") {
        openai();
        return;
    }
    lookupAiKey(QStringLiteral("anthropic"), [self, model, want, openai, done](const QString &key, bool ran) {
        if (!self)
            return;
        if (!key.isEmpty()) {
            done(Ai::Provider{QStringLiteral("anthropic"), QStringLiteral("Claude"), Ai::AnthropicUrl,
                              model.isEmpty() ? Ai::DefaultAnthropicModel : model, key, QStringLiteral("anthropic")},
                 QString(), false);
            return;
        }
        if (!ran) {
            done(std::nullopt, tr("secret-tool could not be started"), false);
            return;
        }
        if (want == "anthropic") {
            done(std::nullopt, tr("No Anthropic API key is in your keyring"), true);
            return;
        }
        openai();
    });
}

QList<Ai::Message> Backend::aiMessages() const {
    QList<Ai::Message> messages;
    for (int i = 0; i + 1 < m_ai.turns.size(); ++i) {
        const AiTurn &turn = m_ai.turns[i];
        // A question that got no answer isn't part of the conversation.
        if (turn.failed || turn.answer.isEmpty())
            continue;
        messages << Ai::Message{QStringLiteral("user"), turn.question};
        messages << Ai::Message{QStringLiteral("assistant"), turn.answer, turn.content};
    }
    if (!m_ai.turns.isEmpty())
        messages << Ai::Message{QStringLiteral("user"), m_ai.turns.last().question};
    return messages;
}

void Backend::streamAi(const Ai::Provider &provider) {
    if (!m_platform)
        return;
    const int request = m_aiRequest;
    m_ai.provider = provider.name;
    m_ai.model = provider.model;
    m_ai.reader = Ai::Reader(provider.kind);
    const QByteArray body = Ai::body(provider, m_ai.system, aiMessages(), m_config.aiEffort);
    QPointer<Backend> self(this);
    const int job = m_platform->stream(
        "curl", Ai::curlArguments(), Ai::curlConfig(provider, body),
        [self, request](const QByteArray &data) {
            if (!self || request != self->m_aiRequest || self->m_ai.turns.isEmpty())
                return;
            if (!self->m_ai.reader.feed(data).isEmpty()) {
                self->m_ai.turns.last().answer = self->m_ai.reader.text();
                emit self->aiChanged();
            }
        },
        [self, request](int exitCode) {
            if (self)
                self->endAi(request, exitCode);
        });
    // A program that never started has ended already.
    if (m_ai.running && request == m_aiRequest)
        m_ai.job = job;
    emit changed();
    emit aiChanged();
}

QString Backend::aiError(int exitCode, const Ai::Reader &reader, const QString &provider) const {
    if (exitCode == -1)
        return tr("curl could not be started");
    // The service's own words: a wrong key, a model it doesn't have.
    if (!reader.error().isEmpty())
        return reader.error();
    // curl's exit codes: 6 and 7 no connection, 28 too slow.
    if (exitCode == 6 || exitCode == 7)
        return tr("%1 can't be reached").arg(provider);
    if (exitCode == 28)
        return tr("%1 took too long to answer").arg(provider);
    const QString said = QString::fromUtf8(reader.rest()).trimmed();
    if (exitCode != 0)
        return said.isEmpty() ? tr("curl failed with exit code %1").arg(exitCode) : said;
    return tr("%1 sent no answer").arg(provider);
}

void Backend::endAi(int request, int exitCode) {
    if (request != m_aiRequest || m_ai.turns.isEmpty())
        return;
    m_ai.reader.finish();
    const bool stopped = m_ai.stopping;
    m_ai.running = false;
    m_ai.stopping = false;
    m_ai.job = 0;
    AiTurn &turn = m_ai.turns.last();
    turn.answer = m_ai.reader.text();
    turn.done = true;
    if (!m_ai.reader.model().isEmpty())
        m_ai.model = m_ai.reader.model();
    const QString reason = m_ai.reader.stopReason();
    if (stopped) {
        turn.note = tr("Stopped");
    } else if (!m_ai.reader.error().isEmpty() || exitCode != 0 || (turn.answer.isEmpty() && reason != "refusal")) {
        turn.failed = true;
        turn.error = aiError(exitCode, m_ai.reader, m_ai.provider);
    } else if (reason == "refusal") {
        // What came before the decline isn't an answer to keep.
        turn.failed = true;
        turn.answer.clear();
        turn.error = tr("%1 declined to answer this").arg(m_ai.provider);
    } else {
        if (reason == "max_tokens" || reason == "length")
            turn.note = tr("The answer was cut off at its longest");
        else if (!m_ai.reader.complete())
            turn.note = tr("The answer ended before it was complete");
        // Sent back with the next question as it came, so the model reads
        // its own answer, thinking and all.
        else if (m_ai.reader.content().size() > 0)
            turn.content = m_ai.reader.content();
    }
    emit changed();
    emit aiChanged();
    deliverAi(stopped);
}

const Backend::AiTurn *Backend::lastAnswer() const {
    for (auto it = m_ai.turns.crbegin(); it != m_ai.turns.crend(); ++it)
        if (!it->failed && !it->answer.isEmpty())
            return &*it;
    return nullptr;
}

std::optional<RootSearch::Candidate> Backend::aiCandidate(const QString &id, const QString &query) const {
    if (!m_config.ai)
        return std::nullopt;
    RootSearch::Candidate c;
    c.id = id;
    c.type = QStringLiteral("command");
    c.glyph = Glyph;
    const QString q = query.trimmed();
    if (id == NewId) {
        if (q.isEmpty())
            return std::nullopt;
        c.kind = QStringLiteral("ai-new");
        c.title = tr("Ask AI");
        c.subtitle = TextActions::preview(q.simplified(), PreviewLength);
        c.typeLabel = tr("AI");
        c.when = RootSearch::When::Searching;
        return c;
    }
    if (id == AskId) {
        if (q.isEmpty())
            return std::nullopt;
        c.kind = QStringLiteral("ai-ask");
        c.title = TextActions::preview(q.simplified(), PreviewLength);
        c.subtitle = m_ai.turns.isEmpty() ? tr("Ask") : tr("Ask a follow-up");
        c.glyph = QStringLiteral(u"\uf1d8");
        return c;
    }
    if (id == AnswerId) {
        if (m_ai.turns.isEmpty())
            return std::nullopt;
        c.kind = QStringLiteral("ai-answer");
        const AiTurn &turn = m_ai.turns.last();
        if (m_ai.running)
            c.title = turn.answer.isEmpty() ? tr("Thinking…") : TextActions::preview(turn.answer, PreviewLength);
        else if (turn.failed)
            c.title = turn.error;
        else
            c.title = TextActions::preview(turn.answer, PreviewLength);
        c.subtitle = m_ai.model.isEmpty() ? m_ai.provider : tr("%1 · %2").arg(m_ai.provider, m_ai.model);
        return c;
    }
    if (id.startsWith(SetupPrefix)) {
        const QString how = id.mid(SetupPrefix.size());
        c.kind = QStringLiteral("ai-setup");
        if (how == "anthropic") {
            c.title = tr("Add an Anthropic API Key");
            c.subtitle = tr("Claude, with a key from platform.claude.com");
            c.glyph = QStringLiteral(u"\uf084");
        } else if (how == "openai") {
            c.title = tr("Add an OpenAI API Key");
            c.subtitle = tr("OpenAI, or the service named as [ai] url");
            c.glyph = QStringLiteral(u"\uf084");
        } else if (how == "local") {
            c.title = tr("Set Up a Local Model");
            c.subtitle = tr("omarchy models use best text, in a terminal");
            c.glyph = QStringLiteral(u"\U000F06A9");
        } else if (how == "config") {
            c.title = tr("Open Configuration File");
            c.subtitle = QStringLiteral("~/.config/omago/config.toml");
            c.glyph = QStringLiteral(u"\uf013");
        } else {
            return std::nullopt;
        }
        return c;
    }
    return std::nullopt;
}

QList<RootSearch::Section> Backend::aiSections(const QString &query) const {
    if (!m_config.ai)
        return {};
    RootSearch::Section section{QStringLiteral("ai"), QString(), {}};
    if (m_ai.setup) {
        section.title = tr("Set Up AI");
        for (const char *how : {"anthropic", "openai", "local", "config"})
            if (const auto row = aiCandidate(SetupPrefix + how, query))
                section.rows << *row;
    } else if (const auto ask = aiCandidate(AskId, query)) {
        section.rows << *ask;
    } else if (const auto answer = aiCandidate(AnswerId, query)) {
        section.rows << *answer;
    }
    if (section.rows.isEmpty())
        return {};
    return {section};
}

QList<RootSearch::Action> Backend::aiActions(const RootSearch::Candidate &c) const {
    if (c.kind == "ai-new")
        return {RootSearch::Action{"open", tr("Ask AI"), "↵", "primary", Glyph}};
    if (c.kind == "ai-ask")
        return {RootSearch::Action{"ask", m_ai.turns.isEmpty() ? tr("Ask") : tr("Ask a Follow-up"), "↵", "primary",
                                   QStringLiteral(u"\uf1d8")}};
    if (c.kind == "ai-setup" || c.kind == "ai-command")
        return {RootSearch::Action{"open", c.title, "↵", "primary", c.glyph}};
    if (c.kind != "ai-answer")
        return {};
    const QString app = RootSearch::appName(appEntries(), m_activeClass);
    const RootSearch::Action copy{"copy", tr("Copy Answer"), "", "primary", QStringLiteral(u"\uf0c5")};
    const RootSearch::Action paste{"paste", app.isEmpty() ? tr("Paste to Active App") : tr("Paste to %1").arg(app), "", "primary",
                                   QStringLiteral(u"\uf0ea")};
    QList<RootSearch::Action> list;
    // The selection is still selected in the window behind, so a paste
    // puts the answer in its place.
    if (m_ai.fromSelection && m_ai.replaces)
        list << RootSearch::Action{"paste", tr("Replace Selection"), "", "primary", QStringLiteral(u"\uf0ea")} << copy;
    else
        list << copy << paste;
    list[0].shortcut = QStringLiteral("↵");
    list[1].shortcut = QStringLiteral("Ctrl ↵");
    list << RootSearch::Action{"text-actions", tr("Text Actions"), "Tab", "primary", QStringLiteral(u"\uf246")};
    if (m_ai.running)
        list << RootSearch::Action{"stop", tr("Stop Answering"), "Ctrl .", "primary", QStringLiteral(u"\uf04d")};
    else
        list << RootSearch::Action{"regenerate", tr("Ask Again"), "Ctrl R", "primary", QStringLiteral(u"\uf01e")};
    list << RootSearch::Action{"copy-chat", tr("Copy Chat"), "", "copy", QStringLiteral(u"\uf0c5")};
    return list;
}

Outcome Backend::aiAction(const RootSearch::Candidate &c, const QString &action, const QString &query,
                          const QHash<QString, QString> &arguments) {
    if (c.kind == "ai-new") {
        const QString question = query.trimmed();
        if (question.isEmpty())
            return failure(tr("Type a question first"));
        startChat(question, QString(), quickSystem(), false);
        Outcome next;
        next.push = aiView(QString(), false);
        return next;
    }
    if (c.kind == "ai-ask") {
        const QString question = query.trimmed();
        if (question.isEmpty())
            return failure(tr("Type a question first"));
        if (m_ai.running)
            return failure(tr("The answer is still being written"), tr("Stop it with Ctrl+. first"));
        if (m_ai.turns.isEmpty()) {
            // Ask AI About This: the first question goes with the text.
            const QString context = m_ai.context;
            const bool selected = m_ai.fromSelection;
            startChat(context.isEmpty() ? question : Ai::aboutMessage(context, question), question, quickSystem(), selected);
            m_ai.context = context;
        } else {
            AiTurn turn;
            turn.question = question;
            turn.shown = question;
            // A question that failed is asked again in its place.
            if (m_ai.turns.last().failed)
                m_ai.turns.removeLast();
            m_ai.turns << turn;
            askAi();
        }
        Outcome asked;
        asked.clear = true;
        return asked;
    }
    if (c.kind == "ai-command") {
        const bool fromText = c.id.startsWith(TextPrefix);
        const QString id = fromText ? c.id.mid(TextPrefix.size() + TextCommandPrefix.size()) : c.id.mid(AiCommandPrefix.size());
        const std::optional<Ai::Command> command = aiCommand(id);
        if (!command)
            return failure(tr("There is no AI command %1").arg(id));
        if (fromText) {
            if (!m_subject)
                return failure(tr("The text is gone"));
            return runAiCommand(*command, m_subject->text, m_subject->fromSelection);
        }
        // From the search or a key binding: on what is selected in the
        // window in front, read first. Ctrl+C is pressed for it only while
        // Omago isn't shown, or it would go to Omago.
        QPointer<Backend> self(this);
        const Ai::Command run = *command;
        const bool background = run.output == "replace" || run.output == "copy";
        readSelection(m_config.selectionCopyFallback && !m_shown, [self, run, background](const Subject &subject) {
            if (!self)
                return;
            if (subject.text.trimmed().isEmpty()) {
                self->hud(tr("Nothing is selected"), true);
                return;
            }
            if (background) {
                const Outcome ran = self->runAiCommand(run, subject.text, true);
                if (ran.push)
                    emit self->subjectReady(*ran.push);
                else if (ran.toast && ran.toast->failure)
                    self->hud(ran.toast->message.isEmpty() ? ran.toast->title : ran.toast->message, true);
                return;
            }
            // The view first: opening it leaves an earlier chat, which stops.
            emit self->subjectReady(aiView(run.title, true));
            const Outcome ran = self->runAiCommand(run, subject.text, true);
            if (ran.toast && ran.toast->failure)
                emit self->failed(ran.toast->message.isEmpty() ? ran.toast->title : ran.toast->message);
        });
        if (!background)
            return Outcome();
        Outcome working;
        working.close = true;
        working.hud = tr("%1…").arg(run.title);
        return working;
    }
    if (c.kind == "ai-setup") {
        const QString how = c.id.mid(SetupPrefix.size());
        if (how == "anthropic" || how == "openai")
            return perform(QStringLiteral("builtin:ai-key-") + how, QStringLiteral("open"), QString(), arguments);
        Outcome done;
        done.close = true;
        if (how == "local") {
            if (!start({"omarchy-launch-floating-terminal-with-presentation", "omarchy-models use best text"}))
                return failure(tr("%1 could not be started").arg("omarchy-launch-floating-terminal-with-presentation"));
            return done;
        }
        if (!start({"omarchy-launch-editor", QDir::homePath() + "/.config/omago/config.toml"}))
            return failure(tr("%1 could not be started").arg("omarchy-launch-editor"));
        return done;
    }
    // The answer's own.
    if (action == "stop") {
        stopAi();
        return Outcome();
    }
    if (action == "regenerate") {
        if (m_ai.running || m_ai.turns.isEmpty())
            return failure(tr("The answer is still being written"));
        askAi();
        return Outcome();
    }
    if (action == "copy-chat") {
        QStringList parts;
        for (const AiTurn &turn : std::as_const(m_ai.turns)) {
            if (turn.failed || turn.answer.isEmpty())
                continue;
            parts << QStringLiteral("> ") + QString(turn.shown).replace('\n', QLatin1String("\n> ")) << turn.answer;
        }
        if (parts.isEmpty())
            return failure(tr("There is no answer yet"));
        copy(parts.join(QStringLiteral("\n\n")));
        Outcome done;
        done.close = true;
        done.hud = tr("Copied to Clipboard");
        return done;
    }
    const AiTurn *answer = lastAnswer();
    if (m_ai.running || !answer) {
        if (!m_ai.running && !m_ai.turns.isEmpty() && m_ai.turns.last().failed)
            return failure(tr("There is no answer"), m_ai.turns.last().error);
        return failure(tr("The answer isn't there yet"));
    }
    // A command's result as it would take the text's place.
    const QString text = m_ai.replaces ? Ai::pasteable(answer->answer, m_ai.original) : answer->answer;
    if (action == "text-actions") {
        Outcome next;
        View view = textView(text, m_ai.fromSelection);
        view.title = tr("Answer");
        next.push = view;
        return next;
    }
    Outcome done;
    done.close = true;
    if (action == "copy") {
        copy(text);
        done.hud = tr("Copied to Clipboard");
        return done;
    }
    if (action == "paste" || action == "open") {
        paste(text);
        return done;
    }
    return failure(tr("Unknown action %1").arg(action));
}

Outcome Backend::storeAiKey(const QString &provider, const QString &key) {
    const QString secret = key.trimmed();
    if (secret.isEmpty())
        return failure(tr("Type the key first"));
    if (!m_platform)
        return failure(tr("The keyring can't be reached"));
    const QString label = provider == "anthropic" ? QStringLiteral("Omago: Anthropic API key") : QStringLiteral("Omago: OpenAI API key");
    QPointer<Backend> self(this);
    // The key goes to secret-tool on its standard input, and from there to
    // the keyring; Omago keeps it nowhere.
    m_platform->run("secret-tool", QStringList{QStringLiteral("store"), QStringLiteral("--label"), label} + Ai::keyAttributes(provider),
                    secret.toUtf8(), [self](int code, const QByteArray &, const QByteArray &errors) {
                        if (!self)
                            return;
                        if (code != 0) {
                            const QString said = QString::fromUtf8(errors).trimmed();
                            emit self->failed(code == -1 ? tr("secret-tool could not be started")
                                                         : said.isEmpty() ? tr("The key could not be saved") : said);
                            return;
                        }
                        Toast saved;
                        saved.title = tr("The key is in your keyring");
                        emit self->notify(saved);
                        // A question that waited for it is asked now.
                        if (self->m_ai.setup && !self->m_ai.turns.isEmpty())
                            self->askAi();
                    });
    Outcome back;
    back.back = true;
    return back;
}

QList<Ai::Command> Backend::aiCommands() const {
    QList<Ai::Command> commands = Ai::builtinCommands();
    QSet<QString> ids;
    for (const Ai::Command &command : std::as_const(commands))
        ids << command.id;
    for (const Config::AiCommand &own : m_config.aiCommands) {
        Ai::Command command;
        const QString base = Ai::commandId(own.name);
        command.id = base;
        for (int n = 2; ids.contains(command.id); ++n)
            command.id = base + '-' + QString::number(n);
        ids << command.id;
        command.title = own.name.trimmed();
        command.english = command.title;
        command.prompt = own.prompt;
        command.output = own.output;
        command.glyph = Glyph;
        commands << command;
    }
    return commands;
}

std::optional<Ai::Command> Backend::aiCommand(const QString &id) const {
    for (const Ai::Command &command : aiCommands())
        if (command.id == id)
            return command;
    return std::nullopt;
}

RootSearch::Candidate Backend::aiCommandCandidate(const Ai::Command &command) const {
    RootSearch::Candidate c;
    c.id = AiCommandPrefix + command.id;
    c.type = QStringLiteral("command");
    c.kind = QStringLiteral("ai-command");
    c.title = command.title;
    c.subtitle = tr("AI");
    c.glyph = command.glyph.isEmpty() ? Glyph : command.glyph;
    c.keywords = command.keywords;
    c.keywords << QStringLiteral("ai") << QStringLiteral("selection");
    // Found by its English title too, whatever language it is shown in.
    if (command.english != command.title)
        c.keywords << command.english;
    c.typeLabel = tr("Command");
    // Among the results once typed, not in the empty search's list.
    c.when = RootSearch::When::Searching;
    return c;
}

QList<RootSearch::Candidate> Backend::aiTextRows() const {
    QList<RootSearch::Candidate> rows;
    if (!m_config.ai || !m_subject || m_subject->kind != "text")
        return rows;
    for (const Ai::Command &command : aiCommands()) {
        // A text row like the others, so a query ranks them together; its
        // id says it is an AI command's.
        RootSearch::Candidate c = aiCommandCandidate(command);
        c.id = TextPrefix + TextCommandPrefix + command.id;
        c.kind = QStringLiteral("text");
        c.typeLabel.clear();
        c.subtitle.clear();
        c.when = RootSearch::When::Always;
        rows << c;
    }
    return rows;
}

Outcome Backend::runAiCommand(const Ai::Command &command, const QString &text, bool fromSelection) {
    if (!m_config.ai)
        return failure(tr("AI is turned off"), tr("[ai] enabled is false in config.toml"));
    if (text.trimmed().isEmpty())
        return failure(tr("There is no text to work on"));
    stopAi();
    m_ai = AiChat();
    m_ai.fromSelection = fromSelection;
    m_ai.title = command.title;
    if (command.output == "chat") {
        // Asked once the first question is typed.
        m_ai.context = text;
        emit changed();
        emit aiChanged();
        Outcome next;
        next.push = aiView(command.title, fromSelection);
        return next;
    }
    // Omago's prompts name the language it is shown in; the user's own may
    // use the placeholders a snippet does, {selection} among them.
    QString prompt = command.prompt;
    const Translation::Language *language = Translation::language(Translation::codeFor(QLocale()));
    prompt.replace(QStringLiteral("{language}"), language ? QString::fromUtf8(language->name) : QStringLiteral("English"));
    const bool textInPrompt = Placeholders::uses(prompt, QStringLiteral("selection"));
    const Placeholders::Expansion expanded = Placeholders::expand(prompt, {}, placeholderEnv(text), Placeholders::Use::Snippet);
    if (!expanded.error.isEmpty())
        return failure(tr("%1 can't be run").arg(command.title), expanded.error);
    m_ai.system = Ai::commandSystem();
    m_ai.original = text;
    m_ai.replaces = command.output == "replace" || command.output == "preview";
    const bool background = command.output == "replace" || command.output == "copy";
    if (background) {
        m_ai.deliver = command.output;
        m_ai.window = m_hyprland ? m_hyprland->activeWindow() : QString();
    }
    AiTurn turn;
    turn.question = Ai::commandMessage(expanded.text, text, textInPrompt);
    turn.shown = tr("%1: %2").arg(command.title, TextActions::preview(text.simplified(), PreviewLength));
    m_ai.turns << turn;
    m_aiStarting = true;
    askAi();
    m_aiStarting = false;
    const bool failedNow = m_ai.turns.last().failed;
    if (!background || (failedNow && m_ai.setup)) {
        // Nothing can be asked yet: the chat's view offers to set one up,
        // and the answer comes there once one is.
        m_ai.deliver.clear();
        Outcome next;
        next.push = aiView(command.title, fromSelection);
        return next;
    }
    if (failedNow) {
        m_ai.deliver.clear();
        return failure(tr("%1 can't be run").arg(command.title), m_ai.turns.last().error);
    }
    Outcome working;
    working.close = true;
    working.hud = tr("%1…").arg(command.title);
    return working;
}

void Backend::deliverAi(bool stopped) {
    // A command started just now says how it went itself.
    if (m_ai.deliver.isEmpty() || m_ai.turns.isEmpty() || m_aiStarting || m_ai.running)
        return;
    const QString how = m_ai.deliver;
    m_ai.deliver.clear();
    const AiTurn &turn = m_ai.turns.last();
    if (stopped)
        return;
    if (turn.failed) {
        // Nothing is set up: the window opens to set something up.
        if (m_ai.setup)
            emit subjectReady(aiView(m_ai.title, m_ai.fromSelection));
        else
            hud(tr("%1: %2").arg(m_ai.title, turn.error), true);
        return;
    }
    const QString text = Ai::pasteable(turn.answer, m_ai.original);
    // A text cut short never replaces the selection.
    if (!turn.note.isEmpty()) {
        copy(text);
        hud(tr("%1, so it is on the clipboard").arg(turn.note));
        return;
    }
    // Into the window the text was selected in, while it is still in front
    // and Omago isn't.
    if (how == "replace" && !m_shown && (!m_hyprland || m_hyprland->activeWindow() == m_ai.window)) {
        paste(text);
        return;
    }
    copy(text);
    hud(how == "replace" ? tr("Another window is in front, so the result is on the clipboard") : tr("Copied to Clipboard"));
}
