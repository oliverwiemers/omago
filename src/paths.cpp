#include "paths.h"

#include <QDir>
#include <QFileInfo>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

QString base(const char *variable, const QString &fallback) {
    const QString value = qEnvironmentVariable(variable);
    return value.startsWith('/') ? value : QDir::homePath() + "/" + fallback;
}

bool fail(QString *error, const QString &what) {
    if (error)
        *error = what;
    return false;
}

} // namespace

Paths Paths::standard() {
    return {base("XDG_CONFIG_HOME", ".config") + "/omago", base("XDG_DATA_HOME", ".local/share") + "/omago",
            base("XDG_CACHE_HOME", ".cache") + "/omago"};
}

Paths Paths::under(const QString &root) { return {root + "/config", root + "/data", root + "/cache"}; }

bool Private::tighten(const QString &path, QString *error) {
    const QByteArray name = QFile::encodeName(path);
    struct stat info {};
    if (::lstat(name.constData(), &info) != 0)
        return fail(error, QStringLiteral("%1: %2").arg(path, QString::fromLocal8Bit(std::strerror(errno))));
    // A link is followed by whoever opens it; its own mode means nothing.
    if (S_ISLNK(info.st_mode) || !(info.st_mode & 077))
        return true;
    if (::chmod(name.constData(), info.st_mode & 07700) != 0)
        return fail(error, QStringLiteral("%1: %2").arg(path, QString::fromLocal8Bit(std::strerror(errno))));
    return true;
}

bool Private::makeDirectory(const QString &root, const QString &path, QString *error) {
    const QString top = QDir::cleanPath(root);
    const QString target = QDir::cleanPath(path);
    if (target != top && !target.startsWith(top + "/"))
        return fail(error, QStringLiteral("%1 is not inside %2").arg(target, top));
    // Above Omago's own folder (~/.local/share), whatever the desktop does.
    const QString above = QFileInfo(top).absolutePath();
    if (!QDir().mkpath(above))
        return fail(error, QStringLiteral("%1: could not be made").arg(above));
    QString current = top;
    const QStringList below = target.mid(top.size()).split('/', Qt::SkipEmptyParts);
    for (int i = -1; i < below.size(); ++i) {
        if (i >= 0)
            current += "/" + below[i];
        const QByteArray name = QFile::encodeName(current);
        // Made with 0700 rather than tightened after, so it is never open.
        if (::mkdir(name.constData(), 0700) != 0 && errno != EEXIST)
            return fail(error, QStringLiteral("%1: %2").arg(current, QString::fromLocal8Bit(std::strerror(errno))));
        if (!tighten(current, error))
            return false;
    }
    return true;
}

bool Private::makeFile(const QString &path, QString *error) {
    const QByteArray name = QFile::encodeName(path);
    const int fd = ::open(name.constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd >= 0) {
        ::close(fd);
        return true;
    }
    if (errno != EEXIST)
        return fail(error, QStringLiteral("%1: %2").arg(path, QString::fromLocal8Bit(std::strerror(errno))));
    return tighten(path, error);
}
