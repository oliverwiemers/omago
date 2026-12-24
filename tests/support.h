#pragma once

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>
#include <optional>

#include "platform.h"

// What the test programs share: files in temp directories, and a platform
// that writes down what would have run instead of running it.
namespace Support {

inline bool write(const QString &path, const QByteArray &contents) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

inline QByteArray read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Omarchy's emoji keywords (emojis.json) as omacast's tests give them: the
// second without its variation selector, as some of Omarchy's are.
inline QString emojiKeywords(const QString &directory) {
    const QString path = directory + "/emojis.json";
    write(path, "[{\"e\":\"\\ud83d\\ude02\",\"k\":\"face with tears of joy lol haha\"},"
                "{\"e\":\"\\u2764\",\"k\":\"red heart love\"}]");
    return path;
}

inline bool makeExecutable(const QString &path) {
    return QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
}

class FakePlatform : public Platform {
public:
    struct Call {
        QString program;
        QStringList arguments;
        QByteArray input;
        QString directory;
    };
    // What a program run to its end answers with.
    struct Answer {
        int exitCode = 0;
        QByteArray output;
        QByteArray errors;
    };

    QList<Call> started; // programs let go with start()
    QList<Call> ran;     // programs run to their end with run()
    QHash<QString, Answer> answers; // by program name; anything else exits 0 with no output
    QStringList missing;            // programs that aren't installed
    QList<std::function<void()>> waiting; // what later() was asked to do
    // Answers a run by what it was asked, before `answers` is looked at.
    std::function<std::optional<Answer>(const Call &)> respond;
    // When set, runs wait in `pending` until a test answers them.
    bool holdRuns = false;
    struct Pending {
        Call call;
        Done done;
    };
    QList<Pending> pending;

    bool start(const QString &program, const QStringList &arguments, const QString &directory = QString()) override {
        if (missing.contains(program))
            return false;
        started.append({program, arguments, QByteArray(), directory});
        return true;
    }

    void run(const QString &program, const QStringList &arguments, const QByteArray &input, Done done) override {
        const Call call{program, arguments, input, QString()};
        ran.append(call);
        if (missing.contains(program)) {
            done(-1, QByteArray(), QByteArray());
            return;
        }
        if (holdRuns) {
            pending.append({call, std::move(done)});
            return;
        }
        const Answer answer = answerFor(call);
        done(answer.exitCode, answer.output, answer.errors);
    }

    Answer answerFor(const Call &call) const {
        if (respond)
            if (const std::optional<Answer> answer = respond(call))
                return *answer;
        return answers.value(call.program);
    }

    // Answers the runs that wait, in the order they came.
    void answerPending() {
        while (!pending.isEmpty()) {
            Pending next = pending.takeFirst();
            const Answer answer = answerFor(next.call);
            next.done(answer.exitCode, answer.output, answer.errors);
        }
    }

    void later(int, std::function<void()> then) override { waiting.append(std::move(then)); }

    // Calls to the Omarchy shell over its socket; without one, none go.
    QList<QStringList> shellCalls;
    bool shellSocket = true;
    bool shell(const QStringList &call) override {
        if (!shellSocket)
            return false;
        shellCalls.append(call);
        return true;
    }
    // The last OSD sent to the shell ({icon, message, duration}), or {}.
    QJsonObject lastOsdShown() const {
        for (auto it = shellCalls.crbegin(); it != shellCalls.crend(); ++it)
            if (it->mid(0, 2) == QStringList{"osd", "show"})
                return QJsonDocument::fromJson(it->value(2).toUtf8()).object();
        return QJsonObject();
    }
    QString lastOsd() const { return lastOsdShown().value("message").toString(); }

    // Desktop notifications sent.
    struct Notification {
        QString title;
        QString body;
        QString glyph;
    };
    QList<Notification> notified;
    bool notify(const QString &title, const QString &body, const QString &glyph) override {
        notified.append({title, body, glyph});
        return true;
    }

    // Programs whose output streams: a test sends it and ends them.
    struct Stream {
        Call call;
        Output output;
        Finished done;
        bool stopped = false;
        bool ended = false;
    };
    QList<Stream> streams;
    int stream(const QString &program, const QStringList &arguments, const QByteArray &input, Output output,
               Finished done) override {
        streams.append({{program, arguments, input, QString()}, std::move(output), std::move(done)});
        if (missing.contains(program)) {
            streams.last().ended = true;
            streams.last().done(-1);
        }
        return int(streams.size());
    }
    void stop(int job) override {
        if (job < 1 || job > streams.size() || streams[job - 1].ended)
            return;
        streams[job - 1].stopped = true;
        end(job, 143);
    }
    // The last stream's number, or 0.
    int lastStream() const { return int(streams.size()); }
    void send(int job, const QByteArray &data) {
        if (job >= 1 && job <= streams.size() && !streams[job - 1].ended)
            streams[job - 1].output(data);
    }
    void end(int job, int exitCode) {
        if (job < 1 || job > streams.size() || streams[job - 1].ended)
            return;
        streams[job - 1].ended = true;
        streams[job - 1].done(exitCode);
    }

    // Lets the pauses pass.
    void flush() {
        while (!waiting.isEmpty())
            waiting.takeFirst()();
    }

    // The last call of a program among those started or run, or an empty one.
    Call last(const QString &program) const {
        for (auto list : {&ran, &started})
            for (auto call = list->crbegin(); call != list->crend(); ++call)
                if (call->program == program)
                    return *call;
        return {};
    }

    bool used(const QString &program) const { return !last(program).program.isEmpty(); }

    // The last program started or run, or an empty call when there was none,
    // so a test that expected one fails instead of crashing.
    Call lastStarted() const { return started.value(started.size() - 1); }
    Call lastRan() const { return ran.value(ran.size() - 1); }
};

} // namespace Support
