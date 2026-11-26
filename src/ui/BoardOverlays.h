#ifndef BOARDOVERLAYS_H
#define BOARDOVERLAYS_H

#include "InWindowModalOverlay.h"
#include "LanSyncManager.h"
#include "NoteTypes.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <functional>

class QCloseEvent;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QTextBrowser;
class QThread;
class QTimer;
class QUrl;
class QVBoxLayout;
class NoteEditor;
class SegmentedControl;
class StorageManager;
class TopIconButton;
class WebSyncManager;

// ============================================================================
// 1. Image Lightbox Overlay
// ============================================================================
class ImageLightboxOverlay : public InWindowModalOverlay
{
    Q_OBJECT

public:
    ImageLightboxOverlay(const QString &absImagePath, QWidget *parentWindow);
};

// ============================================================================
// 2. Project Switcher & Creator Overlay
// ============================================================================
class ProjectSwitcherOverlay : public InWindowModalOverlay
{
    Q_OBJECT

public:
    ProjectSwitcherOverlay(StorageManager *storage,
                           const QString &currentProject,
                           QWidget *parentWindow);

signals:
    void projectSelected(const QString &projectName);
    void projectRenamed(const QString &oldProject,
                        const QString &newProject,
                        const QStringList &movedNoteIds,
                        qint64 renamedMs);
    void projectDeleted(const QString &deletedProject,
                        const QString &fallbackProject,
                        const QStringList &deletedNoteIds,
                        qint64 deletedMs);
    void openDataDirRequested();
    void manageStorageRequested();
    void toastRequested(const QString &msg, bool isError);

private:
    void rebuildProjectList();

    StorageManager *m_storage = nullptr;
    QString m_currentProject;
    QString m_editingProject;
    QWidget *m_card = nullptr;
    QWidget *m_listHost = nullptr;
    QVBoxLayout *m_listVBox = nullptr;
};

// ============================================================================
// 3. Note Preview Detail Overlay
// ============================================================================
class NotePreviewOverlay : public InWindowModalOverlay
{
    Q_OBJECT

public:
    NotePreviewOverlay(StorageManager *storage,
                       LanSyncManager *sync,
                       const QString &projectName,
                       const QString &noteId,
                       QWidget *parentWindow);

signals:
    void noteUpdated(const QString &projectName, const QString &noteId);
    void historyRequested(const QString &projectName, const QString &noteId);
    void exportRequested(const QString &projectName, const QString &noteId);
    void editRequested(const QString &projectName, const QString &noteId);
    void deleteRequested(const QString &projectName, const QString &noteId);
    void imagePreviewRequested(const QString &absImagePath);
    void cloneRequested(const QString &projectName, const QString &noteId);
    void toastRequested(const QString &msg, bool isError);

private slots:
    void onAnchorClicked(const QUrl &url);

private:
    void reloadContent();
    QString buildMarkdownHtml(const QString &bodyMarkdown) const;

    StorageManager *m_storage = nullptr;
    LanSyncManager *m_sync = nullptr;
    QString m_projectName;
    QString m_noteId;
    bool m_isPinned = false;
    bool m_narrowLayout = false;
    int m_previewLimitChars = 64 * 1024;

    QLabel *m_titleLabel = nullptr;
    TopIconButton *m_btnPin = nullptr;
    QPushButton *m_btnCommits = nullptr;
    QTextBrowser *m_browser = nullptr;
    QWidget *m_linksContainer = nullptr;
    QVBoxLayout *m_linksVBox = nullptr;
    QWidget *m_attContainer = nullptr;
    QVBoxLayout *m_attVBox = nullptr;
};

// ============================================================================
// 4. Rich Toolbar Markdown Editor Overlay
// ============================================================================
class NoteEditorOverlay : public InWindowModalOverlay
{
    Q_OBJECT

public:
    NoteEditorOverlay(StorageManager *storage,
                      LanSyncManager *sync,
                      const QString &projectName,
                      const QString &noteId,
                      QWidget *parentWindow);
    ~NoteEditorOverlay() override;

    QString noteProject() const { return m_projectName; }
    QString noteId() const { return m_noteId; }

signals:
    void noteCommitted(const QString &projectName, const QString &noteId);
    void previewRequested(const QString &projectName, const QString &noteId);
    void filesDroppedRequested(const QStringList &filePaths);
    void imagePreviewRequested(const QString &absImagePath);
    void toastRequested(const QString &msg, bool isError);

protected:
    void closeEvent(QCloseEvent *event) override;

private slots:
    void saveAndClose();
    void saveAndPreview();
    void onEditorTextChanged();
    void onAutoSnapshot();
    void rebuildAttachmentChips();

private:
    bool saveToDisk(bool createSnapshot, bool notifySync);
    QString assembledMarkdown() const;
    void updatePinPillStyle();
    void toggleInlineDrawer(QWidget *drawer);
    void wrapSelection(const QString &prefix, const QString &suffix, const QString &placeholder);
    void insertLinePrefix(const QString &prefix);
    void pickAndInsertImage();
    void removeAssetReferences(const QString &assetName);

    StorageManager *m_storage = nullptr;
    LanSyncManager *m_sync = nullptr;
    QString m_projectName;
    QString m_noteId;
    QString m_initialContent;
    QString m_commitRemark;
    bool m_isPinned = false;
    bool m_initialPinned = false;
    bool m_savedOrClosing = false;
    bool m_narrowLayout = false;

    QPushButton *m_btnProjPill = nullptr;
    QPushButton *m_btnPinPill = nullptr;
    QPushButton *m_btnRemarkPill = nullptr;
    QWidget *m_projectDrawer = nullptr;
    QWidget *m_remarkDrawer = nullptr;
    QWidget *m_refDrawer = nullptr;
    QLineEdit *m_remarkEdit = nullptr;

    QLineEdit *m_titleEdit = nullptr;
    QLabel *m_lockBadge = nullptr;
    NoteEditor *m_editor = nullptr;
    QWidget *m_attachBar = nullptr;
    QLabel *m_attachCountLabel = nullptr;
    QPushButton *m_btnAttachAdd = nullptr;
    QScrollArea *m_attachScroll = nullptr;
    QHBoxLayout *m_attachLayout = nullptr;
    QStringList m_lastAttachmentAssets;
    bool m_attachmentsInitialized = false;
    QTimer *m_liveSyncTimer = nullptr;
    QTimer *m_snapshotTimer = nullptr;
    QTimer *m_attachDebounceTimer = nullptr;
    QThread *m_editorImportThread = nullptr;
};

// ============================================================================
// 5. Git-Style History Diff & 1-Click Rollback Overlay
// ============================================================================
class HistoryOverlay : public InWindowModalOverlay
{
    Q_OBJECT

public:
    HistoryOverlay(StorageManager *storage,
                   LanSyncManager *sync,
                   const QString &projectName,
                   const QString &noteId,
                   const QString &noteTitle,
                   QWidget *parentWindow);

signals:
    void noteRestored(const QString &projectName, const QString &noteId);
    void toastRequested(const QString &msg, bool isError);

private slots:
    void refreshDiffView();
    void onRestoreClicked();

private:
    void selectVersionIndex(int idx);

    StorageManager *m_storage = nullptr;
    LanSyncManager *m_sync = nullptr;
    QString m_projectName;
    QString m_noteId;
    QString m_currentContent;
    QList<HistoryVersion> m_versions; // newest first: idx 0 = latest
    QList<QPushButton *> m_versionCards;
    int m_selectedIndex = 0;
    bool m_compareWithLatest = false; // false = compare vs previous ver, true = vs latest ver

    QLabel *m_diffHeaderLabel = nullptr;
    QLabel *m_plusBadge = nullptr;
    QLabel *m_minusBadge = nullptr;
    SegmentedControl *m_compareSeg = nullptr;
    QPushButton *m_btnRestore = nullptr;
    QPlainTextEdit *m_diffEdit = nullptr;
};

// ============================================================================
// 6. Export & Local Save Overlay (.md / 2x PNG / clipboard / raw source)
// ============================================================================
class ExportOverlay : public InWindowModalOverlay
{
    Q_OBJECT

public:
    ExportOverlay(StorageManager *storage,
                  const QString &projectName,
                  const QString &noteId,
                  QWidget *parentWindow);

signals:
    void toastRequested(const QString &msg, bool isError);

private:
    QTextBrowser *m_previewBrowser = nullptr;
    QPlainTextEdit *m_rawEdit = nullptr;
    QPushButton *m_btnExpandRaw = nullptr;
    bool m_rawExpanded = false;
    bool m_rawLoaded = false;
};

// ============================================================================
// 7. Personalization Theme & Color Accent Overlay
// ============================================================================
class ThemeOverlay : public InWindowModalOverlay
{
    Q_OBJECT

public:
    ThemeOverlay(StorageManager *storage, QWidget *parentWindow);

signals:
    void themeChanged();
    void toastRequested(const QString &msg, bool isError);

private:
    void rebuildUi();

    StorageManager *m_storage = nullptr;
    QWidget *m_card = nullptr;
    QVBoxLayout *m_rootVBox = nullptr;
    QWidget *m_scrollHost = nullptr;
    QVBoxLayout *m_scrollVBox = nullptr;
};

// ============================================================================
// 8. Confirmation Overlay
// ============================================================================
class ConfirmOverlay : public InWindowModalOverlay
{
    Q_OBJECT

public:
    ConfirmOverlay(const QString &title,
                   const QString &message,
                   const QString &confirmText,
                   bool danger,
                   std::function<void()> onConfirm,
                   QWidget *parentWindow);
};

// ============================================================================
// 9. LAN & Vercel Web Sync Pairing / Status Overlay
// ============================================================================
class LanSyncOverlay : public InWindowModalOverlay
{
    Q_OBJECT

public:
    LanSyncOverlay(LanSyncManager *sync, WebSyncManager *webSync, QWidget *parentWindow);

signals:
    void toastRequested(const QString &msg, bool isError);

private slots:
    void refreshStatusAndPeers();
    void onApplyClicked();
    void refreshWebSyncStatus();
    void onApplyWebClicked();

private:
    LanSyncManager *m_sync = nullptr;
    WebSyncManager *m_webSync = nullptr;
    bool m_pendingEnabled = false;
    bool m_pendingWebEnabled = false;

    QWidget *m_lanPage = nullptr;
    QWidget *m_webPage = nullptr;

    QPushButton *m_toggleBtn = nullptr;
    QPushButton *m_btnSyncNow = nullptr;
    QLineEdit *m_deviceNameEdit = nullptr;
    QLineEdit *m_passwordEdit = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_warnLabel = nullptr;
    QListWidget *m_peerList = nullptr;

    QPushButton *m_webToggleBtn = nullptr;
    QPushButton *m_webBtnSyncNow = nullptr;
    QLineEdit *m_webUrlEdit = nullptr;
    QLineEdit *m_webPasswordEdit = nullptr;
    QLabel *m_webWarnLabel = nullptr;
    QLabel *m_webStatusLabel = nullptr;
};

// ============================================================================
// 10. Storage Location Guidance & Selection Overlay
// ============================================================================
class StorageLocationOverlay : public InWindowModalOverlay
{
    Q_OBJECT

public:
    StorageLocationOverlay(StorageManager *storage,
                           bool isStartupOnboarding,
                           QWidget *parentWindow);

signals:
    void storageLocationChanged(bool resetToDefault, bool needsWorkspaceReload);
    void toastRequested(const QString &msg, bool isError);

protected:
    void closeEvent(QCloseEvent *event) override;

private slots:
    void onPrimaryActionClicked();
    void onResetDefaultClicked();

private:
    void refreshDisplay();

    StorageManager *m_storage = nullptr;
    bool m_isStartupOnboarding = false;
    bool m_picking = false;
    QWidget *m_card = nullptr;
    QLabel *m_statusPill = nullptr;
    QLabel *m_pathValueLabel = nullptr;
    QLabel *m_detailHintLabel = nullptr;
    QPushButton *m_btnPick = nullptr;
    QPushButton *m_btnReset = nullptr;
    QPushButton *m_btnKeepDefault = nullptr;
};

#endif // BOARDOVERLAYS_H
