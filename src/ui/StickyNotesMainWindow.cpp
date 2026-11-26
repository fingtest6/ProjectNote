#include "StickyNotesMainWindow.h"

#include "BoardOverlays.h"
#include "BoardWidgets.h"
#include "NoteCardWidget.h"
#include "ThemeTokens.h"
#include "UiFx.h"

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputMethod>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPalette>
#include <QParallelAnimationGroup>
#include <QPixmapCache>
#include <QPointer>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QShowEvent>
#include <QStyleHints>
#include <QThread>
#include <QTimer>
#include <QToolTip>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>
#include <memory>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#include <windows.h>
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#endif

namespace {

bool isDocPath(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == QLatin1String("md") || ext == QLatin1String("markdown") || ext == QLatin1String("txt");
}

bool isImgPath(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == QLatin1String("png") || ext == QLatin1String("jpg")
           || ext == QLatin1String("jpeg") || ext == QLatin1String("bmp")
           || ext == QLatin1String("webp") || ext == QLatin1String("gif");
}

} // namespace

StickyNotesMainWindow::StickyNotesMainWindow(const QString &overrideDataDir, QWidget *parent)
    : QMainWindow(parent)
    , m_storage(overrideDataDir)
    , m_sync(&m_storage, 45454, 45455, this)
    , m_webSync(&m_storage, this)
    , m_currentProject(m_storage.currentProject())
    , m_hasOverrideDataDir(!overrideDataDir.trimmed().isEmpty())
{
    ThemeTokens &t = ThemeTokens::instance();
    t.applyThemeMode(m_storage.themeMode());
    const QString savedHex = m_storage.accentHex();
    if (!savedHex.isEmpty() && QColor(savedHex).isValid())
        t.applyCustomColor(QColor(savedHex));
    else
        t.applyPaletteIndex(m_storage.paletteIndex());

    if (!QApplication::windowIcon().isNull()) {
        setWindowIcon(QApplication::windowIcon());
    } else {
        QIcon icon;
        icon.addFile(QStringLiteral(":/icons/app_icon_32.png"), QSize(32, 32));
        icon.addFile(QStringLiteral(":/icons/app_icon_64.png"), QSize(64, 64));
        icon.addFile(QStringLiteral(":/icons/app_icon_128.png"), QSize(128, 128));
        icon.addFile(QStringLiteral(":/icons/app_icon_256.png"), QSize(256, 256));
        if (!icon.isNull())
            setWindowIcon(icon);
    }

    setWindowTitle(QStringLiteral("项目便签 - %1").arg(m_currentProject));
#ifdef Q_OS_ANDROID
    // Disable QMainWindow's automatic safe-area contentsMargins (enabled by default in Qt 6.12):
    // m_headerBar / m_boardOuterHBox / overlays already apply Android edge-to-edge insets explicitly,
    // so keeping WA_ContentsMarginsRespectsSafeArea=true double-insets m_central and exposes #F4F6FA above the header.
    setAttribute(Qt::WA_ContentsMarginsRespectsSafeArea, false);
    setWindowFlag(Qt::ExpandedClientAreaHint, true);
    setWindowFlag(Qt::NoTitleBarBackgroundHint, true);
    setMinimumSize(300, 440);
#else
    resize(1240, 820);
    setMinimumSize(360, 440);
#endif
    setAcceptDrops(true);

    setupUi();
    applyThemeStyles();
    refreshBoard();

    if (QGuiApplication::styleHints()) {
        connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this]() {
            ThemeTokens &tk = ThemeTokens::instance();
            if (tk.themeMode == ThemeTokens::SystemMode) {
                beginThemeTransition();
                tk.applyThemeMode(ThemeTokens::SystemMode);
                applyThemeStyles();
                relayoutGrid(true);
            }
        });
    }

    // Keyboard shortcuts
    auto *scNew = new QShortcut(QKeySequence::New, this);
    connect(scNew, &QShortcut::activated, this, &StickyNotesMainWindow::createNewNote);
    auto *scFind = new QShortcut(QKeySequence::Find, this);
    connect(scFind, &QShortcut::activated, this, [this]() {
        if (!m_searchOpen)
            setSearchVisible(true);
        else
            m_searchEdit->setFocus();
    });

    connect(&m_sync, &LanSyncManager::stateChanged, this, &StickyNotesMainWindow::updateSyncIconState);
    connect(&m_sync, &LanSyncManager::remoteDataChanged, this,
            [this](const QString &proj, const QString &) {
                const QStringList projects = m_storage.listProjects();
                if (!projects.contains(m_currentProject)) {
                    const QString nextProj = m_storage.currentProject();
                    if (!nextProj.isEmpty() && nextProj != m_currentProject) {
                        switchProject(nextProj);
                        return;
                    }
                }
                if (proj.isEmpty() || proj == m_currentProject)
                    refreshBoard();
            });
    connect(&m_sync, &LanSyncManager::syncNotice, this, [this](const QString &msg) {
        ToastOverlay::showMessage(this, msg, false);
    });

    connect(&m_webSync, &WebSyncManager::stateChanged, this, [this](WebSyncManager::SyncState, const QString &) {
        updateSyncIconState(m_sync.state(), m_sync.statusSummary());
    });
    connect(&m_webSync, &WebSyncManager::remoteDataChanged, this, [this](const QStringList &changedProjects) {
        if (changedProjects.isEmpty() || changedProjects.contains(m_currentProject))
            refreshBoard();
    });
    connect(&m_webSync, &WebSyncManager::syncNotice, this, [this](const QString &msg, bool isErr) {
        ToastOverlay::showMessage(this, msg, isErr);
    });

    connect(StorageEvents::instance(), &StorageEvents::safSyncFinished, this,
            [this](bool ok, bool dataChanged, const QString &message) {
                if (dataChanged)
                    reloadStorageWorkspace(true);
                if (!message.isEmpty())
                    ToastOverlay::showMessage(this, message, !ok);
            });
    if (!m_hasOverrideDataDir)
        m_storage.startAndroidSafStartupSync();

    m_sync.startIfEnabled();
    m_webSync.startIfEnabled();
    updateSyncIconState(m_sync.state(), m_sync.statusSummary());
}

StickyNotesMainWindow::~StickyNotesMainWindow()
{
    m_pendingImports.clear();
    if (m_importThread) {
        m_importThread->requestInterruption();
        m_importThread->wait();
        delete m_importThread;
        m_importThread = nullptr;
    }
    m_sync.stop();
    m_webSync.stop();
    QPixmapCache::clear();
}

void StickyNotesMainWindow::setupUi()
{
    m_central = new QWidget(this);
    m_central->setObjectName(QStringLiteral("boardCanvas"));
    setCentralWidget(m_central);

    auto *rootVBox = new QVBoxLayout(m_central);
    rootVBox->setContentsMargins(0, 0, 0, 0);
    rootVBox->setSpacing(0);

    // 1. Top 64px navigation header (960px max width centered)
    m_headerBar = new QWidget(m_central);
    m_headerBar->setObjectName(QStringLiteral("topHeaderBar"));
    m_headerBar->setFixedHeight(64);
    m_headerOuterHBox = new QHBoxLayout(m_headerBar);
    m_headerOuterHBox->setContentsMargins(24, 0, 24, 0);
    m_headerOuterHBox->setSpacing(0);

    auto *headerInner = new QWidget(m_headerBar);
    headerInner->setMaximumWidth(960);
    headerInner->setAutoFillBackground(false);
    m_headerHBox = new QHBoxLayout(headerInner);
    m_headerHBox->setContentsMargins(0, 0, 0, 0);
    m_headerHBox->setSpacing(6);

    m_projectSelector = new ProjectPillSelector(headerInner);
    m_projectSelector->setProjectName(m_currentProject);
    connect(m_projectSelector, &QPushButton::clicked, this, &StickyNotesMainWindow::onOpenProjectSwitcher);
    m_headerHBox->addWidget(m_projectSelector);
    m_headerHBox->addStretch(1);

    m_searchEdit = new QLineEdit(headerInner);
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索标题或内容...  (Esc 关闭)"));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setMinimumWidth(0);
    m_searchEdit->setMaximumWidth(0);
    m_searchEdit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_searchEdit->setFixedHeight(34);
    m_searchEdit->hide();
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this]() { relayoutGrid(true); });
    auto *scEsc = new QShortcut(QKeySequence(Qt::Key_Escape), m_searchEdit, nullptr, nullptr, Qt::WidgetShortcut);
    connect(scEsc, &QShortcut::activated, this, [this]() { setSearchVisible(false); });
    m_headerHBox->addWidget(m_searchEdit);

    m_btnSearch = new TopIconButton(VectorIcons::Search, false, QStringLiteral("搜索过滤便签 (Ctrl+F)"), headerInner);
    m_btnMoon = new TopIconButton(ThemeTokens::instance().isDark ? VectorIcons::Sun : VectorIcons::Moon, false,
                                  QStringLiteral("快速切换深 / 浅色模式"), headerInner);
    m_btnPalette = new TopIconButton(VectorIcons::Palette, false, QStringLiteral("个性化主题与色彩"), headerInner);
    m_btnSync = new TopIconButton(VectorIcons::Sync, false, QStringLiteral("多端安全同步配置（局域网 / Vercel 网页端）"), headerInner);

    connect(m_btnSearch, &QPushButton::clicked, this, &StickyNotesMainWindow::onToggleSearch);
    connect(m_btnMoon, &QPushButton::clicked, this, &StickyNotesMainWindow::onToggleDarkMode);
    connect(m_btnPalette, &QPushButton::clicked, this, &StickyNotesMainWindow::onOpenThemeOverlay);
    connect(m_btnSync, &QPushButton::clicked, this, &StickyNotesMainWindow::onOpenLanSyncOverlay);

    m_headerHBox->addWidget(m_btnSearch);
    m_headerHBox->addWidget(m_btnMoon);
    m_headerHBox->addWidget(m_btnPalette);
    m_headerHBox->addWidget(m_btnSync);

    m_headerOuterHBox->addWidget(headerInner);
    rootVBox->addWidget(m_headerBar);

    // 2. Main scrollable board (960px centered equal-height card grid)
    m_scrollArea = new QScrollArea(m_central);
    m_scrollArea->setObjectName(QStringLiteral("boardScrollArea"));
    m_scrollArea->setFrameShape(QFrame::NoFrame);
    m_scrollArea->setWidgetResizable(true);
    m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
#ifdef Q_OS_ANDROID
    m_scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
#endif
    m_scrollArea->viewport()->setAutoFillBackground(false);
    m_scrollArea->setStyleSheet(QStringLiteral("QScrollArea#boardScrollArea { background: transparent; border: none; }"));
    UiFx::enableKineticScroll(m_scrollArea, false, true);
    connect(m_scrollArea->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int v) {
        const bool scrolled = v > 2;
        if (scrolled != m_headerScrolled) {
            m_headerScrolled = scrolled;
            applyHeaderStyle();
        }
    });

    m_scrollContent = new QWidget(m_scrollArea);
    m_scrollContent->setAutoFillBackground(false);
    m_boardOuterHBox = new QHBoxLayout(m_scrollContent);
    m_boardOuterHBox->setContentsMargins(24, 24, 24, 80);
    m_boardOuterHBox->setSpacing(0);

    m_boardCenterContainer = new QWidget(m_scrollContent);
    m_boardCenterContainer->setMaximumWidth(960);
    m_boardCenterContainer->setAutoFillBackground(false);
    auto *boardVBox = new QVBoxLayout(m_boardCenterContainer);
    boardVBox->setContentsMargins(0, 0, 0, 0);
    boardVBox->setSpacing(14);

    // Sub-header row (responsive: single row on desktop >= 580px, clean 2 rows on mobile < 580px)
    m_subGrid = new QGridLayout();
    m_subGrid->setContentsMargins(4, 0, 4, 0);
    m_subGrid->setHorizontalSpacing(8);
    m_subGrid->setVerticalSpacing(0);

    m_subTitleHost = new QWidget(m_boardCenterContainer);
    m_subTitleHost->setAutoFillBackground(false);
    auto *titleRow = new QHBoxLayout(m_subTitleHost);
    titleRow->setContentsMargins(0, 0, 0, 0);
    titleRow->setSpacing(6);

    m_blueDot = new QLabel(QStringLiteral("●"), m_subTitleHost);
    m_subTitleLabel = new QLabel(m_currentProject, m_subTitleHost);
    m_subTitleLabel->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    m_countBadge = new QLabel(QStringLiteral("0"), m_subTitleHost);
    m_countBadge->setAlignment(Qt::AlignCenter);
    m_countBadge->setFixedHeight(20);
    m_countBadge->setMinimumWidth(24);
    titleRow->addWidget(m_blueDot);
    titleRow->addWidget(m_subTitleLabel);
    titleRow->addWidget(m_countBadge);

    m_filterHost = new QWidget(m_boardCenterContainer);
    m_filterHost->setAutoFillBackground(false);
    auto *filterRow = new QHBoxLayout(m_filterHost);
    filterRow->setContentsMargins(0, 0, 0, 0);
    filterRow->setSpacing(0);

    m_filterSeg = new SegmentedControl({QStringLiteral("全部"), QStringLiteral("置顶"), QStringLiteral("含图")}, m_filterHost);
    m_filterSeg->setToolTip(QStringLiteral("按类型筛选便签"));
    connect(m_filterSeg, &SegmentedControl::currentChanged, this, [this](int mode) {
        m_filterMode = mode;
        relayoutGrid(true);
    });
    filterRow->addWidget(m_filterSeg);

    m_btnImportMd = new QPushButton(QStringLiteral("导入 .md"), m_boardCenterContainer);
    m_btnImportMd->setCursor(Qt::PointingHandCursor);
    m_btnImportMd->setFixedSize(104, 32);
    m_btnImportMd->setIconSize(QSize(16, 16));
    m_btnImportMd->setToolTip(QStringLiteral("导入 Markdown / 文本文件（也可直接拖入窗口）"));
    UiFx::setRippleRadius(m_btnImportMd, 16);
    UiFx::attachRipple(m_btnImportMd);
    connect(m_btnImportMd, &QPushButton::clicked, this, &StickyNotesMainWindow::onPickAndImportFiles);

    boardVBox->addLayout(m_subGrid);

    m_gridHost = new QWidget(m_boardCenterContainer);
    m_gridHost->setAutoFillBackground(false);
    m_gridHost->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_gridLayout = new QGridLayout(m_gridHost);
    m_gridLayout->setContentsMargins(0, 0, 0, 0);
    m_gridLayout->setHorizontalSpacing(12);
    m_gridLayout->setVerticalSpacing(8);
    boardVBox->addWidget(m_gridHost);
    boardVBox->addStretch(1);

    m_boardOuterHBox->addWidget(m_boardCenterContainer);
    UiFx::attachTransparentScrollWidget(m_scrollArea, m_scrollContent, false, true);
    rootVBox->addWidget(m_scrollArea, 1);

    // 3. Floating circular + action button
    m_fabBtn = new FloatingAddButton(this);
    connect(m_fabBtn, &QPushButton::clicked, this, &StickyNotesMainWindow::createNewNote);
}

void StickyNotesMainWindow::beginThemeTransition()
{
    CrossfadeOverlay::start(this, 320);
}

void StickyNotesMainWindow::applyHeaderStyle()
{
    const ThemeTokens &t = ThemeTokens::instance();
    const QColor border = m_headerScrolled ? t.borderStrong() : t.borderNormal();
    m_headerBar->setStyleSheet(QStringLiteral(
        "QWidget#topHeaderBar { background-color: %1; border-bottom: 1px solid %2; }")
        .arg(t.bgSurface().name(), border.name()));
}

void StickyNotesMainWindow::ensureSafeAreaConnected()
{
    if (m_safeMarginsConnected)
        return;
    auto resyncChromeAndModals = [this]() {
        updateResponsiveMargins();
        relayoutGrid(false);
        for (auto *ov : findChildren<InWindowModalOverlay *>()) {
            if (ov->isVisible()) {
                QResizeEvent re(ov->size(), ov->size());
                QApplication::sendEvent(ov, &re);
            }
        }
        for (auto *to : findChildren<ToastOverlay *>()) {
            if (to->isVisible())
                to->reposition();
        }
    };

    if (QWindow *wh = windowHandle()) {
        m_safeMarginsConnected = true;
        connect(wh, &QWindow::safeAreaMarginsChanged, this, [resyncChromeAndModals](const QMargins &) {
            resyncChromeAndModals();
        });
        if (QInputMethod *im = QGuiApplication::inputMethod()) {
            auto scheduleImeResync = [this]() {
                updateResponsiveMargins();
                for (auto *to : findChildren<ToastOverlay *>()) {
                    if (to->isVisible())
                        to->reposition();
                }
                QPointer<StickyNotesMainWindow> self(this);
                auto delayed = [self]() {
                    if (!self)
                        return;
                    self->updateResponsiveMargins();
                    for (auto *to : self->findChildren<ToastOverlay *>()) {
                        if (to->isVisible())
                            to->reposition();
                    }
                };
                QTimer::singleShot(80, this, delayed);
                QTimer::singleShot(220, this, delayed);
            };
            connect(im, &QInputMethod::visibleChanged, this, scheduleImeResync);
            connect(im, &QInputMethod::keyboardRectangleChanged, this, scheduleImeResync);
        }
    }
}

void StickyNotesMainWindow::applyThemeStyles()
{
    const ThemeTokens &t = ThemeTokens::instance();

#ifdef Q_OS_WIN
    if (HWND hwnd = reinterpret_cast<HWND>(winId())) {
        const BOOL dark = t.isDark ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    }
#endif

    // Ensure top-level window + canvas paint t.bgCanvas() edge-to-edge behind cutouts/system bars on Android
    QPalette winPal = palette();
    winPal.setColor(QPalette::Window, t.bgCanvas());
    setPalette(winPal);
    setAutoFillBackground(true);
#ifdef Q_OS_ANDROID
    UiFx::syncAndroidSystemBars(t.isDark, t.bgCanvas());
#endif

    // Use ID selector #boardCanvas (NEVER bare QWidget { ... }) so child popup QToolTip never inherits broken black box
    m_central->setPalette(winPal);
    m_central->setAutoFillBackground(true);
    m_central->setStyleSheet(QStringLiteral("QWidget#boardCanvas { background-color: %1; }").arg(t.bgCanvas().name()));

    QPalette tipPal = QToolTip::palette();
    tipPal.setColor(QPalette::ToolTipBase, t.bgElevated());
    tipPal.setColor(QPalette::ToolTipText, t.textPrimary());
    tipPal.setColor(QPalette::Window, t.bgElevated());
    tipPal.setColor(QPalette::WindowText, t.textPrimary());
    QToolTip::setPalette(tipPal);
    if (qApp) {
        const QColor sbThumb = UiFx::withAlpha(t.textMuted(), t.isDark ? 90 : 75);
        const QColor sbHover = UiFx::withAlpha(t.textMuted(), t.isDark ? 150 : 130);
        qApp->setStyleSheet(QStringLiteral(
            "QToolTip { background-color: %1; color: %2; border: 1px solid %3; "
            "border-radius: 8px; padding: 5px 10px; font-size: 11px; }"
            "QScrollBar:vertical { background: transparent; width: 7px; margin: 4px 1px; }"
            "QScrollBar::handle:vertical { background: %4; border-radius: 3px; min-height: 28px; }"
            "QScrollBar::handle:vertical:hover { background: %5; }"
            "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical, "
            "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; height: 0px; }"
            "QScrollBar:horizontal { background: transparent; height: 7px; margin: 1px 4px; }"
            "QScrollBar::handle:horizontal { background: %4; border-radius: 3px; min-width: 28px; }"
            "QScrollBar::handle:horizontal:hover { background: %5; }"
            "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal, "
            "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: none; width: 0px; }")
            .arg(t.bgElevated().name(), t.textPrimary().name(), t.borderStrong().name(),
                 sbThumb.name(QColor::HexArgb), sbHover.name(QColor::HexArgb)));
    }

    // Apply AFTER qApp->setStyleSheet so StyleChange repolish does not reset viewport autoFillBackground
    if (m_scrollArea) {
        m_scrollArea->setStyleSheet(QStringLiteral("QScrollArea#boardScrollArea { background-color: %1; border: none; }")
                                        .arg(t.bgCanvas().name()));
        if (QWidget *vp = m_scrollArea->viewport()) {
            QPalette vpPal = vp->palette();
            vpPal.setColor(QPalette::Window, t.bgCanvas());
            vp->setPalette(vpPal);
            vp->setStyleSheet(QStringLiteral("QWidget#%1 { background-color: %2; border: none; }")
                                  .arg(vp->objectName().isEmpty() ? QStringLiteral("fxScrollViewport") : vp->objectName(),
                                       t.bgCanvas().name()));
            vp->setAutoFillBackground(true);
        }
    }

    applyHeaderStyle();
    m_blueDot->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; background: transparent;").arg(t.accent.name()));
    m_subTitleLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 15px; font-weight: bold; background: transparent;")
                                       .arg(t.textPrimary().name()));
    m_countBadge->setStyleSheet(QStringLiteral(
        "background: %1; color: %2; border-radius: 10px; font-size: 11px; font-weight: bold; padding: 0 8px;")
        .arg(t.accentSoftBg().name(), t.accent.name()));

    m_btnImportMd->setIcon(VectorIcons::icon(VectorIcons::FileText, t.accent, 14, devicePixelRatioF()));
    m_btnImportMd->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; border: 1px solid %2; border-radius: 15px; color: %3; font-size: 12px; font-weight: 600; padding: 0 12px; }"
        "QPushButton:hover { background: %4; border-color: %5; color: %5; }")
        .arg(t.bgSurface().name(), t.borderNormal().name(), t.textPrimary().name(), t.bgSubtle().name(), t.accent.name()));
    UiFx::setRippleColor(m_btnImportMd, t.accent);

    m_searchEdit->setStyleSheet(QStringLiteral(
        "QLineEdit { background: %1; border: 1px solid %2; border-radius: 17px; padding: 0 14px; color: %3; font-size: 12px; }"
        "QLineEdit:hover { border-color: %4; }"
        "QLineEdit:focus { border: 1.5px solid %5; background: %6; }")
        .arg(t.bgCanvas().name(), t.borderNormal().name(), t.textPrimary().name(),
             t.borderStrong().name(), t.accent.name(), t.bgSurface().name()));

    m_btnMoon->setIconType(t.isDark ? VectorIcons::Sun : VectorIcons::Moon, true);
    m_btnMoon->setCustomColor(t.isDark ? QColor(QStringLiteral("#FBBF24")) : QColor());
    m_btnPalette->setUseAccent(false);
    m_btnSearch->setUseAccent(m_searchOpen);

    m_projectSelector->update();
    if (m_filterSeg)
        m_filterSeg->update();
    m_btnSearch->update();
    m_btnMoon->update();
    m_btnPalette->update();
    m_btnSync->update();
    m_fabBtn->update();
    update();
}

void StickyNotesMainWindow::updateResponsiveMargins()
{
    const QMargins safe = UiFx::safeAreaMargins(this);
    const QMargins headerSafe = UiFx::headerSafeAreaMargins(this);
    const bool landscapeCutout = (width() > height());
    const int availW = qMax(260, width() - (landscapeCutout ? (safe.left() + safe.right()) : 0));
    const bool isMobileNarrow = (availW < 760);
    const bool compactHeader = (availW < 600);
    const int headerSidePad = isMobileNarrow ? 14 : qBound(24, (availW - 960) / 2, 480);
    const int boardSidePad = isMobileNarrow ? 8 : headerSidePad;
    const int headerBaseH = isMobileNarrow ? 54 : 64;

    if (m_headerBar)
        m_headerBar->setFixedHeight(headerBaseH + headerSafe.top());
    if (m_headerOuterHBox)
        m_headerOuterHBox->setContentsMargins(headerSafe.left() + headerSidePad, headerSafe.top(),
                                              headerSafe.right() + headerSidePad, 0);
    if (m_headerHBox)
        m_headerHBox->setSpacing(compactHeader ? 3 : 6);
    if (m_projectSelector) {
        m_projectSelector->setCompact(availW < 380);
        m_projectSelector->setVisible(!(compactHeader && m_searchOpen));
    }
    if (m_searchEdit && m_searchOpen && !m_searchAnim) {
        const int targetW = compactHeader ? qMax(120, availW - headerSidePad * 2 - 4 * 40 - 8) : 230;
        m_searchEdit->setMaximumWidth(targetW);
    }
    if (m_subTitleLabel)
        m_subTitleLabel->setMaximumWidth(isMobileNarrow ? qMax(96, availW - 180) : 420);

    const int subNarrow = (availW < 580) ? 1 : 0;
    if (m_subGrid) {
        const int subSide = isMobileNarrow ? 6 : 4;
        m_subGrid->setContentsMargins(subSide, 0, subSide, 0);
    }
    if (m_boardCenterContainer && m_boardCenterContainer->layout())
        m_boardCenterContainer->layout()->setSpacing(isMobileNarrow ? 10 : 14);
    if (m_gridLayout)
        m_gridLayout->setVerticalSpacing(isMobileNarrow ? 2 : 8);
    if (m_subGrid && subNarrow != m_lastSubNarrow) {
        m_lastSubNarrow = subNarrow;
        while (QLayoutItem *item = m_subGrid->takeAt(0))
            delete item;
        for (int c = 0; c < 4; ++c)
            m_subGrid->setColumnStretch(c, 0);

        if (subNarrow == 1) {
            m_subGrid->setVerticalSpacing(6);
            m_subGrid->addWidget(m_subTitleHost, 0, 0, Qt::AlignLeft | Qt::AlignVCenter);
            m_subGrid->setColumnStretch(1, 1);
            m_subGrid->addWidget(m_btnImportMd, 0, 2, Qt::AlignRight | Qt::AlignVCenter);
            m_subGrid->addWidget(m_filterHost, 1, 0, 1, 3, Qt::AlignLeft | Qt::AlignVCenter);
        } else {
            m_subGrid->setVerticalSpacing(0);
            m_subGrid->addWidget(m_subTitleHost, 0, 0, Qt::AlignLeft | Qt::AlignVCenter);
            m_subGrid->addWidget(m_filterHost, 0, 1, Qt::AlignLeft | Qt::AlignVCenter);
            m_subGrid->setColumnStretch(2, 1);
            m_subGrid->addWidget(m_btnImportMd, 0, 3, Qt::AlignRight | Qt::AlignVCenter);
        }
    }

    const int imeBottom = UiFx::imeBottomInset(this);
    const int bLeft = (landscapeCutout ? safe.left() : 0) + boardSidePad;
    const int bRight = (landscapeCutout ? safe.right() : 0) + boardSidePad;
    m_boardOuterHBox->setContentsMargins(
        bLeft,
        isMobileNarrow ? 12 : 24,
        bRight,
        qMax(82, 62 + qMax(safe.bottom(), imeBottom)));
    if (m_fabBtn) {
        m_fabBtn->setCompact(isMobileNarrow);
        const int fabRightPad = isMobileNarrow ? 8 : 20;
        const int fabBottomPad = isMobileNarrow ? 10 : 20;
        const int fabSafeRight = landscapeCutout ? safe.right() : 0;
        m_fabBtn->move(width() - fabSafeRight - m_fabBtn->width() - fabRightPad,
                       height() - safe.bottom() - m_fabBtn->height() - fabBottomPad);
        m_fabBtn->raise();
    }
}

void StickyNotesMainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    updateResponsiveMargins();
    relayoutGrid(false);
}

void StickyNotesMainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    ensureSafeAreaConnected();
    updateResponsiveMargins();
    relayoutGrid(m_shownIds.isEmpty());
#ifdef Q_OS_ANDROID
    UiFx::syncAndroidSystemBars(ThemeTokens::instance().isDark, ThemeTokens::instance().bgCanvas());
    QPointer<StickyNotesMainWindow> self(this);
    auto resync = [self]() {
        if (!self)
            return;
        self->updateResponsiveMargins();
        self->relayoutGrid(false);
    };
    QTimer::singleShot(100, this, resync);
    QTimer::singleShot(300, this, resync);
    QTimer::singleShot(600, this, resync);
#endif
    if (!m_startupStoragePromptChecked && !m_hasOverrideDataDir) {
        m_startupStoragePromptChecked = true;
        if (!StorageManager::hasAcknowledgedStoragePrompt()) {
            QPointer<StickyNotesMainWindow> selfPrompt(this);
            QTimer::singleShot(380, this, [selfPrompt]() {
                if (!selfPrompt || !selfPrompt->isVisible())
                    return;
                const auto existingOverlays = selfPrompt->findChildren<InWindowModalOverlay *>(
                    QString(), Qt::FindDirectChildrenOnly);
                for (InWindowModalOverlay *ov : existingOverlays) {
                    if (ov && ov->isVisible() && !ov->isClosing())
                        return;
                }
                selfPrompt->onOpenStorageLocationOverlay(true);
            });
        }
    }
}

void StickyNotesMainWindow::closeEvent(QCloseEvent *event)
{
    m_sync.stop();
    QPixmapCache::clear();
    QMainWindow::closeEvent(event);
}

void StickyNotesMainWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Back) {
        const auto overlays = findChildren<InWindowModalOverlay *>(QString(), Qt::FindDirectChildrenOnly);
        for (int i = overlays.size() - 1; i >= 0; --i) {
            InWindowModalOverlay *ov = overlays.at(i);
            if (ov && ov->isVisible() && !ov->isClosing()) {
                event->accept();
                ov->close();
                return;
            }
        }
        if (m_searchOpen) {
            event->accept();
            setSearchVisible(false);
            return;
        }
    }
    QMainWindow::keyPressEvent(event);
}

void StickyNotesMainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        for (const QUrl &u : event->mimeData()->urls()) {
            if (u.isLocalFile() && (isDocPath(u.toLocalFile()) || isImgPath(u.toLocalFile()))) {
                event->acceptProposedAction();
                return;
            }
        }
    }
    QMainWindow::dragEnterEvent(event);
}

void StickyNotesMainWindow::dropEvent(QDropEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        QStringList docs;
        QStringList imgs;
        for (const QUrl &u : event->mimeData()->urls()) {
            if (!u.isLocalFile())
                continue;
            const QString p = u.toLocalFile();
            if (isDocPath(p))
                docs << p;
            else if (isImgPath(p))
                imgs << p;
        }
        if (!docs.isEmpty())
            importMarkdownFiles(docs);

        int addedImgCount = 0;
        for (const QString &imgPath : imgs) {
            const QString rel = m_storage.importImageFileToPool(imgPath);
            if (!rel.isEmpty()) {
                const QString newId = m_storage.generateNoteId();
                const QString title = QFileInfo(imgPath).completeBaseName();
                const QString body = QStringLiteral("# %1\n\n![%1](%2)\n").arg(title, rel);
                if (m_storage.writeNote(m_currentProject, newId, body)) {
                    m_storage.saveSnapshotIfChanged(newId, body, QStringLiteral("拖入图片创建便签「%1」").arg(title));
                    m_sync.notifyLocalNoteSaved(m_currentProject, newId);
                    ++addedImgCount;
                }
            }
        }
        if (addedImgCount > 0) {
            refreshBoard();
            ToastOverlay::showMessage(this, QStringLiteral("已导入 %1 张图片为新便签").arg(addedImgCount));
        }
        if (!docs.isEmpty() || addedImgCount > 0) {
            event->acceptProposedAction();
            return;
        }
    }
    QMainWindow::dropEvent(event);
}

void StickyNotesMainWindow::switchProject(const QString &projectName)
{
    const QString clean = StorageManager::sanitizeName(projectName);
    if (clean.isEmpty() || clean == m_currentProject)
        return;

    m_currentProject = clean;
    m_storage.setCurrentProject(m_currentProject);
    QPixmapCache::clear();
    m_shownIds.clear();

    setWindowTitle(QStringLiteral("项目便签 - %1").arg(m_currentProject));
    m_projectSelector->setProjectName(m_currentProject);
    m_subTitleLabel->setText(m_currentProject);
    refreshBoard();
}

void StickyNotesMainWindow::refreshBoard()
{
    m_allCards = m_storage.listNoteCards(m_currentProject);
    relayoutGrid(true);
}

void StickyNotesMainWindow::relayoutGrid(bool force)
{
    const QMargins safe = UiFx::safeAreaMargins(this);
    const bool landscapeCutout = (width() > height());
    const int availW = qMax(260, width() - (landscapeCutout ? (safe.left() + safe.right()) : 0));
    const int colCount = (availW < 760) ? 1 : 2;

    if (!force && colCount == m_lastColumnCount)
        return;
    const bool colChanged = (colCount != m_lastColumnCount && m_lastColumnCount > 0);
    m_lastColumnCount = colCount;

    if (m_flipGroup) {
        m_flipGroup->stop();
        m_flipGroup->deleteLater();
        m_flipGroup = nullptr;
    }

    // Record existing card positions + carousel indices
    QHash<QString, QPoint> oldPositions;
    QHash<QString, int> oldImageIndices;
    const bool hadShown = !m_shownIds.isEmpty();
    const bool canFlip = isVisible() && m_gridHost->isVisible() && !colChanged && hadShown;
    bool anyNonZeroPos = false;
    for (int i = 0; i < m_gridLayout->count(); ++i) {
        if (auto *card = qobject_cast<NoteCardWidget *>(m_gridLayout->itemAt(i)->widget())) {
            if (canFlip && !card->size().isEmpty()) {
                oldPositions.insert(card->noteId(), card->pos());
                if (!card->pos().isNull())
                    anyNonZeroPos = true;
            }
            if (card->currentImageIndex() > 0)
                oldImageIndices.insert(card->noteId(), card->currentImageIndex());
        }
    }
    if (oldPositions.size() > 1 && !anyNonZeroPos)
        oldPositions.clear();

    while (QLayoutItem *item = m_gridLayout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    const QString query = m_searchEdit->text().trimmed();
    m_visibleCards.clear();
    for (const NoteCardData &c : std::as_const(m_allCards)) {
        if (m_filterMode == 1 && !c.isPinned)
            continue;
        if (m_filterMode == 2 && c.imageCount <= 0)
            continue;
        if (!query.isEmpty()
            && !c.title.contains(query, Qt::CaseInsensitive)
            && !c.contentPreview.contains(query, Qt::CaseInsensitive)) {
            continue;
        }
        m_visibleCards.append(c);
    }

    m_countBadge->setText(QString::number(m_visibleCards.size()));
    m_gridLayout->setColumnStretch(0, 1);
    m_gridLayout->setColumnStretch(1, colCount == 2 ? 1 : 0);

    if (m_visibleCards.isEmpty()) {
        m_shownIds.clear();
        QString emptyTitle = QStringLiteral("小窝里还没有便签呢~");
#ifdef Q_OS_ANDROID
        QString emptySub = QStringLiteral("戳一戳右下角「+」，把闪现的小灵感收进来吧~");
#else
        QString emptySub = QStringLiteral("戳一戳右下角「+」新建便签，或把 .md / 图片直接拖进来吧~");
#endif
        bool searchMode = !query.isEmpty();
        if (searchMode) {
            emptyTitle = QStringLiteral("没有找到和「%1」有关的便签~").arg(query);
#ifdef Q_OS_ANDROID
            emptySub = QStringLiteral("换个关键词再找找，或者清空搜索看看别的便签吧~");
#else
            emptySub = QStringLiteral("换个关键词再找找，或者按 Esc 清空搜索框看看全部吧~");
#endif
        } else if (m_filterMode == 1) {
            emptyTitle = QStringLiteral("还没有置顶的小便签呢~");
            emptySub = QStringLiteral("点一点便签上的小图钉，就能把重要内容乖乖固定在这里啦~");
        } else if (m_filterMode == 2) {
            emptyTitle = QStringLiteral("还没有带图片的小便签呢~");
#ifdef Q_OS_ANDROID
            emptySub = QStringLiteral("新建或编辑便签时添加图片，美图就会乖乖住进来啦~");
#else
            emptySub = QStringLiteral("编辑时添加图片、Ctrl+V 粘贴截图或直接拖图进来都可以哟~");
#endif
        }
        auto *emptyState = new EmptyStateWidget(emptyTitle, emptySub, searchMode, m_gridHost);
        m_gridLayout->addWidget(emptyState, 0, 0, 1, colCount);
        return;
    }

    QList<NoteCardWidget *> createdCards;
    createdCards.reserve(m_visibleCards.size());
    QSet<QString> nextShownIds;
    int staggerIdx = 0;

    for (int i = 0; i < m_visibleCards.size(); ++i) {
        const NoteCardData &data = m_visibleCards.at(i);
        auto *card = new NoteCardWidget(data, m_gridHost);
        card->setCompactMobile(colCount == 1);
        if (const auto imgIt = oldImageIndices.constFind(data.id); imgIt != oldImageIndices.constEnd())
            card->setCurrentImageIndex(imgIt.value());
        if (colCount == 1)
            card->setMaximumWidth(960);
        connect(card, &NoteCardWidget::cardClicked, this, &StickyNotesMainWindow::handleCardClicked);
        connect(card, &NoteCardWidget::cardActionTriggered, this, &StickyNotesMainWindow::handleCardAction);
        connect(card, &NoteCardWidget::todoToggled, this, &StickyNotesMainWindow::handleCardTodoToggled);
        connect(card, &NoteCardWidget::imagePreviewRequested, this, &StickyNotesMainWindow::openLightbox);
        connect(card, &NoteCardWidget::linkPillClicked, this, &StickyNotesMainWindow::handleCardLinkPillClicked);
        m_gridLayout->addWidget(card, i / colCount, i % colCount);
        createdCards.append(card);

        if (isVisible()) {
            nextShownIds.insert(data.id);
            if (!m_shownIds.contains(data.id)) {
#ifdef Q_OS_ANDROID
                if (staggerIdx < 5)
                    card->playEntrance(staggerIdx * 28);
#else
                card->playEntrance(qMin(staggerIdx, 6) * 48);
#endif
                ++staggerIdx;
            }
        }
    }
    if (isVisible())
        m_shownIds = nextShownIds;

    // Resolve layout immediately so FLIP animations can compare old vs target pos
    if (canFlip && !oldPositions.isEmpty()) {
        m_gridLayout->invalidate();
        m_gridLayout->activate();
        if (m_boardCenterContainer && m_boardCenterContainer->layout())
            m_boardCenterContainer->layout()->activate();
        if (m_scrollContent && m_scrollContent->layout())
            m_scrollContent->layout()->activate();
        auto *group = new QParallelAnimationGroup(this);
        for (int idx = 0; idx < createdCards.size(); ++idx) {
            NoteCardWidget *card = createdCards.at(idx);
            auto it = oldPositions.constFind(card->noteId());
            if (it == oldPositions.constEnd())
                continue;
            const QPoint oldPos = it.value();
            const QPoint newPos = card->pos();
            if (idx > 0 && newPos.isNull())
                continue;
            if (oldPos != newPos) {
                card->move(oldPos);
                auto *anim = new QPropertyAnimation(card, "pos", group);
                anim->setDuration(240);
                anim->setStartValue(oldPos);
                anim->setEndValue(newPos);
                anim->setEasingCurve(QEasingCurve::OutCubic);
                group->addAnimation(anim);
            }
        }
        if (group->animationCount() > 0) {
            m_flipGroup = group;
            group->start(QAbstractAnimation::DeleteWhenStopped);
        } else {
            delete group;
        }
    }
}

void StickyNotesMainWindow::setSearchVisible(bool visible)
{
    if (m_searchOpen == visible)
        return;
    m_searchOpen = visible;
    m_btnSearch->setUseAccent(visible);

    if (m_searchAnim) {
        m_searchAnim->stop();
        m_searchAnim->deleteLater();
        m_searchAnim = nullptr;
    }

    const QMargins safe = UiFx::safeAreaMargins(this);
    const int availW = qMax(260, width() - safe.left() - safe.right());
    const bool compactHeader = (availW < 600);
    const int headerSidePad = (availW < 760) ? 14 : qBound(24, (availW - 960) / 2, 480);
    const int targetW = compactHeader ? qMax(120, availW - headerSidePad * 2 - 4 * 40 - 8) : 230;
    auto *anim = new QPropertyAnimation(m_searchEdit, "maximumWidth", this);
    anim->setDuration(UiFx::kDurBase + 40);
    anim->setEasingCurve(QEasingCurve::OutCubic);
    m_searchAnim = anim;

    if (visible) {
        m_searchEdit->setMaximumWidth(0);
        m_searchEdit->show();
        updateResponsiveMargins();
        anim->setStartValue(0);
        anim->setEndValue(targetW);
        connect(anim, &QPropertyAnimation::finished, this, [this]() {
            if (m_searchOpen) {
                const QMargins s = UiFx::safeAreaMargins(this);
                const int aw = qMax(260, width() - s.left() - s.right());
                const int hPad = (aw < 760) ? 14 : qBound(24, (aw - 960) / 2, 480);
                const int w = (aw < 600) ? qMax(120, aw - hPad * 2 - 4 * 40 - 8) : 230;
                m_searchEdit->setMaximumWidth(w);
                m_searchEdit->setFocus();
            }
        });
        anim->start(QAbstractAnimation::DeleteWhenStopped);
    } else {
        m_searchEdit->clear();
        anim->setStartValue(m_searchEdit->width());
        anim->setEndValue(0);
        connect(anim, &QPropertyAnimation::finished, this, [this]() {
            if (!m_searchOpen) {
                m_searchEdit->hide();
                updateResponsiveMargins();
            }
        });
        anim->start(QAbstractAnimation::DeleteWhenStopped);
    }
}

void StickyNotesMainWindow::onToggleSearch()
{
    setSearchVisible(!m_searchOpen);
}

void StickyNotesMainWindow::onToggleDarkMode()
{
    beginThemeTransition();
    ThemeTokens &t = ThemeTokens::instance();
    const int nextMode = t.isDark ? ThemeTokens::LightMode : ThemeTokens::DarkMode;
    t.applyThemeMode(nextMode);
    m_storage.setThemeMode(nextMode);
    applyThemeStyles();
    relayoutGrid(true);
}

void StickyNotesMainWindow::onOpenThemeOverlay()
{
    auto *overlay = new ThemeOverlay(&m_storage, this);
    connect(overlay, &ThemeOverlay::themeChanged, this, [this]() {
        beginThemeTransition();
        applyThemeStyles();
        relayoutGrid(true);
    });
    connect(overlay, &ThemeOverlay::toastRequested, this, [this](const QString &msg, bool err) {
        ToastOverlay::showMessage(this, msg, err);
    });
}

void StickyNotesMainWindow::onOpenProjectSwitcher()
{
    auto *overlay = new ProjectSwitcherOverlay(&m_storage, m_currentProject, this);
    connect(overlay, &ProjectSwitcherOverlay::projectSelected, this, &StickyNotesMainWindow::switchProject);
    connect(overlay, &ProjectSwitcherOverlay::projectRenamed, this,
            [this](const QString &oldProject,
                   const QString &newProject,
                   const QStringList &movedNoteIds,
                   qint64 renamedMs) {
                for (const QString &noteId : movedNoteIds)
                    m_sync.notifyLocalNoteDeleted(oldProject, noteId, renamedMs);
                m_sync.notifyLocalProjectDeleted(oldProject, renamedMs);
                for (const QString &noteId : movedNoteIds)
                    m_sync.notifyLocalNoteSaved(newProject, noteId);
                if (oldProject == m_currentProject)
                    switchProject(newProject);
                else
                    refreshBoard();
            });
    connect(overlay, &ProjectSwitcherOverlay::projectDeleted, this,
            [this](const QString &deletedProject,
                   const QString &fallbackProject,
                   const QStringList &deletedNoteIds,
                   qint64 deletedMs) {
                for (const QString &noteId : deletedNoteIds)
                    m_sync.notifyLocalNoteDeleted(deletedProject, noteId, deletedMs);
                m_sync.notifyLocalProjectDeleted(deletedProject, deletedMs);
                if (deletedProject == m_currentProject && !fallbackProject.isEmpty())
                    switchProject(fallbackProject);
            });
    connect(overlay, &ProjectSwitcherOverlay::openDataDirRequested, this, [this]() {
#ifdef Q_OS_ANDROID
        const QString loc = m_storage.displayStorageLocation();
        if (QClipboard *cb = QApplication::clipboard())
            cb->setText(loc);
        ToastOverlay::showMessage(this, QStringLiteral("存储路径已复制：%1").arg(loc), false);
#else
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_storage.rootDir()));
#endif
    });
    connect(overlay, &ProjectSwitcherOverlay::manageStorageRequested, this, [this]() {
        onOpenStorageLocationOverlay(false);
    });
    connect(overlay, &ProjectSwitcherOverlay::toastRequested, this, [this](const QString &msg, bool err) {
        ToastOverlay::showMessage(this, msg, err);
    });
}

void StickyNotesMainWindow::onOpenStorageLocationOverlay(bool isStartupOnboarding)
{
    auto *overlay = new StorageLocationOverlay(&m_storage, isStartupOnboarding, this);
    connect(overlay, &StorageLocationOverlay::storageLocationChanged, this,
            [this](bool, bool needsWorkspaceReload) {
                if (needsWorkspaceReload)
                    reloadStorageWorkspace(true);
            });
    connect(overlay, &StorageLocationOverlay::toastRequested, this, [this](const QString &msg, bool err) {
        ToastOverlay::showMessage(this, msg, err);
    });
}

void StickyNotesMainWindow::reloadStorageWorkspace(bool refreshTheme)
{
    if (refreshTheme) {
        ThemeTokens &t = ThemeTokens::instance();
        t.applyThemeMode(m_storage.themeMode());
        const QString savedHex = m_storage.accentHex();
        if (!savedHex.isEmpty() && QColor(savedHex).isValid())
            t.applyCustomColor(QColor(savedHex));
        else
            t.applyPaletteIndex(m_storage.paletteIndex());
        applyThemeStyles();
    }

    QPixmapCache::clear();
    m_shownIds.clear();
    m_currentProject = m_storage.currentProject();
    setWindowTitle(QStringLiteral("项目便签 - %1").arg(m_currentProject));
    if (m_projectSelector)
        m_projectSelector->setProjectName(m_currentProject);
    if (m_subTitleLabel)
        m_subTitleLabel->setText(m_currentProject);

    m_sync.stop();
    m_sync.applyConfig(m_storage.syncEnabled(), m_storage.syncPassword(), m_storage.deviceName());
    m_webSync.stop();
    m_webSync.applyConfig(m_storage.webSyncEnabled(), m_storage.webSyncUrl(), m_storage.webSyncPassword());
    updateSyncIconState(m_sync.state(), m_sync.statusSummary());

    refreshBoard();
}

void StickyNotesMainWindow::onOpenLanSyncOverlay()
{
    auto *overlay = new LanSyncOverlay(&m_sync, &m_webSync, this);
    connect(overlay, &LanSyncOverlay::toastRequested, this, [this](const QString &msg, bool err) {
        ToastOverlay::showMessage(this, msg, err);
    });
}

void StickyNotesMainWindow::onPickAndImportFiles()
{
    QPointer<StickyNotesMainWindow> self(this);
    const QStringList paths = QFileDialog::getOpenFileNames(
        this,
        QStringLiteral("导入 Markdown 或文本便签"),
        QString(),
        QStringLiteral("Markdown / Text (*.md *.markdown *.txt);;All Files (*)"));
    if (self && !paths.isEmpty())
        self->importMarkdownFiles(paths);
}

void StickyNotesMainWindow::importMarkdownFiles(const QStringList &filePaths)
{
    if (filePaths.isEmpty())
        return;

    for (const QString &p : filePaths) {
        if (!p.isEmpty())
            m_pendingImports.append(qMakePair(m_currentProject, p));
    }
    if (m_pendingImports.isEmpty())
        return;

    if (m_importThread) {
        ToastOverlay::showMessage(this,
                                  QStringLiteral("已加入后台导入队列（待处理 %1 个文件）…")
                                      .arg(m_pendingImports.size()));
        return;
    }

    startNextImportBatch();
}

void StickyNotesMainWindow::startNextImportBatch()
{
    if (m_importThread || m_pendingImports.isEmpty())
        return;

    const QList<QPair<QString, QString>> batch = std::move(m_pendingImports);
    m_pendingImports.clear();

    struct ImportResult {
        QString project;
        QString noteId;
        QString error;
    };
    auto results = std::make_shared<QList<ImportResult>>();
    results->reserve(batch.size());
    StorageManager *storage = &m_storage;

    QThread *th = QThread::create([storage, batch, results]() {
        QThread *selfThread = QThread::currentThread();
        for (const auto &item : batch) {
            if (selfThread && selfThread->isInterruptionRequested())
                break;
            QString err;
            const QString newId = storage->importMarkdownOrTextDetailed(item.second, item.first, &err);
            results->append(ImportResult{item.first, newId, err});
        }
    });
    m_importThread = th;

    connect(th, &QThread::finished, this, [this, th, results]() {
        th->wait();
        if (m_importThread == th)
            m_importThread = nullptr;
        th->deleteLater();

        int imported = 0;
        int failed = 0;
        QString firstError;
        for (const ImportResult &r : *results) {
            if (!r.noteId.isEmpty()) {
                m_sync.notifyLocalNoteSaved(r.project, r.noteId);
                m_webSync.notifyLocalNoteSaved(r.project, r.noteId);
                ++imported;
            } else {
                ++failed;
                if (firstError.isEmpty() && !r.error.isEmpty())
                    firstError = r.error;
            }
        }

        if (imported > 0) {
            refreshBoard();
            if (failed > 0) {
                ToastOverlay::showMessage(
                    this,
                    QStringLiteral("已导入 %1 篇，%2 个跳过：%3")
                        .arg(imported)
                        .arg(failed)
                        .arg(firstError.isEmpty() ? QStringLiteral("无法读取文件") : firstError),
                    true);
            } else {
                ToastOverlay::showMessage(this, QStringLiteral("成功导入 %1 篇便签（已自动归档本地图片）").arg(imported));
            }
        } else if (failed > 0) {
            ToastOverlay::showMessage(
                this,
                firstError.isEmpty() ? QStringLiteral("未能读取所选文件，请检查文件权限或格式") : firstError,
                true);
        }

        if (!m_pendingImports.isEmpty())
            startNextImportBatch();
    }, Qt::QueuedConnection);

    th->start();

    QPointer<QThread> thGuard(th);
    QTimer::singleShot(200, this, [this, thGuard]() {
        if (thGuard && thGuard == m_importThread)
            ToastOverlay::showMessage(this, QStringLiteral("正在后台读取并导入，请稍候…"));
    });
}

void StickyNotesMainWindow::createNewNote()
{
    const QString newId = m_storage.generateNoteId();
    const QString initial = QStringLiteral("# 新建便签\n\n");
    if (!m_storage.writeNote(m_currentProject, newId, initial))
        return;
    m_storage.saveSnapshotIfChanged(newId, initial, QStringLiteral("创建新便签「新建便签」"));
    m_sync.notifyLocalNoteSaved(m_currentProject, newId);
    refreshBoard();
    openEditorOverlay(m_currentProject, newId);
}

void StickyNotesMainWindow::openPreviewOverlay(const QString &projectName, const QString &noteId)
{
    auto *overlay = new NotePreviewOverlay(&m_storage, &m_sync, projectName, noteId, this);
    connect(overlay, &NotePreviewOverlay::noteUpdated, this, [this](const QString &proj, const QString &id) {
        m_webSync.notifyLocalNoteSaved(proj, id);
        if (proj == m_currentProject)
            refreshBoard();
    });
    connect(overlay, &NotePreviewOverlay::historyRequested, this, &StickyNotesMainWindow::openHistoryOverlay);
    connect(overlay, &NotePreviewOverlay::exportRequested, this, &StickyNotesMainWindow::openExportOverlay);
    connect(overlay, &NotePreviewOverlay::editRequested, this, &StickyNotesMainWindow::openEditorOverlay);
    connect(overlay, &NotePreviewOverlay::deleteRequested, this, &StickyNotesMainWindow::confirmDeleteNote);
    connect(overlay, &NotePreviewOverlay::cloneRequested, this, &StickyNotesMainWindow::cloneNoteById);
    connect(overlay, &NotePreviewOverlay::imagePreviewRequested, this, &StickyNotesMainWindow::openLightbox);
    connect(overlay, &NotePreviewOverlay::toastRequested, this, [this](const QString &msg, bool err) {
        ToastOverlay::showMessage(this, msg, err);
    });
}

void StickyNotesMainWindow::openEditorOverlay(const QString &projectName, const QString &noteId)
{
    auto *overlay = new NoteEditorOverlay(&m_storage, &m_sync, projectName, noteId, this);
    connect(overlay, &NoteEditorOverlay::noteCommitted, this, [this](const QString &proj, const QString &id) {
        m_webSync.notifyLocalNoteSaved(proj, id);
        if (proj == m_currentProject)
            refreshBoard();
    });
    connect(overlay, &NoteEditorOverlay::previewRequested, this, &StickyNotesMainWindow::openPreviewOverlay);
    connect(overlay, &NoteEditorOverlay::filesDroppedRequested, this, &StickyNotesMainWindow::importMarkdownFiles);
    connect(overlay, &NoteEditorOverlay::imagePreviewRequested, this, &StickyNotesMainWindow::openLightbox);
    connect(overlay, &NoteEditorOverlay::toastRequested, this, [this](const QString &msg, bool err) {
        ToastOverlay::showMessage(this, msg, err);
    });
}

void StickyNotesMainWindow::openHistoryOverlay(const QString &projectName, const QString &noteId)
{
    const QString title = StorageManager::extractTitle(m_storage.readNote(projectName, noteId), noteId);
    auto *overlay = new HistoryOverlay(&m_storage, &m_sync, projectName, noteId, title, this);
    connect(overlay, &HistoryOverlay::noteRestored, this, [this](const QString &proj, const QString &) {
        if (proj == m_currentProject)
            refreshBoard();
    });
    connect(overlay, &HistoryOverlay::toastRequested, this, [this](const QString &msg, bool err) {
        ToastOverlay::showMessage(this, msg, err);
    });
}

void StickyNotesMainWindow::openExportOverlay(const QString &projectName, const QString &noteId)
{
    auto *overlay = new ExportOverlay(&m_storage, projectName, noteId, this);
    connect(overlay, &ExportOverlay::toastRequested, this, [this](const QString &msg, bool err) {
        ToastOverlay::showMessage(this, msg, err);
    });
}

void StickyNotesMainWindow::confirmDeleteNote(const QString &projectName, const QString &noteId)
{
    new ConfirmOverlay(
        QStringLiteral("确认永久删除便签"),
        QStringLiteral("确定删除此便签及其 .history 历史快照吗？\n（全局共享池 assets/ 中的图片不会被移除）"),
        QStringLiteral("永久删除"),
        true,
        [this, projectName, noteId]() {
            auto performDelete = [this, projectName, noteId]() {
                const qint64 ts = QDateTime::currentMSecsSinceEpoch();
                m_storage.deleteNote(projectName, noteId, ts);
                m_sync.notifyLocalNoteDeleted(projectName, noteId, ts);
                refreshBoard();
                ToastOverlay::showMessage(this, QStringLiteral("已永久删除便签"));
            };

            NoteCardWidget *targetCard = nullptr;
            if (projectName == m_currentProject && m_gridHost) {
                const auto cards = m_gridHost->findChildren<NoteCardWidget *>();
                for (NoteCardWidget *c : cards) {
                    if (c->noteId() == noteId && !c->isExiting()) {
                        targetCard = c;
                        break;
                    }
                }
            }
            auto ran = std::make_shared<bool>(false);
            auto runOnce = [performDelete, ran]() {
                if (*ran)
                    return;
                *ran = true;
                performDelete();
            };
            if (targetCard) {
                connect(targetCard, &NoteCardWidget::exitFinished, this, [runOnce](const QString &) {
                    runOnce();
                }, Qt::SingleShotConnection);
                connect(targetCard, &QObject::destroyed, this, [this, runOnce]() {
                    QTimer::singleShot(0, this, runOnce);
                });
                targetCard->playExit();
            } else {
                runOnce();
            }
        },
        this);
}

void StickyNotesMainWindow::cloneNoteById(const QString &projectName, const QString &noteId)
{
    const QString clonedId = m_storage.cloneNote(projectName, noteId);
    if (!clonedId.isEmpty()) {
        m_sync.notifyLocalNoteSaved(projectName, clonedId);
        m_webSync.notifyLocalNoteSaved(projectName, clonedId);
        refreshBoard();
        ToastOverlay::showMessage(this, QStringLiteral("已克隆便签（图片复用全局池，零重复解码）"));
    }
}

void StickyNotesMainWindow::openLightbox(const QString &absImagePath)
{
    new ImageLightboxOverlay(absImagePath, this);
}

void StickyNotesMainWindow::handleCardClicked(const QString &noteId)
{
    openPreviewOverlay(m_currentProject, noteId);
}

void StickyNotesMainWindow::handleCardLinkPillClicked(const QString &noteId)
{
    for (const NoteCardData &c : std::as_const(m_allCards)) {
        if (c.id == noteId) {
            if (c.linkedNotes.size() == 1) {
                openPreviewOverlay(m_currentProject, c.linkedNotes.first().noteId);
                return;
            }
            break;
        }
    }
    openPreviewOverlay(m_currentProject, noteId);
}

void StickyNotesMainWindow::handleCardTodoToggled(const QString &noteId, int sourceLineIdx)
{
    if (m_storage.toggleTodoAtLine(m_currentProject, noteId, sourceLineIdx)) {
        m_sync.notifyLocalNoteSaved(m_currentProject, noteId);
        refreshBoard();
        if (m_gridHost) {
            for (NoteCardWidget *c : m_gridHost->findChildren<NoteCardWidget *>()) {
                if (c->noteId() == noteId && !c->isExiting()) {
                    c->playTodoPop(sourceLineIdx);
                    break;
                }
            }
        }
    }
}

void StickyNotesMainWindow::handleCardAction(const QString &noteId, int actionIdx)
{
    switch (actionIdx) {
    case NoteCardWidget::ActionPin: {
        const bool nextPin = !m_storage.isNotePinned(m_currentProject, noteId);
        m_storage.setNotePinned(m_currentProject, noteId, nextPin);
        m_sync.notifyLocalNoteSaved(m_currentProject, noteId);
        refreshBoard();
        break;
    }
    case NoteCardWidget::ActionHistory:
        openHistoryOverlay(m_currentProject, noteId);
        break;
    case NoteCardWidget::ActionShare:
        openExportOverlay(m_currentProject, noteId);
        break;
    case NoteCardWidget::ActionClone:
        cloneNoteById(m_currentProject, noteId);
        break;
    case NoteCardWidget::ActionEdit:
        openEditorOverlay(m_currentProject, noteId);
        break;
    case NoteCardWidget::ActionDelete:
        confirmDeleteNote(m_currentProject, noteId);
        break;
    default:
        break;
    }
}

void StickyNotesMainWindow::updateSyncIconState(LanSyncManager::SyncState state, const QString &summary)
{
    const ThemeTokens &t = ThemeTokens::instance();
    const WebSyncManager::SyncState webState = m_webSync.state();
    QString tip = summary;
    if (m_webSync.isEnabled() || webState == WebSyncManager::Error) {
        if (!tip.isEmpty())
            tip += QLatin1Char('\n');
        tip += QStringLiteral("网页端：%1").arg(m_webSync.statusSummary());
    }
    m_btnSync->setToolTip(tip);

    LanSyncManager::SyncState effective = state;
    if (state == LanSyncManager::Syncing || webState == WebSyncManager::Syncing) {
        effective = LanSyncManager::Syncing;
    } else if (state == LanSyncManager::Error || webState == WebSyncManager::Error) {
        effective = LanSyncManager::Error;
    } else if (state == LanSyncManager::Connected || webState == WebSyncManager::Success) {
        effective = LanSyncManager::Connected;
    } else if (state == LanSyncManager::Listening || webState == WebSyncManager::Ready) {
        effective = LanSyncManager::Listening;
    } else {
        effective = LanSyncManager::Disabled;
    }

    switch (effective) {
    case LanSyncManager::Disabled:
        m_btnSync->setUseAccent(false);
        m_btnSync->setStatusDot(false);
        m_btnSync->setStatusPulse(false);
        m_btnSync->setSpinning(false);
        break;
    case LanSyncManager::Listening:
        m_btnSync->setUseAccent(true);
        m_btnSync->setStatusDot(true, t.accent);
        m_btnSync->setStatusPulse(false);
        m_btnSync->setSpinning(false);
        break;
    case LanSyncManager::Connected:
        m_btnSync->setCustomColor(t.successColor());
        m_btnSync->setStatusDot(true, t.successColor());
        m_btnSync->setStatusPulse(true);
        m_btnSync->setSpinning(false);
        break;
    case LanSyncManager::Syncing:
        m_btnSync->setCustomColor(t.warningColor());
        m_btnSync->setStatusDot(true, t.warningColor());
        m_btnSync->setStatusPulse(true);
        m_btnSync->setSpinning(true);
        break;
    case LanSyncManager::Error:
        m_btnSync->setCustomColor(t.dangerColor());
        m_btnSync->setStatusDot(true, t.dangerColor());
        m_btnSync->setStatusPulse(false);
        m_btnSync->setSpinning(false);
        break;
    }
}
