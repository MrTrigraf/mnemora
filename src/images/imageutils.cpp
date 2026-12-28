#include "imageutils.h"

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QPainter>
#include <QSet>
#include <QSvgRenderer>
#include <QUrl>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <QtMath>
#include "../vault/vaultutils.h"

#include <sys/stat.h>

#include <cmath>
#include <limits>
#include <mutex>

namespace ImageUtils {
namespace {

struct FormatInfo {
    QString extension;
    QString qtFormat;
    QString mime;
};

const QVector<FormatInfo> &formatTable()
{
    static const QVector<FormatInfo> table{
        {QStringLiteral("png"), QStringLiteral("png"), QStringLiteral("image/png")},
        {QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("image/jpeg")},
        {QStringLiteral("jpeg"), QStringLiteral("jpeg"), QStringLiteral("image/jpeg")},
        {QStringLiteral("webp"), QStringLiteral("webp"), QStringLiteral("image/webp")},
        {QStringLiteral("gif"), QStringLiteral("gif"), QStringLiteral("image/gif")},
        {QStringLiteral("bmp"), QStringLiteral("bmp"), QStringLiteral("image/bmp")},
        {QStringLiteral("svg"), QStringLiteral("svg"), QStringLiteral("image/svg+xml")},
        {QStringLiteral("tif"), QStringLiteral("tiff"), QStringLiteral("image/tiff")},
        {QStringLiteral("tiff"), QStringLiteral("tiff"), QStringLiteral("image/tiff")},
        {QStringLiteral("tga"), QStringLiteral("tga"), QStringLiteral("image/x-tga")},
        {QStringLiteral("ico"), QStringLiteral("ico"), QStringLiteral("image/x-icon")},
    };
    return table;
}

const FormatInfo *findByExtension(const QString &name)
{
    const int dot = name.lastIndexOf(QLatin1Char('.'));
    if (dot <= 0 || dot + 1 >= name.size())
        return nullptr;
    const QString ext = name.mid(dot + 1).toLower();
    for (const FormatInfo &info : formatTable()) {
        if (info.extension == ext)
            return &info;
    }
    return nullptr;
}

const FormatInfo *findByMime(const QString &mime)
{
    const QString lower = mime.trimmed().toLower();
    if (lower == QStringLiteral("image/jpg"))
        return &formatTable().at(1);
    if (lower == QStringLiteral("image/vnd.microsoft.icon"))
        return &formatTable().at(10);
    if (lower == QStringLiteral("image/tga"))
        return &formatTable().at(9);
    for (const FormatInfo &info : formatTable()) {
        if (info.mime == lower)
            return &info;
    }
    return nullptr;
}

bool isCancelled(const std::atomic_bool *cancel)
{
    return cancel && cancel->load(std::memory_order_relaxed);
}

bool isFinitePositive(double value)
{
    return std::isfinite(value) && value > 0.0;
}

bool validSvgIdRef(const QString &value)
{
    if (!value.startsWith(QLatin1Char('#')) || value.size() < 2 || value.size() > 256)
        return false;
    for (int i = 1; i < value.size(); ++i) {
        const QChar c = value.at(i);
        if (!(c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-')
              || c == QLatin1Char('.') || c == QLatin1Char(':')))
            return false;
    }
    return true;
}

bool allUrlsInternal(const QString &value)
{
    int pos = 0;
    const QString lower = value.toLower();
    while (pos < lower.size()) {
        const int at = lower.indexOf(QStringLiteral("url("), pos);
        if (at < 0)
            return true;
        int i = at + 4;
        while (i < lower.size() && lower.at(i).isSpace())
            ++i;
        QChar quote;
        if (i < lower.size() && (lower.at(i) == QLatin1Char('\'') || lower.at(i) == QLatin1Char('"'))) {
            quote = lower.at(i);
            ++i;
            while (i < lower.size() && lower.at(i).isSpace())
                ++i;
        }
        if (i >= lower.size() || lower.at(i) != QLatin1Char('#'))
            return false;
        const int close = lower.indexOf(QLatin1Char(')'), i);
        if (close < 0)
            return false;
        Q_UNUSED(quote);
        pos = close + 1;
    }
    return true;
}

bool safeSvgAttributeValue(const QString &name, const QString &value, QString *error)
{
    if (value.contains(QChar(0))) {
        if (error)
            *error = QStringLiteral("SVG attribute contains NUL.");
        return false;
    }
    const QString lower = value.toLower();
    if (lower.contains(QStringLiteral("javascript:"))
        || lower.contains(QStringLiteral("vbscript:"))
        || lower.contains(QStringLiteral("data:"))
        || lower.contains(QStringLiteral("file:"))
        || lower.contains(QStringLiteral("expression("))
        || lower.contains(QStringLiteral("behavior:"))
        || lower.contains(QStringLiteral("-moz-binding"))) {
        if (error)
            *error = QStringLiteral("SVG contains an unsafe URL or script value.");
        return false;
    }
    if (!allUrlsInternal(value)) {
        if (error)
            *error = QStringLiteral("SVG contains an external resource reference.");
        return false;
    }
    if (name == QStringLiteral("style")) {
        if (lower.contains(QLatin1Char('@')) || lower.contains(QLatin1Char('\\'))
            || lower.contains(QStringLiteral("animation")) || lower.contains(QStringLiteral("transition"))
            || lower.contains(QStringLiteral("url("))) {
            // Internal url(#id) is permitted; anything else was rejected above.
            if (!allUrlsInternal(value) || lower.contains(QLatin1Char('@'))
                || lower.contains(QLatin1Char('\\'))
                || lower.contains(QStringLiteral("animation"))
                || lower.contains(QStringLiteral("transition")))
                return false;
        }
    }
    return true;
}

bool allowedSvgElement(const QString &name)
{
    static const QSet<QString> allowed{
        QStringLiteral("svg"), QStringLiteral("g"), QStringLiteral("defs"),
        QStringLiteral("symbol"), QStringLiteral("use"), QStringLiteral("path"),
        QStringLiteral("rect"), QStringLiteral("circle"), QStringLiteral("ellipse"),
        QStringLiteral("line"), QStringLiteral("polyline"), QStringLiteral("polygon"),
        QStringLiteral("text"), QStringLiteral("tspan"), QStringLiteral("textpath"),
        QStringLiteral("title"), QStringLiteral("desc"),
        QStringLiteral("lineargradient"), QStringLiteral("radialgradient"),
        QStringLiteral("stop"), QStringLiteral("clippath"), QStringLiteral("mask"),
        QStringLiteral("pattern"), QStringLiteral("marker")
    };
    return allowed.contains(name.toLower());
}

bool forbiddenSvgElement(const QString &name)
{
    const QString lower = name.toLower();
    if (lower.startsWith(QStringLiteral("animate")) || lower.startsWith(QStringLiteral("fe")))
        return true;
    static const QSet<QString> forbidden{
        QStringLiteral("script"), QStringLiteral("style"), QStringLiteral("foreignobject"),
        QStringLiteral("a"), QStringLiteral("image"), QStringLiteral("iframe"),
        QStringLiteral("object"), QStringLiteral("embed"), QStringLiteral("set"),
        QStringLiteral("discard"), QStringLiteral("mpath"), QStringLiteral("handler"),
        QStringLiteral("listener"), QStringLiteral("filter"), QStringLiteral("switch")
    };
    return forbidden.contains(lower);
}

bool allowedSvgAttribute(const QString &name)
{
    static const QSet<QString> allowed{
        QStringLiteral("id"), QStringLiteral("class"), QStringLiteral("d"),
        QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("x1"), QStringLiteral("y1"),
        QStringLiteral("x2"), QStringLiteral("y2"), QStringLiteral("cx"), QStringLiteral("cy"),
        QStringLiteral("r"), QStringLiteral("rx"), QStringLiteral("ry"), QStringLiteral("width"),
        QStringLiteral("height"), QStringLiteral("viewbox"), QStringLiteral("preserveaspectratio"),
        QStringLiteral("transform"), QStringLiteral("points"), QStringLiteral("fill"),
        QStringLiteral("fill-opacity"), QStringLiteral("fill-rule"), QStringLiteral("stroke"),
        QStringLiteral("stroke-width"), QStringLiteral("stroke-linecap"), QStringLiteral("stroke-linejoin"),
        QStringLiteral("stroke-miterlimit"), QStringLiteral("stroke-dasharray"),
        QStringLiteral("stroke-dashoffset"), QStringLiteral("stroke-opacity"), QStringLiteral("opacity"),
        QStringLiteral("color"), QStringLiteral("display"), QStringLiteral("visibility"),
        QStringLiteral("font-family"), QStringLiteral("font-size"), QStringLiteral("font-weight"),
        QStringLiteral("font-style"), QStringLiteral("text-anchor"), QStringLiteral("dominant-baseline"),
        QStringLiteral("letter-spacing"), QStringLiteral("word-spacing"), QStringLiteral("dx"),
        QStringLiteral("dy"), QStringLiteral("rotate"), QStringLiteral("textlength"),
        QStringLiteral("lengthadjust"), QStringLiteral("offset"), QStringLiteral("stop-color"),
        QStringLiteral("stop-opacity"), QStringLiteral("gradientunits"), QStringLiteral("gradienttransform"),
        QStringLiteral("spreadmethod"), QStringLiteral("patternunits"), QStringLiteral("patterncontentunits"),
        QStringLiteral("patterntransform"), QStringLiteral("clippathunits"), QStringLiteral("maskunits"),
        QStringLiteral("maskcontentunits"), QStringLiteral("markerwidth"), QStringLiteral("markerheight"),
        QStringLiteral("refx"), QStringLiteral("refy"), QStringLiteral("orient"),
        QStringLiteral("markerunits"), QStringLiteral("marker-start"), QStringLiteral("marker-mid"),
        QStringLiteral("marker-end"), QStringLiteral("clip-path"), QStringLiteral("mask"),
        QStringLiteral("overflow"), QStringLiteral("vector-effect"), QStringLiteral("shape-rendering"),
        QStringLiteral("text-rendering"), QStringLiteral("image-rendering"), QStringLiteral("style"),
        QStringLiteral("version"), QStringLiteral("baseprofile"), QStringLiteral("space")
    };
    return allowed.contains(name.toLower());
}

bool strictBase64Decode(const QByteArray &input, QByteArray *out, qint64 maxBytes,
                        QString *error, const std::atomic_bool *cancel)
{
    out->clear();
    if (input.isEmpty()) {
        if (error)
            *error = QStringLiteral("Empty base64 payload.");
        return false;
    }
    if (input.size() % 4 != 0) {
        if (error)
            *error = QStringLiteral("Invalid base64 length.");
        return false;
    }
    int padding = 0;
    if (input.endsWith("=="))
        padding = 2;
    else if (input.endsWith('='))
        padding = 1;
    const qint64 decodedSize = (static_cast<qint64>(input.size()) / 4) * 3 - padding;
    if (decodedSize < 0 || decodedSize > maxBytes) {
        if (error)
            *error = QStringLiteral("Decoded image is too large.");
        return false;
    }
    static const int Invalid = -2;
    static const int Pad = -1;
    int table[256];
    for (int &v : table)
        v = Invalid;
    const char *alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (int i = 0; i < 64; ++i)
        table[static_cast<unsigned char>(alphabet[i])] = i;
    table[static_cast<unsigned char>('=')] = Pad;

    out->reserve(static_cast<qsizetype>(decodedSize));
    const unsigned char *data = reinterpret_cast<const unsigned char *>(input.constData());
    const int n = input.size();
    for (int i = 0; i < n; i += 4) {
        if ((i & 0xFFFF) == 0 && isCancelled(cancel)) {
            if (error)
                *error = QStringLiteral("Cancelled.");
            return false;
        }
        const int a = table[data[i]];
        const int b = table[data[i + 1]];
        const int c = data[i + 2] == '=' ? Pad : table[data[i + 2]];
        const int d = data[i + 3] == '=' ? Pad : table[data[i + 3]];
        if (a < 0 || b < 0 || c == Invalid || d == Invalid) {
            if (error)
                *error = QStringLiteral("Invalid base64 characters.");
            return false;
        }
        const bool last = i + 4 == n;
        if ((c == Pad || d == Pad) && !last) {
            if (error)
                *error = QStringLiteral("Invalid base64 padding.");
            return false;
        }
        if (c == Pad && d != Pad) {
            if (error)
                *error = QStringLiteral("Invalid base64 padding.");
            return false;
        }
        const quint32 triple = (static_cast<quint32>(a) << 18)
                               | (static_cast<quint32>(b) << 12)
                               | (static_cast<quint32>(c < 0 ? 0 : c) << 6)
                               | static_cast<quint32>(d < 0 ? 0 : d);
        out->append(static_cast<char>((triple >> 16) & 0xFF));
        if (c != Pad)
            out->append(static_cast<char>((triple >> 8) & 0xFF));
        if (d != Pad)
            out->append(static_cast<char>(triple & 0xFF));
    }
    if (out->size() != decodedSize) {
        if (error)
            *error = QStringLiteral("Invalid base64 size.");
        return false;
    }
    return true;
}

bool renderSvgImage(const QByteArray &sanitized, bool embedded, QImage *out,
                    QSize *naturalSize, QString *errorKey, QString *errorDetail,
                    const std::atomic_bool *cancel)
{
    if (isCancelled(cancel)) {
        if (errorKey)
            *errorKey = QStringLiteral("image.error.cancelled");
        return false;
    }
    QSvgRenderer renderer;
    renderer.setOptions(QtSvg::Tiny12FeaturesOnly | QtSvg::DisableAnimations);
    renderer.setAnimationEnabled(false);
    if (!renderer.load(sanitized) || !renderer.isValid()) {
        if (errorKey)
            *errorKey = QStringLiteral("image.error.invalid");
        if (errorDetail)
            *errorDetail = QStringLiteral("Invalid SVG.");
        return false;
    }
    QSizeF size = renderer.defaultSize();
    if (!size.isValid() || size.width() <= 0.0 || size.height() <= 0.0)
        size = renderer.viewBoxF().size();
    if (!isFinitePositive(size.width()) || !isFinitePositive(size.height())) {
        if (errorKey)
            *errorKey = QStringLiteral("image.error.invalid");
        if (errorDetail)
            *errorDetail = QStringLiteral("SVG has invalid dimensions.");
        return false;
    }
    const double pixels = size.width() * size.height();
    const qint64 maxPixels = embedded ? MaxEmbeddedPixels : MaxDecodePixels;
    if (!std::isfinite(pixels) || pixels > static_cast<double>(maxPixels)) {
        if (errorKey)
            *errorKey = QStringLiteral("image.error.too_large_pixels");
        return false;
    }
    QSize target = fittedDisplaySize(size.toSize().expandedTo(QSize(1, 1)), 0, 0);
    if (target.width() < 1 || target.height() < 1) {
        if (errorKey)
            *errorKey = QStringLiteral("image.error.invalid");
        return false;
    }
    if (target.width() * 1LL * target.height() > maxPixels) {
        if (errorKey)
            *errorKey = QStringLiteral("image.error.too_large_pixels");
        return false;
    }
    QImage image(target, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) {
        if (errorKey)
            *errorKey = QStringLiteral("image.error.memory");
        return false;
    }
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    renderer.render(&painter);
    painter.end();
    if (image.isNull()) {
        if (errorKey)
            *errorKey = QStringLiteral("image.error.memory");
        return false;
    }
    *out = image;
    *naturalSize = QSize(qMax(1, qRound(size.width())), qMax(1, qRound(size.height())));
    return true;
}

struct TgaInfo {
    int idLength = 0;
    int colorMapType = 0;
    int imageType = 0;
    int colorMapFirst = 0;
    int colorMapLength = 0;
    int colorMapEntryBits = 0;
    int width = 0;
    int height = 0;
    int pixelDepth = 0;
    int descriptor = 0;
    int colorMapBytes = 0;
    int dataOffset = 0;
    int bytesPerPixel = 0;
    bool rle = false;
    bool colorMapped = false;
    bool grayscale = false;
    bool trueColor = false;
};

quint16 readLe16(const uchar *p)
{
    return static_cast<quint16>(p[0] | (static_cast<quint16>(p[1]) << 8));
}

bool parseTgaHeader(const QByteArray &bytes, TgaInfo *info, QString *error)
{
    if (error)
        error->clear();
    if (!info || bytes.size() < 18) {
        if (error)
            *error = QStringLiteral("TGA header is incomplete.");
        return false;
    }
    const uchar *p = reinterpret_cast<const uchar *>(bytes.constData());
    TgaInfo h;
    h.idLength = p[0];
    h.colorMapType = p[1];
    h.imageType = p[2];
    h.colorMapFirst = readLe16(p + 3);
    h.colorMapLength = readLe16(p + 5);
    h.colorMapEntryBits = p[7];
    h.width = readLe16(p + 12);
    h.height = readLe16(p + 14);
    h.pixelDepth = p[16];
    h.descriptor = p[17];
    if (h.width <= 0 || h.height <= 0) {
        if (error)
            *error = QStringLiteral("TGA dimensions are invalid.");
        return false;
    }
    switch (h.imageType) {
    case 1:
    case 9:
        h.colorMapped = true;
        h.rle = h.imageType == 9;
        if (h.colorMapType != 1 || h.colorMapLength <= 0
            || (h.pixelDepth != 8 && h.pixelDepth != 16)
            || !(h.colorMapEntryBits == 15 || h.colorMapEntryBits == 16
                 || h.colorMapEntryBits == 24 || h.colorMapEntryBits == 32)) {
            if (error)
                *error = QStringLiteral("Unsupported color-mapped TGA header.");
            return false;
        }
        break;
    case 2:
    case 10:
        h.trueColor = true;
        h.rle = h.imageType == 10;
        if (h.colorMapType != 0
            || !(h.pixelDepth == 15 || h.pixelDepth == 16
                 || h.pixelDepth == 24 || h.pixelDepth == 32)) {
            if (error)
                *error = QStringLiteral("Unsupported true-color TGA header.");
            return false;
        }
        break;
    case 3:
    case 11:
        h.grayscale = true;
        h.rle = h.imageType == 11;
        if (h.colorMapType != 0 || (h.pixelDepth != 8 && h.pixelDepth != 16)) {
            if (error)
                *error = QStringLiteral("Unsupported grayscale TGA header.");
            return false;
        }
        break;
    default:
        if (error)
            *error = QStringLiteral("Unsupported TGA image type.");
        return false;
    }
    h.bytesPerPixel = (h.pixelDepth + 7) / 8;
    const qint64 cmapBytes = h.colorMapped
        ? static_cast<qint64>(h.colorMapLength) * ((h.colorMapEntryBits + 7) / 8)
        : 0;
    const qint64 dataOffset = 18LL + h.idLength + cmapBytes;
    if (cmapBytes < 0 || dataOffset > bytes.size()
        || dataOffset > std::numeric_limits<int>::max()) {
        if (error)
            *error = QStringLiteral("TGA data offset is invalid.");
        return false;
    }
    h.colorMapBytes = static_cast<int>(cmapBytes);
    h.dataOffset = static_cast<int>(dataOffset);
    if (!h.rle) {
        const qint64 pixels = static_cast<qint64>(h.width) * h.height;
        const qint64 needed = pixels * h.bytesPerPixel;
        if (needed < 0 || needed > bytes.size() - h.dataOffset) {
            if (error)
                *error = QStringLiteral("TGA pixel data is incomplete.");
            return false;
        }
    } else if (h.dataOffset >= bytes.size()) {
        if (error)
            *error = QStringLiteral("TGA pixel data is missing.");
        return false;
    }
    *info = h;
    return true;
}

QRgb tgaColorFromPixel(const uchar *p, const TgaInfo &info, const QVector<QRgb> &palette)
{
    if (info.colorMapped) {
        int index = info.pixelDepth == 16 ? readLe16(p) : p[0];
        index -= info.colorMapFirst;
        if (index < 0 || index >= palette.size())
            return qRgba(0, 0, 0, 0);
        return palette.at(index);
    }
    if (info.grayscale) {
        const int gray = p[0];
        const int alpha = info.pixelDepth == 16 && (info.descriptor & 0x0F) ? p[1] : 255;
        return qRgba(gray, gray, gray, alpha);
    }
    if (info.pixelDepth == 24)
        return qRgba(p[2], p[1], p[0], 255);
    if (info.pixelDepth == 32) {
        const int alpha = (info.descriptor & 0x0F) ? p[3] : 255;
        return qRgba(p[2], p[1], p[0], alpha);
    }
    const quint16 value = readLe16(p);
    const int r = ((value >> 10) & 31) * 255 / 31;
    const int g = ((value >> 5) & 31) * 255 / 31;
    const int b = (value & 31) * 255 / 31;
    int alpha = 255;
    if (info.pixelDepth == 16 && (info.descriptor & 0x0F))
        alpha = (value & 0x8000) ? 255 : 0;
    return qRgba(r, g, b, alpha);
}

DecodeResult decodeTgaFallback(const QByteArray &bytes, bool embedded,
                               const std::atomic_bool *cancel)
{
    ensureAllocationLimit();
    DecodeResult result;
    if (isCancelled(cancel)) {
        result.cancelled = true;
        result.errorKey = QStringLiteral("image.error.cancelled");
        return result;
    }
    TgaInfo info;
    QString detail;
    if (!parseTgaHeader(bytes, &info, &detail)) {
        result.errorKey = QStringLiteral("image.error.invalid");
        result.errorDetail = detail;
        return result;
    }
    const qint64 maxPixels = embedded ? MaxEmbeddedPixels : MaxDecodePixels;
    const qint64 pixels = static_cast<qint64>(info.width) * info.height;
    if (pixels <= 0 || pixels > maxPixels) {
        result.errorKey = QStringLiteral("image.error.too_large_pixels");
        return result;
    }
    QVector<QRgb> palette;
    if (info.colorMapped) {
        const int entryBytes = (info.colorMapEntryBits + 7) / 8;
        const uchar *cmap = reinterpret_cast<const uchar *>(bytes.constData()) + 18
                            + info.idLength;
        TgaInfo colorInfo = info;
        colorInfo.colorMapped = false;
        colorInfo.grayscale = false;
        colorInfo.trueColor = true;
        colorInfo.pixelDepth = info.colorMapEntryBits;
        colorInfo.descriptor = info.colorMapEntryBits == 32 ? 0x08 : 0;
        palette.resize(info.colorMapLength);
        for (int i = 0; i < info.colorMapLength; ++i)
            palette[i] = tgaColorFromPixel(cmap + i * entryBytes, colorInfo, {});
    }
    QImage image(info.width, info.height, QImage::Format_ARGB32);
    if (image.isNull()) {
        result.errorKey = QStringLiteral("image.error.memory");
        return result;
    }
    image.fill(Qt::transparent);
    const uchar *data = reinterpret_cast<const uchar *>(bytes.constData());
    const int bpp = info.bytesPerPixel;
    const bool rightToLeft = (info.descriptor & 0x10) != 0;
    const bool topToBottom = (info.descriptor & 0x20) != 0;
    auto writePixel = [&](qint64 index, const uchar *pixel) {
        const int x = static_cast<int>(index % info.width);
        const int y = static_cast<int>(index / info.width);
        const int dx = rightToLeft ? info.width - 1 - x : x;
        const int dy = topToBottom ? y : info.height - 1 - y;
        QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(dy));
        line[dx] = tgaColorFromPixel(pixel, info, palette);
    };
    if (!info.rle) {
        for (qint64 i = 0; i < pixels; ++i) {
            if ((i & 0xFFFF) == 0 && isCancelled(cancel)) {
                result.cancelled = true;
                result.errorKey = QStringLiteral("image.error.cancelled");
                return result;
            }
            writePixel(i, data + info.dataOffset + i * bpp);
        }
    } else {
        int offset = info.dataOffset;
        qint64 index = 0;
        while (index < pixels) {
            if (isCancelled(cancel)) {
                result.cancelled = true;
                result.errorKey = QStringLiteral("image.error.cancelled");
                return result;
            }
            if (offset >= bytes.size()) {
                result.errorKey = QStringLiteral("image.error.invalid");
                result.errorDetail = QStringLiteral("TGA RLE packet is incomplete.");
                return result;
            }
            const uchar packet = data[offset++];
            const int count = (packet & 0x7F) + 1;
            if (index + count > pixels) {
                result.errorKey = QStringLiteral("image.error.invalid");
                result.errorDetail = QStringLiteral("TGA RLE packet exceeds image size.");
                return result;
            }
            if (packet & 0x80) {
                if (offset + bpp > bytes.size()) {
                    result.errorKey = QStringLiteral("image.error.invalid");
                    result.errorDetail = QStringLiteral("TGA RLE pixel is missing.");
                    return result;
                }
                const uchar *pixel = data + offset;
                offset += bpp;
                for (int j = 0; j < count; ++j)
                    writePixel(index++, pixel);
            } else {
                if (offset + count * bpp > bytes.size()) {
                    result.errorKey = QStringLiteral("image.error.invalid");
                    result.errorDetail = QStringLiteral("TGA raw packet is incomplete.");
                    return result;
                }
                for (int j = 0; j < count; ++j) {
                    writePixel(index++, data + offset);
                    offset += bpp;
                }
            }
        }
    }
    const QSize original(info.width, info.height);
    const QSize target = fittedDisplaySize(original, 0, 0);
    if (target.width() < 1 || target.height() < 1) {
        result.errorKey = QStringLiteral("image.error.too_large_pixels");
        return result;
    }
    if (target != original)
        image = image.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (image.isNull()) {
        result.errorKey = QStringLiteral("image.error.memory");
        return result;
    }
    if (image.format() != QImage::Format_ARGB32_Premultiplied)
        image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    result.ok = true;
    result.image = image;
    result.naturalSize = original;
    return result;
}

} // namespace

void ensureAllocationLimit()
{
    static std::once_flag once;
    std::call_once(once, [] {
        // 50 MP at 32 bpp is about 191 MiB; allow scale/decode temporaries
        // within the approved 256 MiB ceiling. Explicit checks still run
        // before every allocation.
        QImageReader::setAllocationLimit(256);
    });
}

SingleImageResolution resolveSingleImagePath(const QString &noteAbsPath, const QString &rawTarget,
                                             bool decodePercent)
{
    SingleImageResolution result;
    QString target = rawTarget.trimmed();
    if (decodePercent)
        target = QUrl::fromPercentEncoding(target.toUtf8());
    target.replace(QStringLiteral("\\"), QStringLiteral("/"));
    while (!decodePercent && target.startsWith(QStringLiteral("./")))
        target.remove(0, 2);
    bool schemeLike = false;
    if (!target.isEmpty() && target.at(0).isLetter()) {
        int i = 1;
        while (i < target.size()
               && (target.at(i).isLetterOrNumber() || target.at(i) == QLatin1Char('+')
                   || target.at(i) == QLatin1Char('-') || target.at(i) == QLatin1Char('.'))) {
            ++i;
        }
        schemeLike = i < target.size() && target.at(i) == QLatin1Char(':');
    }
    if (target.isEmpty() || target.contains(QChar(0)) || target.startsWith(QLatin1Char('/'))
        || target.contains(QStringLiteral("://")) || schemeLike) {
        result.errorKey = QStringLiteral("image.error.invalid");
        return result;
    }
    if (!isImageName(target)) {
        result.errorKey = QStringLiteral("image.error.unsupported");
        return result;
    }
    const QString noteDir = QFileInfo(noteAbsPath).absolutePath();
    const QString abs = QDir::cleanPath(QDir(noteDir).filePath(target));
    if (!abs.startsWith(QLatin1Char('/'))) {
        result.errorKey = QStringLiteral("image.error.invalid");
        return result;
    }
    struct stat st{};
    bool exists = false;
    QString error;
    if (!VaultUtils::lstatAbsoluteNoFollow(abs, &st, &exists, &error)) {
        if (error.isEmpty() && !exists)
            result.errorKey = QStringLiteral("image.error.not_found");
        else if (error.contains(QStringLiteral("Symlink"), Qt::CaseInsensitive))
            result.errorKey = QStringLiteral("image.error.security");
        else
            result.errorKey = QStringLiteral("image.error.invalid");
        return result;
    }
    if (S_ISLNK(st.st_mode)) {
        result.errorKey = QStringLiteral("image.error.security");
        return result;
    }
    if (!S_ISREG(st.st_mode)) {
        result.errorKey = QStringLiteral("image.error.invalid");
        return result;
    }
    result.ok = true;
    result.absPath = abs;
    return result;
}

bool isImageName(const QString &name)
{
    return findByExtension(name) != nullptr;
}

QStringList supportedExtensions()
{
    return {QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
            QStringLiteral("webp"), QStringLiteral("gif"), QStringLiteral("bmp"),
            QStringLiteral("svg"), QStringLiteral("tif"), QStringLiteral("tiff"),
            QStringLiteral("tga"), QStringLiteral("ico")};
}

QString canonicalExtensionForName(const QString &name)
{
    const FormatInfo *info = findByExtension(name);
    return info ? info->extension : QString();
}

QString qtFormatForName(const QString &name)
{
    const FormatInfo *info = findByExtension(name);
    return info ? info->qtFormat : QString();
}

QString mimeForName(const QString &name)
{
    const FormatInfo *info = findByExtension(name);
    return info ? info->mime : QString();
}

QString canonicalExtensionForMime(const QString &mime)
{
    const FormatInfo *info = findByMime(mime);
    return info ? info->extension : QString();
}

QString qtFormatForMime(const QString &mime)
{
    const FormatInfo *info = findByMime(mime);
    return info ? info->qtFormat : QString();
}

QString sanitizeImageFileName(const QString &input, const QString &fallbackExtension)
{
    QString name = input.trimmed();
    const int slash = qMax(name.lastIndexOf(QLatin1Char('/')), name.lastIndexOf(QLatin1Char('\\')));
    if (slash >= 0)
        name = name.mid(slash + 1);
    QString cleaned;
    cleaned.reserve(name.size());
    for (const QChar c : name) {
        if (c.unicode() < 0x20 || c == QChar(0x7F))
            continue;
        if (c == QLatin1Char('/') || c == QLatin1Char('\\') || c == QLatin1Char('|')
            || c == QLatin1Char('#') || c == QLatin1Char('^') || c == QLatin1Char('[')
            || c == QLatin1Char(']') || c == QLatin1Char(':') || c == QLatin1Char('*')
            || c == QLatin1Char('?') || c == QLatin1Char('"') || c == QLatin1Char('<')
            || c == QLatin1Char('>')) {
            cleaned.append(QLatin1Char('_'));
        } else {
            cleaned.append(c);
        }
    }
    cleaned = cleaned.trimmed();
    while (cleaned.startsWith(QLatin1Char('.')))
        cleaned.remove(0, 1);
    if (cleaned.isEmpty())
        cleaned = QStringLiteral("image");

    int dot = cleaned.lastIndexOf(QLatin1Char('.'));
    QString base = dot > 0 ? cleaned.left(dot) : cleaned;
    QString ext = dot > 0 ? cleaned.mid(dot + 1).toLower() : fallbackExtension.toLower();
    if (!isImageName(QStringLiteral("x.") + ext)) {
        base = cleaned;
        ext = fallbackExtension.toLower();
        if (!isImageName(QStringLiteral("x.") + ext))
            ext = QStringLiteral("png");
    }
    base = base.trimmed();
    while (base.endsWith(QLatin1Char('.')) || base.endsWith(QLatin1Char(' ')))
        base.chop(1);
    if (base.isEmpty())
        base = QStringLiteral("image");
    const int maxBaseChars = 180;
    if (base.size() > maxBaseChars)
        base = base.left(maxBaseChars);
    while (base.toUtf8().size() > 230 && !base.isEmpty())
        base.chop(1);
    while (base.endsWith(QLatin1Char('.')) || base.endsWith(QLatin1Char(' ')))
        base.chop(1);
    if (base.isEmpty())
        base = QStringLiteral("image");
    return base + QLatin1Char('.') + ext;
}

QString makeImageFileNameCandidate(const QString &baseName, int suffix, const QString &extension)
{
    QString base = baseName.trimmed();
    const int dot = base.lastIndexOf(QLatin1Char('.'));
    if (dot > 0)
        base = base.left(dot);
    if (base.isEmpty())
        base = QStringLiteral("image");
    QString name = base;
    if (suffix > 0)
        name += QLatin1Char(' ') + QString::number(suffix);
    name += QLatin1Char('.') + extension.toLower();
    return name;
}

bool parseDataUri(const QString &url, QString *mime, QString *qtFormat,
                  QString *extension, qint64 *encodedLength, QString *error)
{
    if (mime)
        mime->clear();
    if (qtFormat)
        qtFormat->clear();
    if (extension)
        extension->clear();
    if (encodedLength)
        *encodedLength = 0;
    if (!url.startsWith(QStringLiteral("data:"), Qt::CaseInsensitive)) {
        if (error)
            *error = QStringLiteral("Not a data URI.");
        return false;
    }
    const int comma = url.indexOf(QLatin1Char(','), 5);
    if (comma < 0 || comma > 256) {
        if (error)
            *error = QStringLiteral("Invalid data URI header.");
        return false;
    }
    const QString header = url.mid(5, comma - 5).toLower();
    const QStringList parts = header.split(QLatin1Char(';'));
    if (parts.size() != 2 || parts.at(1) != QStringLiteral("base64")) {
        if (error)
            *error = QStringLiteral("Only base64 data URIs are supported.");
        return false;
    }
    const QString m = parts.at(0).trimmed();
    if (!m.startsWith(QStringLiteral("image/"))) {
        if (error)
            *error = QStringLiteral("Unsupported data URI MIME type.");
        return false;
    }
    const FormatInfo *info = findByMime(m);
    if (!info) {
        if (error)
            *error = QStringLiteral("Unsupported image MIME type.");
        return false;
    }
    const int length = url.size() - comma - 1;
    if (length <= 0 || length > MaxDataUriBase64Bytes) {
        if (error)
            *error = QStringLiteral("Data URI is too large.");
        return false;
    }
    if (mime)
        *mime = info->mime;
    if (qtFormat)
        *qtFormat = info->qtFormat;
    if (extension)
        *extension = info->extension;
    if (encodedLength)
        *encodedLength = length;
    return true;
}

bool decodeDataUri(const QString &url, QByteArray *bytes, QString *error,
                   const std::atomic_bool *cancel)
{
    if (bytes)
        bytes->clear();
    QString mime, qtFormat, extension;
    qint64 encodedLength = 0;
    if (!parseDataUri(url, &mime, &qtFormat, &extension, &encodedLength, error))
        return false;
    const int comma = url.indexOf(QLatin1Char(','));
    const QString payload = url.mid(comma + 1);
    bool ascii = true;
    for (const QChar c : payload) {
        if (c.unicode() > 0x7F) {
            ascii = false;
            break;
        }
    }
    if (!ascii) {
        if (error)
            *error = QStringLiteral("Invalid base64 data.");
        return false;
    }
    const QByteArray encoded = payload.toLatin1();
    return strictBase64Decode(encoded, bytes, MaxEmbeddedBytes, error, cancel);
}

QString makeDataUri(const QByteArray &bytes, const QString &mime)
{
    return QStringLiteral("data:") + mime + QStringLiteral(";base64,")
           + QString::fromLatin1(bytes.toBase64());
}

DecodeResult decodeImage(const QByteArray &bytes, const QString &extension,
                         bool embedded, const std::atomic_bool *cancel)
{
    ensureAllocationLimit();
    DecodeResult result;
    if (isCancelled(cancel)) {
        result.cancelled = true;
        result.errorKey = QStringLiteral("image.error.cancelled");
        return result;
    }
    const QString extCanonical = canonicalExtensionForName(QStringLiteral("x.") + extension);
    const QString format = qtFormatForName(QStringLiteral("x.") + extension);
    if (extCanonical.isEmpty() || format.isEmpty()) {
        result.errorKey = QStringLiteral("image.error.unsupported");
        return result;
    }
    const qint64 maxFileBytes = embedded ? MaxEmbeddedBytes : MaxImageFileBytes;
    if (bytes.size() > maxFileBytes) {
        result.errorKey = QStringLiteral("image.error.too_large_file");
        return result;
    }
    if (extension.compare(QStringLiteral("svg"), Qt::CaseInsensitive) == 0) {
        if (bytes.size() > MaxSvgBytes) {
            result.errorKey = QStringLiteral("image.error.too_large_file");
            return result;
        }
        QByteArray sanitized;
        QString svgError;
        if (!sanitizeSvg(bytes, &sanitized, &svgError, cancel)) {
            if (isCancelled(cancel)) {
                result.cancelled = true;
                result.errorKey = QStringLiteral("image.error.cancelled");
            } else {
                result.errorKey = QStringLiteral("image.error.unsafe_svg");
                result.errorDetail = svgError;
            }
            return result;
        }
        result.ok = renderSvgImage(sanitized, embedded, &result.image, &result.naturalSize,
                                   &result.errorKey, &result.errorDetail, cancel);
        return result;
    }

    QByteArray data = bytes;
    QBuffer buffer(&data);
    if (!buffer.open(QIODevice::ReadOnly)) {
        result.errorKey = QStringLiteral("image.error.invalid");
        return result;
    }
    QImageReader reader(&buffer, format.toLatin1());
    reader.setAutoDetectImageFormat(false);
    reader.setDecideFormatFromContent(false);
    reader.setAutoTransform(true);
    const bool legacyTga = extCanonical == QStringLiteral("tga");
    if (!reader.canRead()) {
        if (legacyTga)
            return decodeTgaFallback(bytes, embedded, cancel);
        result.errorKey = QStringLiteral("image.error.invalid");
        result.errorDetail = reader.errorString();
        return result;
    }
    QSize original = reader.size();
    if (!original.isValid() || original.width() <= 0 || original.height() <= 0) {
        if (legacyTga)
            return decodeTgaFallback(bytes, embedded, cancel);
        result.errorKey = QStringLiteral("image.error.invalid");
        return result;
    }
    const qint64 maxPixels = embedded ? MaxEmbeddedPixels : MaxDecodePixels;
    const qint64 pixels = static_cast<qint64>(original.width()) * original.height();
    if (pixels <= 0 || pixels > maxPixels) {
        result.errorKey = QStringLiteral("image.error.too_large_pixels");
        return result;
    }
    const QSize target = fittedDisplaySize(original, 0, 0);
    if (target.width() < 1 || target.height() < 1) {
        result.errorKey = QStringLiteral("image.error.too_large_pixels");
        return result;
    }
    if (target != original && target.width() > 0 && target.height() > 0)
        reader.setScaledSize(target);
    if (isCancelled(cancel)) {
        result.cancelled = true;
        result.errorKey = QStringLiteral("image.error.cancelled");
        return result;
    }
    QImage image = reader.read();
    if (image.isNull()) {
        if (isCancelled(cancel)) {
            result.cancelled = true;
            result.errorKey = QStringLiteral("image.error.cancelled");
        } else if (legacyTga) {
            return decodeTgaFallback(bytes, embedded, cancel);
        } else {
            result.errorKey = QStringLiteral("image.error.invalid");
            result.errorDetail = reader.errorString();
        }
        return result;
    }
    if (static_cast<qint64>(image.width()) * image.height() > maxPixels) {
        result.errorKey = QStringLiteral("image.error.too_large_pixels");
        return result;
    }
    if (qMax(image.width(), image.height()) > MaxDisplaySide) {
        image = image.scaled(QSize(MaxDisplaySide, MaxDisplaySide), Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
        if (image.isNull()) {
            result.errorKey = QStringLiteral("image.error.memory");
            return result;
        }
    }
    if (image.format() != QImage::Format_ARGB32_Premultiplied)
        image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) {
        result.errorKey = QStringLiteral("image.error.memory");
        return result;
    }
    result.ok = true;
    result.image = image;
    result.naturalSize = original;
    return result;
}

bool probeImage(const QByteArray &bytes, const QString &extension, bool embedded,
                QString *errorKey, QString *errorDetail)
{
    ensureAllocationLimit();
    if (errorKey)
        errorKey->clear();
    if (errorDetail)
        errorDetail->clear();
    const QString format = qtFormatForName(QStringLiteral("x.") + extension);
    if (format.isEmpty()) {
        if (errorKey)
            *errorKey = QStringLiteral("image.error.unsupported");
        return false;
    }
    if (bytes.isEmpty()) {
        if (errorKey)
            *errorKey = QStringLiteral("image.error.invalid");
        return false;
    }
    const qint64 maxFile = embedded ? MaxEmbeddedBytes : MaxImageFileBytes;
    if (bytes.size() > maxFile) {
        if (errorKey)
            *errorKey = QStringLiteral("image.error.too_large_file");
        return false;
    }
    const qint64 maxPixels = embedded ? MaxEmbeddedPixels : MaxDecodePixels;
    if (extension.compare(QStringLiteral("svg"), Qt::CaseInsensitive) == 0) {
        if (bytes.size() > MaxSvgBytes) {
            if (errorKey)
                *errorKey = QStringLiteral("image.error.too_large_file");
            return false;
        }
        QByteArray sanitized;
        QString svgError;
        if (!sanitizeSvg(bytes, &sanitized, &svgError)) {
            if (errorKey)
                *errorKey = QStringLiteral("image.error.unsafe_svg");
            if (errorDetail)
                *errorDetail = svgError;
            return false;
        }
        QSvgRenderer renderer;
        renderer.setOptions(QtSvg::Tiny12FeaturesOnly | QtSvg::DisableAnimations);
        renderer.setAnimationEnabled(false);
        if (!renderer.load(sanitized) || !renderer.isValid()) {
            if (errorKey)
                *errorKey = QStringLiteral("image.error.invalid");
            return false;
        }
        QSizeF size = renderer.defaultSize();
        if (!size.isValid() || size.width() <= 0.0 || size.height() <= 0.0)
            size = renderer.viewBoxF().size();
        if (!isFinitePositive(size.width()) || !isFinitePositive(size.height())) {
            if (errorKey)
                *errorKey = QStringLiteral("image.error.invalid");
            return false;
        }
        const double pixels = size.width() * size.height();
        if (!std::isfinite(pixels) || pixels > static_cast<double>(maxPixels)) {
            if (errorKey)
                *errorKey = QStringLiteral("image.error.too_large_pixels");
            return false;
        }
        return true;
    }
    QByteArray copy = bytes;
    QBuffer buffer(&copy);
    if (!buffer.open(QIODevice::ReadOnly)) {
        if (errorKey)
            *errorKey = QStringLiteral("image.error.invalid");
        return false;
    }
    QImageReader reader(&buffer, format.toLatin1());
    reader.setAutoDetectImageFormat(false);
    reader.setDecideFormatFromContent(false);
    if (!reader.canRead()) {
        const QString extCanonical = canonicalExtensionForName(QStringLiteral("x.") + extension);
        if (extCanonical == QStringLiteral("tga")) {
            TgaInfo info;
            QString detail;
            if (!parseTgaHeader(bytes, &info, &detail)) {
                if (errorKey)
                    *errorKey = QStringLiteral("image.error.invalid");
                if (errorDetail)
                    *errorDetail = detail;
                return false;
            }
            const qint64 pixels = static_cast<qint64>(info.width) * info.height;
            if (pixels <= 0 || pixels > maxPixels) {
                if (errorKey)
                    *errorKey = QStringLiteral("image.error.too_large_pixels");
                return false;
            }
            return true;
        }
        if (errorKey)
            *errorKey = QStringLiteral("image.error.invalid");
        if (errorDetail)
            *errorDetail = reader.errorString();
        return false;
    }
    const QSize size = reader.size();
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0) {
        if (errorKey)
            *errorKey = QStringLiteral("image.error.invalid");
        return false;
    }
    const qint64 pixels = static_cast<qint64>(size.width()) * size.height();
    if (pixels <= 0 || pixels > maxPixels) {
        if (errorKey)
            *errorKey = QStringLiteral("image.error.too_large_pixels");
        return false;
    }
    return true;
}

bool sanitizeSvg(const QByteArray &input, QByteArray *output,
                 QString *error, const std::atomic_bool *cancel)
{
    if (output)
        output->clear();
    if (!output) {
        if (error)
            *error = QStringLiteral("No output buffer.");
        return false;
    }
    if (input.isEmpty() || input.size() > MaxSvgBytes) {
        if (error)
            *error = QStringLiteral("SVG size is outside the allowed limit.");
        return false;
    }
    QXmlStreamReader reader(input);
    reader.setNamespaceProcessing(true);
    QXmlStreamWriter writer(output);
    writer.setAutoFormatting(false);
    const QString svgNs = QStringLiteral("http://www.w3.org/2000/svg");
    const QString xlinkNs = QStringLiteral("http://www.w3.org/1999/xlink");
    bool rootStarted = false;
    bool rootClosed = false;
    int depth = 0;
    int skipDepth = 0;
    int elements = 0;
    int totalText = 0;

    while (!reader.atEnd()) {
        if (isCancelled(cancel)) {
            if (error)
                *error = QStringLiteral("Cancelled.");
            return false;
        }
        reader.readNext();
        if (reader.hasError()) {
            if (error)
                *error = reader.errorString();
            return false;
        }
        if (reader.isDTD() || reader.isProcessingInstruction()) {
            if (error)
                *error = QStringLiteral("DTD and processing instructions are not allowed in SVG.");
            return false;
        }
        if (reader.isEntityReference()) {
            if (error)
                *error = QStringLiteral("XML entities are not allowed in SVG.");
            return false;
        }
        if (skipDepth > 0) {
            if (reader.isStartElement())
                ++skipDepth;
            else if (reader.isEndElement())
                --skipDepth;
            continue;
        }
        if (reader.isStartElement()) {
            if (isCancelled(cancel)) {
                if (error)
                    *error = QStringLiteral("Cancelled.");
                return false;
            }
            const QString name = reader.name().toString();
            const QString ns = reader.namespaceUri().toString();
            const QString lower = name.toLower();
            if (forbiddenSvgElement(lower)) {
                if (error)
                    *error = QStringLiteral("SVG contains forbidden active or external content.");
                return false;
            }
            if (ns != svgNs && !ns.isEmpty()) {
                // Editor metadata and foreign namespaces are dropped.
                skipDepth = 1;
                continue;
            }
            if (!allowedSvgElement(lower)) {
                skipDepth = 1;
                continue;
            }
            const bool isRoot = !rootStarted;
            if (isRoot) {
                if (lower != QStringLiteral("svg")) {
                    if (error)
                        *error = QStringLiteral("SVG root element is missing.");
                    return false;
                }
                rootStarted = true;
            } else if (lower == QStringLiteral("svg")) {
                if (error)
                    *error = QStringLiteral("Nested SVG roots are not allowed.");
                return false;
            }
            ++elements;
            ++depth;
            if (elements > 50000 || depth > 64) {
                if (error)
                    *error = QStringLiteral("SVG structure limit exceeded.");
                return false;
            }
            if (isRoot) {
                writer.writeStartElement(QStringLiteral("svg"));
                writer.writeDefaultNamespace(svgNs);
                writer.writeNamespace(xlinkNs, QStringLiteral("xlink"));
            } else {
                writer.writeStartElement(lower);
            }
            const QXmlStreamAttributes attrs = reader.attributes();
            if (attrs.size() > 64) {
                if (error)
                    *error = QStringLiteral("SVG attribute limit exceeded.");
                return false;
            }
            for (const QXmlStreamAttribute &attr : attrs) {
                const QString attrName = attr.name().toString();
                const QString attrNs = attr.namespaceUri().toString();
                const QString attrLower = attrName.toLower();
                QString value = attr.value().toString();
                if (attrLower == QStringLiteral("xmlns") || attrLower.startsWith(QStringLiteral("xmlns:")))
                    continue;
                if (value.size() > 4 * 1024 * 1024) {
                    if (error)
                        *error = QStringLiteral("SVG attribute is too large.");
                    return false;
                }
                if (attrLower.startsWith(QStringLiteral("on"))) {
                    if (error)
                        *error = QStringLiteral("SVG event handlers are not allowed.");
                    return false;
                }
                if (attrLower == QStringLiteral("href")) {
                    if (!validSvgIdRef(value.trimmed())) {
                        if (error)
                            *error = QStringLiteral("SVG external references are not allowed.");
                        return false;
                    }
                    if (attrNs == xlinkNs)
                        writer.writeAttribute(xlinkNs, QStringLiteral("href"), value.trimmed());
                    else
                        writer.writeAttribute(QStringLiteral("href"), value.trimmed());
                    continue;
                }
                if (!allowedSvgAttribute(attrLower))
                    continue;
                if (!safeSvgAttributeValue(attrLower, value, error))
                    return false;
                if (attrNs.isEmpty() || attrNs == svgNs)
                    writer.writeAttribute(attrName, value);
            }
            continue;
        }
        if (reader.isEndElement()) {
            if (!rootStarted)
                continue;
            if (depth <= 0) {
                if (error)
                    *error = QStringLiteral("Invalid SVG structure.");
                return false;
            }
            writer.writeEndElement();
            --depth;
            if (depth == 0)
                rootClosed = true;
            continue;
        }
        if (reader.isCharacters()) {
            if (!rootStarted || depth <= 0)
                continue;
            const QString text = reader.text().toString();
            totalText += text.size();
            if (totalText > static_cast<int>(MaxSvgBytes * 2)) {
                if (error)
                    *error = QStringLiteral("SVG text limit exceeded.");
                return false;
            }
            writer.writeCharacters(text);
        }
    }
    if (reader.hasError()) {
        if (error)
            *error = reader.errorString();
        return false;
    }
    if (!rootStarted || !rootClosed || depth != 0 || output->isEmpty()) {
        if (error)
            *error = QStringLiteral("Invalid or empty SVG.");
        return false;
    }
    return true;
}

bool validateDisplaySize(int width, int height)
{
    if (width < 1 || width > MaxDisplaySide || height < 0 || height > MaxDisplaySide)
        return false;
    return height == 0 || width >= 1;
}

bool parseTitleDisplaySize(const QString &title, int *width, int *height,
                           bool *isSizeTitle)
{
    if (width)
        *width = 0;
    if (height)
        *height = 0;
    if (isSizeTitle)
        *isSizeTitle = false;
    const QString trimmed = title.trimmed();
    if (!trimmed.startsWith(QLatin1Char('=')))
        return false;
    const QString value = trimmed.mid(1);
    const int x = value.indexOf(QLatin1Char('x'));
    const QString wPart = x >= 0 ? value.left(x) : value;
    const QString hPart = x >= 0 ? value.mid(x + 1) : QString();
    if (wPart.isEmpty() || (x >= 0 && hPart.isEmpty()))
        return false;
    for (const QChar c : wPart) {
        if (!c.isDigit())
            return false;
    }
    for (const QChar c : hPart) {
        if (!c.isDigit())
            return false;
    }
    bool okW = false, okH = true;
    const int w = wPart.toInt(&okW);
    int h = 0;
    if (x >= 0)
        h = hPart.toInt(&okH);
    if (!okW || !okH || !validateDisplaySize(w, h))
        return false;
    if (width)
        *width = w;
    if (height)
        *height = h;
    if (isSizeTitle)
        *isSizeTitle = true;
    return true;
}

QString formatTitleDisplaySize(int width, int height)
{
    if (width < 1 || width > MaxDisplaySide || height < 0 || height > MaxDisplaySide)
        return {};
    if (height > 0)
        return QStringLiteral("=%1x%2").arg(width).arg(height);
    return QStringLiteral("=%1").arg(width);
}

QSize fittedDisplaySize(const QSize &natural, int requestedWidth, int requestedHeight,
                        int maxSide)
{
    if (!natural.isValid() || natural.width() <= 0 || natural.height() <= 0)
        return {};
    double width = requestedWidth > 0 ? requestedWidth : natural.width();
    double height = requestedHeight > 0 ? requestedHeight : 0.0;
    if (requestedWidth <= 0 && requestedHeight > 0) {
        width = height * natural.width() / natural.height();
    } else if (height <= 0.0) {
        height = width * natural.height() / natural.width();
    } else if (requestedWidth > 0 && requestedHeight > 0) {
        // Explicit box size: preserve exact requested dimensions.
        height = requestedHeight;
    }
    const double longest = qMax(width, height);
    if (longest > maxSide) {
        const double scale = maxSide / longest;
        width *= scale;
        height *= scale;
    }
    return QSize(qMax(1, qRound(width)), qMax(1, qRound(height)));
}

} // namespace ImageUtils
