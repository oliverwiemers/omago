#include <QtTest>
#include <unistd.h>

#include "processes.h"
#include "reminders.h"
#include "support.h"

class RemindersTests : public QObject {
    Q_OBJECT

private slots:
    void aQueryNamesTheTimeAndWhatToSay_data() {
        QTest::addColumn<QString>("query");
        QTest::addColumn<int>("minutes");
        QTest::addColumn<QString>("message");
        QTest::newRow("bare minutes") << "timer 10" << 10 << "";
        QTest::newRow("bare with a message") << "timer 10 tea" << 10 << "tea";
        QTest::newRow("m") << "timer 25m" << 25 << "";
        QTest::newRow("min") << "timer 5 min pasta" << 5 << "pasta";
        QTest::newRow("minutes") << "reminder 45 minutes stand up" << 45 << "stand up";
        QTest::newRow("hours") << "timer 2 hours" << 120 << "";
        QTest::newRow("h and m") << "timer 1h30m" << 90 << "";
        QTest::newRow("h and bare") << "timer 1h 30 bread" << 90 << "bread";
        QTest::newRow("hour and minutes") << "remind me in 1 hour and 15 minutes to call Ada" << 75 << "call Ada";
        QTest::newRow("decimal hours") << "timer 1.5h" << 90 << "";
        QTest::newRow("comma hours") << "timer 1,5 h" << 90 << "";
        QTest::newRow("remind me in") << "remind me in 20 minutes to call Ada" << 20 << "call Ada";
        QTest::newRow("remind") << "remind 15 check the oven" << 15 << "check the oven";
        QTest::newRow("colon") << "timer 10: tea" << 10 << "tea";
        QTest::newRow("dash") << "timer 10 - tea" << 10 << "tea";
        QTest::newRow("for") << "timer 3m for the eggs" << 3 << "the eggs";
        QTest::newRow("a word starting with m") << "timer 10 milk" << 10 << "milk";
        QTest::newRow("case") << "Timer 10 Tea" << 10 << "Tea";
        QTest::newRow("a week") << "timer 168h" << 7 * 24 * 60 << "";
        QTest::newRow("numbers in the message") << "timer 5 take 2 pills" << 5 << "take 2 pills";
    }
    void aQueryNamesTheTimeAndWhatToSay() {
        QFETCH(QString, query);
        QFETCH(int, minutes);
        QFETCH(QString, message);
        const auto request = Reminders::parse(query);
        QVERIFY(request);
        QCOMPARE(request->minutes, minutes);
        QCOMPARE(request->message, message);
    }

    void anythingElseIsNoReminder_data() {
        QTest::addColumn<QString>("query");
        QTest::newRow("no time") << "timer";
        QTest::newRow("only a word") << "timer tea";
        QTest::newRow("no keyword") << "10 minutes tea";
        QTest::newRow("a word that starts alike") << "timers 10";
        QTest::newRow("zero") << "timer 0";
        QTest::newRow("under a minute") << "timer 0.2";
        QTest::newRow("over a week") << "timer 169h";
        QTest::newRow("the app") << "reminders";
    }
    void anythingElseIsNoReminder() {
        QFETCH(QString, query);
        QVERIFY(!Reminders::parse(query));
    }

    void unitsAreNamedAsOmarchyNamesThem() {
        const QString unit = Reminders::unitName(25, 1766570000);
        QCOMPARE(unit, QString("omarchy-reminder-25m-1766570000"));
        QVERIFY(Reminders::validUnit(unit));
        QCOMPARE(Reminders::minutesOf(unit), 25);
        for (const char *bad : {"omarchy-reminder-25m-", "omarchy-reminder-25-1766570000", "omarchy-reminder-25m-17 66",
                                "other-25m-1766570000", "omarchy-reminder-25m-1766570000.timer",
                                "omarchy-reminder-25m-1766570000/../x"})
            QVERIFY2(!Reminders::validUnit(bad), bad);
        QCOMPARE(Reminders::messageFile("/run/user/1000", unit),
                 QString("/run/user/1000/omarchy-reminders/omarchy-reminder-25m-1766570000.message"));
    }

    void pendingRemindersAreReadSoonestFirst() {
        const QByteArray json = R"json([
            {"unit":"omarchy-reminder-60m-1766571200.timer","next":1766574800000000,"activates":"omarchy-reminder-60m-1766571200.service"},
            {"unit":"omarchy-reminder-25m-1766570000.timer","next":1766571500000000,"activates":"omarchy-reminder-25m-1766570000.service"},
            {"unit":"omarchy-reminder-5m-1766560000.timer","next":0,"activates":"omarchy-reminder-5m-1766560000.service"},
            {"unit":"backup.timer","next":1766574800000000,"activates":"backup.service"}
        ])json";
        const QList<Reminders::Pending> pending = Reminders::read(json, 1766571000);
        QCOMPARE(pending.size(), 2);
        QCOMPARE(pending[0].unit, QString("omarchy-reminder-25m-1766570000"));
        QCOMPARE(pending[0].at, qint64(1766571500));
        QCOMPARE(pending[0].minutes, 25);
        QCOMPARE(pending[1].unit, QString("omarchy-reminder-60m-1766571200"));
        QVERIFY(Reminders::read("not json", 0).isEmpty());
    }

    void processesAreTheUsersOwnMostMemoryFirst() {
        QTemporaryDir dir;
        const uint me = ::getuid();
        auto process = [&](int pid, const QByteArray &name, const QByteArray &command, int kilobytes, uint uid, char state = 'S') {
            const QString folder = dir.path() + "/" + QString::number(pid);
            Support::write(folder + "/status", "Name:\t" + name + "\nState:\t" + state + " (sleeping)\nUid:\t" +
                                                   QByteArray::number(uid) + "\t" + QByteArray::number(uid) +
                                                   "\nVmRSS:\t" + QByteArray::number(kilobytes) + " kB\n");
            Support::write(folder + "/stat", QByteArray::number(pid) + " (" + name + ") " + state +
                                                 " 1 2 3 0 -1 0 0 0 0 0 0 0 0 0 20 0 1 0 " + QByteArray::number(5000 + pid) + " 0\n");
            Support::write(folder + "/cmdline", QByteArray(command).replace(' ', '\0') + (command.isEmpty() ? "" : QByteArray(1, '\0')));
        };
        process(100, "small", "small --quiet", 1000, me);
        process(200, "large", "/usr/bin/large", 90000, me);
        process(300, "root-owned", "/usr/bin/root-owned", 500000, 0);
        process(400, "kworker", "", 0, me);
        process(500, "gone", "gone", 0, me, 'Z');
        process(600, "itself", "itself", 4000, me);
        // /proc keeps 15 characters of a name; the program's file has it all.
        process(700, "a-very-long-pro", "/opt/a-very-long-program-name --flag", 2000, me);
        // A name with a bracket and a space in it.
        process(800, "odd) name", "odd", 3000, me);
        QDir().mkpath(dir.path() + "/self");
        QDir().mkpath(dir.path() + "/sys");

        const QList<Processes::Process> list = Processes::read(dir.path(), me, 600);
        QStringList names;
        for (const Processes::Process &p : list)
            names << p.name;
        QCOMPARE(names, (QStringList{"large", "odd) name", "a-very-long-program-name", "small"}));
        QCOMPARE(list[0].pid, qint64(200));
        QCOMPARE(list[0].memory, qint64(90000) * 1024);
        QCOMPARE(list[0].started, qint64(5200));
        QCOMPARE(list[1].started, qint64(5800));
        QCOMPARE(list[3].command, QString("small --quiet"));
        QCOMPARE(Processes::started(dir.path(), 100), qint64(5100));
        QCOMPARE(Processes::started(dir.path(), 999), qint64(0));

        const QString id = Processes::id(list[0]);
        QCOMPARE(id, QString("process:200:5200"));
        qint64 pid = 0, started = 0;
        QVERIFY(Processes::parseId(id, &pid, &started));
        QCOMPARE(pid, qint64(200));
        QCOMPARE(started, qint64(5200));
        for (const char *bad : {"process:200", "process:x:1", "process:0:1", "window:200:1", "process:200:1:2"})
            QVERIFY2(!Processes::parseId(bad, &pid, &started), bad);
    }
};

QTEST_GUILESS_MAIN(RemindersTests)
#include "reminders_tests.moc"
