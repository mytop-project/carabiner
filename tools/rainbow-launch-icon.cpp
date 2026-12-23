// SPDX-License-Identifier: GPL-3.0-only
// rainbow-launch-icon ICON SIZE
// Draws one icon for carabiner's launch feedback and writes it to standard output as "RLI1", the size as a
// little-endian 32-bit number, then SIZE*SIZE pixels of premultiplied ARGB32 (DRM_FORMAT_ARGB8888), row by row.
// ICON is an icon theme name or an absolute path. The icon theme is KDE's, from kdeglobals [Icons] Theme, so
// the icon is the one Plasma shows; the compositor never parses an image file itself.
#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QPainter>
#include <QSettings>
#include <QStandardPaths>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

static bool write_all(const void *data, size_t size) {
    const char *p = static_cast<const char *>(data);
    while (size > 0) {
        const ssize_t n = write(STDOUT_FILENO, p, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        size -= static_cast<size_t>(n);
    }
    return true;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: rainbow-launch-icon ICON SIZE\n");
        return 2;
    }
    const long size = std::strtol(argv[2], nullptr, 10);
    if (size < 1 || size > 256) return 2;
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);

    QString theme = QStringLiteral("breeze");
    const QString globals = QStandardPaths::locate(QStandardPaths::GenericConfigLocation, QStringLiteral("kdeglobals"));
    if (!globals.isEmpty()) {
        QSettings settings(globals, QSettings::IniFormat);
        const QString configured = settings.value(QStringLiteral("Icons/Theme")).toString();
        if (!configured.isEmpty()) theme = configured;
    }
    QIcon::setThemeName(theme);
    QIcon::setFallbackThemeName(QStringLiteral("hicolor"));

    const QString name = QString::fromUtf8(argv[1]);
    QIcon icon;
    if (name.startsWith(QLatin1Char('/'))) {
        if (QFile::exists(name)) icon = QIcon(name);
    } else {
        icon = QIcon::fromTheme(name);
    }
    if (icon.isNull()) icon = QIcon::fromTheme(QStringLiteral("system-run"));
    if (icon.isNull()) return 1;

    const QImage drawn = icon.pixmap(QSize(size, size), 1.0).toImage();
    QImage out(size, size, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    {
        QPainter painter(&out);
        const QImage scaled = drawn.size() == QSize(size, size)
            ? drawn : drawn.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        painter.drawImage((size - scaled.width()) / 2, (size - scaled.height()) / 2, scaled);
    }
    const uint32_t s = static_cast<uint32_t>(size);
    const unsigned char header[8] = {'R', 'L', 'I', '1', static_cast<unsigned char>(s & 0xff),
        static_cast<unsigned char>((s >> 8) & 0xff), static_cast<unsigned char>((s >> 16) & 0xff),
        static_cast<unsigned char>((s >> 24) & 0xff)};
    if (!write_all(header, sizeof(header))) return 1;
    // Format_ARGB32_Premultiplied keeps each pixel as a native-endian 32-bit 0xAARRGGBB, which on little-endian
    // machines is DRM_FORMAT_ARGB8888's byte order.
    for (int y = 0; y < out.height(); y++) {
        if (!write_all(out.constScanLine(y), static_cast<size_t>(size) * 4)) return 1;
    }
    return 0;
}
