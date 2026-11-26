#ifndef STORAGEMANAGER_H
#define STORAGEMANAGER_H

#include "NoteTypes.h"

#include <QColor>
#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QStringList>

class QTextDocument;

class StorageEvents : public QObject
{
    Q_OBJECT

public:
    static StorageEvents *instance();

signals:
    void safFolderPickFinished(bool ok,
                               const QString &treeUri,
                               const QString &displayPath,
                               const QString &errorMsg);
    void safSyncFinished(bool ok,
                         bool dataChanged,
                         const QString &message);

private:
    explicit StorageEvents(QObject *parent = nullptr);
};

struct MarkdownRenderOptions
{
    QColor textPrimary = QColor(QStringLiteral("#0F172A"));
    QColor textMuted = QColor(QStringLiteral("#64748B"));
    QColor accent = QColor(QStringLiteral("#3B82F6"));
    QColor subtleBg = QColor(QStringLiteral("#EEF1F6"));
    QColor borderNormal = QColor(QStringLiteral("#E3E8F0"));
    QColor successColor = QColor(QStringLiteral("#10B981"));
    QColor cardBg = QColor(QStringLiteral("#FFFFFF"));
    bool skipImages = false;
    bool interactiveLinks = false;
    int maxImageLogicalWidth = 460;
    qreal imageDpr = 1.0;
    QString emptyFallback = QStringLiteral("（暂无正文内容）");
};

class StorageManager
{
public:
    explicit StorageManager(const QString &overrideRoot = QString());

    QString rootDir() const { return m_rootDir; }
    QString assetsDir() const;
    QString projectsDir() const;
    QString historyDir() const;

    // Storage folder management & Android SAF mirror
    static QString defaultRootDir();
    static QString configuredCustomRootDir();
    bool hasOverrideRoot() const { return m_hasOverrideRoot; }
    bool isUsingCustomStorage() const;
    static bool hasAcknowledgedStoragePrompt();
    static void setAcknowledgedStoragePrompt(bool acknowledged = true);
    QString displayStorageLocation() const;
    bool switchRootDirectory(const QString &targetDir,
                             bool resetToDefault = false,
                             QString *outError = nullptr);
    static QString androidSafTreeUri();
    static QString androidSafDisplayPath();
    bool isAndroidSafLinked() const;
    bool requestAndroidSafFolderPicker() const;
    void resetAndroidSafFolder() const;
    void startAndroidSafStartupSync() const;
    void startAndroidSafSync(bool isInitialLink = false) const;

    // Project & app state operations
    QStringList listProjects() const;
    QString currentProject() const;
    void setCurrentProject(const QString &project) const;
    bool darkBoardMode() const;
    void setDarkBoardMode(bool dark) const;
    int themeMode() const;
    void setThemeMode(int mode) const;
    int paletteIndex() const;
    void setPaletteIndex(int idx) const;
    QString accentHex() const;
    void setAccentHex(const QString &hex) const;

    // LAN sync settings persisted in _state.json
    bool syncEnabled() const;
    void setSyncEnabled(bool enabled) const;
    QString syncPassword() const;
    void setSyncPassword(const QString &password) const;
    QString deviceId() const;
    QString deviceName() const;
    void setDeviceName(const QString &name) const;

    // Web (Vercel) non-destructive missing-note sync settings in _state.json
    bool webSyncEnabled() const;
    void setWebSyncEnabled(bool enabled) const;
    QString webSyncUrl() const;
    void setWebSyncUrl(const QString &url) const;
    QString webSyncPassword() const;
    void setWebSyncPassword(const QString &password) const;

    bool createProject(const QString &project) const;
    bool renameProject(const QString &oldProject,
                       const QString &newProject,
                       QStringList *movedNoteIdsOut = nullptr,
                       qint64 *renamedMsOut = nullptr) const;
    bool deleteProject(const QString &project,
                       qint64 explicitDeletedMs = 0,
                       QStringList *deletedNoteIdsOut = nullptr) const;
    int projectNoteCount(const QString &project) const;
    static QString sanitizeName(const QString &raw);

    // Layout persistence (_layout.json)
    QHash<QString, NoteLayout> loadLayout(const QString &project) const;
    bool saveLayout(const QString &project, const QHash<QString, NoteLayout> &layouts) const;
    bool setNotePinned(const QString &project, const QString &noteId, bool pinned) const;
    bool isNotePinned(const QString &project, const QString &noteId) const;
    qint64 noteUpdatedMs(const QString &project, const QString &noteId) const;

    // Note CRUD
    QList<NoteInfo> listNotes(const QString &project) const;
    QList<NoteCardData> listNoteCards(const QString &project) const;
    QList<NoteLinkRef> relatedLinksForNote(const QString &project, const QString &noteId) const;
    QString generateNoteId() const;
    QString noteFilePath(const QString &project, const QString &noteId) const;
    QString readNote(const QString &project, const QString &noteId) const;
    QString readNoteHead(const QString &project, const QString &noteId, qint64 maxBytes = 65536) const;
    bool writeNote(const QString &project,
                   const QString &noteId,
                   const QString &content,
                   qint64 explicitUpdatedMs = 0) const;
    QString cloneNote(const QString &project, const QString &sourceNoteId) const;
    bool moveNoteProject(const QString &fromProject, const QString &toProject, const QString &noteId) const;
    bool deleteNote(const QString &project,
                    const QString &noteId,
                    qint64 explicitDeletedMs = 0) const;
    bool toggleTodoAtLine(const QString &project, const QString &noteId, int lineIndex) const;

    static QString extractTitle(const QString &content, const QString &fallbackId);
    static QPair<QString, QString> splitTitleAndBody(const QString &rawMarkdown);
    static QString joinTitleAndBody(const QString &title, const QString &body);

    // Global deduplicated asset pool (SHA-1)
    QString saveImageToPool(const QImage &image) const;
    QString importImageFileToPool(const QString &localFilePath) const;
    QString resolveAssetPath(const QString &relPath) const;
    QString resolveAssetFileNamePath(const QString &fileName) const;
    static QStringList extractAssetNames(const QString &content);
    QByteArray readAssetBytes(const QString &fileName) const;
    bool saveAssetBytesIfMissing(const QString &fileName, const QByteArray &data) const;

    // .history/<note_id>/ snapshots (max 20)
    QString historyDirForNote(const QString &noteId) const;
    bool saveSnapshotIfChanged(const QString &noteId,
                               const QString &content,
                               const QString &commitMessage = QString()) const;
    QStringList listSnapshots(const QString &noteId) const; // newest first
    QList<HistoryVersion> listHistoryVersions(const QString &noteId) const; // newest first
    QString readSnapshot(const QString &noteId, const QString &fileName) const;
    bool restoreSnapshot(const QString &project, const QString &noteId, const QString &fileName) const;
    static QList<DiffLine> buildSnapshotDiff(const QString &fromContent, const QString &toContent);

    // Import & Export
    static constexpr qint64 kMaxImportBytes = 16 * 1024 * 1024;
    static QString decodeTextAuto(const QByteArray &rawBytes);
    static QString readExternalTextFile(const QString &filePath, QString *outErrorReason = nullptr);
    QString buildMarkdownHtml(const QString &markdown, const MarkdownRenderOptions &opt) const;
    void registerMarkdownResources(QTextDocument *doc, const QString &markdown, const MarkdownRenderOptions &opt) const;
    QString importMarkdownOrText(const QString &filePath, const QString &project) const;
    QString importMarkdownOrTextDetailed(const QString &filePath,
                                         const QString &project,
                                         QString *outErrorReason = nullptr) const;
    bool exportMarkdown(const QString &content, const QString &destMdFilePath) const;
    bool exportLongPng(const QString &content, bool darkMode, const QColor &accent, const QString &destPngFilePath) const;
    bool exportLongPngToClipboard(const QString &content, bool darkMode, const QColor &accent) const;

    // LAN Sync helpers
    QList<SyncNoteMeta> allSyncMeta() const;
    QList<SyncTombstone> loadTombstones() const;
    QList<SyncProjectTombstone> loadProjectTombstones() const;
    static bool isSafeSyncProjectName(const QString &raw);
    static bool isSafeSyncNoteId(const QString &raw);
    bool applyMissingNoteOnly(const QString &project,
                              const QString &noteId,
                              const QString &content,
                              qint64 updatedMs,
                              bool pinned) const;
    bool applyRemoteNote(const QString &project,
                         const QString &noteId,
                         const QString &content,
                         qint64 updatedMs,
                         bool pinned) const;
    bool applyRemoteDelete(const QString &project,
                           const QString &noteId,
                           qint64 deletedMs) const;
    bool applyRemoteDeleteProject(const QString &project,
                                  qint64 deletedMs) const;

private:
    void ensureBaseStructure();
    QJsonObject readStateObject() const;
    bool writeStateObject(const QJsonObject &obj) const;
    bool recordTombstone(const QString &project, const QString &noteId, qint64 deletedMs) const;
    bool clearTombstone(const QString &project, const QString &noteId) const;
    bool recordProjectTombstone(const QString &project, qint64 deletedMs) const;
    bool clearProjectTombstone(const QString &project) const;
    qint64 projectTombstoneMs(const QString &project) const;
    qint64 projectTouchMs(const QString &project) const;
    void recordProjectTouch(const QString &project, qint64 touchMs) const;
    void clearProjectTouch(const QString &project) const;
    qint64 latestProjectActivityMs(const QString &project) const;
    QImage renderLongPngImage(const QString &content, bool darkMode, const QColor &accent) const;
    static bool isValidUtf8(const QByteArray &data);
    static QByteArray sha1Hex(const QByteArray &data);
    static QString cleanPreviewText(const QString &line);
    bool canUseAndroidSafMirror() const;
    void safNotifyPutRel(const QString &relPath) const;
    void safNotifyEnsureDir(const QString &relDir) const;
    void safNotifyDeleteRel(const QString &relPath) const;
    void safNotifyRenameProject(const QString &oldProj, const QString &newProj) const;

    QString m_rootDir;
    bool m_hasOverrideRoot = false;
    bool m_allowSafMirror = false;
};

#endif // STORAGEMANAGER_H
