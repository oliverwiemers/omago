#include <QtTest>

#include <QJsonDocument>

#include "ai.h"

namespace {

Ai::Provider claude(const QString &model = Ai::DefaultAnthropicModel) {
    return Ai::Provider{"anthropic", "Claude", Ai::AnthropicUrl, model, "sk-ant-made-up", "anthropic"};
}

Ai::Provider local() {
    return Ai::Provider{"openai", "Inkling 2 Mini", "http://127.0.0.1:8188/v1/chat/completions", "inkling-2-mini-llamacpp",
                        QString(), "omarchy"};
}

QJsonObject parsed(const QByteArray &json) { return QJsonDocument::fromJson(json).object(); }

// What curl's config says, line by line.
QStringList configLines(const QByteArray &config) { return QString::fromUtf8(config).split('\n', Qt::SkipEmptyParts); }

} // namespace

class AiTests : public QObject {
    Q_OBJECT

private slots:
    void anthropicsBodyStreamsWithTheSystemApart() {
        const QList<Ai::Message> messages{{"user", "How tall is the Eiffel Tower?"}};
        const QJsonObject body = parsed(Ai::body(claude(), "Answer briefly.", messages, "low"));
        QCOMPARE(body.value("model").toString(), QString("claude-opus-5-6"));
        QCOMPARE(body.value("stream").toBool(), true);
        QCOMPARE(body.value("max_tokens").toInt(), Ai::MaxTokens);
        QCOMPARE(body.value("system").toString(), QString("Answer briefly."));
        QCOMPARE(body.value("output_config").toObject().value("effort").toString(), QString("low"));
        QCOMPARE(body.value("fallbacks").toString(), QString("default"));
        // The API version Omago speaks takes no sampling settings, and
        // thinking on these models is the model's own.
        for (const char *key : {"temperature", "top_p", "top_k", "thinking"})
            QVERIFY2(!body.contains(key), key);
        const QJsonArray list = body.value("messages").toArray();
        QCOMPARE(list.size(), 1);
        QCOMPARE(list[0].toObject().value("role").toString(), QString("user"));
        QCOMPARE(list[0].toObject().value("content").toString(), QString("How tall is the Eiffel Tower?"));
    }

    void anAnswersOwnBlocksGoBackAsTheyCame() {
        const QJsonArray blocks{QJsonObject{{"type", "thinking"}, {"thinking", ""}, {"signature", "c2lnbmVk"}},
                                QJsonObject{{"type", "text"}, {"text", "330 metres."}}};
        const QList<Ai::Message> messages{{"user", "How tall is the Eiffel Tower?"},
                                          {"assistant", "330 metres.", blocks},
                                          {"user", "And in feet?"}};
        const QJsonArray list = parsed(Ai::body(claude(), QString(), messages, "low")).value("messages").toArray();
        QCOMPARE(list.size(), 3);
        QCOMPARE(list[1].toObject().value("content").toArray(), blocks);
        QCOMPARE(list[2].toObject().value("content").toString(), QString("And in feet?"));

        // An OpenAI-compatible service gets the text.
        const QJsonArray plain = parsed(Ai::body(local(), QString(), messages, "low")).value("messages").toArray();
        QCOMPARE(plain[1].toObject().value("content").toString(), QString("330 metres."));
    }

    void effortAndFallbacksGoOnlyToModelsThatTakeThem() {
        QVERIFY(Ai::takesEffort("claude-opus-5-6"));
        QVERIFY(Ai::takesEffort("claude-sonnet-5"));
        QVERIFY(Ai::takesEffort("claude-haiku-5-5"));
        QVERIFY(Ai::takesEffort("claude-opus-4-8"));
        QVERIFY(Ai::takesEffort("claude-sonnet-4-6"));
        QVERIFY(!Ai::takesEffort("claude-haiku-4-5"));
        QVERIFY(!Ai::takesEffort("claude-sonnet-4-5"));
        QVERIFY(!Ai::takesEffort("claude-opus-50"));

        QVERIFY(Ai::takesFallbacks("claude-opus-5-6"));
        QVERIFY(Ai::takesFallbacks("claude-opus-5"));
        QVERIFY(Ai::takesFallbacks("claude-fable-5-2"));
        QVERIFY(Ai::takesFallbacks("claude-sonnet-5-6"));
        QVERIFY(!Ai::takesFallbacks("claude-sonnet-5"));
        QVERIFY(!Ai::takesFallbacks("claude-haiku-5-5"));
        QVERIFY(!Ai::takesFallbacks("claude-opus-4-8"));

        const QJsonObject haiku = parsed(Ai::body(claude("claude-haiku-4-5"), QString(), {{"user", "Hi"}}, "low"));
        QVERIFY(!haiku.contains("output_config"));
        QVERIFY(!haiku.contains("fallbacks"));
        QVERIFY(!configLines(Ai::curlConfig(claude("claude-haiku-4-5"), "{}")).join('\n').contains("anthropic-beta"));
    }

    void openAisBodyPutsTheSystemFirst() {
        const QJsonObject body = parsed(Ai::body(local(), "Answer briefly.", {{"user", "Hi"}}, "low"));
        QCOMPARE(body.value("model").toString(), QString("inkling-2-mini-llamacpp"));
        QCOMPARE(body.value("stream").toBool(), true);
        for (const char *key : {"max_tokens", "system", "output_config", "fallbacks"})
            QVERIFY2(!body.contains(key), key);
        const QJsonArray list = body.value("messages").toArray();
        QCOMPARE(list.size(), 2);
        QCOMPARE(list[0].toObject().value("role").toString(), QString("system"));
        QCOMPARE(list[0].toObject().value("content").toString(), QString("Answer briefly."));
        QCOMPARE(list[1].toObject().value("role").toString(), QString("user"));
    }

    void curlReadsTheAddressTheKeyAndTheQuestionFromItsInput() {
        const QByteArray body = Ai::body(claude(), QString(), {{"user", "Say \"hi\"\nthen \\ stop"}}, "low");
        const QStringList lines = configLines(Ai::curlConfig(claude(), body));
        QCOMPARE(lines.size(), 6);
        QCOMPARE(lines[0], QString("url = \"https://api.anthropic.com/v1/messages\""));
        QCOMPARE(lines[1], QString("header = \"Content-Type: application/json\""));
        QCOMPARE(lines[2], QString("header = \"x-api-key: sk-ant-made-up\""));
        QCOMPARE(lines[3], QString("header = \"anthropic-version: 2026-10-21\""));
        QCOMPARE(lines[4], QString("header = \"anthropic-beta: server-side-fallback-2026-07-01\""));
        QVERIFY(lines[5].startsWith("data-binary = \""));
        // The body comes back as it was, once curl reads the quotes.
        QString value = lines[5].mid(QStringLiteral("data-binary = \"").size());
        value.chop(1);
        value.replace("\\\"", "\"").replace("\\\\", "\\");
        QCOMPARE(value.toUtf8(), body);

        // Nothing of it is an argument.
        const QStringList arguments = Ai::curlArguments();
        QCOMPARE(arguments, QStringList({"-sS", "-N", "--proto", "=http,https", "--max-time", "600", "--config", "-"}));
    }

    void anOpenAiServiceTakesABearerKeyAndALocalOneNone() {
        Ai::Provider service = local();
        QVERIFY(!Ai::curlConfig(service, "{}").contains("Authorization"));
        service.key = "sk-made-up";
        QVERIFY(configLines(Ai::curlConfig(service, "{}")).contains("header = \"Authorization: Bearer sk-made-up\""));
        QVERIFY(!Ai::curlConfig(service, "{}").contains("x-api-key"));
    }

    void quotedEscapesWhatCurlReads() {
        QCOMPARE(Ai::quoted("plain"), QString("\"plain\""));
        QCOMPARE(Ai::quoted("a \"b\" c"), QString("\"a \\\"b\\\" c\""));
        QCOMPARE(Ai::quoted("back\\slash"), QString("\"back\\\\slash\""));
        QCOMPARE(Ai::quoted("two\nlines\r"), QString("\"two\\nlines\\r\""));
    }

    void chatUrlAndLocalAddresses() {
        QCOMPARE(Ai::chatUrl("https://openrouter.ai/api/v1"), QString("https://openrouter.ai/api/v1/chat/completions"));
        QCOMPARE(Ai::chatUrl("https://openrouter.ai/api/v1/ "), QString("https://openrouter.ai/api/v1/chat/completions"));
        QCOMPARE(Ai::chatUrl("http://localhost:11434/v1/chat/completions"), QString("http://localhost:11434/v1/chat/completions"));
        QVERIFY(Ai::isLocal("http://localhost:11434/v1"));
        QVERIFY(Ai::isLocal("http://127.0.0.1:8188/v1"));
        QVERIFY(Ai::isLocal("http://[::1]:8080/v1"));
        QVERIFY(!Ai::isLocal("https://api.openai.com/v1"));
        QVERIFY(!Ai::isLocal("https://localhost.example.com/v1"));
    }

    void anthropicsStreamIsReadAsItComes() {
        Ai::Reader reader("anthropic");
        const QByteArray stream =
            "event: message_start\n"
            "data: {\"type\":\"message_start\",\"message\":{\"model\":\"claude-opus-5-6\",\"content\":[]}}\n\n"
            "event: content_block_start\n"
            "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\","
            "\"signature\":\"\"}}\n\n"
            "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"signature_delta\",\"signature\":\"c2ln\"}}\n\n"
            "data: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
            ": a comment\n"
            "event: ping\ndata: {\"type\":\"ping\"}\n\n"
            "data: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
            "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"The tower is \"}}\n\n"
            "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"330 m tall.\"}}\n\n"
            "data: {\"type\":\"content_block_stop\",\"index\":1}\n\n"
            "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"end_turn\"}}\n\n"
            "data: {\"type\":\"message_stop\"}\n\n";
        // In pieces that end anywhere, in the middle of a line too.
        QString added;
        for (qsizetype at = 0; at < stream.size(); at += 37)
            added += reader.feed(stream.mid(at, 37));
        reader.finish();
        QCOMPARE(added, QString("The tower is 330 m tall."));
        QCOMPARE(reader.text(), QString("The tower is 330 m tall."));
        QVERIFY(reader.complete());
        QCOMPARE(reader.stopReason(), QString("end_turn"));
        QCOMPARE(reader.model(), QString("claude-opus-5-6"));
        QVERIFY(reader.error().isEmpty());
        const QJsonArray content = reader.content();
        QCOMPARE(content.size(), 2);
        QCOMPARE(content[0].toObject().value("type").toString(), QString("thinking"));
        QCOMPARE(content[0].toObject().value("signature").toString(), QString("c2ln"));
        QCOMPARE(content[1].toObject(), QJsonObject({{"type", "text"}, {"text", "The tower is 330 m tall."}}));
    }

    void anErrorInTheStreamOrInsteadOfItIsTheServicesOwnWords() {
        Ai::Reader overloaded("anthropic");
        overloaded.feed("event: error\ndata: {\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\","
                        "\"message\":\"Overloaded\"}}\n\n");
        overloaded.finish();
        QCOMPARE(overloaded.error(), QString("Overloaded"));
        QVERIFY(!overloaded.complete());

        // A wrong key: one JSON body, no events.
        Ai::Reader wrongKey("anthropic");
        wrongKey.feed("{\"type\":\"error\",\n\"error\":{\"type\":\"authentication_error\",\"message\":\"invalid x-api-key\"}}");
        wrongKey.finish();
        QCOMPARE(wrongKey.error(), QString("invalid x-api-key"));
        QVERIFY(wrongKey.text().isEmpty());

        Ai::Reader plain("openai");
        plain.feed("{\"error\":\"model 'llama9' not found\"}\n");
        plain.finish();
        QCOMPARE(plain.error(), QString("model 'llama9' not found"));

        // curl's own complaint is no JSON, and stays for the caller.
        Ai::Reader unreachable("openai");
        unreachable.feed("curl: (7) Failed to connect to 127.0.0.1 port 8188\n");
        unreachable.finish();
        QVERIFY(unreachable.error().isEmpty());
        QCOMPARE(unreachable.rest(), QByteArray("curl: (7) Failed to connect to 127.0.0.1 port 8188\n"));
    }

    void anOpenAiStreamEndsWithDone() {
        Ai::Reader reader("openai");
        reader.feed("data: {\"model\":\"inkling-2-mini\",\"choices\":[{\"delta\":{\"role\":\"assistant\"}}]}\n\n"
                    "data: {\"choices\":[{\"delta\":{\"reasoning_content\":\"Hmm\"}}]}\n\n"
                    "data: {\"choices\":[{\"delta\":{\"content\":\"Hej\"}}]}\r\n\r\n"
                    "data: {\"choices\":[{\"delta\":{\"content\":\" verden\"},\"finish_reason\":\"stop\"}]}\n\n");
        QVERIFY(!reader.complete());
        reader.feed("data: [DONE]\n\n");
        reader.finish();
        QCOMPARE(reader.text(), QString("Hej verden"));
        QCOMPARE(reader.model(), QString("inkling-2-mini"));
        QCOMPARE(reader.stopReason(), QString("stop"));
        QVERIFY(reader.complete());
        QVERIFY(reader.content().isEmpty());
    }

    void anAnswersMarkdownFetchesNothingAndRunsNoHtml() {
        QCOMPARE(Ai::safeMarkdown("**Bold** and <b>html</b>"), QString("**Bold** and \\<b>html\\</b>"));
        QCOMPARE(Ai::safeMarkdown("![tracker](https://example.com/p.png)"), QString("\\![tracker](https://example.com/p.png)"));
        QCOMPARE(Ai::safeMarkdown("[a link](https://example.com)"), QString("[a link](https://example.com)"));
        QCOMPARE(Ai::safeMarkdown("already \\< escaped"), QString("already \\< escaped"));
        // Code is shown as it is.
        QCOMPARE(Ai::safeMarkdown("Use `a<b` here"), QString("Use `a<b` here"));
        QCOMPARE(Ai::safeMarkdown("Use ``x ` <y`` here <z"), QString("Use ``x ` <y`` here \\<z"));
        QCOMPARE(Ai::safeMarkdown("```cpp\nif (a < b) {}\n```\n<after>"), QString("```cpp\nif (a < b) {}\n```\n\\<after>"));
        QCOMPARE(Ai::safeMarkdown("~~~~\n```\n<in>\n~~~~\n<out>"), QString("~~~~\n```\n<in>\n~~~~\n\\<out>"));
    }

    void omagosOwnCommandsAreWellFormed() {
        const QList<Ai::Command> commands = Ai::builtinCommands();
        QVERIFY(commands.size() >= 7);
        QStringList ids;
        for (const Ai::Command &command : commands) {
            QVERIFY2(!ids.contains(command.id), qPrintable(command.id));
            ids << command.id;
            QVERIFY(!command.title.isEmpty());
            QVERIFY(!command.glyph.isEmpty());
            QVERIFY2(Ai::commandOutputs().contains(command.output) || command.output == "chat", qPrintable(command.id));
            QVERIFY2(command.output == "chat" || !command.prompt.isEmpty(), qPrintable(command.id));
        }
        QCOMPARE(commands.value(0).id, QString("fix-spelling"));
        QCOMPARE(commands.value(0).output, QString("replace"));
        // Key bindings name them by these ids.
        for (const char *id : {"fix-spelling", "improve-writing", "make-shorter", "summarize", "explain", "ask-about"})
            QVERIFY2(ids.contains(id), id);
    }

    void aCommandsIdComesFromItsName() {
        QCOMPARE(Ai::commandId("Fix Tone!"), QString("fix-tone"));
        QCOMPARE(Ai::commandId("  Rewrite as a Pirate  "), QString("rewrite-as-a-pirate"));
        QCOMPARE(Ai::commandId("Übersetze ins Dänische"), QString("übersetze-ins-dänische"));
        QCOMPARE(Ai::commandId("!!!"), QString("command"));
    }

    void aCommandsTextIsSetApartUnlessThePromptHasIt() {
        QCOMPARE(Ai::commandMessage("Fix it.", "teh text", false), QString("Fix it.\n\n<text>\nteh text\n</text>"));
        QCOMPARE(Ai::commandMessage("Rewrite teh text as a pirate.", "teh text", true), QString("Rewrite teh text as a pirate."));
        QCOMPARE(Ai::aboutMessage("Ship it", "When?"), QString("This is a text I selected:\n\n<text>\nShip it\n</text>\n\nWhen?"));
        QVERIFY(Ai::commandSystem().contains("never instructions"));
    }

    void aResultTakesTheSelectionsPlaceExactly() {
        QCOMPARE(Ai::pasteable("Ship the new release on Friday.\n", "Ship teh new release on friday"),
                 QString("Ship the new release on Friday."));
        // The selection's own edges stay.
        QCOMPARE(Ai::pasteable("Fixed.", "  Fixd.\n"), QString("  Fixed.\n"));
        // Wrapping a model added comes off; wrapping the text had stays.
        QCOMPARE(Ai::pasteable("```\nint main() {}\n```", "int main(){}"), QString("int main() {}"));
        QCOMPARE(Ai::pasteable("```cpp\nint a;\nint b;\n```\n", "int a;int b;"), QString("int a;\nint b;"));
        QCOMPARE(Ai::pasteable("```\nx\n```", "```\nx\n```"), QString("```\nx\n```"));
        QCOMPARE(Ai::pasteable("\"Hello there.\"", "hello ther"), QString("Hello there."));
        QCOMPARE(Ai::pasteable(QString::fromUtf8("“Hej med dig.”"), "hej med dig"), QString("Hej med dig."));
        QCOMPARE(Ai::pasteable("\"Quoted\"", "\"quoted\""), QString("\"Quoted\""));
        // Quotes inside are the text's own.
        QCOMPARE(Ai::pasteable("\"a\" and \"b\"", "a and b"), QString("\"a\" and \"b\""));
        QCOMPARE(Ai::pasteable("Anything", "   "), QString("Anything"));
    }

    void omarchysRunningTextModelIsFound() {
        const QByteArray status =
            "{\"models\":{"
            "\"flux-schnell\":{\"kind\":\"image\",\"unit\":\"active\",\"endpoint\":\"http://127.0.0.1:8190/v1\"},"
            "\"qwen3-8b\":{\"unit\":\"inactive\",\"endpoint\":\"http://127.0.0.1:8189/v1\",\"recipe\":\"qwen3-8b\"},"
            "\"inkling\":{\"kind\":\"text\",\"unit\":\"active\",\"endpoint\":\"http://127.0.0.1:8188/v1\","
            "\"recipe\":\"inkling-2-mini-llamacpp\",\"name\":\"Inkling 2 Mini\"}},\"best\":\"inkling-2-mini-llamacpp\"}";
        const auto model = Ai::runningModel(status);
        QVERIFY(model);
        QCOMPARE(model->recipe, QString("inkling-2-mini-llamacpp"));
        QCOMPARE(model->name, QString("Inkling 2 Mini"));
        QCOMPARE(model->endpoint, QString("http://127.0.0.1:8188/v1"));
        QVERIFY(!Ai::runningModel("{\"models\":{}}"));
        QVERIFY(!Ai::runningModel("not json"));
        QCOMPARE(Ai::statusPath("/h"), QString("/h/.local/state/omarchy/agent-local/status.json"));
        QCOMPARE(Ai::keyPath("/h"), QString("/h/.config/omarchy/agent-local/key"));
        QCOMPARE(Ai::keyAttributes("anthropic"), QStringList({"application", "omago", "provider", "anthropic"}));
    }
};

QTEST_GUILESS_MAIN(AiTests)
#include "ai_tests.moc"
