#include <QDateTime>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <sys/stat.h>
#include <unistd.h>

#include "exchangerates.h"
#include "support.h"

namespace {

const QByteArray ecb = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><gesmes:Envelope "
                       "xmlns:gesmes=\"http://www.gesmes.org/xml/2002-08-01\" "
                       "xmlns=\"http://www.ecb.int/vocabulary/2002-08-01/eurofxref\"><Cube><Cube time=\"2026-12-21\">"
                       "<Cube currency=\"USD\" rate=\"1.05\"/><Cube currency=\"DKK\" rate=\"7.46\"/></Cube></Cube>"
                       "</gesmes:Envelope>";

const qint64 now = 1'800'000'000'000;

mode_t modeOf(const QString &path) {
    struct stat info {};
    return ::stat(QFile::encodeName(path).constData(), &info) == 0 ? (info.st_mode & 07777) : mode_t(-1);
}

void age(const QString &path, qint64 at) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadWrite));
    QVERIFY(file.setFileTime(QDateTime::fromMSecsSinceEpoch(at), QFileDevice::FileModificationTime));
}

} // namespace

// The ECB's rates: fetched only when a conversion asks for them, kept for
// twelve hours where only the user can read them, and never with the
// setting off.
class ExchangeRatesTests : public QObject {
    Q_OBJECT

    mode_t m_umask = 0;

private slots:
    void init() { m_umask = ::umask(022); }
    void cleanup() { ::umask(m_umask); }

    void nothingIsFetchedUntilAConversionAsks() {
        QTemporaryDir dir;
        Support::FakePlatform platform;
        platform.answers["curl"] = {0, ecb, {}};
        ExchangeRates rates(&platform, dir.path() + "/cache");
        QVERIFY(platform.ran.isEmpty());
        QVERIFY(!rates.rates());

        QSignalSpy changed(&rates, &ExchangeRates::changed);
        rates.want(now);
        QCOMPARE(platform.ran.size(), 1);
        // A fixed address and nothing of the user's.
        QCOMPARE(platform.lastRan().program, QString("curl"));
        QCOMPARE(platform.lastRan().arguments,
                 (QStringList{"-fsSL", "--max-time", "15", "https://www.ecb.europa.eu/stats/eurofxref/eurofxref-daily.xml"}));
        QVERIFY(platform.lastRan().input.isEmpty());
        QCOMPARE(changed.count(), 1);
        QVERIFY(rates.rates());
        QCOMPARE(rates.rates()->perBase.value("DKK"), 7.46);
        QCOMPARE(rates.fetchedAt(), now);

        // Kept privately, and enough for twelve hours.
        QCOMPARE(QString::number(modeOf(dir.path() + "/cache"), 8), QString("700"));
        QCOMPARE(QString::number(modeOf(rates.path()), 8), QString("600"));
        QCOMPARE(Support::read(rates.path()), ecb);
        rates.want(now + ExchangeRates::MaxAgeMs - 1);
        QCOMPARE(platform.ran.size(), 1);
        rates.want(now + ExchangeRates::MaxAgeMs);
        QCOMPARE(platform.ran.size(), 2);
    }

    void keptRatesNeedNoNetworkUntilTheyAreStale() {
        QTemporaryDir dir;
        Support::FakePlatform platform;
        QVERIFY(Support::write(dir.path() + "/rates.xml", ecb));
        const qint64 fetched = QDateTime::currentMSecsSinceEpoch() - 3600 * 1000;
        age(dir.path() + "/rates.xml", fetched);
        ExchangeRates rates(&platform, dir.path());
        QVERIFY(rates.rates());
        QCOMPARE(rates.rates()->perBase.value("USD"), 1.05);
        QVERIFY(qAbs(rates.fetchedAt() - fetched) < 1000);
        rates.want(fetched + 3600 * 1000);
        QVERIFY(platform.ran.isEmpty());
        rates.want(fetched + ExchangeRates::MaxAgeMs + 1);
        QCOMPARE(platform.ran.size(), 1);
    }

    void aFailedFetchKeepsTheOldRatesAndWaitsBeforeTryingAgain() {
        QTemporaryDir dir;
        Support::FakePlatform platform;
        QVERIFY(Support::write(dir.path() + "/rates.xml", ecb));
        age(dir.path() + "/rates.xml", now - ExchangeRates::MaxAgeMs - 1);
        platform.answers["curl"] = {6, {}, "curl: (6) Could not resolve host"};
        ExchangeRates rates(&platform, dir.path());
        QSignalSpy failed(&rates, &ExchangeRates::failed);
        rates.want(now);
        QCOMPARE(failed.count(), 1);
        QVERIFY(failed.first().first().toString().contains("Could not resolve host"));
        QVERIFY(rates.rates());
        QCOMPARE(Support::read(dir.path() + "/rates.xml"), ecb);
        rates.want(now + ExchangeRates::RetryMs - 1);
        QCOMPARE(platform.ran.size(), 1);
        rates.want(now + ExchangeRates::RetryMs);
        QCOMPARE(platform.ran.size(), 2);

        // An answer that isn't the bank's file is no rates either.
        platform.answers["curl"] = {0, "<html>a captive portal</html>", {}};
        rates.want(now + 2 * ExchangeRates::RetryMs);
        QCOMPARE(failed.count(), 3);
        QCOMPARE(Support::read(dir.path() + "/rates.xml"), ecb);
    }

    void aFetchUnderWayIsNotStartedTwice() {
        QTemporaryDir dir;
        Support::FakePlatform platform;
        platform.holdRuns = true;
        platform.answers["curl"] = {0, ecb, {}};
        ExchangeRates rates(&platform, dir.path());
        rates.want(now);
        rates.want(now + ExchangeRates::RetryMs);
        QCOMPARE(platform.ran.size(), 1);
        QVERIFY(rates.fetching());
        platform.answerPending();
        QVERIFY(!rates.fetching());
        QVERIFY(rates.rates());
    }

    void turnedOffNothingIsFetchedOrHandedOut() {
        QTemporaryDir dir;
        Support::FakePlatform platform;
        QVERIFY(Support::write(dir.path() + "/rates.xml", ecb));
        ExchangeRates rates(&platform, dir.path());
        QSignalSpy changed(&rates, &ExchangeRates::changed);
        rates.setEnabled(false);
        QCOMPARE(changed.count(), 1);
        QVERIFY(!rates.rates());
        rates.want(now + 10 * ExchangeRates::MaxAgeMs);
        QVERIFY(platform.ran.isEmpty());
        rates.setEnabled(true);
        QVERIFY(rates.rates());
    }
};

QTEST_GUILESS_MAIN(ExchangeRatesTests)
#include "exchangerates_tests.moc"
