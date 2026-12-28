#include "encoding.h"

#include <QChar>
#include <QStringConverter>
#include <QStringDecoder>
#include <QStringEncoder>

namespace TextCodec {
namespace {

constexpr char32_t ReplacementCharacter = 0xFFFD;

const char32_t Windows1251High[128] = {
    0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021,
    0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F,
    0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x0098, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F,
    0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7,
    0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407,
    0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7,
    0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457,
    0x0410, 0x0411, 0x0412, 0x0413, 0x0414, 0x0415, 0x0416, 0x0417,
    0x0418, 0x0419, 0x041A, 0x041B, 0x041C, 0x041D, 0x041E, 0x041F,
    0x0420, 0x0421, 0x0422, 0x0423, 0x0424, 0x0425, 0x0426, 0x0427,
    0x0428, 0x0429, 0x042A, 0x042B, 0x042C, 0x042D, 0x042E, 0x042F,
    0x0430, 0x0431, 0x0432, 0x0433, 0x0434, 0x0435, 0x0436, 0x0437,
    0x0438, 0x0439, 0x043A, 0x043B, 0x043C, 0x043D, 0x043E, 0x043F,
    0x0440, 0x0441, 0x0442, 0x0443, 0x0444, 0x0445, 0x0446, 0x0447,
    0x0448, 0x0449, 0x044A, 0x044B, 0x044C, 0x044D, 0x044E, 0x044F
};

const char32_t Windows1252High[128] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
    0x00A0, 0x00A1, 0x00A2, 0x00A3, 0x00A4, 0x00A5, 0x00A6, 0x00A7,
    0x00A8, 0x00A9, 0x00AA, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x00AF,
    0x00B0, 0x00B1, 0x00B2, 0x00B3, 0x00B4, 0x00B5, 0x00B6, 0x00B7,
    0x00B8, 0x00B9, 0x00BA, 0x00BB, 0x00BC, 0x00BD, 0x00BE, 0x00BF,
    0x00C0, 0x00C1, 0x00C2, 0x00C3, 0x00C4, 0x00C5, 0x00C6, 0x00C7,
    0x00C8, 0x00C9, 0x00CA, 0x00CB, 0x00CC, 0x00CD, 0x00CE, 0x00CF,
    0x00D0, 0x00D1, 0x00D2, 0x00D3, 0x00D4, 0x00D5, 0x00D6, 0x00D7,
    0x00D8, 0x00D9, 0x00DA, 0x00DB, 0x00DC, 0x00DD, 0x00DE, 0x00DF,
    0x00E0, 0x00E1, 0x00E2, 0x00E3, 0x00E4, 0x00E5, 0x00E6, 0x00E7,
    0x00E8, 0x00E9, 0x00EA, 0x00EB, 0x00EC, 0x00ED, 0x00EE, 0x00EF,
    0x00F0, 0x00F1, 0x00F2, 0x00F3, 0x00F4, 0x00F5, 0x00F6, 0x00F7,
    0x00F8, 0x00F9, 0x00FA, 0x00FB, 0x00FC, 0x00FD, 0x00FE, 0x00FF
};

const char32_t Koi8RHigh[128] = {
    0x2500, 0x2502, 0x250C, 0x2510, 0x2514, 0x2518, 0x251C, 0x2524,
    0x252C, 0x2534, 0x253C, 0x2580, 0x2584, 0x2588, 0x258C, 0x2590,
    0x2591, 0x2592, 0x2593, 0x2320, 0x25A0, 0x2219, 0x221A, 0x2248,
    0x2264, 0x2265, 0x00A0, 0x2321, 0x00B0, 0x00B2, 0x00B7, 0x00F7,
    0x2550, 0x2551, 0x2552, 0x0451, 0x2553, 0x2554, 0x2555, 0x2556,
    0x2557, 0x2558, 0x2559, 0x255A, 0x255B, 0x255C, 0x255D, 0x255E,
    0x255F, 0x2560, 0x2561, 0x0401, 0x2562, 0x2563, 0x2564, 0x2565,
    0x2566, 0x2567, 0x2568, 0x2569, 0x256A, 0x256B, 0x256C, 0x00A9,
    0x044E, 0x0430, 0x0431, 0x0446, 0x0434, 0x0435, 0x0444, 0x0433,
    0x0445, 0x0438, 0x0439, 0x043A, 0x043B, 0x043C, 0x043D, 0x043E,
    0x043F, 0x044F, 0x0440, 0x0441, 0x0442, 0x0443, 0x0436, 0x0432,
    0x044C, 0x044B, 0x0437, 0x0448, 0x044D, 0x0449, 0x0447, 0x044A,
    0x042E, 0x0410, 0x0411, 0x0426, 0x0414, 0x0415, 0x0424, 0x0413,
    0x0425, 0x0418, 0x0419, 0x041A, 0x041B, 0x041C, 0x041D, 0x041E,
    0x041F, 0x042F, 0x0420, 0x0421, 0x0422, 0x0423, 0x0416, 0x0412,
    0x042C, 0x042B, 0x0417, 0x0428, 0x042D, 0x0429, 0x0427, 0x042A
};

const char32_t Iso8859_5High[128] = {
    0x0080, 0x0081, 0x0082, 0x0083, 0x0084, 0x0085, 0x0086, 0x0087,
    0x0088, 0x0089, 0x008A, 0x008B, 0x008C, 0x008D, 0x008E, 0x008F,
    0x0090, 0x0091, 0x0092, 0x0093, 0x0094, 0x0095, 0x0096, 0x0097,
    0x0098, 0x0099, 0x009A, 0x009B, 0x009C, 0x009D, 0x009E, 0x009F,
    0x00A0, 0x0401, 0x0402, 0x0403, 0x0404, 0x0405, 0x0406, 0x0407,
    0x0408, 0x0409, 0x040A, 0x040B, 0x040C, 0x00AD, 0x040E, 0x040F,
    0x0410, 0x0411, 0x0412, 0x0413, 0x0414, 0x0415, 0x0416, 0x0417,
    0x0418, 0x0419, 0x041A, 0x041B, 0x041C, 0x041D, 0x041E, 0x041F,
    0x0420, 0x0421, 0x0422, 0x0423, 0x0424, 0x0425, 0x0426, 0x0427,
    0x0428, 0x0429, 0x042A, 0x042B, 0x042C, 0x042D, 0x042E, 0x042F,
    0x0430, 0x0431, 0x0432, 0x0433, 0x0434, 0x0435, 0x0436, 0x0437,
    0x0438, 0x0439, 0x043A, 0x043B, 0x043C, 0x043D, 0x043E, 0x043F,
    0x0440, 0x0441, 0x0442, 0x0443, 0x0444, 0x0445, 0x0446, 0x0447,
    0x0448, 0x0449, 0x044A, 0x044B, 0x044C, 0x044D, 0x044E, 0x044F,
    0x2116, 0x0451, 0x0452, 0x0453, 0x0454, 0x0455, 0x0456, 0x0457,
    0x0458, 0x0459, 0x045A, 0x045B, 0x045C, 0x00A7, 0x045E, 0x045F
};

bool isSingleByte(Encoding encoding)
{
    return encoding == Encoding::Windows1251 || encoding == Encoding::Windows1252
           || encoding == Encoding::Koi8R || encoding == Encoding::Iso8859_1
           || encoding == Encoding::Iso8859_5;
}

const char32_t *highTable(Encoding encoding)
{
    switch (encoding) {
    case Encoding::Windows1251: return Windows1251High;
    case Encoding::Windows1252: return Windows1252High;
    case Encoding::Koi8R: return Koi8RHigh;
    case Encoding::Iso8859_5: return Iso8859_5High;
    default: return nullptr;
    }
}

char32_t singleByteToUnicode(Encoding encoding, unsigned char byte)
{
    if (byte < 0x80)
        return byte;
    if (encoding == Encoding::Iso8859_1)
        return byte;
    const char32_t *table = highTable(encoding);
    return table[byte - 0x80];
}

bool unicodeToSingleByte(Encoding encoding, char32_t codepoint, unsigned char *out)
{
    if (codepoint < 0x80) {
        *out = static_cast<unsigned char>(codepoint);
        return true;
    }
    if (encoding == Encoding::Iso8859_1) {
        if (codepoint <= 0xFF) {
            *out = static_cast<unsigned char>(codepoint);
            return true;
        }
        return false;
    }
    if (codepoint == ReplacementCharacter)
        return false;
    const char32_t *table = highTable(encoding);
    for (int i = 0; i < 128; ++i) {
        if (table[i] == codepoint) {
            *out = static_cast<unsigned char>(0x80 + i);
            return true;
        }
    }
    return false;
}

void appendCodePoint(QString *out, char32_t codepoint)
{
    if (codepoint <= 0xFFFF) {
        out->append(QChar(static_cast<ushort>(codepoint)));
    } else {
        const char32_t adjusted = codepoint - 0x10000;
        out->append(QChar(static_cast<ushort>(0xD800 + (adjusted >> 10))));
        out->append(QChar(static_cast<ushort>(0xDC00 + (adjusted & 0x3FF))));
    }
}

DecodeResult failure(Encoding encoding, const QString &error)
{
    DecodeResult result;
    result.encoding = encoding;
    result.error = error;
    return result;
}

DecodeResult decodeUtf8(const QByteArray &bytes, bool stripBom)
{
    DecodeResult result;
    result.encoding = Encoding::Utf8;
    QByteArrayView view(bytes);
    if (stripBom)
        view = view.sliced(3);
    else if (view.size() >= 3 && static_cast<unsigned char>(view[0]) == 0xEF
             && static_cast<unsigned char>(view[1]) == 0xBB
             && static_cast<unsigned char>(view[2]) == 0xBF) {
        view = view.sliced(3);
        result.bom = true;
    }

    QStringDecoder decoder(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
    const QString text = decoder.decode(view);
    if (decoder.hasError())
        return failure(Encoding::Utf8, QStringLiteral("Invalid UTF-8 byte sequence."));
    result.ok = true;
    result.text = text;
    return result;
}

DecodeResult decodeUtf16(const QByteArray &bytes, bool littleEndian, bool stripBom)
{
    const Encoding encoding = littleEndian ? Encoding::Utf16LE : Encoding::Utf16BE;
    DecodeResult result;
    result.encoding = encoding;
    QByteArrayView view(bytes);

    const unsigned char b0 = view.size() > 0 ? static_cast<unsigned char>(view[0]) : 0;
    const unsigned char b1 = view.size() > 1 ? static_cast<unsigned char>(view[1]) : 0;
    const bool hasBom = littleEndian ? (b0 == 0xFF && b1 == 0xFE) : (b0 == 0xFE && b1 == 0xFF);
    if (hasBom) {
        result.bom = true;
        view = view.sliced(2);
    } else if (stripBom) {
        return failure(encoding, QStringLiteral("UTF-16 byte-order mark is missing."));
    }

    if (view.size() % 2 != 0)
        return failure(encoding, QStringLiteral("UTF-16 data has odd byte length."));

    QString text;
    text.reserve(view.size() / 2);
    const auto unitAt = [&view, littleEndian](qsizetype index) -> ushort {
        const unsigned char a = static_cast<unsigned char>(view[index]);
        const unsigned char b = static_cast<unsigned char>(view[index + 1]);
        return littleEndian ? static_cast<ushort>(a | (b << 8)) : static_cast<ushort>((a << 8) | b);
    };

    for (qsizetype i = 0; i < view.size(); i += 2) {
        const ushort unit = unitAt(i);
        if (unit >= 0xD800 && unit <= 0xDBFF) {
            if (i + 2 >= view.size())
                return failure(encoding, QStringLiteral("UTF-16 has an unpaired high surrogate."));
            const ushort low = unitAt(i + 2);
            if (low < 0xDC00 || low > 0xDFFF)
                return failure(encoding, QStringLiteral("UTF-16 has an invalid surrogate pair."));
            text.append(QChar(unit));
            text.append(QChar(low));
            i += 2;
        } else if (unit >= 0xDC00 && unit <= 0xDFFF) {
            return failure(encoding, QStringLiteral("UTF-16 has an unpaired low surrogate."));
        } else {
            text.append(QChar(unit));
        }
    }

    result.ok = true;
    result.text = text;
    return result;
}

DecodeResult decodeUtf32(const QByteArray &bytes, bool littleEndian)
{
    const Encoding encoding = littleEndian ? Encoding::Utf32LE : Encoding::Utf32BE;
    DecodeResult result;
    result.encoding = encoding;
    QByteArrayView view(bytes);

    const auto byteAt = [&view](qsizetype i) -> unsigned char {
        return i < view.size() ? static_cast<unsigned char>(view[i]) : 0;
    };
    const bool leBom = byteAt(0) == 0xFF && byteAt(1) == 0xFE && byteAt(2) == 0 && byteAt(3) == 0;
    const bool beBom = byteAt(0) == 0 && byteAt(1) == 0 && byteAt(2) == 0xFE && byteAt(3) == 0xFF;
    if (littleEndian ? leBom : beBom) {
        result.bom = true;
        view = view.sliced(4);
    }

    if (view.size() % 4 != 0)
        return failure(encoding, QStringLiteral("UTF-32 data length is not a multiple of four."));

    QString text;
    text.reserve(view.size() / 2);
    for (qsizetype i = 0; i < view.size(); i += 4) {
        const char32_t b0 = static_cast<unsigned char>(view[i]);
        const char32_t b1 = static_cast<unsigned char>(view[i + 1]);
        const char32_t b2 = static_cast<unsigned char>(view[i + 2]);
        const char32_t b3 = static_cast<unsigned char>(view[i + 3]);
        const char32_t codepoint = littleEndian
                                       ? (b0 | (b1 << 8) | (b2 << 16) | (b3 << 24))
                                       : ((b0 << 24) | (b1 << 16) | (b2 << 8) | b3);
        if (codepoint > 0x10FFFF || (codepoint >= 0xD800 && codepoint <= 0xDFFF))
            return failure(encoding, QStringLiteral("UTF-32 contains an invalid code point."));
        appendCodePoint(&text, codepoint);
    }

    result.ok = true;
    result.text = text;
    return result;
}

DecodeResult decodeSingleByte(const QByteArray &bytes, Encoding encoding)
{
    DecodeResult result;
    result.encoding = encoding;
    QString text;
    text.reserve(bytes.size());
    for (char raw : bytes) {
        const char32_t codepoint = singleByteToUnicode(encoding, static_cast<unsigned char>(raw));
        appendCodePoint(&text, codepoint);
    }
    result.ok = true;
    result.text = text;
    return result;
}

bool hasUtf8Bom(const QByteArray &bytes)
{
    return bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF
           && static_cast<unsigned char>(bytes[1]) == 0xBB
           && static_cast<unsigned char>(bytes[2]) == 0xBF;
}

bool hasUtf32LeBom(const QByteArray &bytes)
{
    return bytes.size() >= 4 && static_cast<unsigned char>(bytes[0]) == 0xFF
           && static_cast<unsigned char>(bytes[1]) == 0xFE
           && static_cast<unsigned char>(bytes[2]) == 0x00
           && static_cast<unsigned char>(bytes[3]) == 0x00;
}

bool hasUtf32BeBom(const QByteArray &bytes)
{
    return bytes.size() >= 4 && static_cast<unsigned char>(bytes[0]) == 0x00
           && static_cast<unsigned char>(bytes[1]) == 0x00
           && static_cast<unsigned char>(bytes[2]) == 0xFE
           && static_cast<unsigned char>(bytes[3]) == 0xFF;
}

bool hasUtf16LeBom(const QByteArray &bytes)
{
    return bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFF
           && static_cast<unsigned char>(bytes[1]) == 0xFE;
}

bool hasUtf16BeBom(const QByteArray &bytes)
{
    return bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFE
           && static_cast<unsigned char>(bytes[1]) == 0xFF;
}

bool containsNull(const QString &text)
{
    return text.contains(QChar(0));
}

bool looksLikeBinary(const QByteArray &bytes)
{
    if (bytes.isEmpty())
        return false;
    qsizetype suspicious = 0;
    for (char raw : bytes) {
        const unsigned char byte = static_cast<unsigned char>(raw);
        if (byte == 0)
            return true;
        if (byte < 0x09 || (byte > 0x0D && byte < 0x20 && byte != 0x1B))
            ++suspicious;
    }
    return suspicious > qMax<qsizetype>(1, bytes.size() / 100);
}

// BOM-less UTF-16 heuristic: ASCII-heavy text has zero bytes on one side of
// every code unit.
Encoding detectBomlessUtf16(const QByteArray &bytes)
{
    if (bytes.size() < 4 || bytes.size() % 2 != 0)
        return Encoding::Utf8;

    const qsizetype units = bytes.size() / 2;
    qsizetype evenZero = 0;
    qsizetype oddZero = 0;
    for (qsizetype i = 0; i < bytes.size(); i += 2) {
        if (bytes[i] == 0)
            ++evenZero;
        if (bytes[i + 1] == 0)
            ++oddZero;
    }
    const qsizetype threshold = qMax<qsizetype>(2, units / 3);
    if (oddZero >= threshold && evenZero * 10 <= units)
        return Encoding::Utf16LE;
    if (evenZero >= threshold && oddZero * 10 <= units)
        return Encoding::Utf16BE;
    return Encoding::Utf8;
}

Encoding guessLegacy(const QByteArray &bytes)
{
    qsizetype high = 0;
    qsizetype cyrillicRange = 0;
    for (char raw : bytes) {
        const unsigned char byte = static_cast<unsigned char>(raw);
        if (byte >= 0x80) {
            ++high;
            if (byte >= 0xC0)
                ++cyrillicRange;
        }
    }
    if (high > 0 && cyrillicRange * 2 >= high)
        return Encoding::Windows1251;
    return Encoding::Windows1252;
}

bool validateUtf16Units(QStringView text)
{
    for (qsizetype i = 0; i < text.size(); ++i) {
        const ushort unit = text[i].unicode();
        if (unit >= 0xD800 && unit <= 0xDBFF) {
            if (i + 1 >= text.size())
                return false;
            const ushort low = text[++i].unicode();
            if (low < 0xDC00 || low > 0xDFFF)
                return false;
        } else if (unit >= 0xDC00 && unit <= 0xDFFF) {
            return false;
        }
    }
    return true;
}

} // namespace

QString name(Encoding encoding)
{
    switch (encoding) {
    case Encoding::Utf8: return QStringLiteral("utf-8");
    case Encoding::Utf16LE: return QStringLiteral("utf-16le");
    case Encoding::Utf16BE: return QStringLiteral("utf-16be");
    case Encoding::Utf32LE: return QStringLiteral("utf-32le");
    case Encoding::Utf32BE: return QStringLiteral("utf-32be");
    case Encoding::Windows1251: return QStringLiteral("windows-1251");
    case Encoding::Windows1252: return QStringLiteral("windows-1252");
    case Encoding::Koi8R: return QStringLiteral("koi8-r");
    case Encoding::Iso8859_1: return QStringLiteral("iso-8859-1");
    case Encoding::Iso8859_5: return QStringLiteral("iso-8859-5");
    }
    return QStringLiteral("utf-8");
}

QString label(Encoding encoding)
{
    switch (encoding) {
    case Encoding::Utf8: return QStringLiteral("UTF-8");
    case Encoding::Utf16LE: return QStringLiteral("UTF-16 LE");
    case Encoding::Utf16BE: return QStringLiteral("UTF-16 BE");
    case Encoding::Utf32LE: return QStringLiteral("UTF-32 LE");
    case Encoding::Utf32BE: return QStringLiteral("UTF-32 BE");
    case Encoding::Windows1251: return QStringLiteral("Windows-1251");
    case Encoding::Windows1252: return QStringLiteral("Windows-1252");
    case Encoding::Koi8R: return QStringLiteral("KOI8-R");
    case Encoding::Iso8859_1: return QStringLiteral("ISO-8859-1");
    case Encoding::Iso8859_5: return QStringLiteral("ISO-8859-5");
    }
    return QStringLiteral("UTF-8");
}

bool fromName(const QString &name, Encoding *out)
{
    for (int i = 0; i <= static_cast<int>(Encoding::Iso8859_5); ++i) {
        const auto encoding = static_cast<Encoding>(i);
        if (TextCodec::name(encoding) == name) {
            if (out)
                *out = encoding;
            return true;
        }
    }
    return false;
}

QVector<Encoding> manualChoices()
{
    return {
        Encoding::Windows1251, Encoding::Windows1252, Encoding::Koi8R,
        Encoding::Iso8859_1, Encoding::Iso8859_5, Encoding::Utf16LE,
        Encoding::Utf16BE, Encoding::Utf32LE, Encoding::Utf32BE, Encoding::Utf8
    };
}

DecodeResult decode(const QByteArray &bytes, Encoding encoding)
{
    DecodeResult result;
    switch (encoding) {
    case Encoding::Utf8:
        result = decodeUtf8(bytes, false);
        break;
    case Encoding::Utf16LE:
        result = decodeUtf16(bytes, true, false);
        break;
    case Encoding::Utf16BE:
        result = decodeUtf16(bytes, false, false);
        break;
    case Encoding::Utf32LE:
        result = decodeUtf32(bytes, true);
        break;
    case Encoding::Utf32BE:
        result = decodeUtf32(bytes, false);
        break;
    case Encoding::Windows1251:
    case Encoding::Windows1252:
    case Encoding::Koi8R:
    case Encoding::Iso8859_1:
    case Encoding::Iso8859_5:
        result = decodeSingleByte(bytes, encoding);
        break;
    default:
        return failure(Encoding::Utf8, QStringLiteral("Unknown encoding."));
    }
    if (result.ok && containsNull(result.text)) {
        result.ok = false;
        result.binary = true;
        result.error = QStringLiteral("File contains NUL bytes and looks binary.");
    }
    return result;
}

DecodeResult detect(const QByteArray &bytes)
{
    if (bytes.isEmpty()) {
        DecodeResult result;
        result.ok = true;
        result.encoding = Encoding::Utf8;
        return result;
    }

    if (hasUtf32LeBom(bytes))
        return decode(bytes, Encoding::Utf32LE);
    if (hasUtf32BeBom(bytes))
        return decode(bytes, Encoding::Utf32BE);
    if (hasUtf16LeBom(bytes))
        return decode(bytes, Encoding::Utf16LE);
    if (hasUtf16BeBom(bytes))
        return decode(bytes, Encoding::Utf16BE);
    if (hasUtf8Bom(bytes))
        return decode(bytes, Encoding::Utf8);

    // BOM-less UTF-16 is tried before UTF-8: ASCII-heavy UTF-16 bytes contain
    // NULs but are still valid UTF-8 byte sequences.
    const Encoding utf16Guess = detectBomlessUtf16(bytes);
    if (utf16Guess != Encoding::Utf8) {
        DecodeResult utf16 = decode(bytes, utf16Guess);
        if (utf16.ok && !containsNull(utf16.text))
            return utf16;
    }

    DecodeResult utf8 = decode(bytes, Encoding::Utf8);
    if (utf8.ok) {
        if (containsNull(utf8.text)) {
            DecodeResult result;
            result.encoding = Encoding::Utf8;
            result.binary = true;
            result.error = QStringLiteral("File contains NUL bytes and looks binary.");
            return result;
        }
        return utf8;
    }

    if (looksLikeBinary(bytes)) {
        DecodeResult result;
        result.encoding = Encoding::Utf8;
        result.binary = true;
        result.error = QStringLiteral("File looks binary.");
        return result;
    }

    DecodeResult result;
    result.ambiguous = true;
    result.suggested = guessLegacy(bytes);
    result.encoding = result.suggested;
    result.error = QStringLiteral("Encoding choice required.");
    return result;
}

QByteArray encode(QStringView text, Encoding encoding, bool withBom, bool *ok, QString *error)
{
    const auto succeed = [ok, error](const QByteArray &bytes) {
        if (ok)
            *ok = true;
        if (error)
            error->clear();
        return bytes;
    };
    const auto fail = [ok, error](const QString &message) {
        if (ok)
            *ok = false;
        if (error)
            *error = message;
        return QByteArray();
    };

    if (isSingleByte(encoding)) {
        QByteArray out;
        out.reserve(text.size());
        for (qsizetype i = 0; i < text.size(); ++i) {
            const ushort unit = text[i].unicode();
            if (unit >= 0xD800 && unit <= 0xDFFF) {
                return fail(QStringLiteral("Surrogate code point cannot be encoded in %1.").arg(label(encoding)));
            }
            unsigned char byte = 0;
            if (!unicodeToSingleByte(encoding, unit, &byte)) {
                const QString hex = QString::number(unit, 16).toUpper().rightJustified(4, QLatin1Char('0'));
                return fail(QStringLiteral("Character U+%1 cannot be encoded in %2.")
                                .arg(hex, label(encoding)));
            }
            out.append(static_cast<char>(byte));
        }
        return succeed(out);
    }

    switch (encoding) {
    case Encoding::Utf8: {
        QStringEncoder encoder(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
        QByteArray out = encoder.encode(text);
        if (encoder.hasError())
            return fail(QStringLiteral("UTF-8 encoding failed."));
        if (withBom)
            out.prepend(QByteArray::fromHex("EFBBBF"));
        return succeed(out);
    }
    case Encoding::Utf16LE:
    case Encoding::Utf16BE: {
        if (!validateUtf16Units(text))
            return fail(QStringLiteral("Text contains an invalid UTF-16 surrogate pair."));
        const bool little = encoding == Encoding::Utf16LE;
        QByteArray out;
        out.reserve(text.size() * 2 + (withBom ? 2 : 0));
        if (withBom)
            out.append(little ? QByteArray::fromHex("FFFE") : QByteArray::fromHex("FEFF"));
        for (qsizetype i = 0; i < text.size(); ++i) {
            const ushort unit = text[i].unicode();
            const char low = static_cast<char>(unit & 0xFF);
            const char high = static_cast<char>((unit >> 8) & 0xFF);
            if (little) {
                out.append(low);
                out.append(high);
            } else {
                out.append(high);
                out.append(low);
            }
        }
        return succeed(out);
    }
    case Encoding::Utf32LE:
    case Encoding::Utf32BE: {
        if (!validateUtf16Units(text))
            return fail(QStringLiteral("Text contains an invalid UTF-16 surrogate pair."));
        const bool little = encoding == Encoding::Utf32LE;
        QByteArray out;
        out.reserve(text.size() * 4 + (withBom ? 4 : 0));
        if (withBom)
            out.append(little ? QByteArray::fromHex("FFFE0000") : QByteArray::fromHex("0000FEFF"));
        const auto writeCodePoint = [&out, little](char32_t cp) {
            const char bytes[4] = {
                static_cast<char>(cp & 0xFF),
                static_cast<char>((cp >> 8) & 0xFF),
                static_cast<char>((cp >> 16) & 0xFF),
                static_cast<char>((cp >> 24) & 0xFF)
            };
            if (little) {
                out.append(bytes, 4);
            } else {
                out.append(bytes[3]);
                out.append(bytes[2]);
                out.append(bytes[1]);
                out.append(bytes[0]);
            }
        };
        for (qsizetype i = 0; i < text.size(); ++i) {
            const ushort unit = text[i].unicode();
            if (unit >= 0xD800 && unit <= 0xDBFF) {
                const ushort low = text[++i].unicode();
                const char32_t cp = 0x10000
                                    + ((static_cast<char32_t>(unit) - 0xD800) << 10)
                                    + (static_cast<char32_t>(low) - 0xDC00);
                writeCodePoint(cp);
            } else {
                writeCodePoint(unit);
            }
        }
        return succeed(out);
    }
    default:
        return fail(QStringLiteral("Unsupported encoding."));
    }
}

} // namespace TextCodec
