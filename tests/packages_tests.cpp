#include <QtTest>

#include "packages.h"
#include "support.h"

class PackagesTests : public QObject {
    Q_OBJECT

private slots:
    void pacmansListIsRead() {
        const QByteArray output = "core/bash 5.3.3-2 [installed]\n    The GNU Bourne Again shell\n"
                                  "extra/fd 10.3.0-1\n    Simple, fast and user-friendly alternative to find\n"
                                  "core/base-devel 1-2 (base-devel) [installed: 1-1]\n    Basic tools to build Arch Linux packages\n"
                                  "extra/no-description 1.0-1\n"
                                  "extra/Bad;name 1.0-1\n    Never handed to a command\n"
                                  "omarchy/omacalc 1.2.0-1\n    A calculator for Omarchy\n";
        const QList<Packages::Package> packages = Packages::readSync(output);
        QCOMPARE(packages.size(), 5);
        QCOMPARE(packages[0].repository, QString("core"));
        QCOMPARE(packages[0].name, QString("bash"));
        QCOMPARE(packages[0].version, QString("5.3.3-2"));
        QCOMPARE(packages[0].description, QString("The GNU Bourne Again shell"));
        QVERIFY(packages[0].installed);
        QVERIFY(!packages[1].installed);
        QCOMPARE(packages[2].name, QString("base-devel"));
        QVERIFY(packages[2].installed);
        QCOMPARE(packages[3].description, QString());
        QCOMPARE(packages[4].repository, QString("omarchy"));
        QCOMPARE(packages[4].description, QString("A calculator for Omarchy"));
    }

    void theAursAnswerIsReadMostVotesFirst() {
        const QByteArray json = R"json({"resultcount":3,"type":"search","version":5,"results":[
            {"Name":"harbour-cli","Version":"0.9.2-1","Description":"Book a berth","NumVotes":7},
            {"Name":"lighthouse-bin","Version":"2.3.0-1","Description":"A beacon","NumVotes":128},
            {"Name":"--evil","Version":"1","Description":"An option, not a name","NumVotes":999}]})json";
        const QList<Packages::Package> packages = Packages::readAur(json);
        QCOMPARE(packages.size(), 2);
        QCOMPARE(packages[0].name, QString("lighthouse-bin"));
        QCOMPARE(packages[0].repository, QString("aur"));
        QCOMPARE(packages[0].votes, 128);
        QCOMPARE(packages[1].description, QString("Book a berth"));
        QVERIFY(Packages::readAur("<html>").isEmpty());
    }

    void onlyAPackagesNameIsAName() {
        for (const char *good : {"bash", "base-devel", "lib32-gcc-libs", "python3.12", "gtk+", "@scope_x", "0ad"})
            QVERIFY2(Packages::validName(good), good);
        for (const char *bad : {"", "-rf", ".hidden", "Bash", "a b", "a;b", "a$(x)", "a/b", "a\nb", "ä"})
            QVERIFY2(!Packages::validName(bad), bad);
    }

    void sshHostsAreReadWithTheFilesTheyInclude() {
        QTemporaryDir dir;
        const QString folder = dir.path() + "/.ssh";
        QVERIFY(Support::write(folder + "/config",
                               "# Ada's hosts\n"
                               "Host harbour h\n  HostName harbour.example.org\n  User ada\n\n"
                               "Host lighthouse\n  HostName=10.0.0.12\n  User \"keeper\"\n  Port 2222\n  HostName ignored.example\n\n"
                               "Host *.internal !secret\n  User ops\n\n"
                               "Match host build-box\n  User nobody\n\n"
                               "Include config.d/*\n"
                               "Include config.d/*\n"
                               "Host -oProxyCommand=evil\n"
                               "Host harbour\n  Port 2200\n"));
        QVERIFY(Support::write(folder + "/config.d/work", "Host build-box\n  hostname build.example.com\n  user ci\n"));
        QVERIFY(Support::write(folder + "/config.d/loop", "Include ../config\n"));
        const QList<Ssh::Host> hosts = Ssh::read(folder + "/config", folder);
        QStringList aliases;
        for (const Ssh::Host &host : hosts)
            aliases << host.alias;
        QCOMPARE(aliases, (QStringList{"harbour", "h", "lighthouse", "build-box"}));
        QCOMPARE(hosts[0].hostName, QString("harbour.example.org"));
        QCOMPARE(hosts[0].user, QString("ada"));
        // Named again further down: what it adds counts.
        QCOMPARE(hosts[0].port, QString("2200"));
        QCOMPARE(hosts[2].hostName, QString("10.0.0.12"));
        QCOMPARE(hosts[2].user, QString("keeper"));
        QCOMPARE(hosts[2].port, QString("2222"));
        QCOMPARE(hosts[3].hostName, QString("build.example.com"));
        QCOMPARE(hosts[3].user, QString("ci"));
        QVERIFY(Ssh::read(folder + "/missing", folder).isEmpty());
        QVERIFY(!Ssh::validAlias("-oProxyCommand=x"));
        QVERIFY(!Ssh::validAlias("a b"));
        QVERIFY(Ssh::validAlias("user@host.example:22"));
    }
};

QTEST_GUILESS_MAIN(PackagesTests)
#include "packages_tests.moc"
