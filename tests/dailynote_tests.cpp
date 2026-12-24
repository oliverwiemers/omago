#include <QtTest>

#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include "dailynote.h"

namespace {

QByteArray contents(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// The owner's, group's and others' bits, as ls shows them.
QFile::Permissions mode(const QString &path) { return QFileInfo(path).permissions() & QFile::Permissions(0x7077); }

} // namespace

class DailyNoteTests : public QObject {
    Q_OBJECT

private slots:
    void aDaysNoteIsNamedByItsPatternInTheFolder() {
        const QDate day(2026, 12, 24);
        QCOMPARE(DailyNote::path({}, day, "/home/ann"), QString("/home/ann/Notes/2026-12-24.md"));
        QCOMPARE(DailyNote::path({"~/Documents/Journal", "dd.MM.yyyy"}, day, "/home/ann"),
                 QString("/home/ann/Documents/Journal/24.12.2026.md"));
        // A folder that isn't absolute is under home, and one that is stays.
        QCOMPARE(DailyNote::path({"notes/daily", "yyyy-MM-dd"}, day, "/home/ann"), QString("/home/ann/notes/daily/2026-12-24.md"));
        QCOMPARE(DailyNote::path({"/srv/notes/", "yyyy-MM-dd"}, day, "/home/ann"), QString("/srv/notes/2026-12-24.md"));
        // Words are in English whatever the language, and a slash in the
        // pattern stays in the name rather than making a folder.
        QCOMPARE(DailyNote::path({"~", "EEEE d MMMM"}, day, "/home/ann"), QString("/home/ann/Thursday 24 December.md"));
        QCOMPARE(DailyNote::path({"~", "yyyy/MM/dd"}, day, "/home/ann"), QString("/home/ann/2026-12-24.md"));
        QCOMPARE(DailyNote::path({"~", "yyyy-MM-dd'.md'"}, day, "/home/ann"), QString("/home/ann/2026-12-24.md"));
        // Empty settings are the defaults.
        QCOMPARE(DailyNote::path({" ", " "}, day, "/home/ann"), QString("/home/ann/Notes/2026-12-24.md"));
    }

    void noteStartsAQuery() {
        QCOMPARE(DailyNote::parse("note buy milk"), std::optional<QString>("buy milk"));
        QCOMPARE(DailyNote::parse("  Note   Call Ann back  "), std::optional<QString>("Call Ann back"));
        QCOMPARE(DailyNote::parse("note"), std::nullopt);
        QCOMPARE(DailyNote::parse("note   "), std::nullopt);
        QCOMPARE(DailyNote::parse("notes"), std::nullopt);
        QCOMPARE(DailyNote::parse("notebook buy"), std::nullopt);
        QCOMPARE(DailyNote::parse("a note"), std::nullopt);
    }

    void anEntryIsAListItemWithItsTime() {
        const QLocale german(QLocale::German, QLocale::Germany);
        QCOMPARE(DailyNote::entry("Buy milk", QTime(14, 5), german), QString("- 14:05 Buy milk\n"));
        // Further lines are indented under it, so the item holds them; blank
        // ones stay blank, and trailing spaces go.
        QCOMPARE(DailyNote::entry("  First\r\nsecond  \n\n  third\n", QTime(9, 30), german),
                 QString("- 09:30 First\n  second\n\n    third\n"));
    }

    void aNewNoteStartsWithItsDayAndEntriesGoAtTheEnd() {
        QCOMPARE(DailyNote::append({}, "- 14:05 Buy milk\n", "24. Dezember 2026"),
                 QByteArray("# 24. Dezember 2026\n\n- 14:05 Buy milk\n"));
        QCOMPARE(DailyNote::append("\n \n", "- 14:05 Buy milk\n", "Today"), QByteArray("# Today\n\n- 14:05 Buy milk\n"));
        // The user's own text stays as it is; a last line without its end
        // gets one first.
        QCOMPARE(DailyNote::append("# Mine\n\nSome thoughts", "- 15:00 More\n", "Today"),
                 QByteArray("# Mine\n\nSome thoughts\n- 15:00 More\n"));
        QCOMPARE(DailyNote::append("- 14:05 Buy milk\n", "- 15:00 Call Ann\n", "Today"),
                 QByteArray("- 14:05 Buy milk\n- 15:00 Call Ann\n"));
        QCOMPARE(DailyNote::append({}, "- Ünïcödé ✓\n", "Heute"), QString("# Heute\n\n- Ünïcödé ✓\n").toUtf8());
    }

    void aNoteOmagoMakesIsPrivateAndOneOfTheUsersKeepsItsMode() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/home/Notes/2026-12-24.md";
        QString error;
        QVERIFY(DailyNote::add(path, "- 14:05 Buy milk\n", "Today", &error));
        QCOMPARE(contents(path), QByteArray("# Today\n\n- 14:05 Buy milk\n"));
        QCOMPARE(mode(dir.path() + "/home/Notes"),
                 QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QCOMPARE(mode(path), QFile::ReadOwner | QFile::WriteOwner);
        QVERIFY(DailyNote::add(path, "- 15:00 Call Ann\n", "Today", &error));
        QCOMPARE(contents(path), QByteArray("# Today\n\n- 14:05 Buy milk\n- 15:00 Call Ann\n"));

        // A note the user made, readable by others, stays so.
        const QString theirs = dir.path() + "/home/Notes/2026-12-25.md";
        {
            QFile file(theirs);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("# Christmas\n");
        }
        QFile::setPermissions(theirs, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
        QVERIFY(DailyNote::add(theirs, "- 10:00 Presents\n", "Today", &error));
        QCOMPARE(contents(theirs), QByteArray("# Christmas\n- 10:00 Presents\n"));
        QCOMPARE(mode(theirs),
                 QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);
    }

    void aNoteThatCantBeWrittenSaysWhy() {
        QTemporaryDir dir;
        QFile blocker(dir.path() + "/Notes");
        QVERIFY(blocker.open(QIODevice::WriteOnly)); // a file where the folder would be
        blocker.close();
        QString error;
        QVERIFY(!DailyNote::add(dir.path() + "/Notes/2026-12-24.md", "- x\n", "Today", &error));
        QVERIFY(!error.isEmpty());
    }
};

QTEST_GUILESS_MAIN(DailyNoteTests)
#include "dailynote_tests.moc"
