#include <QtTest>

#include "support.h"
#include "translation.h"
#include "translator.h"

// Google's answers as they come, with the parts Omago doesn't read.
static const QByteArray TwoLines =
    "[[[\"Hallo Welt\\n\",\"hello world\\n\",null,null,3,null,null,[[]],[[[\"84d4\",\"en_de_2023q1.md\"],true]]],"
    "[\"zweite Zeile\",\"second line\",null,null,3,null,null,[[]],[[[\"84d4\",\"en_de_2023q1.md\"]]]]],"
    "null,\"en\",null,null,null,0.9654556,[],[[\"en\"],null,[0.9654556],[\"en\"]]]";
static const QByteArray Danish =
    "[[[\"hello world\",\"hej verden\",null,null,3,null,null,[[]],[[[\"1eb5\",\"tea_AllEn_2022q2.md\"]]]]],"
    "null,\"da\",null,null,null,1,[],[[\"da\"],null,[1],[\"da\"]]]";

class TranslationTests : public QObject {
    Q_OBJECT

    QTemporaryDir dir;
    std::unique_ptr<Translator> translator;

    void speak(const QString &language) {
        if (translator)
            QCoreApplication::removeTranslator(translator.get());
        QVERIFY(Support::write(dir.path() + "/language", (language + "\n").toUtf8()));
        translator = std::make_unique<Translator>(dir.path() + "/language");
        QCoreApplication::installTranslator(translator.get());
    }

private slots:
    void initTestCase() { speak("en"); }
    void cleanupTestCase() { QCoreApplication::removeTranslator(translator.get()); }
    void cleanup() { speak("en"); }

    void aQueryNamingALanguageAsksForATranslation_data() {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("target");
        QTest::newRow("in") << "hello in german" << "hello" << "de";
        QTest::newRow("to") << "how are you to Danish" << "how are you" << "da";
        QTest::newRow("into") << "good morning into french" << "good morning" << "fr";
        QTest::newRow("its own name") << "thank you in Deutsch" << "thank you" << "de";
        QTest::newRow("accents aside") << "where is the station in espanol" << "where is the station" << "es";
        QTest::newRow("two words") << "tea in traditional chinese" << "tea" << "zh-TW";
        QTest::newRow("an alias") << "peace in farsi" << "peace" << "fa";
        QTest::newRow("the last one counts") << "go to bed in italian" << "go to bed" << "it";
        QTest::newRow("a language as text") << "spanish in english" << "spanish" << "en";
        QTest::newRow("keyword") << "translate bonjour" << "bonjour" << "";
        QTest::newRow("keyword and code") << "translate hallo to da" << "hallo" << "da";
        QTest::newRow("keyword and locale's code") << "Translate shalom to he" << "shalom" << "iw";
        QTest::newRow("keyword and name") << "translate cat in japanese" << "cat" << "ja";
    }
    void aQueryNamingALanguageAsksForATranslation() {
        QFETCH(QString, query);
        QFETCH(QString, text);
        QFETCH(QString, target);
        const auto request = Translation::parse(query);
        QVERIFY2(request, qPrintable(query));
        QCOMPARE(request->text, text);
        QCOMPARE(request->target, target);
    }

    void otherQueriesAskForNothing_data() {
        QTest::addColumn<QString>("query");
        QTest::newRow("no language") << "hello";
        QTest::newRow("not a language") << "made in china";
        QTest::newRow("a country") << "made in indonesia";
        QTest::newRow("a code needs the keyword") << "log in to it";
        QTest::newRow("nothing to translate") << "in german";
        QTest::newRow("the keyword alone") << "translate";
        QTest::newRow("the keyword and a space") << "translate   ";
        QTest::newRow("a word inside a word") << "hello ingerman";
    }
    void otherQueriesAskForNothing() {
        QFETCH(QString, query);
        QVERIFY2(!Translation::parse(query), qPrintable(query));
    }

    void languagesAreNamedInTheLanguageShown() {
        QCOMPARE(Translation::name("de"), QStringLiteral("German"));
        QCOMPARE(Translation::nativeName("de"), QStringLiteral("Deutsch"));
        QCOMPARE(Translation::nativeName("en"), QStringLiteral("English"));
        speak("de");
        QCOMPARE(Translation::name("de"), QStringLiteral("Deutsch"));
        QCOMPARE(Translation::name("da"), QStringLiteral("Dänisch"));
        // In German the names are German too, and English still works.
        QCOMPARE(Translation::parse("hello in Englisch")->target, QStringLiteral("en"));
        QCOMPARE(Translation::parse("hello in danish")->target, QStringLiteral("da"));
        speak("da");
        QCOMPARE(Translation::name("de"), QStringLiteral("Tysk"));
        QCOMPARE(Translation::parse("hej in tysk")->target, QStringLiteral("de"));
    }

    void everyLanguageHasANameAndAValidCode() {
        QSet<QString> codes;
        for (const Translation::Language &language : Translation::languages()) {
            QVERIFY2(!codes.contains(language.code), qPrintable(language.code));
            codes << language.code;
            QVERIFY2(!Translation::url(language.code).isEmpty(), qPrintable(language.code));
            QVERIFY2(!Translation::nativeName(language.code).isEmpty(), qPrintable(language.code));
            QCOMPARE(Translation::find(QString::fromLatin1(language.name), false), language.code);
            QCOMPARE(Translation::find(language.code, true), language.code);
        }
    }

    void localesBecomeGooglesCodes_data() {
        QTest::addColumn<QString>("locale");
        QTest::addColumn<QString>("code");
        QTest::newRow("de") << "de_DE" << "de";
        QTest::newRow("pt-BR") << "pt_BR" << "pt";
        QTest::newRow("zh-TW") << "zh_TW" << "zh-TW";
        QTest::newRow("zh-HK") << "zh_HK" << "zh-TW";
        QTest::newRow("zh") << "zh_CN" << "zh-CN";
        QTest::newRow("he") << "he_IL" << "iw";
        QTest::newRow("nb") << "nb_NO" << "no";
        QTest::newRow("C") << "C" << "en";
    }
    void localesBecomeGooglesCodes() {
        QFETCH(QString, locale);
        QFETCH(QString, code);
        QCOMPARE(Translation::codeFor(QLocale(locale)), code);
    }

    void languagesAreFoundByAnyOfTheirNames() {
        const QList<Translation::Language> dan = Translation::matching("dan");
        QVERIFY(!dan.isEmpty());
        QCOMPARE(dan.first().code, QStringLiteral("da"));
        QCOMPARE(Translation::matching("").size(), Translation::languages().size());
        // Those starting with it come before those holding it.
        const QList<Translation::Language> ish = Translation::matching("ish");
        QVERIFY(!ish.isEmpty());
        QVERIFY(Translation::matching("svenska").first().code == "sv");
    }

    void theAddressHoldsOnlyTheLanguages() {
        QCOMPARE(Translation::url("de"), QStringLiteral("https://translate.googleapis.com/translate_a/single?client=gtx&sl=auto&tl=de&dt=t"));
        QCOMPARE(Translation::url("zh-TW", "en"),
                 QStringLiteral("https://translate.googleapis.com/translate_a/single?client=gtx&sl=en&tl=zh-TW&dt=t"));
        QVERIFY(Translation::url("de&q=secret").isEmpty());
        QVERIFY(Translation::url("auto").isEmpty());
        QVERIFY(Translation::url("").isEmpty());
        QCOMPARE(Translation::body("a b&c=ü\n"), QByteArray("q=a%20b%26c%3D%C3%BC%0A"));
    }

    void googlesAnswerIsRead() {
        const auto lines = Translation::read(TwoLines);
        QVERIFY(lines);
        QCOMPARE(lines->text, QStringLiteral("Hallo Welt\nzweite Zeile"));
        QCOMPARE(lines->source, QStringLiteral("en"));
        const auto danish = Translation::read(Danish);
        QVERIFY(danish);
        QCOMPARE(danish->text, QStringLiteral("hello world"));
        QCOMPARE(danish->source, QStringLiteral("da"));
        QVERIFY(!Translation::read("<html>429 Too Many Requests</html>"));
        QVERIFY(!Translation::read("[null,null,\"en\"]"));
        QVERIFY(!Translation::read("[[],null,\"en\"]"));
    }
};

QTEST_GUILESS_MAIN(TranslationTests)
#include "translation_tests.moc"
