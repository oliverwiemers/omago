#pragma once

#include <QObject>
#include <QString>
#include <optional>

#include "calculator.h"

class Platform;

// The ECB's daily euro reference rates, for the calculator's currencies.
// They are fetched only when a conversion between currencies is typed and
// what is kept is missing or older than 12 hours, never on a timer, and not
// at all with `exchange_rates = false`. What was fetched is kept in
// ~/.cache/omago/rates.xml (0600), so a restart needs no network.
class ExchangeRates : public QObject {
    Q_OBJECT

public:
    // `cache` is ~/.cache/omago: everything from there down is private.
    ExchangeRates(Platform *platform, const QString &cache, QObject *parent = nullptr);

    // Turned off, no rates are handed out and nothing is fetched.
    void setEnabled(bool enabled);
    bool enabled() const { return m_enabled; }
    // What is known now, if anything and turned on.
    std::optional<Calculator::Rates> rates() const;
    // When the rates were fetched (the cache file's time), or 0.
    qint64 fetchedAt() const { return m_fetchedAt; }
    bool fetching() const { return m_fetching; }

    // A conversion between currencies was typed at `nowMs`: fetches when the
    // rates are missing or stale, at most once per retry interval.
    void want(qint64 nowMs);

    QString path() const { return m_path; }

    static constexpr qint64 MaxAgeMs = 12LL * 3600 * 1000;
    static constexpr qint64 RetryMs = 30LL * 60 * 1000;
    // A fixed address with nothing of the user's in it.
    static constexpr const char *Url = "https://www.ecb.europa.eu/stats/eurofxref/eurofxref-daily.xml";

signals:
    // New rates: what the calculator shows may have changed.
    void changed();
    // A fetch failed; the old rates, if any, stay.
    void failed(const QString &message);

private:
    void readCache();
    bool writeCache(const QByteArray &xml, QString *error);

    Platform *m_platform;
    QString m_root;
    QString m_path;
    bool m_enabled = true;
    bool m_fetching = false;
    std::optional<Calculator::Rates> m_rates;
    qint64 m_fetchedAt = 0;
    qint64 m_lastAttempt = 0;
};
