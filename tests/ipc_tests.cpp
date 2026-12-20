#include <QFileInfo>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "ipc.h"

// The socket between the running Bonito and every later `bonito …`.
class IpcTests : public QObject {
    Q_OBJECT

private:
    // send() blocks until the answer is in, so it goes on a thread of its
    // own while this one serves, as the two are separate programs for real.
    static bool send(const QString &path, const QStringList &words, Ipc::Reply *reply) {
        bool sent = false;
        QThread *thread = QThread::create([&] { sent = Ipc::send(path, words, reply); });
        thread->start();
        const bool finished = QTest::qWaitFor([thread] { return thread->isFinished(); }, 10000);
        thread->wait();
        delete thread;
        return finished && sent;
    }

private slots:
    void anAnswerCanComeLater() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + "/bonito.sock";
        Ipc ipc(path);
        Ipc::Respond later;
        QVERIFY(ipc.serve([&](const QStringList &words, const Ipc::Respond &respond) {
            QCOMPARE(words, QStringList({"pick", "", "text", "alpha", "beta"}));
            later = respond;
        }));
        // The asker waits on its thread until the answer is given.
        Ipc::Reply reply;
        bool sent = false;
        QThread *thread = QThread::create([&] { sent = Ipc::send(path, {"pick", "", "text", "alpha", "beta"}, &reply, -1); });
        thread->start();
        QVERIFY(QTest::qWaitFor([&] { return bool(later); }, 5000));
        QTest::qWait(100);
        QVERIFY(thread->isRunning());
        later({true, "beta"});
        QVERIFY(QTest::qWaitFor([&] { return thread->isFinished(); }, 5000));
        delete thread;
        QVERIFY(sent);
        QVERIFY(reply.ok);
        QCOMPARE(reply.message, QString("beta"));
    }

    void wordsReachTheRunningOneAndItsAnswerComesBack() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/bonito.sock";
        Ipc ipc(path);
        QStringList heard;
        QVERIFY(ipc.listen([&](const QStringList &words) {
            heard = words;
            return Ipc::Reply{true, "done"};
        }));

        // Spaces, quotes and anything else arrive as they were given.
        const QStringList words{"stage", "file:~/a b.txt", "ünïcode \"quoted\"\nline", ""};
        Ipc::Reply reply;
        QVERIFY(send(path, words, &reply));
        QCOMPARE(heard, words);
        QVERIFY(reply.ok);
        QCOMPARE(reply.message, QString("done"));
    }

    void aRefusalComesBackAsOne() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/bonito.sock";
        Ipc ipc(path);
        QVERIFY(ipc.listen([](const QStringList &) { return Ipc::Reply{false, "there is no item app:nothing"}; }));
        Ipc::Reply reply;
        QVERIFY(send(path, {"stage", "app:nothing"}, &reply));
        QVERIFY(!reply.ok);
        QCOMPARE(reply.message, QString("there is no item app:nothing"));
    }

    void severalMessagesAreEachAnswered() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/bonito.sock";
        Ipc ipc(path);
        int count = 0;
        QVERIFY(ipc.listen([&](const QStringList &words) { return Ipc::Reply{true, words.value(0) + QString::number(++count)}; }));
        for (int i = 1; i <= 5; ++i) {
            Ipc::Reply reply;
            QVERIFY(send(path, {"toggle"}, &reply));
            QCOMPARE(reply.message, "toggle" + QString::number(i));
        }
    }

    void withNothingListeningSendSaysSo() {
        QTemporaryDir dir;
        Ipc::Reply reply;
        QVERIFY(!Ipc::send(dir.path() + "/bonito.sock", {"toggle"}, &reply));
        // A path too long for a socket is nobody listening, not a crash.
        QVERIFY(!Ipc::send(dir.path() + "/" + QString(200, 'x'), {"toggle"}, &reply));
    }

    void aSocketLeftBehindByACrashIsTakenOver() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/bonito.sock";
        // Bound and never cleaned up, as a killed Bonito leaves it.
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        const QByteArray name = path.toLocal8Bit();
        memcpy(address.sun_path, name.constData(), name.size());
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        QVERIFY(fd >= 0);
        QCOMPARE(::bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)), 0);
        ::close(fd);
        QVERIFY(QFileInfo::exists(path));

        Ipc::Reply reply;
        QVERIFY(!Ipc::send(path, {"toggle"}, &reply));
        Ipc ipc(path);
        QVERIFY(ipc.listen([](const QStringList &) { return Ipc::Reply{true, "alive"}; }));
        QVERIFY(send(path, {"toggle"}, &reply));
        QCOMPARE(reply.message, QString("alive"));
    }

    void onlyTheUserCanTalkToIt() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/bonito.sock";
        Ipc ipc(path);
        QVERIFY(ipc.listen([](const QStringList &) { return Ipc::Reply(); }));
        const QFile::Permissions others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther | QFile::WriteOther
                                          | QFile::ExeOther;
        QVERIFY(!(QFileInfo(path).permissions() & others));
    }

    void theSocketLivesInTheRuntimeDirectory() { QVERIFY(Ipc::defaultPath().endsWith("/bonito.sock")); }
};

QTEST_GUILESS_MAIN(IpcTests)
#include "ipc_tests.moc"
