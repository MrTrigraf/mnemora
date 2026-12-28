#include "textdocument.h"
#include "pathwatch.h"

#include <QDir>
#include <QFileInfo>
#include <QSignalBlocker>
#include <algorithm>

namespace {

QString normalizeNewlines(const QString &input)
{
    if (!input.contains(QLatin1Char('\r')))
        return input;

    QString out;
    out.reserve(input.size());
    for (qsizetype i = 0; i < input.size(); ++i) {
        const QChar c = input.at(i);
        if (c == QLatin1Char('\r')) {
            if (i + 1 < input.size() && input.at(i + 1) == QLatin1Char('\n'))
                ++i;
            out.append(QLatin1Char('\n'));
        } else {
            out.append(c);
        }
    }
    return out;
}

struct LineStats {
    qint64 lf = 0;
    qint64 crlf = 0;
    qint64 cr = 0;
    bool endsWithNewline = false;
};

LineStats scanLineStats(const QString &text)
{
    LineStats stats;
    const QChar *data = text.constData();
    const qsizetype n = text.size();
    for (qsizetype i = 0; i < n; ++i) {
        const ushort c = data[i].unicode();
        if (c == '\r') {
            if (i + 1 < n && data[i + 1].unicode() == '\n') {
                ++stats.crlf;
                ++i;
            } else {
                ++stats.cr;
            }
        } else if (c == '\n') {
            ++stats.lf;
        }
    }
    if (n > 0) {
        const ushort last = data[n - 1].unicode();
        stats.endsWithNewline = last == '\n' || last == '\r';
    }
    return stats;
}

} // namespace

TextDocument::TextDocument(QObject *parent)
    : QObject(parent)
{
    m_watchDebounce.setSingleShot(true);
    m_watchDebounce.setInterval(150);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_watchDebounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_watchDebounce.start(); });
    connect(&m_watchDebounce, &QTimer::timeout, this, [this] {
        refreshExternalState();
        rearmWatch();
    });
}

QString TextDocument::fileName() const
{
    return m_path.isEmpty() ? QString() : QFileInfo(m_path).fileName();
}

QString TextDocument::lineEndingName() const
{
    switch (m_lineEnding) {
    case LineEnding::Lf: return QStringLiteral("LF");
    case LineEnding::CrLf: return QStringLiteral("CRLF");
    case LineEnding::Cr: return QStringLiteral("CR");
    }
    return QStringLiteral("LF");
}

void TextDocument::analyzeAndNormalize(const QString &decodedText, QString *normalized)
{
    const LineStats stats = scanLineStats(decodedText);
    const int styles = (stats.lf > 0 ? 1 : 0) + (stats.crlf > 0 ? 1 : 0) + (stats.cr > 0 ? 1 : 0);
    m_mixedLineEndings = styles > 1;

    // Dominant ending; ties prefer LF, then CRLF, then CR.
    qint64 best = stats.lf;
    m_lineEnding = LineEnding::Lf;
    if (stats.crlf > best) {
        best = stats.crlf;
        m_lineEnding = LineEnding::CrLf;
    }
    if (stats.cr > best) {
        m_lineEnding = LineEnding::Cr;
    }

    if (stats.crlf == 0 && stats.cr == 0)
        *normalized = decodedText;
    else
        *normalized = normalizeNewlines(decodedText);
}

void TextDocument::resetFromDecoded(const QByteArray &originalBytes,
                                    const FileIO::FileIdentity &identity,
                                    const QString &decodedText,
                                    TextCodec::Encoding encoding, bool bom)
{
    ++m_contentSerial;
    m_effectiveLengthCache = -1;
    m_path = identity.requestedPath;
    m_encoding = encoding;
    m_bom = bom;
    m_originalBytes = originalBytes;
    m_identity = identity;
    m_externalState = FileIO::ExternalState::Unchanged;

    QString normalized;
    analyzeAndNormalize(decodedText, &normalized);
    m_largeFileMode = originalBytes.size() > LargeFileThresholdBytes
                      || normalized.size() > LargeFileThresholdBytes;
    m_buffer.setText(normalized);
    m_undo.clear();
    m_undoIndex = 0;
    m_savedIndex = 0;
    m_editGroupActive = false;
    m_groupChanges.clear();
    m_watching = !m_path.isEmpty();

    rearmWatch();
    emit metadataChanged();
    emit externalStateChanged();
    emit contentChanged();
    emit documentReset();
    emit undoStateChanged();
    emit modifiedChanged();
}

TextDocument::OpenOutcome TextDocument::openFile(const QString &path,
                                                 std::optional<TextCodec::Encoding> forcedEncoding,
                                                 const QString &vaultRoot)
{
    OpenOutcome outcome;
    const FileIO::ReadResult read = FileIO::readFile(path, FileIO::MaxFileBytes, vaultRoot);
    if (read.status == FileIO::ReadStatus::NotFound) {
        outcome.status = OpenStatus::NotFound;
        outcome.error = read.error;
        return outcome;
    }
    if (read.status != FileIO::ReadStatus::Ok) {
        outcome.status = OpenStatus::IoError;
        outcome.error = read.error;
        return outcome;
    }

    TextCodec::DecodeResult decoded;
    if (forcedEncoding) {
        decoded = TextCodec::decode(read.bytes, *forcedEncoding);
        if (!decoded.ok) {
            outcome.status = decoded.binary ? OpenStatus::Binary : OpenStatus::DecodeError;
            outcome.error = decoded.error;
            return outcome;
        }
        if (decoded.text.contains(QChar(0))) {
            outcome.status = OpenStatus::Binary;
            outcome.error = QStringLiteral("File contains NUL characters and looks binary.");
            return outcome;
        }
    } else {
        decoded = TextCodec::detect(read.bytes);
        if (decoded.binary) {
            outcome.status = OpenStatus::Binary;
            outcome.error = decoded.error;
            return outcome;
        }
        if (decoded.ambiguous) {
            outcome.status = OpenStatus::EncodingChoiceRequired;
            outcome.suggested = decoded.suggested;
            outcome.error = decoded.error;
            return outcome;
        }
        if (!decoded.ok) {
            outcome.status = OpenStatus::DecodeError;
            outcome.error = decoded.error;
            return outcome;
        }
    }

    resetFromDecoded(read.bytes, read.identity, decoded.text, decoded.encoding, decoded.bom);
    outcome.status = OpenStatus::Ok;
    return outcome;
}

bool TextDocument::loadSynthetic(const QString &text)
{
    FileIO::FileIdentity identity;
    const QByteArray noOriginalBytes;
    m_path.clear();
    m_watching = false;
    const QStringList armed = m_watcher.files() + m_watcher.directories();
    if (!armed.isEmpty())
        m_watcher.removePaths(armed);
    resetFromDecoded(noOriginalBytes, identity, text, TextCodec::Encoding::Utf8, false);
    return true;
}

void TextDocument::applyPieceEdit(qint64 pos, qint64 removeLength, const QString &insertText)
{
    m_buffer.replace(pos, removeLength, insertText);
}

void TextDocument::notifyAfterBufferChange()
{
    ++m_contentSerial;
    emit contentChanged();
    emit undoStateChanged();
    emit modifiedChanged();
}

qint64 TextDocument::effectiveLengthWithoutDataUris() const
{
    const qint64 rawLength = length();
    if (!m_largeFileMode || rawLength <= LargeFileThresholdBytes)
        return rawLength;
    if (m_effectiveLengthCache >= 0 && m_effectiveLengthSerial == m_contentSerial)
        return m_effectiveLengthCache;
    const QString all = text();
    qint64 removed = 0;
    int pos = 0;
    while (pos < all.size()) {
        const int dataAt = all.indexOf(QStringLiteral("data:image/"), pos, Qt::CaseInsensitive);
        if (dataAt < 0)
            break;
        const int comma = all.indexOf(QLatin1Char(','), dataAt);
        if (comma < 0 || comma - dataAt > 256)
            break;
        if (!all.mid(dataAt, comma - dataAt).contains(QStringLiteral(";base64"),
                                                      Qt::CaseInsensitive)) {
            pos = comma + 1;
            continue;
        }
        int end = comma + 1;
        while (end < all.size()) {
            const QChar c = all.at(end);
            if (!(c.isLetterOrNumber() || c == QLatin1Char('+') || c == QLatin1Char('/')
                  || c == QLatin1Char('='))) {
                break;
            }
            ++end;
        }
        removed += end - (comma + 1);
        pos = qMax(end, comma + 1);
    }
    m_effectiveLengthCache = qMax<qint64>(0, rawLength - removed);
    m_effectiveLengthSerial = m_contentSerial;
    return m_effectiveLengthCache;
}

void TextDocument::trimUndoHistory()
{
    if (m_undo.size() <= MaxUndoEntries)
        return;
    const int drop = m_undo.size() - MaxUndoEntries;
    m_undo.remove(0, drop);
    m_undoIndex -= drop;
    if (m_savedIndex >= 0) {
        m_savedIndex -= drop;
        if (m_savedIndex < 0)
            m_savedIndex = -1;
    }
}

void TextDocument::edit(qint64 pos, qint64 removeLength, const QString &insertText)
{
    if (pos < 0)
        pos = 0;
    if (pos > m_buffer.length())
        pos = m_buffer.length();
    if (removeLength < 0)
        removeLength = 0;
    if (removeLength > m_buffer.length() - pos)
        removeLength = m_buffer.length() - pos;

    const QString normalizedInsert = normalizeNewlines(insertText);
    if (removeLength == 0 && normalizedInsert.isEmpty())
        return;

    const QString removed = m_buffer.slice(pos, removeLength);
    applyPieceEdit(pos, removeLength, normalizedInsert);
    const Change change{pos, removed, normalizedInsert};

    if (m_editGroupActive) {
        m_groupChanges.append(change);
    } else {
        if (m_undoIndex < m_undo.size()) {
            if (m_savedIndex > m_undoIndex)
                m_savedIndex = -1;
            m_undo.resize(m_undoIndex);
        }
        EditEntry entry;
        entry.changes.append(change);
        m_undo.append(entry);
        ++m_undoIndex;
        trimUndoHistory();
    }

    emit contentInvalidatedFrom(pos);
    notifyAfterBufferChange();
}

bool TextDocument::undo()
{
    if (!canUndo())
        return false;
    const EditEntry &entry = m_undo.at(--m_undoIndex);
    qint64 minPos = entry.changes.isEmpty() ? 0 : entry.changes.first().pos;
    for (int i = entry.changes.size() - 1; i >= 0; --i) {
        const Change &change = entry.changes.at(i);
        minPos = qMin(minPos, change.pos);
        applyPieceEdit(change.pos, change.inserted.size(), change.removed);
    }
    emit contentInvalidatedFrom(minPos);
    notifyAfterBufferChange();
    return true;
}

bool TextDocument::redo()
{
    if (!canRedo())
        return false;
    const EditEntry &entry = m_undo.at(m_undoIndex++);
    qint64 minPos = entry.changes.isEmpty() ? 0 : entry.changes.first().pos;
    for (const Change &change : entry.changes) {
        minPos = qMin(minPos, change.pos);
        applyPieceEdit(change.pos, change.removed.size(), change.inserted);
    }
    emit contentInvalidatedFrom(minPos);
    notifyAfterBufferChange();
    return true;
}

void TextDocument::beginEditGroup()
{
    if (m_editGroupActive)
        return;
    m_editGroupActive = true;
    m_groupChanges.clear();
    emit undoStateChanged();
}

void TextDocument::endEditGroup()
{
    if (!m_editGroupActive)
        return;

    if (m_groupChanges.isEmpty()) {
        m_editGroupActive = false;
        emit undoStateChanged();
        return;
    }

    if (m_undoIndex < m_undo.size()) {
        if (m_savedIndex > m_undoIndex)
            m_savedIndex = -1;
        m_undo.resize(m_undoIndex);
    }
    EditEntry entry;
    entry.changes = m_groupChanges;
    m_groupChanges.clear();
    m_undo.append(entry);
    ++m_undoIndex;
    m_editGroupActive = false;
    trimUndoHistory();
    emit undoStateChanged();
    emit modifiedChanged();
}

void TextDocument::cancelEditGroup()
{
    if (!m_editGroupActive)
        return;

    const QVector<Change> changes = m_groupChanges;
    m_groupChanges.clear();
    m_editGroupActive = false;

    if (changes.isEmpty()) {
        emit undoStateChanged();
        return;
    }

    qint64 minPos = changes.first().pos;
    for (int i = changes.size() - 1; i >= 0; --i) {
        const Change &change = changes.at(i);
        minPos = qMin(minPos, change.pos);
        applyPieceEdit(change.pos, change.inserted.size(), change.removed);
    }
    emit contentInvalidatedFrom(minPos);
    notifyAfterBufferChange();
}

TextDocument::SaveOutcome TextDocument::serializeBytes(QByteArray *out, bool allowNormalizeMixed) const
{
    SaveOutcome outcome;
    if (!out) {
        outcome.status = SaveStatus::Error;
        outcome.error = QStringLiteral("No output buffer.");
        return outcome;
    }

    if (!isModified()) {
        *out = m_originalBytes;
        outcome.status = SaveStatus::Ok;
        return outcome;
    }

    if (m_mixedLineEndings && !allowNormalizeMixed) {
        outcome.status = SaveStatus::MixedLineEndings;
        outcome.error = QStringLiteral("File has mixed line endings; explicit normalization is required.");
        return outcome;
    }

    QString text = m_buffer.toText();
    if (m_lineEnding == LineEnding::CrLf || m_lineEnding == LineEnding::Cr) {
        const QString replacement = m_lineEnding == LineEnding::CrLf ? QStringLiteral("\r\n")
                                                                     : QStringLiteral("\r");
        text.replace(QLatin1Char('\n'), replacement);
    }

    bool encoded = false;
    QString encodeError;
    const QByteArray bytes = TextCodec::encode(text, m_encoding, m_bom, &encoded, &encodeError);
    if (!encoded) {
        outcome.status = SaveStatus::Error;
        outcome.error = encodeError;
        return outcome;
    }

    *out = bytes;
    outcome.status = SaveStatus::Ok;
    return outcome;
}

TextDocument::SaveOutcome TextDocument::save(const FileIO::SaveOptions &options,
                                             bool allowNormalizeMixed)
{
    SaveOutcome outcome;
    if (m_path.isEmpty() || !m_identity.exists) {
        if (m_path.isEmpty()) {
            outcome.status = SaveStatus::Error;
            outcome.error = QStringLiteral("Document has no file path.");
            return outcome;
        }
    }

    QByteArray bytes;
    const SaveOutcome serialized = serializeBytes(&bytes, allowNormalizeMixed);
    if (serialized.status != SaveStatus::Ok)
        return serialized;

    if (!isModified()) {
        const FileIO::ExternalState state = FileIO::checkExternal(m_identity);
        setExternalState(state);
        if (state != FileIO::ExternalState::Unchanged && !options.forceOverwrite) {
            outcome.status = SaveStatus::Conflict;
            outcome.error = state == FileIO::ExternalState::Deleted
                                ? QStringLiteral("File was deleted outside Mnemora.")
                                : QStringLiteral("File changed outside Mnemora.");
            return outcome;
        }
        if (state == FileIO::ExternalState::Unchanged) {
            outcome.status = SaveStatus::Ok;
            return outcome;
        }
    }

    const FileIO::SaveResult saved = FileIO::saveFile(m_path, m_identity, bytes, options);
    switch (saved.status) {
    case FileIO::SaveStatus::Ok:
        m_identity = saved.identity;
        m_originalBytes = bytes;
        m_mixedLineEndings = false;
        m_savedIndex = m_undoIndex;
        setExternalState(FileIO::ExternalState::Unchanged);
        rearmWatch();
        emit metadataChanged();
        emit modifiedChanged();
        emit undoStateChanged();
        outcome.status = SaveStatus::Ok;
        return outcome;
    case FileIO::SaveStatus::Conflict:
        refreshExternalState();
        outcome.status = SaveStatus::Conflict;
        outcome.error = saved.error;
        return outcome;
    case FileIO::SaveStatus::NeedsInPlace:
        outcome.status = SaveStatus::NeedsInPlace;
        outcome.error = saved.error;
        return outcome;
    case FileIO::SaveStatus::IoError:
        outcome.status = SaveStatus::Error;
        outcome.error = saved.error;
        return outcome;
    }
    outcome.status = SaveStatus::Error;
    outcome.error = QStringLiteral("Unknown save error.");
    return outcome;
}

bool TextDocument::reloadFromDisk(const QString &vaultRoot)
{
    if (m_path.isEmpty())
        return false;

    const FileIO::ReadResult read = FileIO::readFile(m_path, FileIO::MaxFileBytes, vaultRoot);
    if (read.status != FileIO::ReadStatus::Ok) {
        if (read.status == FileIO::ReadStatus::NotFound)
            setExternalState(FileIO::ExternalState::Deleted);
        return false;
    }

    TextCodec::DecodeResult decoded = TextCodec::decode(read.bytes, m_encoding);
    if (!decoded.ok) {
        decoded = TextCodec::detect(read.bytes);
        if (decoded.ambiguous) {
            const TextCodec::DecodeResult forced = TextCodec::decode(read.bytes, m_encoding);
            if (forced.ok)
                decoded = forced;
        }
    }
    if (!decoded.ok || decoded.binary)
        return false;

    resetFromDecoded(read.bytes, read.identity, decoded.text, decoded.encoding, decoded.bom);
    return true;
}

void TextDocument::retargetFile(const QString &newPath)
{
    if (m_path.isEmpty() || newPath.isEmpty())
        return;

    const QFileInfo info(newPath);
    m_path = info.absoluteFilePath();
    m_identity.requestedPath = m_path;
    const QString canonical = info.canonicalFilePath();
    if (!canonical.isEmpty())
        m_identity.resolvedPath = canonical;
    m_watching = true;
    rearmWatch();
    refreshExternalState();
    emit documentReset();
}

void TextDocument::setExternalState(FileIO::ExternalState state)
{
    if (m_externalState == state)
        return;
    m_externalState = state;
    emit externalStateChanged();
}

void TextDocument::refreshExternalState()
{
    if (m_path.isEmpty() || !m_watching)
        return;
    setExternalState(FileIO::checkExternal(m_identity));
}

void TextDocument::rearmWatch()
{
    QStringList wanted;
    const auto addExisting = [&wanted](const QString &path) {
        if (path.isEmpty())
            return;
        const QFileInfo info(path);
        if (info.exists())
            wanted.append(QDir::cleanPath(info.absoluteFilePath()));
    };

    if (m_watching) {
        const QFileInfo info(m_path);
        addExisting(m_path);
        addExisting(info.absolutePath());
        const QString canonical = info.canonicalFilePath();
        if (!canonical.isEmpty()) {
            addExisting(canonical);
            addExisting(QFileInfo(canonical).absolutePath());
        }
        const QString ancestor = nearestExistingAncestor(m_path);
        if (!ancestor.isEmpty()) {
            addExisting(ancestor);
            addExisting(QFileInfo(ancestor).absolutePath());
        }
        const QString parentAncestor = nearestExistingAncestor(info.absolutePath());
        if (!parentAncestor.isEmpty()) {
            addExisting(parentAncestor);
            addExisting(QFileInfo(parentAncestor).absolutePath());
        }
    }

    wanted.removeDuplicates();
    wanted.removeAll(QStringLiteral("/"));

    const QStringList armed = m_watcher.files() + m_watcher.directories();
    QStringList toRemove;
    for (const QString &path : armed) {
        if (!wanted.contains(path))
            toRemove.append(path);
    }
    if (!toRemove.isEmpty())
        m_watcher.removePaths(toRemove);

    const QStringList stillArmed = m_watcher.files() + m_watcher.directories();
    for (const QString &path : wanted) {
        if (!stillArmed.contains(path) && QFileInfo::exists(path))
            m_watcher.addPath(path);
    }
}
