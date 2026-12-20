#pragma once

#include "encoding.h"
#include "fileio.h"
#include "piecetable.h"

#include <QFileSystemWatcher>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVector>
#include <optional>

class TextDocument : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool modified READ isModified NOTIFY modifiedChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY undoStateChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY undoStateChanged)
    Q_PROPERTY(QString filePath READ filePath NOTIFY documentReset)
    Q_PROPERTY(QString fileName READ fileName NOTIFY documentReset)
    Q_PROPERTY(bool mixedLineEndings READ hasMixedLineEndings NOTIFY metadataChanged)
    Q_PROPERTY(QString encodingName READ encodingName NOTIFY metadataChanged)
    Q_PROPERTY(QString lineEndingName READ lineEndingName NOTIFY metadataChanged)
    Q_PROPERTY(int lineCount READ lineCount NOTIFY contentChanged)
    Q_PROPERTY(int externalState READ externalState NOTIFY externalStateChanged)
    Q_PROPERTY(bool largeFileMode READ isLargeFileMode NOTIFY metadataChanged)

public:
    enum class OpenStatus {
        Ok,
        NotFound,
        IoError,
        Binary,
        EncodingChoiceRequired,
        DecodeError
    };

    struct OpenOutcome {
        OpenStatus status = OpenStatus::IoError;
        QString error;
        TextCodec::Encoding suggested = TextCodec::Encoding::Utf8;
    };

    enum class SaveStatus {
        Ok,
        Conflict,
        NeedsInPlace,
        MixedLineEndings,
        Error
    };

    struct SaveOutcome {
        SaveStatus status = SaveStatus::Error;
        QString error;
    };

    enum class LineEnding { Lf, CrLf, Cr };

    static constexpr qint64 LargeFileThresholdBytes = 10LL * 1024 * 1024;
    static constexpr int MaxUndoEntries = 2000;

    explicit TextDocument(QObject *parent = nullptr);

    OpenOutcome openFile(const QString &path,
                         std::optional<TextCodec::Encoding> forcedEncoding = std::nullopt,
                         const QString &vaultRoot = QString());
    bool loadSynthetic(const QString &text);

    SaveOutcome save(const FileIO::SaveOptions &options = {},
                     bool allowNormalizeMixed = false);

    bool reloadFromDisk(const QString &vaultRoot = QString());
    void retargetFile(const QString &newPath);

    void edit(qint64 pos, qint64 removeLength, const QString &insertText);
    bool undo();
    bool redo();

    void beginEditGroup();
    void endEditGroup();
    void cancelEditGroup();
    bool isEditGroupActive() const { return m_editGroupActive; }

    bool isModified() const
    {
        return m_undoIndex != m_savedIndex || (m_editGroupActive && !m_groupChanges.isEmpty());
    }
    bool canUndo() const { return !m_editGroupActive && m_undoIndex > 0; }
    bool canRedo() const { return !m_editGroupActive && m_undoIndex < m_undo.size(); }

    QString filePath() const { return m_path; }
    QString fileName() const;
    QString text() const { return m_buffer.toText(); }

    qint64 length() const { return m_buffer.length(); }
    int lineCount() const { return m_buffer.lineCount(); }
    int lineForOffset(qint64 offset) const { return m_buffer.lineForOffset(offset); }
    qint64 lineStart(int line) const { return m_buffer.lineStart(line); }
    qint64 lineEnd(int line) const { return m_buffer.lineEnd(line); }
    QString lineText(int line) const { return m_buffer.lineText(line); }
    QString slice(qint64 offset, qint64 length) const { return m_buffer.slice(offset, length); }

    QString encodingName() const { return TextCodec::label(m_encoding); }
    QString encodingId() const { return TextCodec::name(m_encoding); }
    bool hasBom() const { return m_bom; }
    QString lineEndingName() const;
    bool hasMixedLineEndings() const { return m_mixedLineEndings; }
    LineEnding lineEnding() const { return m_lineEnding; }
    bool isLargeFileMode() const { return m_largeFileMode; }
    qint64 effectiveLengthWithoutDataUris() const;

    int externalState() const { return static_cast<int>(m_externalState); }
    FileIO::ExternalState externalStateValue() const { return m_externalState; }
    void refreshExternalState();

    // Serializes the current buffer to the original encoding/EOL. Used by
    // save() and directly by tests.
    SaveOutcome serializeBytes(QByteArray *out, bool allowNormalizeMixed = false) const;

signals:
    void contentChanged();
    void contentInvalidatedFrom(qint64 offset);
    void documentReset();
    void modifiedChanged();
    void undoStateChanged();
    void metadataChanged();
    void externalStateChanged();

private:
    struct Change {
        qint64 pos = 0;
        QString removed;
        QString inserted;
    };

    struct EditEntry {
        QVector<Change> changes;
    };

    void resetFromDecoded(const QByteArray &originalBytes, const FileIO::FileIdentity &identity,
                          const QString &decodedText, TextCodec::Encoding encoding, bool bom);
    void analyzeAndNormalize(const QString &decodedText, QString *normalized);
    void applyPieceEdit(qint64 pos, qint64 removeLength, const QString &insertText);
    void rearmWatch();
    void setExternalState(FileIO::ExternalState state);
    void notifyAfterBufferChange();
    void trimUndoHistory();

    PieceTable m_buffer;
    QVector<EditEntry> m_undo;
    int m_undoIndex = 0;
    int m_savedIndex = 0;
    bool m_editGroupActive = false;
    QVector<Change> m_groupChanges;

    QString m_path;
    QByteArray m_originalBytes;
    TextCodec::Encoding m_encoding = TextCodec::Encoding::Utf8;
    bool m_bom = false;
    LineEnding m_lineEnding = LineEnding::Lf;
    bool m_mixedLineEndings = false;
    bool m_largeFileMode = false;
    mutable qint64 m_effectiveLengthCache = -1;
    mutable quint64 m_effectiveLengthSerial = 0;
    quint64 m_contentSerial = 1;

    FileIO::FileIdentity m_identity;
    FileIO::ExternalState m_externalState = FileIO::ExternalState::Unchanged;

    QFileSystemWatcher m_watcher;
    QTimer m_watchDebounce;
    bool m_watching = false;
};
