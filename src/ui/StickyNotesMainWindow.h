#ifndef STICKYNOTESMAINWINDOW_H
#define STICKYNOTESMAINWINDOW_H

#include "LanSyncManager.h"
#include "NoteTypes.h"
#include "StorageManager.h"
#include "WebSyncManager.h"

#include <QList>
#include <QMainWindow>
#include <QPair>
#include <QPointer>
#include <QSet>
#include <QString>

class FloatingAddButton;
class NoteCardWidget;
class ProjectPillSelector;
class SegmentedControl;
class TopIconButton;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QParallelAnimationGroup;
class QPropertyAnimation;
class QPushButton;
class QScrollArea;
class QThread;
class QVBoxLayout;

class StickyNotesMainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit StickyNotesMainWindow(const QString &overrideDataDir = QString(), QWidget *parent = nullptr);
    ~StickyNotesMainWindow() override;

    StorageManager *storageManager() { return &m_storage; }
    LanSyncManager *syncManager() { return &m_sync; }
    WebSyncManager *webSyncManager() { return &m_webSync; }

public slots:
    void switchProject(const QString &projectName);
    void refreshBoard();
    void createNewNote();
    void importMarkdownFiles(const QStringList &filePaths);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private slots:
    void onToggleSearch();
    void onToggleDarkMode();
    void onOpenThemeOverlay();
    void onOpenProjectSwitcher();
    void onOpenStorageLocationOverlay(bool isStartupOnboarding = false);
    void onOpenLanSyncOverlay();
    void onPickAndImportFiles();
    void handleCardClicked(const QString &noteId);
    void handleCardAction(const QString &noteId, int actionIdx);
    void handleCardTodoToggled(const QString &noteId, int sourceLineIdx);
    void handleCardLinkPillClicked(const QString &noteId);
    void openLightbox(const QString &absImagePath);
    void updateSyncIconState(LanSyncManager::SyncState state, const QString &summary);

private:
    void setupUi();
    void ensureSafeAreaConnected();
    void applyThemeStyles();
    void applyHeaderStyle();
    void reloadStorageWorkspace(bool refreshTheme);
    void beginThemeTransition();
    void setSearchVisible(bool visible);
    void updateResponsiveMargins();
    void relayoutGrid(bool force);
    void openPreviewOverlay(const QString &projectName, const QString &noteId);
    void openEditorOverlay(const QString &projectName, const QString &noteId);
    void openHistoryOverlay(const QString &projectName, const QString &noteId);
    void openExportOverlay(const QString &projectName, const QString &noteId);
    void confirmDeleteNote(const QString &projectName, const QString &noteId);
    void cloneNoteById(const QString &projectName, const QString &noteId);

    StorageManager m_storage;
    LanSyncManager m_sync;
    WebSyncManager m_webSync;
    QString m_currentProject;
    QList<NoteCardData> m_allCards;
    QList<NoteCardData> m_visibleCards;
    int m_filterMode = 0; // 0: all, 1: pinned, 2: with image
    int m_lastColumnCount = 0;
    int m_lastSubNarrow = -1;
    QSet<QString> m_shownIds;
    QPointer<QParallelAnimationGroup> m_flipGroup;
    QPointer<QPropertyAnimation> m_searchAnim;
    bool m_headerScrolled = false;
    bool m_searchOpen = false;
    bool m_safeMarginsConnected = false;
    bool m_hasOverrideDataDir = false;
    bool m_startupStoragePromptChecked = false;

    void startNextImportBatch();
    QThread *m_importThread = nullptr;
    QList<QPair<QString, QString>> m_pendingImports;

    QWidget *m_central = nullptr;
    QWidget *m_headerBar = nullptr;
    QHBoxLayout *m_headerOuterHBox = nullptr;
    QHBoxLayout *m_headerHBox = nullptr;
    ProjectPillSelector *m_projectSelector = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    TopIconButton *m_btnSearch = nullptr;
    TopIconButton *m_btnMoon = nullptr;
    TopIconButton *m_btnPalette = nullptr;
    TopIconButton *m_btnSync = nullptr;

    QScrollArea *m_scrollArea = nullptr;
    QWidget *m_scrollContent = nullptr;
    QHBoxLayout *m_boardOuterHBox = nullptr;
    QWidget *m_boardCenterContainer = nullptr;
    QGridLayout *m_subGrid = nullptr;
    QWidget *m_subTitleHost = nullptr;
    QWidget *m_filterHost = nullptr;
    QLabel *m_blueDot = nullptr;
    QLabel *m_subTitleLabel = nullptr;
    QLabel *m_countBadge = nullptr;
    SegmentedControl *m_filterSeg = nullptr;
    QPushButton *m_btnImportMd = nullptr;
    QWidget *m_gridHost = nullptr;
    QGridLayout *m_gridLayout = nullptr;
    FloatingAddButton *m_fabBtn = nullptr;
};

#endif // STICKYNOTESMAINWINDOW_H
