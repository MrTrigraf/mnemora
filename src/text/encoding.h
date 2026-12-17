#pragma once

#include <QByteArray>
#include <QString>
#include <QStringView>
#include <QVector>

namespace TextCodec {

enum class Encoding {
    Utf8,
    Utf16LE,
    Utf16BE,
    Utf32LE,
    Utf32BE,
    Windows1251,
    Windows1252,
    Koi8R,
    Iso8859_1,
    Iso8859_5
};

struct DecodeResult {
    bool ok = false;
    bool ambiguous = false;
    bool binary = false;
    bool bom = false;
    Encoding encoding = Encoding::Utf8;
    Encoding suggested = Encoding::Utf8;
    QString text;
    QString error;
};

QString name(Encoding encoding);
QString label(Encoding encoding);
bool fromName(const QString &name, Encoding *out);
QVector<Encoding> manualChoices();

// Auto detection: BOM, strict UTF-8, BOM-less UTF-16/32 heuristic. Legacy
// single-byte encodings are never applied silently: the result is ambiguous
// and carries a suggested encoding for an explicit choice.
DecodeResult detect(const QByteArray &bytes);

// Explicit decoding. A matching BOM is stripped and reported; for UTF-8 a BOM
// is preserved as metadata, for UTF-16/32 it selects byte order only.
DecodeResult decode(const QByteArray &bytes, Encoding encoding);

QByteArray encode(QStringView text, Encoding encoding, bool withBom,
                  bool *ok = nullptr, QString *error = nullptr);

} // namespace TextCodec
