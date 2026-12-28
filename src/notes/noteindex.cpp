#include "noteindex.h"
#include "encoding.h"
#include "fileio.h"
#include "vaultutils.h"
#include "../images/imageutils.h"

#include <QCollator>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QMetaObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QThreadPool>
#include <QUrl>
#include <algorithm>
#include <functional>
#include <memory>
#include <sys/stat.h>

struct NoteSearchCacheEntry {
    qint64 mtimeNs = -1;
    qint64 size = -1;
    QStringList lines;
};

struct NoteSearchCache {
    QMutex mutex;
    QHash<QString, NoteSearchCacheEntry> entries;
};

namespace {

const QStringList &supportedIconNames()
{
    static const QStringList names{
        QStringLiteral("file"), QStringLiteral("folder"), QStringLiteral("star"),
        QStringLiteral("book"), QStringLiteral("code"), QStringLiteral("tag"),
        QStringLiteral("check"), QStringLiteral("flag"), QStringLiteral("heart"),
        QStringLiteral("bookmark"), QStringLiteral("bulb"), QStringLiteral("rocket"),
        QStringLiteral("warning"), QStringLiteral("link"), QStringLiteral("list"),
        QStringLiteral("search")
    };
    return names;
}

bool isSupportedIcon(const QString &name)
{
    return !name.isEmpty() && supportedIconNames().contains(name);
}

QString stripMdSuffix(QString name)
{
    if (name.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive))
        name.chop(3);
    return name;
}

QString baseNameOfRel(const QString &rel)
{
    const int slash = rel.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? rel : rel.mid(slash + 1);
}

QString parentOfRel(const QString &rel)
{
    const int slash = rel.lastIndexOf(QLatin1Char('/'));
    return slash < 0 ? QString() : rel.left(slash);
}

QString noteTitleFromRel(const QString &rel)
{
    return stripMdSuffix(baseNameOfRel(rel));
}

bool relIsMarkdown(const QString &rel)
{
    return rel.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive);
}

QString cleanTarget(const QString &target)
{
    QString text = target.trimmed();
    if (text.contains(QLatin1Char('|')))
        text = text.left(text.indexOf(QLatin1Char('|')));
    if (text.contains(QLatin1Char('#')))
        text = text.left(text.indexOf(QLatin1Char('#')));
    text = text.trimmed();
    text.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (text.startsWith(QStringLiteral("./")))
        text = text.mid(2);
    while (text.startsWith(QLatin1Char('/')))
        text.remove(0, 1);
    return text;
}

QString maskDataUris(const QString &text)
{
    if (!text.contains(QStringLiteral("data:"), Qt::CaseInsensitive))
        return text;
    QString out = text;
    int pos = 0;
    while (pos < out.size()) {
        const int dataAt = out.indexOf(QStringLiteral("data:"), pos, Qt::CaseInsensitive);
        if (dataAt < 0)
            break;
        const int comma = out.indexOf(QLatin1Char(','), dataAt);
        if (comma < 0)
            break;
        if (!out.mid(dataAt, comma - dataAt).contains(QStringLiteral(";base64"),
                                                      Qt::CaseInsensitive)) {
            pos = comma + 1;
            continue;
        }
        int end = comma + 1;
        while (end < out.size()) {
            const QChar c = out.at(end);
            if (!(c.isLetterOrNumber() || c == QLatin1Char('+') || c == QLatin1Char('/')
                  || c == QLatin1Char('='))) {
                break;
            }
            out[end] = QChar(0xFFFC);
            ++end;
        }
        pos = end > comma + 1 ? end : comma + 1;
    }
    return out;
}

QString displayWithoutDataUris(const QString &text)
{
    QString out = maskDataUris(text);
    out.replace(QChar(0xFFFC), QLatin1Char(' '));
    out = out.simplified();
    if (out.size() > 240)
        out = out.left(239) + QStringLiteral("\u2026");
    return out;
}

QString maskUrls(const QString &text)
{
    static const QRegularExpression urlRe(QStringLiteral("[A-Za-z][A-Za-z0-9+.-]*://\\S+"));
    QString out = maskDataUris(text);
    QVector<QPair<int, int>> spans;
    auto it = urlRe.globalMatch(out);
    while (it.hasNext()) {
        const auto match = it.next();
        spans.append({match.capturedStart(0), match.capturedLength(0)});
    }
    for (int i = spans.size() - 1; i >= 0; --i)
        out.replace(spans.at(i).first, spans.at(i).second,
                    QString(spans.at(i).second, QLatin1Char(' ')));
    return out;
}

QString maskInlineCode(const QString &line)
{
    QString out = line;
    int i = 0;
    while (i < out.size()) {
        if (out.at(i) != QLatin1Char('`')) {
            ++i;
            continue;
        }
        int fenceEnd = i;
        while (fenceEnd < out.size() && out.at(fenceEnd) == QLatin1Char('`'))
            ++fenceEnd;
        const int fenceLen = fenceEnd - i;
        int close = -1;
        int j = fenceEnd;
        while (j < out.size()) {
            if (out.at(j) == QLatin1Char('`')) {
                int k = j;
                while (k < out.size() && out.at(k) == QLatin1Char('`'))
                    ++k;
                if (k - j == fenceLen) {
                    close = j;
                    break;
                }
                j = k;
            } else {
                ++j;
            }
        }
        if (close < 0) {
            i = fenceEnd;
            continue;
        }
        for (int k = i; k < close + fenceLen; ++k)
            out[k] = QLatin1Char(' ');
        i = close + fenceLen;
    }
    return out;
}

struct LineSlice {
    int start = 0;
    int contentLength = 0;
    int eolLength = 0;
    QString content;
};

QVector<LineSlice> splitLinesKeepEnds(const QString &text)
{
    QVector<LineSlice> lines;
    int start = 0;
    const int n = text.size();
    int i = 0;
    while (i < n) {
        if (text.at(i) == QLatin1Char('\n') || text.at(i) == QLatin1Char('\r')) {
            int eol = 1;
            if (text.at(i) == QLatin1Char('\r') && i + 1 < n && text.at(i + 1) == QLatin1Char('\n'))
                eol = 2;
            LineSlice slice;
            slice.start = start;
            slice.contentLength = i - start;
            slice.eolLength = eol;
            slice.content = text.mid(start, slice.contentLength);
            lines.append(slice);
            i += eol;
            start = i;
        } else {
            ++i;
        }
    }
    if (start < n || lines.isEmpty()) {
        LineSlice slice;
        slice.start = start;
        slice.contentLength = n - start;
        slice.eolLength = 0;
        slice.content = text.mid(start);
        lines.append(slice);
    }
    return lines;
}

class FenceTracker {
public:
    bool feed(const QString &line)
    {
        const QString trimmed = line.trimmed();
        const QChar c = trimmed.isEmpty() ? QChar() : trimmed.at(0);
        int len = 0;
        while (len < trimmed.size() && trimmed.at(len) == c)
            ++len;
        if (!m_active) {
            if ((c == QLatin1Char('`') || c == QLatin1Char('~')) && len >= 3) {
                m_active = true;
                m_char = c;
                m_len = len;
                return true;
            }
            return false;
        }
        if (c == m_char && len >= m_len && trimmed.mid(len).trimmed().isEmpty()) {
            m_active = false;
            m_char = QChar();
            m_len = 0;
        }
        return true;
    }

private:
    bool m_active = false;
    QChar m_char;
    int m_len = 0;
};

struct WikiInner {
    QString base;
    QString heading;
    QString alias;
    bool hasAlias = false;
};

WikiInner parseWikiInner(const QString &inner)
{
    WikiInner result;
    QString left = inner;
    const int pipe = inner.indexOf(QLatin1Char('|'));
    if (pipe >= 0) {
        left = inner.left(pipe);
        result.alias = inner.mid(pipe + 1);
        result.hasAlias = true;
    }
    const int hash = left.indexOf(QLatin1Char('#'));
    if (hash >= 0) {
        result.base = left.left(hash).trimmed();
        result.heading = left.mid(hash + 1).trimmed();
    } else {
        result.base = left.trimmed();
    }
    return result;
}

QString joinWikiInner(const WikiInner &inner)
{
    QString out = inner.base;
    if (!inner.heading.isEmpty())
        out += QLatin1Char('#') + inner.heading;
    if (inner.hasAlias)
        out += QLatin1Char('|') + inner.alias;
    return out;
}

QStringList scanWikiInnerParts(const QString &line, QString *maskedOut = nullptr)
{
    QStringList inners;
    QString masked = maskInlineCode(line);
    static const QRegularExpression re(QStringLiteral("!?\\[\\[([^\\[\\]\\n]+)\\]\\]"));
    auto it = re.globalMatch(masked);
    while (it.hasNext()) {
        const auto match = it.next();
        inners.append(match.captured(1));
    }
    if (maskedOut)
        *maskedOut = masked;
    return inners;
}

struct ReadText {
    bool ok = false;
    QString text;
    TextCodec::Encoding encoding = TextCodec::Encoding::Utf8;
    bool bom = false;
    FileIO::FileIdentity identity;
    QString error;
};

ReadText readTextFile(const QString &absPath, const QString &vaultRoot = QString())
{
    ReadText result;
    const FileIO::ReadResult read = FileIO::readFile(absPath, FileIO::MaxFileBytes, vaultRoot);
    if (read.status != FileIO::ReadStatus::Ok) {
        result.error = read.error;
        return result;
    }
    TextCodec::DecodeResult decoded = TextCodec::detect(read.bytes);
    if (decoded.ambiguous && !decoded.binary) {
        const TextCodec::DecodeResult forced = TextCodec::decode(read.bytes, decoded.suggested);
        if (forced.ok)
            decoded = forced;
    }
    if (!decoded.ok || decoded.binary) {
        const TextCodec::DecodeResult utf8 = TextCodec::decode(read.bytes, TextCodec::Encoding::Utf8);
        if (utf8.ok && !utf8.binary)
            decoded = utf8;
        else {
            result.error = QStringLiteral("Cannot decode text file.");
            return result;
        }
    }
    result.ok = true;
    result.text = decoded.text;
    result.encoding = decoded.encoding;
    result.bom = decoded.bom;
    result.identity = read.identity;
    return result;
}

bool writeTextFile(const QString &absPath, const ReadText &read, const QString &text,
                   QString *error, FileIO::SaveOptions options = {},
                   const QString &vaultRoot = QString())
{
    bool ok = false;
    QString encodeError;
    const QByteArray bytes = TextCodec::encode(text, read.encoding, read.bom, &ok, &encodeError);
    if (!ok) {
        if (error)
            *error = encodeError;
        return false;
    }
    if (!vaultRoot.isEmpty())
        options.vaultRoot = vaultRoot;
    const FileIO::SaveResult saved = FileIO::saveFile(absPath, read.identity, bytes, options);
    if (saved.status != FileIO::SaveStatus::Ok) {
        if (error)
            *error = saved.error;
        return false;
    }
    return true;
}

int frontmatterEndLine(const QVector<LineSlice> &lines)
{
    if (lines.isEmpty() || lines.first().content.trimmed() != QStringLiteral("---"))
        return 0;
    for (int i = 1; i < lines.size(); ++i) {
        if (lines.at(i).content.trimmed() == QStringLiteral("---"))
            return i + 1;
    }
    return 0;
}

QString formatTemplateDate(const QString &format, const QDateTime &now)
{
    QString out;
    int i = 0;
    static const QStringList tokens{
        QStringLiteral("YYYY"), QStringLiteral("YY"), QStringLiteral("MM"),
        QStringLiteral("DD"), QStringLiteral("HH"), QStringLiteral("mm"),
        QStringLiteral("ss")
    };
    while (i < format.size()) {
        bool matched = false;
        for (const QString &token : tokens) {
            if (!format.mid(i).startsWith(token))
                continue;
            if (token == QStringLiteral("YYYY"))
                out += QStringLiteral("%1").arg(now.date().year(), 4, 10, QLatin1Char('0'));
            else if (token == QStringLiteral("YY"))
                out += QStringLiteral("%1").arg(now.date().year() % 100, 2, 10, QLatin1Char('0'));
            else if (token == QStringLiteral("MM"))
                out += QStringLiteral("%1").arg(now.date().month(), 2, 10, QLatin1Char('0'));
            else if (token == QStringLiteral("DD"))
                out += QStringLiteral("%1").arg(now.date().day(), 2, 10, QLatin1Char('0'));
            else if (token == QStringLiteral("HH"))
                out += QStringLiteral("%1").arg(now.time().hour(), 2, 10, QLatin1Char('0'));
            else if (token == QStringLiteral("mm"))
                out += QStringLiteral("%1").arg(now.time().minute(), 2, 10, QLatin1Char('0'));
            else if (token == QStringLiteral("ss"))
                out += QStringLiteral("%1").arg(now.time().second(), 2, 10, QLatin1Char('0'));
            i += token.size();
            matched = true;
            break;
        }
        if (!matched) {
            out += format.at(i);
            ++i;
        }
    }
    return out;
}

QString applyTemplatePlaceholders(const QString &text, const QString &title)
{
    const QDateTime now = QDateTime::currentDateTime();
    static const QRegularExpression re(QStringLiteral("\\{\\{\\s*([^{}]+?)\\s*\\}\\}"));
    QString out;
    int last = 0;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const auto match = it.next();
        out += text.mid(last, match.capturedStart(0) - last);
        const QString inner = match.captured(1).trimmed();
        if (inner == QStringLiteral("title")) {
            out += title;
        } else if (inner == QStringLiteral("date")) {
            out += formatTemplateDate(QStringLiteral("YYYY-MM-DD"), now);
        } else if (inner == QStringLiteral("time")) {
            out += formatTemplateDate(QStringLiteral("HH:mm"), now);
        } else if (inner.startsWith(QStringLiteral("date:"))) {
            out += formatTemplateDate(inner.mid(5), now);
        } else if (inner.startsWith(QStringLiteral("time:"))) {
            out += formatTemplateDate(inner.mid(5), now);
        } else {
            out += match.captured(0);
        }
        last = match.capturedEnd(0);
    }
    out += text.mid(last);
    return out;
}

QString eolOfText(const QString &text)
{
    const int lf = text.indexOf(QLatin1Char('\n'));
    if (lf > 0 && text.at(lf - 1) == QLatin1Char('\r'))
        return QStringLiteral("\r\n");
    if (lf >= 0)
        return QStringLiteral("\n");
    const int cr = text.indexOf(QLatin1Char('\r'));
    if (cr >= 0)
        return QStringLiteral("\r");
    return QStringLiteral("\n");
}

bool rewriteFrontmatterIcon(QString *text, const QString &iconName, QString *error)
{
    const QString original = *text;
    const QVector<LineSlice> lines = splitLinesKeepEnds(original);
    QStringList contents;
    QStringList eols;
    contents.reserve(lines.size());
    eols.reserve(lines.size());
    for (const LineSlice &line : lines) {
        contents.append(line.content);
        eols.append(line.eolLength > 0 ? original.mid(line.start + line.contentLength, line.eolLength)
                                       : QString());
    }

    const bool hasOpening = !lines.isEmpty() && lines.first().content.trimmed() == QStringLiteral("---");
    int closing = -1;
    if (hasOpening) {
        for (int i = 1; i < lines.size(); ++i) {
            if (lines.at(i).content.trimmed() == QStringLiteral("---")) {
                closing = i;
                break;
            }
        }
        if (closing < 0) {
            if (error)
                *error = QStringLiteral("Frontmatter is not closed.");
            return false;
        }
    }

    static const QRegularExpression iconLine(QStringLiteral("^\\s*icon\\s*:"));
    if (hasOpening) {
        int iconIndex = -1;
        for (int i = 1; i < closing; ++i) {
            if (iconLine.match(contents.at(i)).hasMatch()) {
                iconIndex = i;
                break;
            }
        }
        if (iconName.isEmpty()) {
            if (iconIndex >= 0) {
                contents.removeAt(iconIndex);
                eols.removeAt(iconIndex);
            }
        } else if (iconIndex >= 0) {
            contents[iconIndex] = QStringLiteral("icon: ") + iconName;
        } else {
            const QString eol = eols.value(closing, eolOfText(original));
            contents.insert(closing, QStringLiteral("icon: ") + iconName);
            eols.insert(closing, eol);
        }
    } else if (!iconName.isEmpty()) {
        const QString eol = eolOfText(original);
        *text = QStringLiteral("---") + eol + QStringLiteral("icon: ") + iconName + eol
                + QStringLiteral("---") + eol + original;
        return true;
    }

    if (hasOpening && iconName.isEmpty() && contents.size() >= 2
        && contents.at(0).trimmed() == QStringLiteral("---")
        && contents.at(1).trimmed() == QStringLiteral("---")) {
        contents.remove(0, 2);
        eols.remove(0, 2);
    }

    QString rebuilt;
    rebuilt.reserve(original.size() + 32);
    for (int i = 0; i < contents.size(); ++i) {
        rebuilt += contents.at(i);
        rebuilt += eols.value(i);
    }
    *text = rebuilt;
    return true;
}

} // namespace

NoteIndex::NoteIndex(QObject *parent)
    : QObject(parent), m_searchCache(std::make_shared<NoteSearchCache>())
{
    m_searchTimer.setSingleShot(true);
    m_searchTimer.setInterval(150);
    connect(&m_searchTimer, &QTimer::timeout, this, [this] {
        if (!m_searchTaskRunning)
            startSearchTask();
        else
            m_searchPending = true;
    });
}

NoteIndex::~NoteIndex()
{
    if (m_searchTaskRunning)
        QThreadPool::globalInstance()->waitForDone();
}

void NoteIndex::setVaultRoot(const QString &rootAbs)
{
    QString clean;
    if (!rootAbs.isEmpty()) {
        const QFileInfo info(rootAbs);
        clean = info.canonicalFilePath().isEmpty() ? QDir::cleanPath(info.absoluteFilePath())
                                                  : info.canonicalFilePath();
        QString rootError;
        if (!VaultUtils::rememberRootIdentity(clean, &rootError))
            clean.clear();
    }
    if (m_root == clean)
        return;
    m_root = clean;
    m_noteRelsCached = false;
    m_filesCached = false;
    m_imageRelsCached = false;
    m_imageRels.clear();
    m_imageSet.clear();
    m_imagesByName.clear();
    m_preferMarkdownCached = false;
    m_folderIconsCached = false;
    m_folderIconsMtime = -1;
    m_noteIcons.clear();
    if (m_searchCache) {
        QMutexLocker locker(&m_searchCache->mutex);
        m_searchCache->entries.clear();
    }
    clearSearchState();
    emitChanged();
}

void NoteIndex::setShowHidden(bool showHidden)
{
    if (m_showHidden == showHidden)
        return;
    m_showHidden = showHidden;
    notifyVaultChanged();
}

void NoteIndex::notifyVaultChanged()
{
    m_noteRelsCached = false;
    m_filesCached = false;
    m_imageRelsCached = false;
    m_imageRels.clear();
    m_imageSet.clear();
    m_imagesByName.clear();
    m_preferMarkdownCached = false;
    m_folderIconsCached = false;
    m_folderIconsMtime = -1;
    m_noteIcons.clear();
    emitChanged();
}

void NoteIndex::notifyContentChanged()
{
    emitChanged();
}

void NoteIndex::emitChanged()
{
    ++m_revision;
    emit changed();
}

QString NoteIndex::relativePath(const QString &absPath) const
{
    if (m_root.isEmpty() || absPath.isEmpty())
        return {};
    const QString absolute = QDir::cleanPath(QFileInfo(absPath).absoluteFilePath());
    if (!VaultUtils::pathInside(absolute, m_root))
        return {};
    const QString rel = absolute == m_root ? QString() : absolute.mid(m_root.size() + 1);
    QString error;
    if (VaultUtils::resolveInsideRoot(m_root, rel, true, &error).isEmpty())
        return {};
    return rel;
}

QString NoteIndex::absolutePath(const QString &relPath) const
{
    if (m_root.isEmpty())
        return {};
    bool ok = false;
    const QString clean = VaultUtils::cleanRelPath(relPath, &ok);
    if (!ok)
        return {};
    return VaultUtils::resolveInsideRoot(m_root, clean, true);
}

bool NoteIndex::pathExistsInsideRoot(const QString &absPath) const
{
    if (m_root.isEmpty())
        return false;
    return !VaultUtils::resolveAbsoluteInsideRoot(m_root, absPath, false).isEmpty();
}

void NoteIndex::collectFiles(const QString &relDir, bool notesOnly, QVector<QString> *out) const
{
    if (m_root.isEmpty() || !out)
        return;
    constexpr int MaxDepth = 64;
    constexpr int MaxEntries = 100000;
    bool ok = false;
    const QString startRel = VaultUtils::cleanRelPath(relDir, &ok);
    if (!ok)
        return;
    std::function<void(const QString &, int)> scan = [&](const QString &rel, int depth) {
        if (depth > MaxDepth || out->size() >= MaxEntries)
            return;
        QVector<VaultUtils::DirEntry> entries;
        if (!VaultUtils::listDirectoryInsideRoot(m_root, rel, &entries))
            return;
        std::sort(entries.begin(), entries.end(),
                  [](const VaultUtils::DirEntry &a, const VaultUtils::DirEntry &b) {
                      return QString::compare(a.name, b.name, Qt::CaseInsensitive) < 0;
                  });
        for (const VaultUtils::DirEntry &entry : entries) {
            if (out->size() >= MaxEntries)
                return;
            if (VaultUtils::isAlwaysHiddenName(entry.name))
                continue;
            if (entry.name.startsWith(QLatin1Char('.')) && !m_showHidden)
                continue;
            if (entry.isSymlink)
                continue;
            const QString childRel = rel.isEmpty() ? entry.name
                                                   : rel + QLatin1Char('/') + entry.name;
            if (entry.isDir) {
                scan(childRel, depth + 1);
                continue;
            }
            if (!entry.isRegular)
                continue;
            if (notesOnly) {
                if (!relIsMarkdown(childRel))
                    continue;
            } else if (VaultUtils::isBinaryName(entry.name)) {
                continue;
            }
            out->append(childRel);
        }
    };
    scan(startRel, 0);
}

QStringList NoteIndex::noteRels() const
{
    if (!m_noteRelsCached) {
        QStringList rels;
        if (!m_root.isEmpty()) {
            QVector<QString> collected;
            collectFiles(QString(), true, &collected);
            rels.reserve(collected.size());
            for (const QString &rel : collected)
                rels.append(rel);
            std::sort(rels.begin(), rels.end(), [](const QString &a, const QString &b) {
                const int c = QString::compare(a, b, Qt::CaseInsensitive);
                return c == 0 ? a < b : c < 0;
            });
        }
        m_noteRels = rels;
        m_noteRelsCached = true;
    }
    return m_noteRels;
}

QVector<QString> NoteIndex::allTextFiles() const
{
    if (!m_filesCached) {
        QVector<QString> files;
        if (!m_root.isEmpty()) {
            collectFiles(QString(), false, &files);
            std::sort(files.begin(), files.end(), [](const QString &a, const QString &b) {
                const int c = QString::compare(a, b, Qt::CaseInsensitive);
                return c == 0 ? a < b : c < 0;
            });
        }
        m_files = files;
        m_filesCached = true;
    }
    return m_files;
}

void NoteIndex::collectImageFiles(const QString &relDir, QVector<QString> *out) const
{
    if (m_root.isEmpty() || !out)
        return;
    constexpr int MaxDepth = 64;
    constexpr int MaxEntries = 100000;
    bool ok = false;
    const QString startRel = VaultUtils::cleanRelPath(relDir, &ok);
    if (!ok)
        return;
    std::function<void(const QString &, int)> scan = [&](const QString &rel, int depth) {
        if (depth > MaxDepth || out->size() >= MaxEntries)
            return;
        QVector<VaultUtils::DirEntry> entries;
        if (!VaultUtils::listDirectoryInsideRoot(m_root, rel, &entries))
            return;
        std::sort(entries.begin(), entries.end(),
                  [](const VaultUtils::DirEntry &a, const VaultUtils::DirEntry &b) {
                      return QString::compare(a.name, b.name, Qt::CaseInsensitive) < 0;
                  });
        for (const VaultUtils::DirEntry &entry : entries) {
            if (out->size() >= MaxEntries)
                return;
            if (VaultUtils::isAlwaysHiddenName(entry.name))
                continue;
            if (entry.name.startsWith(QLatin1Char('.')) && !m_showHidden)
                continue;
            if (entry.isSymlink)
                continue;
            const QString childRel = rel.isEmpty() ? entry.name
                                                   : rel + QLatin1Char('/') + entry.name;
            if (entry.isDir) {
                scan(childRel, depth + 1);
                continue;
            }
            if (entry.isRegular && ImageUtils::isImageName(entry.name))
                out->append(childRel);
        }
    };
    scan(startRel, 0);
}

QStringList NoteIndex::imageRels() const
{
    if (!m_imageRelsCached) {
        QVector<QString> collected;
        if (!m_root.isEmpty())
            collectImageFiles(QString(), &collected);
        QStringList rels;
        rels.reserve(collected.size());
        for (const QString &rel : collected)
            rels.append(rel);
        std::sort(rels.begin(), rels.end(), [](const QString &a, const QString &b) {
            const int c = QString::compare(a, b, Qt::CaseInsensitive);
            return c == 0 ? a < b : c < 0;
        });
        m_imageRels = rels;
        m_imageSet.clear();
        m_imagesByName.clear();
        for (const QString &rel : rels) {
            m_imageSet.insert(rel);
            m_imagesByName[baseNameOfRel(rel).toLower()].append(rel);
        }
        m_imageRelsCached = true;
    }
    return m_imageRels;
}

void NoteIndex::ensureImageIndex() const
{
    if (!m_imageRelsCached)
        (void)imageRels();
}

bool NoteIndex::preferMarkdownLinks() const
{
    if (m_preferMarkdownCached)
        return m_preferMarkdownLinks;
    bool result = false;
    if (!m_root.isEmpty()) {
        QByteArray bytes;
        if (VaultUtils::readFileInsideRoot(m_root, QStringLiteral(".obsidian/app.json"),
                                           VaultUtils::MaxControlFileBytes, &bytes)
            == VaultUtils::RootReadStatus::Ok) {
            const QJsonDocument document = QJsonDocument::fromJson(bytes);
            if (document.isObject())
                result = document.object().value(QStringLiteral("useMarkdownLinks")).toBool(false);
        }
    }
    m_preferMarkdownLinks = result;
    m_preferMarkdownCached = true;
    return result;
}

QString NoteIndex::relativePathBetween(const QString &fromDirRel, const QString &toRel) const
{
    const QStringList fromParts = fromDirRel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    const QStringList toParts = toRel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    int common = 0;
    while (common < fromParts.size() && common < toParts.size()
           && fromParts.at(common) == toParts.at(common)) {
        ++common;
    }
    QStringList result;
    for (int i = common; i < fromParts.size(); ++i)
        result.append(QStringLiteral(".."));
    for (int i = common; i < toParts.size(); ++i)
        result.append(toParts.at(i));
    return result.isEmpty() ? QStringLiteral(".") : result.join(QLatin1Char('/'));
}

QString NoteIndex::imageLinkForRel(const QString &imageRel, const QString &noteRel,
                                   int width, int height, const QString &alt) const
{
    const QString clean = VaultUtils::cleanRelPath(imageRel);
    if (clean.isEmpty())
        return {};
    const bool validSize = width > 0 && ImageUtils::validateDisplaySize(width, height);
    if (preferMarkdownLinks()) {
        const QString relative = relativePathBetween(parentOfRel(noteRel), clean);
        const QByteArray dest = QUrl::toPercentEncoding(relative, "/-._~");
        QString altText = alt.trimmed();
        if (altText.isEmpty())
            altText = baseNameOfRel(clean);
        altText.replace(QLatin1Char(']'), QStringLiteral("\\]"));
        altText.replace(QLatin1Char('\n'), QLatin1Char(' '));
        QString link = QStringLiteral("![") + altText + QStringLiteral("](")
                       + QString::fromLatin1(dest);
        if (validSize)
            link += QStringLiteral(" \"") + ImageUtils::formatTitleDisplaySize(width, height)
                    + QLatin1Char('"');
        link += QLatin1Char(')');
        return link;
    }
    QString link = QStringLiteral("![[") + clean;
    if (validSize) {
        link += QLatin1Char('|');
        link += height > 0 ? QStringLiteral("%1x%2").arg(width).arg(height)
                           : QString::number(width);
    }
    link += QStringLiteral("]]");
    return link;
}

NoteIndex::ImageResolution NoteIndex::resolveImageLink(MarkdownImageKind kind,
                                                       const QString &target,
                                                       const QString &fromRelPath) const
{
    ImageResolution result;
    if (kind == MarkdownImageKind::DataUri) {
        result.status = ImageResolutionStatus::Ok;
        return result;
    }
    if (m_root.isEmpty()) {
        result.status = ImageResolutionStatus::Invalid;
        result.errorKey = QStringLiteral("image.error.invalid");
        return result;
    }
    ensureImageIndex();
    QString raw = target.trimmed();
    if (kind == MarkdownImageKind::Markdown) {
        raw = QUrl::fromPercentEncoding(raw.toUtf8());
        raw.replace(QStringLiteral("\\"), QStringLiteral("/"));
    } else {
        raw.replace(QStringLiteral("\\"), QStringLiteral("/"));
    }
    if (raw.isEmpty() || raw.contains(QChar(0)) || raw.startsWith(QLatin1Char('/'))
        || raw.contains(QStringLiteral("://"))
        || QRegularExpression(QStringLiteral("^[A-Za-z][A-Za-z0-9+.-]*:"))
               .match(raw).hasMatch()) {
        result.status = ImageResolutionStatus::Invalid;
        result.errorKey = QStringLiteral("image.error.invalid");
        return result;
    }

    if (kind == MarkdownImageKind::Wiki) {
        if (!ImageUtils::isImageName(raw)) {
            result.status = ImageResolutionStatus::Unsupported;
            result.errorKey = QStringLiteral("image.error.unsupported");
            return result;
        }
        while (raw.startsWith(QStringLiteral("./")))
            raw.remove(0, 2);
        const QString lexical = QDir::cleanPath(raw);
        if (lexical == QStringLiteral("..") || lexical.startsWith(QStringLiteral("../"))) {
            result.status = ImageResolutionStatus::Invalid;
            result.errorKey = QStringLiteral("image.error.invalid");
            return result;
        }
        bool ok = false;
        const QString clean = VaultUtils::cleanRelPath(raw, &ok);
        if (ok && !clean.isEmpty() && m_imageSet.contains(clean)) {
            result.status = ImageResolutionStatus::Ok;
            result.relPath = clean;
            return result;
        }
        const QString base = baseNameOfRel(raw).toLower();
        const QStringList matches = m_imagesByName.value(base);
        if (matches.size() == 1) {
            result.status = ImageResolutionStatus::Ok;
            result.relPath = matches.first();
        } else if (matches.size() > 1) {
            result.status = ImageResolutionStatus::Ambiguous;
            result.errorKey = QStringLiteral("image.error.ambiguous");
        } else {
            result.status = ImageResolutionStatus::NotFound;
            result.errorKey = QStringLiteral("image.error.not_found");
        }
        return result;
    }

    // Markdown relative link: resolve from the note folder, and only inside vault.
    if (!ImageUtils::isImageName(raw)) {
        result.status = ImageResolutionStatus::Unsupported;
        result.errorKey = QStringLiteral("image.error.unsupported");
        return result;
    }
    const QString parent = parentOfRel(fromRelPath);
    QString candidate = parent.isEmpty() ? raw : parent + QLatin1Char('/') + raw;
    candidate = QDir::cleanPath(candidate);
    if (candidate == QStringLiteral("..") || candidate.startsWith(QStringLiteral("../"))
        || candidate.startsWith(QLatin1Char('/'))) {
        result.status = ImageResolutionStatus::Invalid;
        result.errorKey = QStringLiteral("image.error.invalid");
        return result;
    }
    bool ok = false;
    const QString clean = VaultUtils::cleanRelPath(candidate, &ok);
    if (!ok || clean.isEmpty()) {
        result.status = ImageResolutionStatus::Invalid;
        result.errorKey = QStringLiteral("image.error.invalid");
        return result;
    }
    if (m_imageSet.contains(clean)) {
        result.status = ImageResolutionStatus::Ok;
        result.relPath = clean;
    } else {
        result.status = ImageResolutionStatus::NotFound;
        result.errorKey = QStringLiteral("image.error.not_found");
    }
    return result;
}

QString NoteIndex::resolveWikiTarget(const QString &target, const QString &fromRelPath) const
{
    const QString clean = cleanTarget(target);
    if (clean.isEmpty())
        return {};
    const QStringList rels = noteRels();
    QString targetLower = clean.toLower();
    if (targetLower.endsWith(QStringLiteral(".md")))
        targetLower.chop(3);
    const bool hasSlash = targetLower.contains(QLatin1Char('/'));
    const QString fromParent = parentOfRel(fromRelPath);
    QString best;
    int bestScore = 1 << 30;
    for (const QString &rel : rels) {
        QString relLower = rel.toLower();
        if (relLower.endsWith(QStringLiteral(".md")))
            relLower.chop(3);
        bool match = false;
        if (hasSlash) {
            match = relLower == targetLower;
        } else {
            const int slash = relLower.lastIndexOf(QLatin1Char('/'));
            const QString base = slash < 0 ? relLower : relLower.mid(slash + 1);
            match = base == targetLower;
        }
        if (!match)
            continue;
        const int score = (parentOfRel(rel).compare(fromParent, Qt::CaseInsensitive) == 0 ? 0 : 100000)
                          + rel.size();
        if (score < bestScore || (score == bestScore && rel < best)) {
            bestScore = score;
            best = rel;
        }
    }
    return best;
}

int NoteIndex::headingLine(const QString &relPath, const QString &heading) const
{
    const QString wanted = heading.trimmed();
    if (wanted.isEmpty())
        return 0;
    const QString abs = absolutePath(relPath);
    if (abs.isEmpty())
        return -1;
    const ReadText read = readTextFile(abs, m_root);
    if (!read.ok)
        return -1;
    const QVector<LineSlice> lines = splitLinesKeepEnds(read.text);
    static const QRegularExpression atx(QStringLiteral("^\\s{0,3}#{1,6}\\s+(.*?)\\s*#*\\s*$"));
    static const QRegularExpression setext(QStringLiteral("^\\s*(=+|-+)\\s*$"));
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines.at(i).content;
        const auto m = atx.match(line);
        if (m.hasMatch()) {
            if (m.captured(1).trimmed().compare(wanted, Qt::CaseInsensitive) == 0)
                return i;
        }
        if (i + 1 < lines.size() && setext.match(lines.at(i + 1).content).hasMatch()) {
            const QString candidate = line.trimmed();
            if (!candidate.isEmpty() && candidate.compare(wanted, Qt::CaseInsensitive) == 0)
                return i;
        }
    }
    return -1;
}

QVariantList NoteIndex::quickSwitchFiles(const QString &query) const
{
    QVariantList result;
    if (m_root.isEmpty())
        return result;
    const QString needle = query.trimmed();
    struct Entry {
        QString rel;
        QString name;
        int score;
    };
    QVector<Entry> entries;
    for (const QString &rel : noteRels()) {
        const QString name = baseNameOfRel(rel);
        const bool nameStarts = name.startsWith(needle, Qt::CaseInsensitive);
        const bool nameContains = name.contains(needle, Qt::CaseInsensitive);
        const bool pathContains = rel.contains(needle, Qt::CaseInsensitive);
        if (!needle.isEmpty() && !pathContains && !nameContains)
            continue;
        const int score = needle.isEmpty() ? 0
                          : nameStarts ? 0
                          : nameContains ? 1
                          : 2;
        entries.append({rel, name, score});
    }
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    std::sort(entries.begin(), entries.end(), [&](const Entry &a, const Entry &b) {
        if (a.score != b.score)
            return a.score < b.score;
        const int c = collator.compare(a.name, b.name);
        if (c != 0)
            return c < 0;
        return a.rel < b.rel;
    });
    result.reserve(entries.size());
    for (const Entry &entry : entries) {
        QVariantMap map;
        map.insert(QStringLiteral("relPath"), entry.rel);
        map.insert(QStringLiteral("name"), entry.name);
        const QString parent = parentOfRel(entry.rel);
        map.insert(QStringLiteral("path"), parent.isEmpty() ? QStringLiteral(".") : parent);
        map.insert(QStringLiteral("iconName"), iconNameForPath(entry.rel, false));
        result.append(map);
    }
    return result;
}

QVariantList NoteIndex::wikiSuggestions(const QString &noteFragment,
                                       const QString &headingFragment,
                                       bool headingMode,
                                       const QString &currentAbsPath) const
{
    QVariantList result;
    if (m_root.isEmpty())
        return result;
    const QString currentRel = relativePath(currentAbsPath);
    if (headingMode) {
        QString targetRel;
        if (noteFragment.trimmed().isEmpty())
            targetRel = currentRel;
        else
            targetRel = resolveWikiTarget(noteFragment, currentRel);
        if (targetRel.isEmpty())
            return result;
        const QString abs = absolutePath(targetRel);
        const ReadText read = readTextFile(abs, m_root);
        if (!read.ok)
            return result;
        const QString needle = headingFragment.trimmed();
        const QVector<LineSlice> lines = splitLinesKeepEnds(read.text);
        static const QRegularExpression atx(QStringLiteral("^\\s{0,3}#{1,6}\\s+(.*?)\\s*#*\\s*$"));
        static const QRegularExpression setext(QStringLiteral("^\\s*(=+|-+)\\s*$"));
        QStringList headings;
        for (int i = 0; i < lines.size(); ++i) {
            const QString line = lines.at(i).content;
            const auto m = atx.match(line);
            if (m.hasMatch()) {
                const QString text = m.captured(1).trimmed();
                if ((needle.isEmpty() || text.contains(needle, Qt::CaseInsensitive))
                    && !headings.contains(text))
                    headings.append(text);
            } else if (i + 1 < lines.size() && setext.match(lines.at(i + 1).content).hasMatch()) {
                const QString text = line.trimmed();
                if (!text.isEmpty() && (needle.isEmpty() || text.contains(needle, Qt::CaseInsensitive))
                    && !headings.contains(text))
                    headings.append(text);
            }
        }
        for (const QString &heading : headings) {
            QVariantMap map;
            map.insert(QStringLiteral("label"), heading);
            QString insert = QStringLiteral("[[");
            if (!noteFragment.trimmed().isEmpty())
                insert += noteFragment.trimmed() + QLatin1Char('#');
            else
                insert += QLatin1Char('#');
            insert += heading + QStringLiteral("]]");
            map.insert(QStringLiteral("insertText"), insert);
            result.append(map);
        }
        return result;
    }

    const QString needle = noteFragment.trimmed();
    const bool pathQuery = needle.contains(QLatin1Char('/'));
    const QStringList rels = noteRels();
    QHash<QString, int> baseCounts;
    for (const QString &rel : rels)
        baseCounts[noteTitleFromRel(rel).toLower()] += 1;
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    QStringList matches;
    for (const QString &rel : rels) {
        const QString title = noteTitleFromRel(rel);
        if (!needle.isEmpty() && !title.contains(needle, Qt::CaseInsensitive)
            && !rel.contains(needle, Qt::CaseInsensitive))
            continue;
        matches.append(rel);
    }
    std::sort(matches.begin(), matches.end(), [&](const QString &a, const QString &b) {
        const QString ta = noteTitleFromRel(a);
        const QString tb = noteTitleFromRel(b);
        const bool prefixA = ta.startsWith(needle, Qt::CaseInsensitive);
        const bool prefixB = tb.startsWith(needle, Qt::CaseInsensitive);
        if (prefixA != prefixB)
            return prefixA;
        const int c = collator.compare(ta, tb);
        return c != 0 ? c < 0 : a < b;
    });
    result.reserve(matches.size());
    for (const QString &rel : matches) {
        const QString title = noteTitleFromRel(rel);
        const QString parent = parentOfRel(rel);
        QString label = title;
        if (baseCounts.value(title.toLower()) > 1 && !parent.isEmpty())
            label += QStringLiteral("  \u2014  ") + parent;
        QVariantMap map;
        map.insert(QStringLiteral("label"), label);
        map.insert(QStringLiteral("name"), title);
        map.insert(QStringLiteral("relPath"), rel);
        map.insert(QStringLiteral("iconName"), iconNameForPath(rel, false));
        QString insertTitle = pathQuery ? stripMdSuffix(rel) : title;
        map.insert(QStringLiteral("insertText"), QStringLiteral("[[") + insertTitle + QStringLiteral("]]"));
        result.append(map);
    }
    return result;
}

QVariantList NoteIndex::backlinksForPath(const QString &absPath) const
{
    QVariantList result;
    if (m_root.isEmpty())
        return result;
    const QString targetRel = relativePath(absPath);
    if (targetRel.isEmpty() || !relIsMarkdown(targetRel))
        return result;
    QSet<QString> seen;
    static const QRegularExpression linkRe(QStringLiteral("!?\\[\\[([^\\[\\]\\n]+)\\]\\]"));
    for (const QString &sourceRel : noteRels()) {
        const QString abs = absolutePath(sourceRel);
        const ReadText read = readTextFile(abs, m_root);
        if (!read.ok)
            continue;
        const QVector<LineSlice> lines = splitLinesKeepEnds(read.text);
        const int bodyStart = frontmatterEndLine(lines);
        FenceTracker fence;
        for (int i = bodyStart; i < lines.size(); ++i) {
            const QString content = lines.at(i).content;
            if (fence.feed(content))
                continue;
            const QString masked = maskDataUris(maskInlineCode(content));
            auto it = linkRe.globalMatch(masked);
            while (it.hasNext()) {
                const auto match = it.next();
                const WikiInner inner = parseWikiInner(match.captured(1));
                QString resolved;
                if (inner.base.isEmpty())
                    resolved = sourceRel;
                else
                    resolved = resolveWikiTarget(inner.base, sourceRel);
                if (resolved != targetRel)
                    continue;
                const QString key = sourceRel + QLatin1Char(':') + QString::number(i);
                if (seen.contains(key))
                    continue;
                seen.insert(key);
                QVariantMap map;
                map.insert(QStringLiteral("relPath"), sourceRel);
                map.insert(QStringLiteral("name"), baseNameOfRel(sourceRel));
                const QString parent = parentOfRel(sourceRel);
                map.insert(QStringLiteral("path"), parent.isEmpty() ? QStringLiteral(".") : parent);
                map.insert(QStringLiteral("line"), i + 1);
                map.insert(QStringLiteral("snippet"), displayWithoutDataUris(content));
                result.append(map);
            }
        }
    }
    return result;
}

QVariantList NoteIndex::tags() const
{
    QVariantList result;
    if (m_root.isEmpty())
        return result;
    struct TagInfo {
        QString display;
        int count = 0;
    };
    QHash<QString, TagInfo> infos;
    static const QRegularExpression bodyTagRe(QStringLiteral("(^|\\s)#([A-Za-z0-9_-]+(?:/[A-Za-z0-9_-]+)*)"));
    static const QRegularExpression urlRe(QStringLiteral("[A-Za-z][A-Za-z0-9+.-]*://\\S+"));
    static const QRegularExpression frontTagRe(QStringLiteral("^\\s*(?:tags?)\\s*:\\s*(.*)$"));
    static const QRegularExpression yamlItemRe(QStringLiteral("^\\s*-\\s+(.+)$"));
    for (const QString &rel : noteRels()) {
        const ReadText read = readTextFile(absolutePath(rel), m_root);
        if (!read.ok)
            continue;
        const QVector<LineSlice> lines = splitLinesKeepEnds(read.text);
        QSet<QString> fileTags;
        const int frontEnd = frontmatterEndLine(lines);
        for (int i = 1; i < frontEnd - 1; ++i) {
            const auto m = frontTagRe.match(lines.at(i).content);
            if (!m.hasMatch())
                continue;
            QStringList values;
            QString rest = m.captured(1).trimmed();
            if (rest.startsWith(QLatin1Char('[')) && rest.endsWith(QLatin1Char(']')))
                rest = rest.mid(1, rest.size() - 2);
            for (const QString &part : rest.split(QRegularExpression(QStringLiteral("[, ]+")), Qt::SkipEmptyParts))
                values.append(part);
            for (int j = i + 1; j < frontEnd - 1; ++j) {
                const auto item = yamlItemRe.match(lines.at(j).content);
                if (!item.hasMatch())
                    break;
                values.append(item.captured(1).trimmed());
            }
            for (QString value : values) {
                value = value.trimmed();
                if (value.startsWith(QLatin1Char('#')))
                    value.remove(0, 1);
                if (value.size() >= 2 && (value.startsWith(QLatin1Char('"')) || value.startsWith(QLatin1Char('\'')))
                    && value.endsWith(value.at(0)))
                    value = value.mid(1, value.size() - 2);
                if (value.isEmpty() || value.contains(QLatin1Char(' ')))
                    continue;
                fileTags.insert(value.toLower());
                auto &info = infos[value.toLower()];
                if (info.display.isEmpty())
                    info.display = value;
            }
        }
        FenceTracker fence;
        for (int i = frontEnd; i < lines.size(); ++i) {
            const QString content = lines.at(i).content;
            if (fence.feed(content))
                continue;
            QString masked = maskUrls(maskInlineCode(content));
            auto it = bodyTagRe.globalMatch(masked);
            while (it.hasNext()) {
                const auto match = it.next();
                const QString tag = match.captured(2);
                const QString key = tag.toLower();
                fileTags.insert(key);
                auto &info = infos[key];
                if (info.display.isEmpty())
                    info.display = tag;
            }
        }
        for (const QString &key : fileTags)
            infos[key].count += 1;
    }
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    QVector<QString> keys = infos.keys().toVector();
    std::sort(keys.begin(), keys.end(), [&](const QString &a, const QString &b) {
        const int c = collator.compare(infos.value(a).display, infos.value(b).display);
        return c != 0 ? c < 0 : a < b;
    });
    for (const QString &key : keys) {
        QVariantMap map;
        map.insert(QStringLiteral("tag"), infos.value(key).display);
        map.insert(QStringLiteral("canonical"), key);
        map.insert(QStringLiteral("count"), infos.value(key).count);
        result.append(map);
    }
    return result;
}

QVariantList NoteIndex::tagMatches(const QString &tag) const
{
    QVariantList result;
    if (m_root.isEmpty())
        return result;
    QString wanted = tag.trimmed();
    if (wanted.startsWith(QLatin1Char('#')))
        wanted.remove(0, 1);
    const QString wantedLower = wanted.toLower();
    if (wantedLower.isEmpty())
        return result;
    QSet<QString> seen;
    static const QRegularExpression bodyTagRe(QStringLiteral("(^|\\s)#([A-Za-z0-9_-]+(?:/[A-Za-z0-9_-]+)*)"));
    static const QRegularExpression frontTagRe(QStringLiteral("^\\s*(?:tags?)\\s*:\\s*(.*)$"));
    static const QRegularExpression yamlItemRe(QStringLiteral("^\\s*-\\s+(.+)$"));
    for (const QString &rel : noteRels()) {
        const ReadText read = readTextFile(absolutePath(rel), m_root);
        if (!read.ok)
            continue;
        const QVector<LineSlice> lines = splitLinesKeepEnds(read.text);
        const int frontEnd = frontmatterEndLine(lines);
        auto addHit = [&](int lineIndex, const QString &snippet) {
            const QString key = rel + QLatin1Char(':') + QString::number(lineIndex);
            if (seen.contains(key))
                return;
            seen.insert(key);
            QVariantMap map;
            map.insert(QStringLiteral("relPath"), rel);
            map.insert(QStringLiteral("name"), baseNameOfRel(rel));
            const QString parent = parentOfRel(rel);
            map.insert(QStringLiteral("path"), parent.isEmpty() ? QStringLiteral(".") : parent);
            map.insert(QStringLiteral("line"), lineIndex + 1);
            map.insert(QStringLiteral("snippet"), snippet.trimmed());
            result.append(map);
        };
        for (int i = 1; i < frontEnd - 1; ++i) {
            const QString content = lines.at(i).content;
            const auto m = frontTagRe.match(content);
            if (m.hasMatch()) {
                QStringList values;
                QString rest = m.captured(1).trimmed();
                if (rest.startsWith(QLatin1Char('[')) && rest.endsWith(QLatin1Char(']')))
                    rest = rest.mid(1, rest.size() - 2);
                for (const QString &part : rest.split(QRegularExpression(QStringLiteral("[, ]+")), Qt::SkipEmptyParts))
                    values.append(part);
                for (int j = i + 1; j < frontEnd - 1; ++j) {
                    const auto item = yamlItemRe.match(lines.at(j).content);
                    if (!item.hasMatch())
                        break;
                    values.append(item.captured(1).trimmed());
                }
                bool matched = false;
                for (QString value : values) {
                    value = value.trimmed();
                    if (value.startsWith(QLatin1Char('#')))
                        value.remove(0, 1);
                    if (value.size() >= 2 && (value.startsWith(QLatin1Char('"')) || value.startsWith(QLatin1Char('\'')))
                        && value.endsWith(value.at(0)))
                        value = value.mid(1, value.size() - 2);
                    if (value.toLower() == wantedLower) {
                        matched = true;
                        break;
                    }
                }
                if (matched)
                    addHit(i, content);
            }
        }
        FenceTracker fence;
        for (int i = frontEnd; i < lines.size(); ++i) {
            const QString content = lines.at(i).content;
            if (fence.feed(content))
                continue;
            QString masked = maskUrls(maskInlineCode(content));
            auto it = bodyTagRe.globalMatch(masked);
            bool matched = false;
            while (it.hasNext()) {
                const auto match = it.next();
                if (match.captured(2).toLower() == wantedLower) {
                    matched = true;
                    break;
                }
            }
            if (matched)
                addHit(i, displayWithoutDataUris(content));
        }
    }
    return result;
}

QVariantList NoteIndex::templates() const
{
    QVariantList result;
    if (m_root.isEmpty())
        return result;
    const QString templatesDir = VaultUtils::resolveInsideRoot(
        m_root, QStringLiteral("Templates"), false);
    if (templatesDir.isEmpty())
        return result;
    const QFileInfo dirInfo(templatesDir);
    if (!dirInfo.exists() || !dirInfo.isDir()
        || !VaultUtils::pathInside(dirInfo.canonicalFilePath(), m_root))
        return result;
    struct Entry {
        QString rel;
        QString name;
    };
    QVector<Entry> entries;
    std::function<void(const QString &, int)> scan = [&](const QString &relDir, int depth) {
        if (depth > 64 || entries.size() >= 10000)
            return;
        const QString rootRel = relDir.isEmpty() ? QStringLiteral("Templates")
                                                 : QStringLiteral("Templates/") + relDir;
        QVector<VaultUtils::DirEntry> infos;
        if (!VaultUtils::listDirectoryInsideRoot(m_root, rootRel, &infos))
            return;
        std::sort(infos.begin(), infos.end(),
                  [](const VaultUtils::DirEntry &a, const VaultUtils::DirEntry &b) {
                      return QString::compare(a.name, b.name, Qt::CaseInsensitive) < 0;
                  });
        for (const VaultUtils::DirEntry &info : infos) {
            if (entries.size() >= 10000)
                return;
            const QString &name = info.name;
            if (VaultUtils::isAlwaysHiddenName(name) || name.startsWith(QLatin1Char('.')))
                continue;
            if (info.isSymlink)
                continue;
            const QString rel = relDir.isEmpty() ? name : relDir + QLatin1Char('/') + name;
            if (info.isDir) {
                scan(rel, depth + 1);
            } else if (info.isRegular && relIsMarkdown(name)) {
                entries.append({QStringLiteral("Templates/") + rel, stripMdSuffix(rel)});
            }
        }
    };
    scan(QString(), 0);
    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        return QString::compare(a.name, b.name, Qt::CaseInsensitive) < 0;
    });
    for (const Entry &entry : entries) {
        QVariantMap map;
        map.insert(QStringLiteral("relPath"), entry.rel);
        map.insert(QStringLiteral("name"), entry.name);
        result.append(map);
    }
    return result;
}

QVariantList NoteIndex::availableIcons() const
{
    QVariantList result;
    for (const QString &name : supportedIconNames())
        result.append(name);
    return result;
}

QVariantMap NoteIndex::renderTemplateResult(const QString &templateRel, const QString &title) const
{
    QVariantMap map;
    QString error;
    const QString text = renderTemplate(templateRel, title, &error);
    map.insert(QStringLiteral("ok"), error.isEmpty());
    map.insert(QStringLiteral("text"), text);
    map.insert(QStringLiteral("error"), error);
    return map;
}

QString NoteIndex::renderTemplate(const QString &templateRel, const QString &title,
                                  QString *error) const
{
    if (error)
        error->clear();
    if (m_root.isEmpty()) {
        if (error)
            *error = QStringLiteral("No vault is open.");
        return {};
    }
    bool ok = false;
    const QString clean = VaultUtils::cleanRelPath(templateRel, &ok);
    if (!ok || !clean.startsWith(QStringLiteral("Templates/")) || !relIsMarkdown(clean)) {
        if (error)
            *error = QStringLiteral("Template is not inside Templates/.");
        return {};
    }
    const QString templatesDir = VaultUtils::resolveInsideRoot(
        m_root, QStringLiteral("Templates"), false);
    if (templatesDir.isEmpty()) {
        if (error)
            *error = QStringLiteral("Template path is outside Templates/.");
        return {};
    }
    const QFileInfo templatesInfo(templatesDir);
    if (!templatesInfo.isDir()
        || !VaultUtils::pathInside(templatesInfo.canonicalFilePath(), m_root)) {
        if (error)
            *error = QStringLiteral("Template path is outside Templates/.");
        return {};
    }
    const QString abs = VaultUtils::resolveInsideRoot(m_root, clean, false);
    if (abs.isEmpty()) {
        if (error)
            *error = QStringLiteral("Template not found.");
        return {};
    }
    const QFileInfo info(abs);
    if (!info.exists() || !info.isFile()) {
        if (error)
            *error = QStringLiteral("Template not found.");
        return {};
    }
    const QString templatesCanonical = templatesInfo.canonicalFilePath();
    const QString canonical = info.canonicalFilePath();
    if (templatesCanonical.isEmpty() || canonical.isEmpty()
        || !VaultUtils::pathInside(canonical, templatesCanonical)
        || !VaultUtils::pathInside(canonical, m_root)) {
        if (error)
            *error = QStringLiteral("Template path is outside Templates/.");
        return {};
    }
    const ReadText read = readTextFile(abs, m_root);
    if (!read.ok) {
        if (error)
            *error = read.error;
        return {};
    }
    return applyTemplatePlaceholders(read.text, title);
}

bool NoteIndex::setIcon(const QString &relPath, const QString &iconName, bool isDir,
                        QString *error)
{
    if (m_root.isEmpty()) {
        if (error)
            *error = QStringLiteral("No vault is open.");
        return false;
    }
    bool ok = false;
    const QString clean = VaultUtils::cleanRelPath(relPath, &ok);
    if (!ok || clean.isEmpty()) {
        if (error)
            *error = QStringLiteral("Invalid path.");
        return false;
    }
    if (!iconName.isEmpty() && !isSupportedIcon(iconName)) {
        if (error)
            *error = QStringLiteral("Unknown icon: %1").arg(iconName);
        return false;
    }
    const QString abs = VaultUtils::resolveInsideRoot(m_root, clean, false);
    const QString expectedAbs = m_root + QLatin1Char('/') + clean;
    if (abs.isEmpty() || QDir::cleanPath(expectedAbs) != abs) {
        if (error)
            *error = QStringLiteral("Invalid path.");
        return false;
    }
    if (isDir) {
        const QFileInfo dirInfo(abs);
        if (!dirInfo.exists() || !dirInfo.isDir()) {
            if (error)
                *error = QStringLiteral("Folder not found.");
            return false;
        }
        const QString mnemoraDir = m_root + QStringLiteral("/.mnemora");
        QString dirError;
        if (!VaultUtils::ensureDirectoryNoFollow(mnemoraDir, &dirError)) {
            if (error)
                *error = dirError.isEmpty() ? QStringLiteral("Cannot create .mnemora directory.")
                                            : dirError;
            return false;
        }
        struct stat mnemoraStat{};
        if (!VaultUtils::lstatPath(mnemoraDir, &mnemoraStat)
            || !S_ISDIR(mnemoraStat.st_mode) || S_ISLNK(mnemoraStat.st_mode)) {
            if (error)
                *error = QStringLiteral("Cannot create .mnemora directory.");
            return false;
        }
        QJsonObject object;
        QByteArray existingBytes;
        QString readError;
        if (VaultUtils::readFileNoFollow(mnemoraDir, QStringLiteral("icons.json"),
                                         VaultUtils::MaxControlFileBytes, &existingBytes, &readError)
            && !existingBytes.isEmpty()) {
            const QJsonDocument document = QJsonDocument::fromJson(existingBytes);
            if (document.isObject())
                object = document.object();
        }
        if (iconName.isEmpty())
            object.remove(clean);
        else
            object.insert(clean, iconName);
        QString writeError;
        if (!VaultUtils::replaceFileNoFollow(
                mnemoraDir, QStringLiteral("icons.json"),
                QJsonDocument(object).toJson(QJsonDocument::Indented), &writeError)) {
            if (error)
                *error = writeError;
            return false;
        }
        m_folderIconsCached = false;
        m_folderIconsMtime = -1;
        emitChanged();
        return true;
    }
    if (!relIsMarkdown(clean)) {
        if (error)
            *error = QStringLiteral("Note icons are stored in Markdown frontmatter.");
        return false;
    }
    const ReadText read = readTextFile(abs, m_root);
    if (!read.ok) {
        if (error)
            *error = read.error;
        return false;
    }
    QString updated = read.text;
    if (!rewriteFrontmatterIcon(&updated, iconName, error))
        return false;
    if (updated == read.text)
        return true;
    QString writeError;
    if (!writeTextFile(abs, read, updated, &writeError, {}, m_root)) {
        if (error)
            *error = writeError;
        return false;
    }
    m_noteIcons.remove(clean);
    emitChanged();
    return true;
}

QString NoteIndex::iconNameForPath(const QString &relPath, bool isDir) const
{
    if (m_root.isEmpty())
        return isDir ? QStringLiteral("folder") : QStringLiteral("file");
    if (isDir) {
        const QString mnemoraDir = m_root + QStringLiteral("/.mnemora");
        const QString iconsRel = QStringLiteral(".mnemora/icons.json");
        struct stat iconsStat{};
        bool iconsExists = false;
        VaultUtils::lstatInsideRoot(m_root, iconsRel, &iconsStat, &iconsExists);
        const bool iconsRegular = iconsExists && S_ISREG(iconsStat.st_mode);
        const qint64 mtime = iconsRegular
                                 ? static_cast<qint64>(iconsStat.st_mtim.tv_sec) * 1000000000LL
                                       + static_cast<qint64>(iconsStat.st_mtim.tv_nsec)
                                 : -1;
        if (!m_folderIconsCached || mtime != m_folderIconsMtime) {
            m_folderIcons.clear();
            if (iconsRegular) {
                QByteArray data;
                if (VaultUtils::readFileNoFollow(
                        mnemoraDir, QStringLiteral("icons.json"),
                        VaultUtils::MaxControlFileBytes, &data)) {
                    const QJsonDocument doc = QJsonDocument::fromJson(data);
                    if (doc.isObject()) {
                        const QJsonObject object = doc.object();
                        for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
                            if (!it.value().isString())
                                continue;
                            QString key = it.key().trimmed();
                            while (key.startsWith(QLatin1Char('/')))
                                key.remove(0, 1);
                            while (key.endsWith(QLatin1Char('/')))
                                key.chop(1);
                            const QString value = it.value().toString().trimmed();
                            if (!key.isEmpty() && isSupportedIcon(value))
                                m_folderIcons.insert(key, value);
                        }
                    }
                }
            }
            m_folderIconsCached = true;
            m_folderIconsMtime = mtime;
        }
        bool cleanOk = false;
        const QString clean = VaultUtils::cleanRelPath(relPath, &cleanOk);
        const QString icon = cleanOk ? m_folderIcons.value(clean) : QString();
        return isSupportedIcon(icon) ? icon : QStringLiteral("folder");
    }
    bool cleanOk = false;
    const QString clean = VaultUtils::cleanRelPath(relPath, &cleanOk);
    if (!cleanOk || !relIsMarkdown(clean))
        return QStringLiteral("file");
    struct stat st{};
    bool exists = false;
    if (!VaultUtils::lstatInsideRoot(m_root, clean, &st, &exists) || !exists
        || S_ISLNK(st.st_mode) || !S_ISREG(st.st_mode)) {
        return QStringLiteral("file");
    }
    const qint64 mtime = static_cast<qint64>(st.st_mtim.tv_sec) * 1000000000LL
                         + static_cast<qint64>(st.st_mtim.tv_nsec);
    const auto cached = m_noteIcons.constFind(clean);
    if (cached != m_noteIcons.constEnd() && cached->mtimeNs == mtime)
        return cached->icon;
    QString icon = QStringLiteral("file");
    QByteArray head;
    if (VaultUtils::readFileInsideRoot(m_root, clean, 8192, &head) == VaultUtils::RootReadStatus::Ok) {
        const QString text = QString::fromUtf8(head);
        const QVector<LineSlice> lines = splitLinesKeepEnds(text);
        if (!lines.isEmpty() && lines.first().content.trimmed() == QStringLiteral("---")) {
            static const QRegularExpression iconRe(QStringLiteral("^\\s*icon\\s*:\\s*(.+?)\\s*$"));
            for (int i = 1; i < lines.size(); ++i) {
                if (lines.at(i).content.trimmed() == QStringLiteral("---"))
                    break;
                const auto m = iconRe.match(lines.at(i).content);
                if (m.hasMatch()) {
                    QString value = m.captured(1).trimmed();
                    if (value.size() >= 2
                        && ((value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"')))
                            || (value.startsWith(QLatin1Char('\'')) && value.endsWith(QLatin1Char('\'')))))
                        value = value.mid(1, value.size() - 2);
                    if (isSupportedIcon(value))
                        icon = value;
                    break;
                }
            }
        }
    }
    m_noteIcons.insert(clean, {mtime, icon});
    return icon;
}

QString NoteIndex::embedExcerptForTarget(const QString &target,
                                         const QString &fromAbsPath) const
{
    if (m_root.isEmpty())
        return {};
    const WikiInner inner = parseWikiInner(target);
    if (inner.base.isEmpty())
        return {};
    const QString base = stripMdSuffix(inner.base);
    if (base.contains(QLatin1Char('.')))
        return {};
    const QString rel = resolveWikiTarget(inner.base, relativePath(fromAbsPath));
    if (rel.isEmpty())
        return {};
    const ReadText read = readTextFile(absolutePath(rel), m_root);
    if (!read.ok)
        return {};
    const QVector<LineSlice> lines = splitLinesKeepEnds(read.text);
    int start = frontmatterEndLine(lines);
    if (!inner.heading.isEmpty()) {
        const int heading = headingLine(rel, inner.heading);
        if (heading >= 0)
            start = heading + 1;
    }
    for (int i = start; i < lines.size(); ++i) {
        QString text = lines.at(i).content.trimmed();
        if (text.isEmpty() || text == QStringLiteral("---"))
            continue;
        while (text.startsWith(QLatin1Char('#')) || text.startsWith(QLatin1Char('>'))
               || text.startsWith(QStringLiteral("- ")) || text.startsWith(QStringLiteral("* ")))
            text = text.mid(text.startsWith(QStringLiteral("- ")) || text.startsWith(QStringLiteral("* "))
                                ? 2 : 1).trimmed();
        text = displayWithoutDataUris(text);
        if (text.isEmpty())
            continue;
        if (text.size() > 120)
            text = text.left(119) + QStringLiteral("\u2026");
        return text;
    }
    return {};
}

void NoteIndex::startSearch(const QString &query, bool caseSensitive)
{
    ++m_searchGeneration;
    m_searchQuery = query;
    m_searchCaseSensitive = caseSensitive;
    m_searchPending = false;
    if (query.trimmed().isEmpty()) {
        m_searchTimer.stop();
        if (!m_searchResults.isEmpty()) {
            m_searchResults.clear();
            emit searchResultsChanged();
        }
        if (m_searchRunning) {
            m_searchRunning = false;
            emit searchRunningChanged();
        }
        return;
    }
    if (!m_searchRunning) {
        m_searchRunning = true;
        emit searchRunningChanged();
    }
    m_searchTimer.start();
}

void NoteIndex::cancelSearch()
{
    ++m_searchGeneration;
    m_searchTimer.stop();
    m_searchPending = false;
    if (m_searchRunning) {
        m_searchRunning = false;
        emit searchRunningChanged();
    }
}

void NoteIndex::clearSearchState()
{
    m_searchTimer.stop();
    ++m_searchGeneration;
    m_searchPending = false;
    if (!m_searchResults.isEmpty()) {
        m_searchResults.clear();
        emit searchResultsChanged();
    }
    if (m_searchRunning) {
        m_searchRunning = false;
        emit searchRunningChanged();
    }
}

void NoteIndex::scheduleSearchStart()
{
    if (!m_searchQuery.trimmed().isEmpty())
        m_searchTimer.start();
}

void NoteIndex::startSearchTask()
{
    if (m_root.isEmpty() || m_searchQuery.trimmed().isEmpty())
        return;
    if (m_searchTaskRunning) {
        m_searchPending = true;
        return;
    }
    const QString query = m_searchQuery;
    const bool caseSensitive = m_searchCaseSensitive;
    const int generation = m_searchGeneration;
    const QString root = m_root;
    QStringList files;
    for (const QString &rel : allTextFiles()) {
        const QString abs = root + QLatin1Char('/') + rel;
        const bool markdown = rel.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive);
        if (!markdown && QFileInfo(abs).size() > 10LL * 1024 * 1024)
            continue;
        files.append(rel);
    }
    m_searchTaskRunning = true;
    QPointer<NoteIndex> guard(this);
    auto searchCache = m_searchCache;
    auto task = [guard, root, files, query, caseSensitive, generation, searchCache]() {
        QVector<SearchHit> hits;
        const Qt::CaseSensitivity cs = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
        for (const QString &rel : files) {
            if (hits.size() >= 1000)
                break;
            const QString abs = root + QLatin1Char('/') + rel;
            if (!rel.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)
                && QFileInfo(abs).size() > 10LL * 1024 * 1024) {
                continue;
            }
            qint64 mtimeNs = -1;
            qint64 fileSize = -1;
            struct stat st{};
            if (VaultUtils::lstatInsideRoot(root, rel, &st, nullptr, nullptr)) {
                mtimeNs = static_cast<qint64>(st.st_mtim.tv_sec) * 1000000000LL
                          + static_cast<qint64>(st.st_mtim.tv_nsec);
                fileSize = static_cast<qint64>(st.st_size);
            }
            QStringList searchableLines;
            bool haveLines = false;
            if (searchCache && mtimeNs >= 0) {
                QMutexLocker locker(&searchCache->mutex);
                const auto cached = searchCache->entries.constFind(rel);
                if (cached != searchCache->entries.constEnd()
                    && cached->mtimeNs == mtimeNs && cached->size == fileSize) {
                    searchableLines = cached->lines;
                    haveLines = true;
                }
            }
            if (!haveLines) {
                const ReadText read = readTextFile(abs, root);
                if (!read.ok)
                    continue;
                if (read.text.size() > 10LL * 1024 * 1024) {
                    const QString maskedAll = maskDataUris(read.text);
                    qint64 effective = 0;
                    for (const QChar c : maskedAll) {
                        if (c.unicode() != 0xFFFC)
                            ++effective;
                    }
                    if (effective > 10LL * 1024 * 1024)
                        continue;
                }
                const QVector<LineSlice> lines = splitLinesKeepEnds(read.text);
                searchableLines.reserve(lines.size());
                for (const LineSlice &slice : lines)
                    searchableLines.append(maskDataUris(slice.content));
                if (searchCache && mtimeNs >= 0) {
                    QMutexLocker locker(&searchCache->mutex);
                    if (searchCache->entries.size() > 4096)
                        searchCache->entries.clear();
                    NoteSearchCacheEntry entry;
                    entry.mtimeNs = mtimeNs;
                    entry.size = fileSize;
                    entry.lines = searchableLines;
                    searchCache->entries.insert(rel, entry);
                }
            }
            for (int i = 0; i < searchableLines.size(); ++i) {
                if (hits.size() >= 1000)
                    break;
                const QString &searchable = searchableLines.at(i);
                int from = 0;
                while (true) {
                    const int pos = searchable.indexOf(query, from, cs);
                    if (pos < 0)
                        break;
                    SearchHit hit;
                    hit.relPath = rel;
                    hit.name = baseNameOfRel(rel);
                    hit.line = i + 1;
                    const int contextBefore = 40;
                    const int contextAfter = 80;
                    const int start = qMax(0, pos - contextBefore);
                    const int end = qMin(searchable.size(), pos + query.size() + contextAfter);
                    const auto displayPart = [&](int at, int length) {
                        QString part = searchable.mid(at, length);
                        part.replace(QChar(0xFFFC), QLatin1Char(' '));
                        return part;
                    };
                    hit.before = displayPart(start, pos - start);
                    hit.match = displayPart(pos, query.size());
                    hit.after = displayPart(pos + query.size(), end - pos - query.size());
                    hits.append(hit);
                    from = pos + query.size();
                    if (hits.size() >= 1000)
                        break;
                }
            }
        }
        if (!guard)
            return;
        QMetaObject::invokeMethod(guard.data(),
                                  [guard, generation, hits]() {
                                      if (guard)
                                          guard->applySearchResult(generation, hits);
                                  },
                                  Qt::QueuedConnection);
    };
    struct SearchRunnable : QRunnable {
        std::function<void()> fn;
        void run() override { fn(); }
    };
    auto *runnable = new SearchRunnable;
    runnable->fn = std::move(task);
    QThreadPool::globalInstance()->start(runnable);
}

void NoteIndex::applySearchResult(int generation, const QVector<SearchHit> &hits)
{
    m_searchTaskRunning = false;
    if (generation == m_searchGeneration) {
        m_searchResults.clear();
        m_searchResults.reserve(hits.size());
        for (const SearchHit &hit : hits) {
            QVariantMap map;
            map.insert(QStringLiteral("relPath"), hit.relPath);
            map.insert(QStringLiteral("name"), hit.name);
            const QString parent = parentOfRel(hit.relPath);
            map.insert(QStringLiteral("path"), parent.isEmpty() ? QStringLiteral(".") : parent);
            map.insert(QStringLiteral("line"), hit.line);
            map.insert(QStringLiteral("before"), hit.before);
            map.insert(QStringLiteral("match"), hit.match);
            map.insert(QStringLiteral("after"), hit.after);
            m_searchResults.append(map);
        }
        emit searchResultsChanged();
        if (!m_searchQuery.trimmed().isEmpty()) {
            m_searchRunning = false;
            emit searchRunningChanged();
        }
    }
    if (m_searchPending || (m_searchTimer.isActive())) {
        m_searchPending = false;
        m_searchTimer.start();
    }
}

bool NoteIndex::rewriteLinksAfterMove(const QString &oldAbsPath, const QString &newAbsPath,
                                      const QString &openAbsPath, bool openModified,
                                      const QString &openBufferText, QString *updatedOpenText,
                                      QStringList *errors)
{
    if (updatedOpenText)
        updatedOpenText->clear();
    if (m_root.isEmpty())
        return true;
    const QString oldRel = relativePath(oldAbsPath);
    QString newRel = relativePath(newAbsPath);
    if (oldRel.isEmpty() || newRel.isEmpty() || oldRel == newRel)
        return true;
    const QFileInfo newInfo(newAbsPath);
    const bool dirMove = newInfo.isDir();
    const bool oldIsNote = relIsMarkdown(oldRel);
    const bool oldIsImage = ImageUtils::isImageName(oldRel);
    if (!dirMove && !oldIsNote && !oldIsImage)
        return true;

    const QStringList currentRels = noteRels();
    const QStringList currentImages = imageRels();
    QStringList virtualNoteRels;
    QStringList virtualImageRels;
    QHash<QString, QString> noteOldToNew;
    QHash<QString, QString> imageOldToNew;
    for (const QString &rel : currentRels) {
        if (dirMove && rel.startsWith(newRel + QLatin1Char('/'))) {
            const QString old = oldRel + rel.mid(newRel.size());
            virtualNoteRels.append(old);
            noteOldToNew.insert(old, rel);
        } else if (!dirMove && oldIsNote && rel == newRel) {
            virtualNoteRels.append(oldRel);
            noteOldToNew.insert(oldRel, rel);
        } else {
            virtualNoteRels.append(rel);
        }
    }
    for (const QString &rel : currentImages) {
        if (dirMove && rel.startsWith(newRel + QLatin1Char('/'))) {
            const QString old = oldRel + rel.mid(newRel.size());
            virtualImageRels.append(old);
            imageOldToNew.insert(old, rel);
        } else if (!dirMove && oldIsImage && rel == newRel) {
            virtualImageRels.append(oldRel);
            imageOldToNew.insert(oldRel, rel);
        } else {
            virtualImageRels.append(rel);
        }
    }

    auto resolveNoteInVirtual = [&](const QString &target, const QString &fromRel) -> QString {
        const QString clean = cleanTarget(target);
        if (clean.isEmpty())
            return {};
        QString targetLower = clean.toLower();
        if (targetLower.endsWith(QStringLiteral(".md")))
            targetLower.chop(3);
        const bool hasSlash = targetLower.contains(QLatin1Char('/'));
        const QString fromParent = parentOfRel(fromRel);
        QString best;
        int bestScore = 1 << 30;
        for (const QString &rel : virtualNoteRels) {
            QString relLower = rel.toLower();
            if (relLower.endsWith(QStringLiteral(".md")))
                relLower.chop(3);
            bool match = false;
            if (hasSlash) {
                match = relLower == targetLower;
            } else {
                const int slash = relLower.lastIndexOf(QLatin1Char('/'));
                const QString base = slash < 0 ? relLower : relLower.mid(slash + 1);
                match = base == targetLower;
            }
            if (!match)
                continue;
            const int score = (parentOfRel(rel).compare(fromParent, Qt::CaseInsensitive) == 0 ? 0 : 100000)
                              + rel.size();
            if (score < bestScore || (score == bestScore && rel < best)) {
                bestScore = score;
                best = rel;
            }
        }
        return best;
    };

    auto resolveImageWikiInVirtual = [&](const QString &target, const QString &fromRel) -> QString {
        QString clean = cleanTarget(target);
        if (clean.isEmpty())
            return {};
        clean.replace(QStringLiteral("\\"), QStringLiteral("/"));
        while (clean.startsWith(QStringLiteral("./")))
            clean.remove(0, 2);
        const QString targetLower = clean.toLower();
        const bool hasSlash = targetLower.contains(QLatin1Char('/'));
        const QString fromParent = parentOfRel(fromRel);
        QString best;
        int bestScore = 1 << 30;
        for (const QString &rel : virtualImageRels) {
            const QString relLower = rel.toLower();
            bool match = false;
            if (hasSlash) {
                match = relLower == targetLower;
            } else {
                const int slash = relLower.lastIndexOf(QLatin1Char('/'));
                const QString base = slash < 0 ? relLower : relLower.mid(slash + 1);
                match = base == targetLower;
            }
            if (!match)
                continue;
            const int score = (parentOfRel(rel).compare(fromParent, Qt::CaseInsensitive) == 0 ? 0 : 100000)
                              + rel.size();
            if (score < bestScore || (score == bestScore && rel < best)) {
                bestScore = score;
                best = rel;
            }
        }
        return best;
    };

    auto resolveImageMarkdownInVirtual = [&](const QString &target,
                                             const QString &fromRel) -> QString {
        if (target.trimmed().isEmpty())
            return {};
        const QString decoded = QUrl::fromPercentEncoding(target.trimmed().toUtf8());
        if (decoded.isEmpty() || decoded.contains(QChar(0)) || decoded.startsWith(QLatin1Char('/'))
            || decoded.contains(QStringLiteral("://"))
            || QRegularExpression(QStringLiteral("^[A-Za-z][A-Za-z0-9+.-]*:"))
                   .match(decoded).hasMatch()) {
            return {};
        }
        QString normalized = decoded;
        normalized.replace(QStringLiteral("\\"), QStringLiteral("/"));
        const QString parent = parentOfRel(fromRel);
        QString candidate = parent.isEmpty() ? normalized : parent + QLatin1Char('/') + normalized;
        candidate = QDir::cleanPath(candidate);
        if (candidate == QStringLiteral("..") || candidate.startsWith(QStringLiteral("../"))
            || candidate.startsWith(QLatin1Char('/'))) {
            return {};
        }
        bool ok = false;
        const QString clean = VaultUtils::cleanRelPath(candidate, &ok);
        if (!ok || clean.isEmpty())
            return {};
        if (virtualImageRels.contains(clean))
            return clean;
        return {};
    };

    static const QRegularExpression linkRe(QStringLiteral("(!?)\\[\\[([^\\[\\]\\n]+)\\]\\]"));
    static const QRegularExpression markdownImageRe(
        QStringLiteral("!\\[([^\\]\\n]*)\\]\\(\\s*(<[^>\\n]+>|[^)\\s]+)(?:\\s+(\"[^\"\\n]*\"|'[^'\\n]*'))?\\s*\\)"));
    struct Replacement {
        int start;
        int end;
        QString text;
    };

    auto rewriteText = [&](const QString &sourceRelOld, const QString &sourceRelNew,
                           const QString &text) -> QString {
        const QVector<LineSlice> lines = splitLinesKeepEnds(text);
        const int bodyStart = frontmatterEndLine(lines);
        FenceTracker fence;
        QString rebuilt;
        rebuilt.reserve(text.size() + 32);
        for (int i = 0; i < lines.size(); ++i) {
            const LineSlice &slice = lines.at(i);
            QString content = slice.content;
            bool skip = i < bodyStart;
            if (!skip && fence.feed(content))
                skip = true;
            if (!skip && content.contains(QStringLiteral("[["))) {
                const QString masked = maskDataUris(maskInlineCode(content));
                QVector<Replacement> replacements;
                auto it = linkRe.globalMatch(masked);
                while (it.hasNext()) {
                    const auto match = it.next();
                    const int innerStart = match.capturedStart(2);
                    const int innerEnd = match.capturedEnd(2);
                    const bool embed = match.captured(1) == QStringLiteral("!");
                    const WikiInner inner = parseWikiInner(match.captured(2));
                    if (inner.base.isEmpty())
                        continue;
                    const bool imageRef = embed && ImageUtils::isImageName(inner.base.trimmed());
                    WikiInner updated = inner;
                    bool changed = false;
                    if (imageRef) {
                        const QString resolvedOld = resolveImageWikiInVirtual(inner.base, sourceRelOld);
                        if (resolvedOld.isEmpty())
                            continue;
                        const QString mappedRel = imageOldToNew.value(resolvedOld, resolvedOld);
                        const bool pathStyle = inner.base.contains(QLatin1Char('/'));
                        if (pathStyle) {
                            if (mappedRel != resolvedOld) {
                                updated.base = mappedRel;
                                changed = true;
                            }
                        } else {
                            const QString oldBase = baseNameOfRel(resolvedOld);
                            const QString newBase = baseNameOfRel(mappedRel);
                            if (oldBase != newBase) {
                                updated.base = newBase;
                                changed = true;
                            }
                        }
                    } else {
                        const QString resolvedOld = resolveNoteInVirtual(inner.base, sourceRelOld);
                        if (resolvedOld.isEmpty() || !noteOldToNew.contains(resolvedOld))
                            continue;
                        const QString mappedRel = noteOldToNew.value(resolvedOld);
                        const bool pathStyle = inner.base.contains(QLatin1Char('/'));
                        if (pathStyle) {
                            updated.base = stripMdSuffix(mappedRel);
                            changed = updated.base != inner.base;
                        } else {
                            const QString oldBase = noteTitleFromRel(resolvedOld);
                            const QString newBase = noteTitleFromRel(mappedRel);
                            if (oldBase.compare(newBase, Qt::CaseSensitive) != 0) {
                                updated.base = newBase;
                                changed = true;
                            }
                        }
                    }
                    if (!changed)
                        continue;
                    const QString newInner = joinWikiInner(updated);
                    if (newInner == match.captured(2))
                        continue;
                    replacements.append({innerStart, innerEnd, newInner});
                }
                for (int r = replacements.size() - 1; r >= 0; --r) {
                    const Replacement &rep = replacements.at(r);
                    content.replace(rep.start, rep.end - rep.start, rep.text);
                }
            }
            if (!skip && content.contains(QStringLiteral("!["))) {
                const QString masked = maskDataUris(maskInlineCode(content));
                QVector<Replacement> replacements;
                auto it = markdownImageRe.globalMatch(masked);
                while (it.hasNext()) {
                    const auto match = it.next();
                    QString dest = match.captured(2);
                    if (dest.startsWith(QLatin1Char('<')) && dest.endsWith(QLatin1Char('>')))
                        dest = dest.mid(1, dest.size() - 2);
                    if (dest.startsWith(QStringLiteral("data:"), Qt::CaseInsensitive))
                        continue;
                    const QString resolvedOld = resolveImageMarkdownInVirtual(dest, sourceRelOld);
                    if (resolvedOld.isEmpty())
                        continue;
                    const QString mappedRel = imageOldToNew.value(resolvedOld, resolvedOld);
                    const QString newRelative = relativePathBetween(parentOfRel(sourceRelNew), mappedRel);
                    const QString newDest = QString::fromLatin1(
                        QUrl::toPercentEncoding(newRelative, "/-._~"));
                    const QString oldDecoded = QUrl::fromPercentEncoding(dest.toUtf8());
                    if (newDest == dest || newRelative == oldDecoded)
                        continue;
                    const QString alt = content.mid(static_cast<int>(match.capturedStart(1)),
                                                    static_cast<int>(match.capturedLength(1)));
                    const QString titleRaw = match.capturedLength(3) > 0
                                                 ? content.mid(static_cast<int>(match.capturedStart(3)),
                                                               static_cast<int>(match.capturedLength(3)))
                                                 : QString();
                    QString replacement = QStringLiteral("![") + alt + QStringLiteral("](")
                                          + newDest;
                    if (!titleRaw.isEmpty())
                        replacement += QLatin1Char(' ') + titleRaw;
                    replacement += QLatin1Char(')');
                    replacements.append({static_cast<int>(match.capturedStart(0)),
                                         static_cast<int>(match.capturedEnd(0)), replacement});
                }
                for (int r = replacements.size() - 1; r >= 0; --r) {
                    const Replacement &rep = replacements.at(r);
                    content.replace(rep.start, rep.end - rep.start, rep.text);
                }
            }
            rebuilt += content;
            if (slice.eolLength > 0) {
                const int pos = slice.start + slice.contentLength;
                rebuilt += text.mid(pos, slice.eolLength);
            }
        }
        return rebuilt;
    };

    const QString openClean = openAbsPath.isEmpty() ? QString()
                                                    : QDir::cleanPath(QFileInfo(openAbsPath).absoluteFilePath());
    for (const QString &rel : currentRels) {
        const QString absPath = absolutePath(rel);
        if (absPath.isEmpty())
            continue;
        const QString abs = absPath;
        QString sourceRelOld = rel;
        if (dirMove && rel.startsWith(newRel + QLatin1Char('/')))
            sourceRelOld = oldRel + rel.mid(newRel.size());
        else if (!dirMove && oldIsNote && rel == newRel)
            sourceRelOld = oldRel;

        const bool isOpen = !openClean.isEmpty()
                            && QDir::cleanPath(QFileInfo(abs).absoluteFilePath()) == openClean;
        if (isOpen && openModified) {
            if (!updatedOpenText)
                continue;
            *updatedOpenText = rewriteText(sourceRelOld, rel, openBufferText);
            continue;
        }
        const ReadText read = readTextFile(absPath, m_root);
        if (!read.ok)
            continue;
        const QString rewritten = rewriteText(sourceRelOld, rel, read.text);
        if (rewritten == read.text)
            continue;
        QString writeError;
        if (!writeTextFile(absPath, read, rewritten, &writeError, {}, m_root)) {
            if (errors)
                errors->append(absPath + QStringLiteral(": ") + writeError);
        }
    }
    notifyVaultChanged();
    return !errors || errors->isEmpty();
}
