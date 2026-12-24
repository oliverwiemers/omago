#include <QtTest>

#include <QTemporaryDir>

#include "passwords.h"
#include "support.h"

namespace {

QString codeAt(const QString &uri, qint64 seconds) {
    QString error;
    const auto code = Passwords::totp(uri, seconds, &error);
    return code ? code->code : "error: " + error;
}

} // namespace

class PasswordsTests : public QObject {
    Q_OBJECT

private slots:
    void theStoresFilesAreItsEntries() {
        QTemporaryDir dir;
        const QString store = dir.path() + "/.password-store";
        QVERIFY(Support::write(store + "/email/ann@example.org.gpg", "made-up"));
        QVERIFY(Support::write(store + "/Banking/Harbour Bank.gpg", "made-up"));
        QVERIFY(Support::write(store + "/wifi.gpg", "made-up"));
        QVERIFY(Support::write(store + "/.gpg-id", "ABCDEF"));
        QVERIFY(Support::write(store + "/.git/objects/x.gpg", "not an entry"));
        QVERIFY(Support::write(store + "/notes.txt", "not an entry"));
        const QList<Passwords::Entry> entries = Passwords::passEntries(store);
        QStringList ids;
        for (const Passwords::Entry &e : entries)
            ids << e.id;
        QCOMPARE(ids, (QStringList{"Banking/Harbour Bank", "email/ann@example.org", "wifi"}));
        QCOMPARE(entries[0].name, QString("Harbour Bank"));
        QCOMPARE(entries[0].folder, QString("Banking"));
        QCOMPARE(entries[2].folder, QString());
        QVERIFY(Passwords::passEntries(dir.path() + "/none").isEmpty());
    }

    void theToolsListsAreReadWithoutTheirSecrets() {
        const auto rbw = Passwords::rbwEntries("1b2c\tHarbour Bank\tann\tBanking\n3d4e\tMastodon\t\t\n\n");
        QCOMPARE(rbw.size(), 2);
        QCOMPARE(rbw[0].id, QString("1b2c"));
        QCOMPARE(rbw[0].name, QString("Harbour Bank"));
        QCOMPARE(rbw[0].user, QString("ann"));
        QCOMPARE(rbw[0].folder, QString("Banking"));
        QCOMPARE(rbw[1].user, QString());

        const QByteArray bw = "["
            "{\"id\": \"a1\", \"type\": 1, \"name\": \"Harbour Bank\", \"folderId\": null,"
            "\"login\": {\"username\": \"ann\", \"password\": \"made-up-secret\", \"totp\": \"JBSWY3DPEHPK3PXP\","
            "\"uris\": [{\"match\": null, \"uri\": \"https://bank.example\"}]}},"
            "{\"id\": \"a2\", \"type\": 2, \"name\": \"A note\", \"notes\": \"secret note\"},"
            "{\"id\": \"a3\", \"type\": 1, \"name\": \"Forum\", \"login\": {\"username\": null, \"password\": \"x\", \"totp\": null, \"uris\": []}}"
            "]";
        const auto entries = Passwords::bwEntries(bw);
        QCOMPARE(entries.size(), 2);
        QCOMPARE(entries[0].name, QString("Harbour Bank"));
        QCOMPARE(entries[0].user, QString("ann"));
        QCOMPARE(entries[0].url, QString("https://bank.example"));
        QVERIFY(entries[0].totp);
        QVERIFY(!entries[1].totp);

        const QByteArray op = "["
            "{\"id\": \"op1\", \"title\": \"Harbour Bank\", \"category\": \"LOGIN\", \"additional_information\": \"ann\","
            "\"vault\": {\"id\": \"v\", \"name\": \"Private\"}, \"urls\": [{\"href\": \"https://other.example\"}, {\"primary\": true, \"href\": \"https://bank.example\"}]},"
            "{\"id\": \"op2\", \"title\": \"Router\", \"category\": \"PASSWORD\", \"vault\": {\"name\": \"Home\"}},"
            "{\"id\": \"op3\", \"title\": \"Passport\", \"category\": \"DOCUMENT\", \"vault\": {\"name\": \"Private\"}}"
            "]";
        const auto items = Passwords::opEntries(op);
        QCOMPARE(items.size(), 2);
        QCOMPARE(items[0].folder, QString("Private"));
        QCOMPARE(items[0].user, QString("ann"));
        QCOMPARE(items[0].url, QString("https://bank.example"));
        QCOMPARE(items[1].name, QString("Router"));

        QCOMPARE(Passwords::bwStatus("{\"serverUrl\": null, \"status\": \"locked\"}"), QString("locked"));
        QCOMPARE(Passwords::bwStatus("not json"), QString());
    }

    void aPassFileHasItsPasswordFirst() {
        const auto file = Passwords::parsePass("made-up pass word\r\n---\nUser: ann\nurl: https://bank.example\n"
                                               "otpauth://totp/Bank:ann?secret=JBSWY3DPEHPK3PXP&issuer=Bank\nnotes: x:y\n");
        QCOMPARE(file.password, QString("made-up pass word"));
        QCOMPARE(file.user, QString("ann"));
        QCOMPARE(file.url, QString("https://bank.example"));
        QVERIFY(file.otpauth.startsWith("otpauth://totp/Bank:ann"));
        QCOMPARE(Passwords::parsePass("only\n").user, QString());
        QCOMPARE(Passwords::parsePass("").password, QString());

        const auto rbw = Passwords::parseRbw("{\"id\": \"1b2c\", \"name\": \"Bank\", \"data\": {\"username\": \"ann\","
            "\"password\": \"made-up\", \"totp\": \"JBSWY3DPEHPK3PXP\", \"uris\": [{\"uri\": \"https://bank.example\"}]}}");
        QCOMPARE(rbw.password, QString("made-up"));
        QCOMPARE(rbw.user, QString("ann"));
        QCOMPARE(rbw.otpauth, QString("JBSWY3DPEHPK3PXP"));
    }

    void base32IsReadAsSecretsAreWritten() {
        QCOMPARE(Passwords::base32("JBSWY3DPEHPK3PXP").value_or("-"), QByteArray("Hello!\xde\xad\xbe\xef"));
        QCOMPARE(Passwords::base32("jbsw y3dp ehpk 3pxp").value_or("-"), QByteArray("Hello!\xde\xad\xbe\xef"));
        QCOMPARE(Passwords::base32("MZXW6===").value_or("-"), QByteArray("foo"));
        QVERIFY(!Passwords::base32("not base32!"));
        QVERIFY(!Passwords::base32(""));
    }

    void oneTimeCodesMatchTheRfcsTable() {
        // RFC 6238, appendix B: its secrets in base32, eight digits.
        const QString sha1 = "otpauth://totp/x?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ&digits=8";
        const QString sha256 = "otpauth://totp/x?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZA&digits=8&algorithm=SHA256";
        const QString sha512 = "otpauth://totp/x?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"
                               "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNA&digits=8&algorithm=SHA512";
        QCOMPARE(codeAt(sha1, 59), QString("94287082"));
        QCOMPARE(codeAt(sha1, 1111111109), QString("07081804"));
        QCOMPARE(codeAt(sha1, 2000000000), QString("69279037"));
        QCOMPARE(codeAt(sha256, 59), QString("46119246"));
        QCOMPARE(codeAt(sha256, 1234567890), QString("91819424"));
        QCOMPARE(codeAt(sha512, 59), QString("90693936"));
        QCOMPARE(codeAt(sha512, 20000000000), QString("47863826"));
        // Six digits and 30 seconds unless the URI says otherwise; a bare
        // secret works too.
        QCOMPARE(codeAt("GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ", 59), QString("287082"));
        QString error;
        const auto code = Passwords::totp("GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ", 65, &error);
        QVERIFY(code);
        QCOMPARE(code->secondsLeft, 25);
        QVERIFY(codeAt("otpauth://hotp/x?secret=GEZDGNBV&counter=1", 59).startsWith("error: only time-based"));
        QVERIFY(codeAt("otpauth://totp/x?secret=!!", 59).startsWith("error:"));
        QVERIFY(codeAt("otpauth://totp/x?secret=GEZDGNBV&algorithm=MD5", 59).startsWith("error:"));
        QVERIFY(codeAt("otpauth://totp/x?secret=GEZDGNBV&digits=12", 59).startsWith("error:"));
    }
};

QTEST_GUILESS_MAIN(PasswordsTests)
#include "passwords_tests.moc"
