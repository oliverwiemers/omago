#include "ai.h"

#include <QJsonDocument>
#include <QJsonValue>
#include <QRegularExpression>
#include <QUrl>

const QString Ai::AnthropicUrl = QStringLiteral("https://api.anthropic.com/v1/messages");
const QString Ai::AnthropicVersion = QStringLiteral("2026-10-21");
const QString Ai::FallbackBeta = QStringLiteral("server-side-fallback-2026-07-01");
const QString Ai::DefaultAnthropicModel = QStringLiteral("claude-opus-5-6");
const QString Ai::OpenAiUrl = QStringLiteral("https://api.openai.com/v1");

bool Ai::takesEffort(const QString &model) {
    static const QRegularExpression family(
        QStringLiteral("^claude-(?:(?:fable|mythos|opus|sonnet|haiku)-5|opus-4-[5-8]|sonnet-4-6)(?:$|[-.])"));
    return family.match(model).hasMatch();
}

bool Ai::takesFallbacks(const QString &model) {
    static const QRegularExpression family(
        QStringLiteral("^claude-(?:fable-5-[12]|opus-5(?:-[56])?|sonnet-5-[56])$"));
    return family.match(model).hasMatch();
}

QByteArray Ai::body(const Provider &provider, const QString &system, const QList<Message> &messages,
                    const QString &effort) {
    QJsonArray list;
    if (provider.kind != "anthropic" && !system.isEmpty())
        list << QJsonObject{{"role", "system"}, {"content", system}};
    for (const Message &message : messages) {
        if (provider.kind == "anthropic" && !message.content.isEmpty())
            list << QJsonObject{{"role", message.role}, {"content", message.content}};
        else
            list << QJsonObject{{"role", message.role}, {"content", message.text}};
    }
    QJsonObject request{{"model", provider.model}, {"stream", true}, {"messages", list}};
    if (provider.kind == "anthropic") {
        request.insert("max_tokens", MaxTokens);
        if (!system.isEmpty())
            request.insert("system", system);
        if (!effort.isEmpty() && takesEffort(provider.model))
            request.insert("output_config", QJsonObject{{"effort", effort}});
        // A declined answer is finished by the model Anthropic picks for
        // what declined it, in the same stream.
        if (takesFallbacks(provider.model))
            request.insert("fallbacks", "default");
    }
    return QJsonDocument(request).toJson(QJsonDocument::Compact);
}

QString Ai::quoted(const QString &value) {
    QString out = value;
    out.replace('\\', QLatin1String("\\\\"));
    out.replace('"', QLatin1String("\\\""));
    // A compact JSON body has no line breaks of its own; a header never does.
    out.replace('\n', QLatin1String("\\n"));
    out.replace('\r', QLatin1String("\\r"));
    return '"' + out + '"';
}

QByteArray Ai::curlConfig(const Provider &provider, const QByteArray &body) {
    QStringList lines;
    lines << "url = " + quoted(provider.url);
    lines << "header = " + quoted(QStringLiteral("Content-Type: application/json"));
    if (provider.kind == "anthropic") {
        lines << "header = " + quoted("x-api-key: " + provider.key);
        lines << "header = " + quoted("anthropic-version: " + AnthropicVersion);
        if (takesFallbacks(provider.model))
            lines << "header = " + quoted("anthropic-beta: " + FallbackBeta);
    } else if (!provider.key.isEmpty()) {
        lines << "header = " + quoted("Authorization: Bearer " + provider.key);
    }
    lines << "data-binary = " + quoted(QString::fromUtf8(body));
    return (lines.join('\n') + '\n').toUtf8();
}

QStringList Ai::curlArguments() {
    // -N: each piece as it comes. No -f, so a refusal's body (the service's
    // own words) comes through too. Only the web is asked, whatever address
    // a setting or a status file names, and no redirect is followed.
    return {QStringLiteral("-sS"),        QStringLiteral("-N"),       QStringLiteral("--proto"), QStringLiteral("=http,https"),
            QStringLiteral("--max-time"), QString::number(MaxSeconds), QStringLiteral("--config"), QStringLiteral("-")};
}

QString Ai::chatUrl(const QString &base) {
    QString url = base.trimmed();
    while (url.endsWith('/'))
        url.chop(1);
    if (url.endsWith(QLatin1String("/chat/completions")))
        return url;
    return url + QStringLiteral("/chat/completions");
}

bool Ai::isLocal(const QString &url) {
    const QString host = QUrl(url).host().toLower();
    return host == "localhost" || host == "127.0.0.1" || host == "::1" || host.startsWith(QLatin1String("127."));
}

Ai::Reader::Reader(const QString &kind) : m_kind(kind) {}

QString Ai::Reader::feed(const QByteArray &data) {
    const QString before = m_text;
    m_buffer += data;
    qsizetype end;
    while ((end = m_buffer.indexOf('\n')) >= 0) {
        QByteArray next = m_buffer.left(end);
        m_buffer.remove(0, end + 1);
        if (next.endsWith('\r'))
            next.chop(1);
        line(next);
    }
    return m_text.mid(before.size());
}

void Ai::Reader::finish() {
    if (!m_buffer.isEmpty()) {
        line(m_buffer);
        m_buffer.clear();
    }
    // An error the service answered with instead of a stream: one JSON
    // body, perhaps over several lines.
    if (m_error.isEmpty() && !m_rest.trimmed().isEmpty()) {
        const QJsonDocument document = QJsonDocument::fromJson(m_rest.trimmed());
        if (document.isObject())
            m_error = errorOf(document.object());
    }
}

void Ai::Reader::line(const QByteArray &raw) {
    if (raw.isEmpty() || raw.startsWith(':'))
        return;
    if (raw.startsWith("event:"))
        return;
    if (!raw.startsWith("data:")) {
        m_rest += raw + '\n';
        return;
    }
    const QByteArray data = raw.mid(5).trimmed();
    if (data == "[DONE]") {
        m_complete = true;
        return;
    }
    const QJsonDocument document = QJsonDocument::fromJson(data);
    if (document.isObject())
        event(document.object());
}

QString Ai::Reader::errorOf(const QJsonObject &object) {
    const QJsonValue error = object.value("error");
    if (error.isObject()) {
        const QString message = error.toObject().value("message").toString();
        return message.isEmpty() ? error.toObject().value("type").toString() : message;
    }
    if (error.isString())
        return error.toString();
    return object.value("message").toString();
}

void Ai::Reader::event(const QJsonObject &data) {
    if (data.contains("error")) {
        m_error = errorOf(data);
        return;
    }
    if (m_kind != "anthropic") {
        if (m_model.isEmpty())
            m_model = data.value("model").toString();
        const QJsonObject choice = data.value("choices").toArray().at(0).toObject();
        // Some servers send what the model thought as reasoning_content;
        // only the answer is shown.
        m_text += choice.value("delta").toObject().value("content").toString();
        const QString finish = choice.value("finish_reason").toString();
        if (!finish.isEmpty())
            m_stopReason = finish;
        return;
    }
    const QString type = data.value("type").toString();
    if (type == "message_start") {
        m_model = data.value("message").toObject().value("model").toString();
    } else if (type == "content_block_start") {
        const int index = data.value("index").toInt();
        while (m_blocks.size() <= index)
            m_blocks << QJsonObject();
        m_blocks[index] = data.value("content_block").toObject();
    } else if (type == "content_block_delta") {
        const int index = data.value("index").toInt();
        while (m_blocks.size() <= index)
            m_blocks << QJsonObject();
        QJsonObject &block = m_blocks[index];
        const QJsonObject delta = data.value("delta").toObject();
        const QString kind = delta.value("type").toString();
        if (kind == "text_delta") {
            const QString text = delta.value("text").toString();
            block.insert("text", block.value("text").toString() + text);
            m_text += text;
        } else if (kind == "thinking_delta") {
            block.insert("thinking", block.value("thinking").toString() + delta.value("thinking").toString());
        } else if (kind == "signature_delta") {
            block.insert("signature", delta.value("signature").toString());
        }
    } else if (type == "message_delta") {
        const QString reason = data.value("delta").toObject().value("stop_reason").toString();
        if (!reason.isEmpty())
            m_stopReason = reason;
    } else if (type == "message_stop") {
        m_complete = true;
    }
}

QJsonArray Ai::Reader::content() const {
    QJsonArray out;
    for (const QJsonObject &block : m_blocks)
        if (!block.isEmpty())
            out << block;
    return out;
}

QString Ai::safeMarkdown(const QString &text) {
    static const QRegularExpression fenceMark(QStringLiteral("^ {0,3}(`{3,}|~{3,})"));
    QStringList lines = text.split('\n');
    QChar fence;
    qsizetype fenceLength = 0;
    for (QString &line : lines) {
        const QRegularExpressionMatch mark = fenceMark.match(line);
        if (mark.hasMatch()) {
            const QString marker = mark.captured(1);
            if (fenceLength == 0) {
                fence = marker.at(0);
                fenceLength = marker.size();
                continue;
            }
            if (marker.at(0) == fence && marker.size() >= fenceLength) {
                fenceLength = 0;
                continue;
            }
        }
        if (fenceLength > 0)
            continue;
        QString out;
        out.reserve(line.size() + 8);
        qsizetype i = 0;
        while (i < line.size()) {
            const QChar c = line.at(i);
            if (c == '`') {
                // A code span is shown as it is, up to its closing run.
                qsizetype run = 0;
                while (i + run < line.size() && line.at(i + run) == '`')
                    ++run;
                const qsizetype close = line.indexOf(QString(run, '`'), i + run);
                const qsizetype end = close >= 0 ? close + run : i + run;
                out += line.mid(i, end - i);
                i = end;
                continue;
            }
            if (c == '\\' && i + 1 < line.size()) {
                out += line.mid(i, 2);
                i += 2;
                continue;
            }
            if (c == '<')
                out += QLatin1String("\\<");
            else if (c == '!' && i + 1 < line.size() && line.at(i + 1) == '[')
                out += QLatin1String("\\!");
            else
                out += c;
            ++i;
        }
        line = out;
    }
    return lines.join('\n');
}

std::optional<Ai::LocalModel> Ai::runningModel(const QByteArray &statusJson) {
    const QJsonObject models = QJsonDocument::fromJson(statusJson).object().value("models").toObject();
    for (auto it = models.constBegin(); it != models.constEnd(); ++it) {
        const QJsonObject model = it.value().toObject();
        // Rows without a kind are text models; image and music ones can't
        // answer a question.
        const QString kind = model.value("kind").toString("text");
        if (kind != "text" || model.value("unit").toString() != "active")
            continue;
        const QString endpoint = model.value("endpoint").toString();
        const QString recipe = model.value("recipe").toString(it.key());
        if (endpoint.isEmpty() || recipe.isEmpty())
            continue;
        return LocalModel{recipe, model.value("name").toString(recipe), endpoint};
    }
    return std::nullopt;
}

QString Ai::statusPath(const QString &home) { return home + QStringLiteral("/.local/state/omarchy/agent-local/status.json"); }

QString Ai::keyPath(const QString &home) { return home + QStringLiteral("/.config/omarchy/agent-local/key"); }

QStringList Ai::keyAttributes(const QString &provider) {
    return {QStringLiteral("application"), QStringLiteral("omago"), QStringLiteral("provider"), provider};
}
