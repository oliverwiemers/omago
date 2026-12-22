#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <sys/stat.h>

#include "snippets.h"
#include "support.h"

class SnippetsTests : public QObject {
    Q_OBJECT

    mode_t m_umask = 0;

private slots:
    // The desktop's usual umask, under which a careless write is world-readable.
    void init() { m_umask = ::umask(022); }
    void cleanup() { ::umask(m_umask); }

    void aFileIsASnippetWithOrWithoutAHeader() {
        Snippets::Snippet s = Snippets::parse("---\nname: Home Address\nkeyword: \";addr\"\nother: kept out\n---\nAda\n12 Street\n",
                                              "/x/home.md");
        QCOMPARE(s.file, QString("home.md"));
        QCOMPARE(s.name, QString("Home Address"));
        QCOMPARE(s.keyword, QString(";addr"));
        QCOMPARE(s.text, QString("Ada\n12 Street"));

        s = Snippets::parse("Just text\n\n", "/x/plain note.md");
        QCOMPARE(s.name, QString("plain note"));
        QCOMPARE(s.text, QString("Just text\n"));

        s = Snippets::parse("---\r\nname: Windows\r\n---\r\nline\r\n", "/x/w.md");
        QCOMPARE(s.name, QString("Windows"));
        QCOMPARE(s.text, QString("line"));

        // An empty header, and a line of dashes that is only text.
        QCOMPARE(Snippets::parse("---\n---\nbody", "/x/e.md").text, QString("body"));
        QCOMPARE(Snippets::parse("---\nnot closed", "/x/n.md").text, QString("---\nnot closed"));
        QCOMPARE(Snippets::parse("---\nname: A\n---text", "/x/t.md").name, QString("t"));
    }

    void writingAndReadingGiveTheSameSnippet() {
        Snippets::Snippet s;
        s.name = "Reply: short";
        s.keyword = ";re";
        s.text = "Hi {argument name=\"Name\"},\n---\nthanks";
        const Snippets::Snippet back = Snippets::parse(Snippets::serialize(s), "/x/reply.md");
        QCOMPARE(back.name, s.name);
        QCOMPARE(back.keyword, s.keyword);
        QCOMPARE(back.text, s.text);
        QCOMPARE(Snippets::serialize(Snippets::Snippet{{}, {}, "No keyword", {}, "x"}), QString("---\nname: No keyword\n---\nx\n"));
    }

    void newFilesAreNamedAfterTheSnippet() {
        QTemporaryDir dir;
        QCOMPARE(Snippets::fileNameFor("Home Address!", dir.path()), QString("home-address.md"));
        QCOMPARE(Snippets::fileNameFor("Grüße & Co", dir.path()), QString("grüße-co.md"));
        QCOMPARE(Snippets::fileNameFor("???", dir.path()), QString("snippet.md"));
        Support::write(dir.path() + "/home-address.md", "x");
        Support::write(dir.path() + "/home-address-2.md", "x");
        QCOMPARE(Snippets::fileNameFor("home address", dir.path()), QString("home-address-3.md"));
    }

    void theFolderIsFollowedAndWritesArePrivate() {
        QTemporaryDir dir;
        const QString folder = dir.path() + "/config/snippets";
        SnippetSource source(folder);
        QVERIFY(source.snippets().isEmpty());

        QString error;
        const QString file = source.create("Sig", "Best,\nAda", &error, ";sig");
        QCOMPARE(file, QString("sig.md"));
        QVERIFY(error.isEmpty());
        QCOMPARE(QFileInfo(folder).permissions() & (QFile::ReadGroup | QFile::ReadOther | QFile::ExeGroup | QFile::ExeOther),
                 QFileDevice::Permissions());
        QCOMPARE(QFileInfo(folder + "/sig.md").permissions() & (QFile::ReadGroup | QFile::ReadOther), QFileDevice::Permissions());
        QCOMPARE(Support::read(folder + "/sig.md"), QByteArray("---\nname: Sig\nkeyword: ;sig\n---\nBest,\nAda\n"));
        QCOMPARE(source.snippets().size(), 1);
        QCOMPARE(source.textOf("sig"), std::optional<QString>("Best,\nAda"));
        QVERIFY(!source.textOf("nope"));

        // Written by hand, or by an editor in place: found again.
        QSignalSpy changed(&source, &SnippetSource::changed);
        Support::write(folder + "/hand.md", "By hand");
        Support::write(folder + "/ignored.txt", "not a snippet");
        QTRY_VERIFY(source.snippet("hand.md"));
        QCOMPARE(source.snippets().size(), 2);
        Support::write(folder + "/sig.md", "---\nname: Signature\n---\nCheers");
        QTRY_COMPARE(source.snippet("sig.md")->name, QString("Signature"));
        QVERIFY(changed.count() >= 2);

        QVERIFY(source.remove("hand.md", &error));
        QVERIFY(!QFile::exists(folder + "/hand.md"));
        QVERIFY(!source.remove("hand.md", &error));
    }

    void aSnippetIsARowFoundByItsKeyword() {
        Snippets::Snippet s = Snippets::parse("---\nname: Reply\nkeyword: ;RE\n---\n\n  Hi {argument name=\"Name\"}  \nmore",
                                              "/x/reply.md");
        const RootSearch::Candidate c = Snippets::candidate(s);
        QCOMPARE(c.id, QString("snippet:reply.md"));
        QCOMPARE(c.kind, QString("snippet"));
        QCOMPARE(c.alias, QString(";re"));
        QCOMPARE(c.subtitle, QString("Hi {argument name=\"Name\"}"));
        QCOMPARE(c.arguments.size(), 1);
        QCOMPARE(c.arguments[0].name, QString("Name"));
        QVERIFY(c.when == RootSearch::When::Searching);

        const ClipboardHistory::Detail detail = Snippets::detail(s);
        QCOMPARE(detail.text, s.text);
        QCOMPARE(detail.info.value(1), qMakePair(QString("Keyword"), QString(";RE")));
    }
};

QTEST_GUILESS_MAIN(SnippetsTests)
#include "snippets_tests.moc"
