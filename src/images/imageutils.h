#pragma once

#include <QByteArray>
#include <QImage>
#include <QSize>
#include <QString>
#include <QStringList>
#include <atomic>

namespace ImageUtils {

constexpr qint64 MaxImageFileBytes = 256LL * 1024 * 1024;
constexpr qint64 MaxEmbeddedBytes = 10LL * 1024 * 1024;
constexpr qint64 MaxEmbeddedPixels = 20LL * 1000 * 1000;
constexpr qint64 MaxDecodePixels = 50LL * 1000 * 1000;
constexpr int MaxDisplaySide = 3200;
constexpr qint64 MaxSvgBytes = 16LL * 1024 * 1024;
constexpr qint64 MaxCacheBytes = 64LL * 1024 * 1024;
constexpr int MaxDataUriBase64Bytes =
    static_cast<int>(((MaxEmbeddedBytes + 2) / 3) * 4);

struct DecodeResult {
    bool ok = false;
    bool cancelled = false;
    QImage image;
    QSize naturalSize;
    QString errorKey;
    QString errorDetail;
};

struct SingleImageResolution {
    bool ok = false;
    QString absPath;
    QString errorKey;
};

SingleImageResolution resolveSingleImagePath(const QString &noteAbsPath, const QString &target,
                                             bool decodePercent);

bool isImageName(const QString &name);
QStringList supportedExtensions();
QString canonicalExtensionForName(const QString &name);
QString qtFormatForName(const QString &name);
QString mimeForName(const QString &name);
QString canonicalExtensionForMime(const QString &mime);
QString qtFormatForMime(const QString &mime);

QString sanitizeImageFileName(const QString &input,
                              const QString &fallbackExtension = QStringLiteral("png"));
QString makeImageFileNameCandidate(const QString &baseName, int suffix,
                                   const QString &extension);

bool parseDataUri(const QString &url, QString *mime, QString *qtFormat,
                  QString *extension, qint64 *encodedLength, QString *error = nullptr);
bool decodeDataUri(const QString &url, QByteArray *bytes, QString *error = nullptr,
                   const std::atomic_bool *cancel = nullptr);
QString makeDataUri(const QByteArray &bytes, const QString &mime);

DecodeResult decodeImage(const QByteArray &bytes, const QString &extension,
                         bool embedded, const std::atomic_bool *cancel = nullptr);
bool probeImage(const QByteArray &bytes, const QString &extension, bool embedded,
                QString *errorKey = nullptr, QString *errorDetail = nullptr);
bool sanitizeSvg(const QByteArray &input, QByteArray *output,
                 QString *error = nullptr, const std::atomic_bool *cancel = nullptr);

bool parseTitleDisplaySize(const QString &title, int *width, int *height,
                           bool *isSizeTitle = nullptr);
QString formatTitleDisplaySize(int width, int height);
bool validateDisplaySize(int width, int height);
QSize fittedDisplaySize(const QSize &natural, int requestedWidth, int requestedHeight,
                        int maxSide = MaxDisplaySide);

void ensureAllocationLimit();

} // namespace ImageUtils
