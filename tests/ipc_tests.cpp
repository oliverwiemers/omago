// Adapted from the Tuna-style Omago's ipc_tests.cpp.
#include <QFileInfo>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "client.h"
#include "ipc.h"

// The socket between the daemon and every `omago …`.
class IpcTests : public QObject {
    Q_OBJECT

private:
    // send() blocks until the answer is in, so it goes on a thread of its
    // own while this one serves, as the two are separate programs for real.
    static bool send(const QString &path, const QStringList &words, Client::Reply *reply, qint64 clock = 0) {
        bool sent = false;
        QThread *thread = QThread::create([&] { sent = Client::send(path, words, reply, 3000, clock); });
        thread->start();
        const bool finished = QTest::qWaitFor([thread] { return thread->isFinished(); }, 10000);
        thread->wait();
        delete thread;
        return finished && sent;
    }

    static void listen(Ipc &ipc, std::function<Ipc::Reply(const Ipc::Request &)> handler) {
        QVERIFY(ipc.serve([handler](const Ipc::Request &request, const Ipc::Respond &respond) { respond(handler(request)); }));
    }

private slots:
    void wordsAndTheClockReachTheDaemonAndTheAnswerComesBack() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/omago.sock";
        Ipc ipc(path);
        Ipc::Request heard;
        listen(ipc, [&](const Ipc::Request &request) {
            heard = request;
            return Ipc::Reply{true, "done"};
        });

        // Spaces, quotes and anything else arrive as they were given.
        const QStringList words{"call", "file:~/a b.txt", "ünïcode \"quoted\"\nline", ""};
        Client::Reply reply;
        QVERIFY(send(path, words, &reply, 1766300000123456789));
        QCOMPARE(heard.words, words);
        QCOMPARE(heard.clock, 1766300000123456789);
        QVERIFY(reply.ok);
        QCOMPARE(reply.message, QString("done"));
    }

    void anAnswerCanComeLater() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/omago.sock";
        Ipc ipc(path);
        Ipc::Respond later;
        QVERIFY(ipc.serve([&](const Ipc::Request &, const Ipc::Respond &respond) { later = respond; }));
        Client::Reply reply;
        bool sent = false;
        QThread *thread = QThread::create([&] { sent = Client::send(path, {"pick"}, &reply, -1); });
        thread->start();
        QVERIFY(QTest::qWaitFor([&] { return bool(later); }, 5000));
        QTest::qWait(100);
        QVERIFY(thread->isRunning());
        later({true, "beta"});
        QVERIFY(QTest::qWaitFor([&] { return thread->isFinished(); }, 5000));
        delete thread;
        QVERIFY(sent);
        QCOMPARE(reply.message, QString("beta"));
    }

    void aRefusalComesBackAsOne() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/omago.sock";
        Ipc ipc(path);
        listen(ipc, [](const Ipc::Request &) { return Ipc::Reply{false, "there is no command 'stage'"}; });
        Client::Reply reply;
        QVERIFY(send(path, {"stage"}, &reply));
        QVERIFY(!reply.ok);
        QCOMPARE(reply.message, QString("there is no command 'stage'"));
    }

    void severalMessagesAreEachAnswered() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/omago.sock";
        Ipc ipc(path);
        int count = 0;
        listen(ipc, [&](const Ipc::Request &request) { return Ipc::Reply{true, request.words.value(0) + QString::number(++count)}; });
        for (int i = 1; i <= 5; ++i) {
            Client::Reply reply;
            QVERIFY(send(path, {"toggle"}, &reply));
            QCOMPARE(reply.message, "toggle" + QString::number(i));
        }
    }

    void withNothingListeningSendSaysSo() {
        QTemporaryDir dir;
        Client::Reply reply;
        QVERIFY(!Client::send(dir.path() + "/omago.sock", {"toggle"}, &reply));
        // A path too long for a socket is nobody listening, not a crash.
        QVERIFY(!Client::send(dir.path() + "/" + QString(200, 'x'), {"toggle"}, &reply));
    }

    void aSocketLeftBehindByACrashIsTakenOver() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/omago.sock";
        // Bound and never cleaned up, as a killed daemon leaves it.
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        const QByteArray name = path.toLocal8Bit();
        memcpy(address.sun_path, name.constData(), size_t(name.size()));
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        QVERIFY(fd >= 0);
        QCOMPARE(::bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)), 0);
        ::close(fd);
        QVERIFY(QFileInfo::exists(path));

        Client::Reply reply;
        QVERIFY(!Client::send(path, {"toggle"}, &reply));
        Ipc ipc(path);
        listen(ipc, [](const Ipc::Request &) { return Ipc::Reply{true, "alive"}; });
        QVERIFY(send(path, {"toggle"}, &reply));
        QCOMPARE(reply.message, QString("alive"));
    }

    void onlyTheUserCanTalkToIt() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/omago.sock";
        Ipc ipc(path);
        listen(ipc, [](const Ipc::Request &) { return Ipc::Reply(); });
        const QFile::Permissions others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther
                                          | QFile::WriteOther | QFile::ExeOther;
        QVERIFY(!(QFileInfo(path).permissions() & others));
    }

    void theSocketsLiveInTheRuntimeDirectory() {
        QTemporaryDir dir;
        qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8());
        QCOMPARE(Client::socketPath(false), dir.path() + "/omago.sock");
        QCOMPARE(Client::lockPath(false), dir.path() + "/omago.lock");
        // The demo never answers for the real one, nor the other way round.
        QCOMPARE(Client::socketPath(true), dir.path() + "/omago-demo.sock");
        QCOMPARE(Client::lockPath(true), dir.path() + "/omago-demo.lock");
        // A relative one doesn't count.
        qputenv("XDG_RUNTIME_DIR", "relative/run");
        QVERIFY(Client::socketPath(false).startsWith('/'));
        qunsetenv("XDG_RUNTIME_DIR");
    }
};

QTEST_GUILESS_MAIN(IpcTests)
#include "ipc_tests.moc"
