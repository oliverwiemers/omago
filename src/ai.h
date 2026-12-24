#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

// Quick AI: a question to a model, and its answer read as it is written.
// The request goes through curl, which reads all of it (the address, the
// key, the question) from its standard input as a config, so neither the
// key nor anything the user wrote shows in another process's arguments.
// Answers are kept in memory only.
namespace Ai {

// Who answers: Anthropic's Messages API, or an endpoint that speaks
// OpenAI's chat completions (OpenAI, OpenRouter, Ollama, llama.cpp, and
// Omarchy's own local models).
struct Provider {
    QString kind; // anthropic or openai, the API it speaks
    QString name; // what answers, as shown: Claude, OpenAI, a local model's name
    QString url;  // the endpoint itself
    QString model;
    QString key = {};    // read for the request and never kept
    QString source = {}; // the setting it came from: anthropic, openai or omarchy
};

extern const QString AnthropicUrl;
extern const QString AnthropicVersion;
// Anthropic's beta that has a declined answer finished by another model.
extern const QString FallbackBeta;
extern const QString DefaultAnthropicModel;
extern const QString OpenAiUrl;
// An Anthropic answer may be this long; the user can stop it sooner.
constexpr int MaxTokens = 64000;
// The longest text Omago sends in one question.
constexpr int MaxLength = 100000;
// curl gives up on an answer that takes longer than this, in seconds.
constexpr int MaxSeconds = 600;

struct Message {
    QString role; // user or assistant
    QString text;
    // An Anthropic answer's own blocks, sent back as they came so the
    // conversation stays as the model wrote it; empty sends `text`.
    QJsonArray content = {};
};

// The request's JSON: streamed, with `system` as the instructions.
// `effort` is Anthropic's, sent to the models that take it.
QByteArray body(const Provider &provider, const QString &system, const QList<Message> &messages,
                const QString &effort);
// What curl reads on its standard input: the address, the headers (the key
// among them) and the body.
QByteArray curlConfig(const Provider &provider, const QByteArray &body);
// curl's own arguments, the same for every request.
QStringList curlArguments();
// A value in curl's config: in quotes, with \ and " escaped.
QString quoted(const QString &value);
// An OpenAI-compatible service's base address ("https://openrouter.ai/api/v1")
// as its chat completions endpoint; a full endpoint stays as it is.
QString chatUrl(const QString &base);
// An address on this machine, which needs no key to be asked.
bool isLocal(const QString &url);
// Whether an Anthropic model takes `output_config.effort`, and the
// server-side fallback for an answer its safety classifiers decline.
bool takesEffort(const QString &model);
bool takesFallbacks(const QString &model);

// The server-sent events of a streamed answer, read as they come.
class Reader {
public:
    explicit Reader(const QString &kind = QStringLiteral("anthropic"));
    // Reads what came; gives back the text it added to the answer.
    QString feed(const QByteArray &data);
    // The stream ended: reads what was left after the last line.
    void finish();

    const QString &text() const { return m_text; }
    // The answer reached its end (message_stop, or [DONE]).
    bool complete() const { return m_complete; }
    // Why the model stopped: end_turn, max_tokens, refusal, stop, length.
    const QString &stopReason() const { return m_stopReason; }
    // What the service said went wrong, in its own words; empty if nothing.
    const QString &error() const { return m_error; }
    // The model that answered, as the service names it.
    const QString &model() const { return m_model; }
    // An Anthropic answer's blocks, in order.
    QJsonArray content() const;
    // What wasn't an event: curl's own complaints.
    const QByteArray &rest() const { return m_rest; }

private:
    void line(const QByteArray &line);
    void event(const QJsonObject &data);
    // An error body ({"error": …}): its message.
    static QString errorOf(const QJsonObject &object);

    QString m_kind;
    QByteArray m_buffer;
    QString m_text;
    bool m_complete = false;
    QString m_stopReason;
    QString m_error;
    QString m_model;
    QByteArray m_rest;
    QList<QJsonObject> m_blocks;
};

// An answer's Markdown made safe to show: outside code, `<` is escaped so no
// HTML is read, and `![` so no picture is fetched from anywhere a prompt in
// the text could name.
QString safeMarkdown(const QString &text);

// An AI command: an instruction carried out on a piece of text (the
// selection, a clipboard entry), Omago's own or one from [[ai.commands]].
struct Command {
    QString id;      // after ai-command: in a command's id
    QString title;   // as shown: translated, for Omago's own
    QString english; // the title in English, which is searched too
    QString prompt;  // what the model is asked to do with the text, in English for Omago's own
    // replace: the result takes the text's place, in the background;
    // preview: it is shown first, with Replace Selection;
    // copy: it goes to the clipboard, in the background;
    // answer: it is shown, an answer about the text rather than a new text;
    // chat: Ask AI, about the text.
    QString output;
    QString glyph = {};
    QStringList keywords = {};
};
// Omago's own, their titles translated into the language Omago is shown in.
QList<Command> builtinCommands();
// What the user's [[ai.commands]] may say as output.
QStringList commandOutputs();
// A command's id from its name: "Fix Tone!" is fix-tone.
QString commandId(const QString &name);
// The instructions every command goes with, for the model.
QString commandSystem();
// The message for a command on `text`: the prompt, then the text set apart,
// unless the prompt (already expanded) put it in itself.
QString commandMessage(const QString &prompt, const QString &text, bool textInPrompt);
// A question about a text, with the text set apart.
QString aboutMessage(const QString &text, const QString &question);
// An answer to put in place of `original`: the wrapping a model may add
// (a code fence, quotes) taken off, and the original's own leading and
// trailing whitespace kept, so a selection is replaced exactly.
QString pasteable(const QString &answer, const QString &original);

// Omarchy's local models (`omarchy models`), as its status file lists them:
// the text model that runs, and where it listens.
struct LocalModel {
    QString recipe; // the model's id in requests
    QString name;
    QString endpoint; // http://127.0.0.1:<port>/v1
};
std::optional<LocalModel> runningModel(const QByteArray &statusJson);
// The status file the shell's models panel watches, and the key the local
// models take, under `home`.
QString statusPath(const QString &home);
QString keyPath(const QString &home);

// A key's attributes in the Secret Service, for secret-tool: Omago's, by
// provider (anthropic or openai).
QStringList keyAttributes(const QString &provider);

} // namespace Ai
