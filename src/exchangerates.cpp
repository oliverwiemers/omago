#include "exchangerates.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QSaveFile>

#include "paths.h"
#include "platform.h"

ExchangeRates::ExchangeRates(Platform *platform, const QString &cache, QObject *parent)
    : QObject(parent), m_platform(platform), m_root(cache), m_path(cache + "/rates.xml") {
    readCache();
}

void ExchangeRates::setEnabled(bool enabled) {
    if (enabled == m_enabled)
        return;
    m_enabled = enabled;
    if (m_rates)
        emit changed();
}

std::optional<Calculator::Rates> ExchangeRates::rates() const {
    return m_enabled ? m_rates : std::nullopt;
}

void ExchangeRates::readCache() {
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    if (const auto rates = Calculator::readEcbRates(file.readAll())) {
        m_rates = rates;
        m_fetchedAt = QFileInfo(m_path).lastModified().toMSecsSinceEpoch();
    }
}

void ExchangeRates::want(qint64 nowMs) {
    if (!m_enabled || m_fetching || !m_platform)
        return;
    if (m_rates && nowMs - m_fetchedAt < MaxAgeMs)
        return;
    if (m_lastAttempt && nowMs - m_lastAttempt < RetryMs)
        return;
    m_lastAttempt = nowMs;
    m_fetching = true;
    QPointer<ExchangeRates> self(this);
    m_platform->run("curl", {"-fsSL", "--max-time", "15", QString::fromLatin1(Url)}, {},
                    [self, nowMs](int code, const QByteArray &output, const QByteArray &errors) {
                        if (!self)
                            return;
                        self->m_fetching = false;
                        const auto rates = code == 0 ? Calculator::readEcbRates(output) : std::nullopt;
                        if (!rates) {
                            const QString reason = code == -1 ? tr("curl could not be started")
                                                   : code != 0 ? QString::fromUtf8(errors).trimmed()
                                                               : tr("The answer held no rates");
                            emit self->failed(tr("The exchange rates could not be fetched: %1").arg(reason));
                            return;
                        }
                        QString error;
                        if (!self->writeCache(output, &error))
                            emit self->failed(tr("The exchange rates could not be kept: %1").arg(error));
                        self->m_rates = rates;
                        self->m_fetchedAt = nowMs;
                        if (self->m_enabled)
                            emit self->changed();
                    });
}

bool ExchangeRates::writeCache(const QByteArray &xml, QString *error) {
    if (!Private::makeDirectory(m_root, m_root, error) || !Private::makeFile(m_path, error))
        return false;
    // QSaveFile keeps the 0600 of the file made above.
    QSaveFile file(m_path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(xml) != xml.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}
