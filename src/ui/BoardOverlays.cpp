#include "BoardOverlays.h"

#include "BoardWidgets.h"
#include "NoteCardWidget.h"
#include "NoteEditor.h"
#include "StorageManager.h"
#include "ThemeTokens.h"
#include "UiFx.h"
#include "VectorIcons.h"
#include "WebSyncManager.h"

#include <QAbstractAnimation>
#include <QClipboard>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QEasingCurve>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QScroller>
#include <QShortcut>
#include <QTextBrowser>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <limits>
#include <memory>

namespace {

bool isNarrowHost(QWidget *host)
{
    if (!host)
        return false;
    const QMargins safe = UiFx::safeAreaMargins(host);
    return (host->width() - safe.left() - safe.right()) < 600;
}

class ProjectBadgeLabel final : public QLabel
{
public:
    ProjectBadgeLabel(const QString &projectName, const QColor &bg, const QColor &fg, bool compact, QWidget *parent)
        : QLabel(projectName, parent), m_bg(bg), m_fg(fg), m_compact(compact)
    {
        QFont f = font();
        f.setPixelSize(compact ? 11 : 12);
        f.setWeight(QFont::Bold);
        setFont(f);
        setToolTip(projectName);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        setFixedHeight(compact ? 24 : 26);
        setMinimumWidth(compact ? 64 : 88);
        setMaximumWidth(compact ? 136 : 240);
    }

    QSize sizeHint() const override
    {
        const int padH = m_compact ? 8 : 10;
        const int dotGap = 11;
        const int w = qMin(maximumWidth(), padH * 2 + dotGap + fontMetrics().horizontalAdvance(text()) + 2);
        return QSize(qMax(minimumWidth(), w), height());
    }

    QSize minimumSizeHint() const override
    {
        return QSize(minimumWidth(), height());
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r(rect());
        p.setPen(Qt::NoPen);
        p.setBrush(m_bg);
        p.drawRoundedRect(r, r.height() / 2.0, r.height() / 2.0);

        const qreal padH = m_compact ? 8.0 : 10.0;
        const qreal dotR = m_compact ? 3.2 : 3.5;
        const qreal cy = r.center().y();
        p.setBrush(m_fg);
        p.drawEllipse(QPointF(padH + dotR, cy), dotR, dotR);

        const qreal textLeft = padH + dotR * 2.0 + 4.5;
        const int availW = qMax(8, width() - qRound(textLeft + padH));
        const QString elided = fontMetrics().elidedText(text(), Qt::ElideRight, availW);
        p.setPen(m_fg);
        p.setFont(font());
        p.drawText(QRectF(textLeft, 0.0, availW, r.height()), Qt::AlignLeft | Qt::AlignVCenter, elided);
    }

private:
    QColor m_bg;
    QColor m_fg;
    bool m_compact = false;
};

class DropdownPillButton final : public QPushButton
{
public:
    DropdownPillButton(const QString &text, const QColor &chevronColor, QWidget *parent)
        : QPushButton(text, parent), m_chevronColor(chevronColor)
    {
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QPushButton::paintEvent(event);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal yOff = (height() - 12.0) / 2.0 + (isDown() ? 0.5 : 0.0);
        VectorIcons::draw(p, VectorIcons::ChevronDown, QRectF(width() - 21.0, yOff, 12.0, 12.0), m_chevronColor);
    }

private:
    QColor m_chevronColor;
};

QPushButton *makeActionButton(const QString &text, bool primary, bool danger, QWidget *parent, int padH = -1)
{
    const ThemeTokens &t = ThemeTokens::instance();
    auto *btn = new QPushButton(text, parent);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setFixedHeight(34);
    UiFx::setRippleRadius(btn, 9);
    const int hPad = (padH >= 0) ? padH : ((danger || primary) ? 16 : 14);

    if (danger) {
        UiFx::setRippleColor(btn, Qt::white);
        btn->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; color: white; border: none; border-radius: 9px; padding: 0 %2px; font-weight: bold; font-size: 12px; }"
            "QPushButton:hover { background: #DC2626; }"
            "QPushButton:pressed { background: #B91C1C; padding-top: 1px; }"
            "QPushButton:disabled { opacity: 0.45; }")
            .arg(t.dangerColor().name()).arg(hPad));
    } else if (primary) {
        UiFx::setRippleColor(btn, t.onAccent());
        btn->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; color: %2; border: none; border-radius: 9px; padding: 0 %7px; font-weight: bold; font-size: 12px; }"
            "QPushButton:hover { background: %3; }"
            "QPushButton:pressed { background: %4; padding-top: 1px; }"
            "QPushButton:disabled { background: %5; color: %6; }")
            .arg(t.accent.name(), t.onAccent().name(), t.accentHover().name(),
                 t.accentPressed().name(), t.bgSubtle().name(), t.textMuted().name()).arg(hPad));
    } else {
        UiFx::setRippleColor(btn, t.accent);
        btn->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; color: %2; border: 1px solid %3; border-radius: 9px; padding: 0 %7px; font-size: 12px; font-weight: 500; }"
            "QPushButton:hover { background: %4; border-color: %5; }"
            "QPushButton:pressed { background: %3; padding-top: 1px; }"
            "QPushButton:disabled { color: %6; }")
            .arg(t.bgCanvas().name(), t.textPrimary().name(), t.borderNormal().name(),
                 t.bgSubtle().name(), t.borderStrong().name(), t.textTime().name()).arg(hPad));
    }
    return btn;
}

void animateHeight(QWidget *w, bool show, int targetHeight = -1, int durationMs = 190)
{
    if (!w)
        return;
    w->setProperty("fxDrawerOpen", show);
    if (auto *old = w->findChild<QPropertyAnimation *>(QStringLiteral("fxHeightAnim"), Qt::FindDirectChildrenOnly)) {
        old->stop();
        old->deleteLater();
    }
    if (show) {
        if (w->isVisible() && w->maximumHeight() == QWIDGETSIZE_MAX)
            return;
        const int goal = targetHeight > 0 ? targetHeight : qMax(36, w->sizeHint().height());
        const int startH = w->isVisible() ? qBound(0, w->height(), goal) : 0;
        w->setMaximumHeight(startH);
        w->show();
        auto *anim = new QPropertyAnimation(w, "maximumHeight", w);
        anim->setObjectName(QStringLiteral("fxHeightAnim"));
        anim->setDuration(durationMs);
        anim->setEasingCurve(QEasingCurve::OutCubic);
        anim->setStartValue(startH);
        anim->setEndValue(goal);
        QObject::connect(anim, &QPropertyAnimation::finished, w, [w]() {
            if (w->property("fxDrawerOpen").toBool())
                w->setMaximumHeight(QWIDGETSIZE_MAX);
        });
        anim->start(QAbstractAnimation::DeleteWhenStopped);
    } else {
        if (!w->isVisible())
            return;
        auto *anim = new QPropertyAnimation(w, "maximumHeight", w);
        anim->setObjectName(QStringLiteral("fxHeightAnim"));
        anim->setDuration(qMax(120, durationMs - 40));
        anim->setEasingCurve(QEasingCurve::InCubic);
        anim->setStartValue(w->height());
        anim->setEndValue(0);
        QObject::connect(anim, &QPropertyAnimation::finished, w, [w]() {
            if (!w->property("fxDrawerOpen").toBool()) {
                w->hide();
                w->setMaximumHeight(QWIDGETSIZE_MAX);
            }
        });
        anim->start(QAbstractAnimation::DeleteWhenStopped);
    }
}

MarkdownRenderOptions makeMarkdownOptions(const ThemeTokens &t,
                                          bool skipImages,
                                          bool interactiveLinks,
                                          int maxImageLogicalWidth,
                                          qreal imageDpr,
                                          const QString &emptyFallback)
{
    MarkdownRenderOptions opt;
    opt.textPrimary = t.textPrimary();
    opt.textMuted = t.textMuted();
    opt.accent = t.accent;
    opt.subtleBg = t.bgSubtle();
    opt.borderNormal = t.borderNormal();
    opt.successColor = t.successColor();
    opt.cardBg = t.bgSurface();
    opt.skipImages = skipImages;
    opt.interactiveLinks = interactiveLinks;
    opt.maxImageLogicalWidth = maxImageLogicalWidth;
    opt.imageDpr = imageDpr;
    opt.emptyFallback = emptyFallback;
    return opt;
}

QTextBrowser *makeTransparentBrowser(QWidget *parent, const QString &objName, const QColor &textPrimary)
{
    auto *browser = new QTextBrowser(parent);
    browser->setObjectName(objName);
    browser->setFrameShape(QFrame::NoFrame);
    browser->setOpenLinks(false);
    browser->setAutoFillBackground(false);
    browser->setStyleSheet(QStringLiteral("QTextBrowser#%1 { background: transparent; border: none; color: %2; font-size: 13px; }")
                               .arg(objName, textPrimary.name()));
    if (QWidget *vp = browser->viewport()) {
        const QString vpName = objName + QStringLiteral("Vp");
        vp->setObjectName(vpName);
        QPalette pal = vp->palette();
        pal.setColor(QPalette::Base, Qt::transparent);
        pal.setColor(QPalette::Window, Qt::transparent);
        vp->setPalette(pal);
        vp->setAutoFillBackground(false);
        vp->setStyleSheet(QStringLiteral("QWidget#%1 { background: transparent; border: none; }").arg(vpName));
    }
#ifdef Q_OS_ANDROID
    browser->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    UiFx::enableKineticScroll(browser, false, true);
#else
    UiFx::enableKineticScroll(browser, false, true, true);
#endif
    return browser;
}

void enableReadOnlyPlainTextKineticScroll(QPlainTextEdit *edit)
{
    if (!edit)
        return;
#ifdef Q_OS_ANDROID
    UiFx::enableKineticScroll(edit, false, true);
#else
    UiFx::enableKineticScroll(edit, false, true, true);
#endif
    if (QScroller *sc = (edit->viewport() && QScroller::hasScroller(edit->viewport()))
                            ? QScroller::scroller(edit->viewport())
                            : nullptr) {
        QObject::connect(sc, &QScroller::stateChanged, edit, [edit](QScroller::State st) {
            if (st == QScroller::Dragging) {
                QTextCursor tc = edit->textCursor();
                if (tc.hasSelection()) {
                    tc.clearSelection();
                    edit->setTextCursor(tc);
                }
            }
        });
    }
}

void clearLayoutItems(QLayout *layout)
{
    if (!layout)
        return;
    while (QLayoutItem *it = layout->takeAt(0)) {
        if (QWidget *w = it->widget()) {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        } else if (QLayout *sub = it->layout()) {
            clearLayoutItems(sub);
        }
        delete it;
    }
}

QHBoxLayout *makeIconLabelRow(VectorIcons::Type iconType,
                              const QColor &iconColor,
                              int iconSize,
                              qreal dpr,
                              const QString &text,
                              const QString &labelStyle,
                              QWidget *parent)
{
    auto *row = new QHBoxLayout();
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(7);
    auto *iconLbl = new QLabel(parent);
    iconLbl->setPixmap(VectorIcons::pixmap(iconType, iconColor, iconSize, dpr));
    iconLbl->setFixedSize(iconSize + 2, iconSize + 2);
    iconLbl->setAlignment(Qt::AlignCenter);
    iconLbl->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    auto *textLbl = new QLabel(text, parent);
    textLbl->setStyleSheet(labelStyle);
    row->addWidget(iconLbl);
    row->addWidget(textLbl, 1);
    return row;
}

} // namespace

// ============================================================================
// 1. ImageLightboxOverlay
// ============================================================================
ImageLightboxOverlay::ImageLightboxOverlay(const QString &absImagePath, QWidget *parentWindow)
    : InWindowModalOverlay(parentWindow)
{
    const ThemeTokens &t = ThemeTokens::instance();
    const bool narrow = isNarrowHost(parentWindow);
    auto *card = new QWidget(this);
    auto *vbox = new QVBoxLayout(card);
    vbox->setContentsMargins(narrow ? 14 : 20, narrow ? 14 : 18, narrow ? 14 : 20, narrow ? 14 : 18);
    vbox->setSpacing(narrow ? 10 : 12);

    auto *topBar = new QHBoxLayout();
    auto *titleLbl = new QLabel(card);
    titleLbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    titleLbl->setText(titleLbl->fontMetrics().elidedText(
        QStringLiteral("图片预览 · %1").arg(QFileInfo(absImagePath).fileName()),
        Qt::ElideMiddle, narrow ? 240 : 520));
    titleLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 14px; font-weight: bold; background: transparent;").arg(t.textPrimary().name()));
    auto *btnClose = new TopIconButton(VectorIcons::Close, false, QStringLiteral("关闭"), card);
    connect(btnClose, &QPushButton::clicked, this, &QWidget::close);
    topBar->addWidget(titleLbl, 1);
    topBar->addWidget(btnClose);
    vbox->addLayout(topBar);

    auto *imgLabel = new QLabel(card);
    imgLabel->setAlignment(Qt::AlignCenter);
    imgLabel->setMinimumSize(1, 1);
    imgLabel->setStyleSheet(QStringLiteral("background: %1; border-radius: 10px; border: 1px solid %2;")
                                .arg(t.bgCanvas().name(), t.borderNormal().name()));

    QString metaText = QStringLiteral("无法读取图片文件");
    QImageReader reader(absImagePath);
    reader.setAutoTransform(true);
    const qreal dpr = devicePixelRatioF();
    const int maxW = parentWindow ? qBound(200, parentWindow->width() - (narrow ? 68 : 100), 580) : 580;
    const int maxH = parentWindow ? qBound(180, parentWindow->height() - (narrow ? 190 : 160), 410) : 410;
    const QSize maxLogical(maxW, maxH);
    const QSize maxPhysical = maxLogical * dpr;

    if (reader.canRead()) {
        const QSize origSize = reader.size();
        if (origSize.isValid() && (origSize.width() > maxPhysical.width() || origSize.height() > maxPhysical.height()))
            reader.setScaledSize(origSize.scaled(maxPhysical, Qt::KeepAspectRatio));
        QImage img = reader.read();
        if (!img.isNull()) {
            if (img.width() > maxPhysical.width() || img.height() > maxPhysical.height())
                img = img.scaled(maxPhysical, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            img.setDevicePixelRatio(dpr);
            imgLabel->setPixmap(QPixmap::fromImage(img));
            const QSize shownOrig = origSize.isValid() ? origSize : img.size();
            metaText = QStringLiteral("原始尺寸：%1 × %2 px · 按 Esc 或点击空白处关闭")
                           .arg(shownOrig.width())
                           .arg(shownOrig.height());
        } else {
            imgLabel->setText(metaText);
        }
    } else {
        imgLabel->setText(metaText);
    }

    vbox->addWidget(imgLabel, 1);

    auto *metaLbl = new QLabel(metaText, card);
    metaLbl->setAlignment(Qt::AlignCenter);
    metaLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; background: transparent;").arg(t.textMuted().name()));
    vbox->addWidget(metaLbl);

    setCenterCard(card, 640, 520);
}

// ============================================================================
// 2. ProjectSwitcherOverlay
// ============================================================================
ProjectSwitcherOverlay::ProjectSwitcherOverlay(StorageManager *storage,
                                               const QString &currentProject,
                                               QWidget *parentWindow)
    : InWindowModalOverlay(parentWindow)
    , m_storage(storage)
    , m_currentProject(currentProject)
{
    const ThemeTokens &t = ThemeTokens::instance();
    m_card = new QWidget(this);
    auto *vbox = new QVBoxLayout(m_card);
    vbox->setContentsMargins(20, 18, 20, 18);
    vbox->setSpacing(10);

    auto *topRow = new QHBoxLayout();
    auto *lbl = new QLabel(QStringLiteral("切换、编辑或新建项目分组"), m_card);
    lbl->setStyleSheet(QStringLiteral("color: %1; font-size: 15px; font-weight: bold; background: transparent;").arg(t.textPrimary().name()));
    auto *btnClose = new TopIconButton(VectorIcons::Close, false, QStringLiteral("关闭"), m_card);
    connect(btnClose, &QPushButton::clicked, this, &QWidget::close);
    topRow->addWidget(lbl, 1);
    topRow->addWidget(btnClose);
    vbox->addLayout(topRow);

    auto *scroll = new QScrollArea(m_card);
    scroll->setObjectName(QStringLiteral("projScroll"));
    scroll->setWidgetResizable(true);
    scroll->setStyleSheet(QStringLiteral("QScrollArea#projScroll { background: transparent; border: none; }"));
    m_listHost = new QWidget(scroll);
    m_listVBox = new QVBoxLayout(m_listHost);
    m_listVBox->setContentsMargins(0, 0, 0, 0);
    m_listVBox->setSpacing(6);
    UiFx::attachTransparentScrollWidget(scroll, m_listHost, false, true);
    vbox->addWidget(scroll, 1);

    auto *createRow = new QHBoxLayout();
    createRow->setSpacing(8);
    auto *newProjEdit = new QLineEdit(m_card);
    newProjEdit->setPlaceholderText(QStringLiteral("+ 输入新项目名称并回车创建..."));
    newProjEdit->setFixedHeight(36);
    newProjEdit->setStyleSheet(QStringLiteral(
        "QLineEdit { background: %1; border: 1px dashed %2; border-radius: 9px; padding: 0 12px; color: %3; font-size: 12px; }"
        "QLineEdit:hover { border-color: %4; }"
        "QLineEdit:focus { border: 1.5px solid %5; background: %6; }")
        .arg(t.bgCanvas().name(), t.borderNormal().name(), t.textPrimary().name(),
             t.borderStrong().name(), t.accent.name(), t.bgSurface().name()));

    auto *btnCreate = makeActionButton(QStringLiteral("新建"), true, false, m_card);
    auto tryCreate = [this, storage, newProjEdit]() {
        const QString clean = StorageManager::sanitizeName(newProjEdit->text());
        if (clean.isEmpty()) {
            emit toastRequested(QStringLiteral("请输入合法的项目名称（不含特殊路径字符）"), true);
            return;
        }
        if (storage && storage->createProject(clean)) {
            emit projectSelected(clean);
            close();
        } else {
            emit toastRequested(QStringLiteral("创建项目目录失败"), true);
        }
    };
    connect(newProjEdit, &QLineEdit::returnPressed, this, tryCreate);
    connect(btnCreate, &QPushButton::clicked, this, tryCreate);
    createRow->addWidget(newProjEdit, 1);
    createRow->addWidget(btnCreate);
    vbox->addLayout(createRow);

    auto *storageBox = new QFrame(m_card);
    storageBox->setObjectName(QStringLiteral("projStorageBox"));
    storageBox->setStyleSheet(QStringLiteral(
        "QFrame#projStorageBox { background: %1; border: 1px solid %2; border-radius: 10px; }")
        .arg(t.bgCanvas().name(), t.borderNormal().name()));
    auto *storageVBox = new QVBoxLayout(storageBox);
    storageVBox->setContentsMargins(10, 8, 10, 8);
    storageVBox->setSpacing(6);

    const QString displayLoc = storage ? storage->displayStorageLocation() : QString();
    const bool isCustomLoc = storage && storage->isUsingCustomStorage();
    auto *locTitleLbl = new QLabel(
        isCustomLoc ? QStringLiteral("存储位置 · 已开启自定义同步") : QStringLiteral("存储位置 · 默认目录"),
        storageBox);
    locTitleLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; font-weight: bold; background: transparent;")
                                   .arg(isCustomLoc ? t.accent.name() : t.textMuted().name()));
    auto *locPathLbl = new QLabel(storageBox);
    locPathLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; background: transparent;").arg(t.textPrimary().name()));
    locPathLbl->setToolTip(displayLoc);
    const QFontMetrics locFm(locPathLbl->font());
    locPathLbl->setText(locFm.elidedText(displayLoc, Qt::ElideMiddle, 340));
    storageVBox->addWidget(locTitleLbl);
    storageVBox->addWidget(locPathLbl);

    auto *storageBtnRow = new QHBoxLayout();
    storageBtnRow->setSpacing(8);
#ifdef Q_OS_ANDROID
    auto *btnOpenDir = makeActionButton(QStringLiteral("复制路径"), false, false, storageBox, 10);
#else
    auto *btnOpenDir = makeActionButton(QStringLiteral("打开目录"), false, false, storageBox, 10);
#endif
    btnOpenDir->setFixedHeight(30);
    btnOpenDir->setIcon(VectorIcons::icon(VectorIcons::Folder, t.textPrimary(), 14, devicePixelRatioF()));
    btnOpenDir->setIconSize(QSize(14, 14));
    connect(btnOpenDir, &QPushButton::clicked, this, [this]() {
        emit openDataDirRequested();
        close();
    });

    auto *btnManageStorage = makeActionButton(QStringLiteral("更改 / 查看位置"), false, false, storageBox, 10);
    btnManageStorage->setFixedHeight(30);
    connect(btnManageStorage, &QPushButton::clicked, this, [this]() {
        emit manageStorageRequested();
        close();
    });

    storageBtnRow->addWidget(btnOpenDir, 1);
    storageBtnRow->addWidget(btnManageStorage, 1);
    storageVBox->addLayout(storageBtnRow);
    vbox->addWidget(storageBox);

    const int initCount = storage ? storage->listProjects().size() : 1;
    const int initH = qBound(348, 274 + initCount * 46, 520);
    setCenterCard(m_card, 404, initH);
    rebuildProjectList();
}

void ProjectSwitcherOverlay::rebuildProjectList()
{
    if (!m_listVBox || !m_listHost)
        return;

    clearLayoutItems(m_listVBox);

    const ThemeTokens &t = ThemeTokens::instance();
    const QStringList projects = m_storage ? m_storage->listProjects() : QStringList{m_currentProject};
    const bool canDelete = (projects.size() > 1);
    const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
    const bool narrow = isNarrowHost(parentWidget());
    if (!m_editingProject.isEmpty() && !projects.contains(m_editingProject))
        m_editingProject.clear();

    for (const QString &proj : projects) {
        const int count = m_storage ? m_storage->projectNoteCount(proj) : 0;
        const bool active = (proj == m_currentProject);

        auto *rowHost = new QWidget(m_listHost);
        rowHost->setObjectName(QStringLiteral("projRowHost"));
        rowHost->setAutoFillBackground(false);
        rowHost->setStyleSheet(QStringLiteral("QWidget#projRowHost { background: transparent; border: none; }"));
        auto *rowLayout = new QHBoxLayout(rowHost);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(6);

        if (m_editingProject == proj) {
            auto *editBox = new QLineEdit(proj, rowHost);
            editBox->setFixedHeight(40);
            editBox->setPlaceholderText(QStringLiteral("输入新的项目分组名称..."));
            editBox->setStyleSheet(QStringLiteral(
                "QLineEdit { background: %1; border: 1.5px solid %2; border-radius: 10px; padding: 0 12px; color: %3; font-size: 13px; font-weight: bold; }")
                .arg(t.bgSurface().name(), t.accent.name(), t.textPrimary().name()));

            auto *btnSaveRename = new QPushButton(rowHost);
            btnSaveRename->setFixedSize(36, 40);
            btnSaveRename->setCursor(Qt::PointingHandCursor);
            btnSaveRename->setToolTip(QStringLiteral("保存重命名"));
            btnSaveRename->setIcon(VectorIcons::icon(VectorIcons::Check, t.onAccent(), 15, dpr));
            btnSaveRename->setIconSize(QSize(15, 15));
            UiFx::setRippleRadius(btnSaveRename, 10);
            UiFx::setRippleColor(btnSaveRename, t.onAccent());
            btnSaveRename->setStyleSheet(QStringLiteral(
                "QPushButton { border-radius: 10px; border: none; background: %1; padding: 0; }"
                "QPushButton:hover { background: %2; }"
                "QPushButton:pressed { background: %3; padding-top: 1px; }")
                .arg(t.accent.name(), t.accentHover().name(), t.accentPressed().name()));
            UiFx::attachRipple(btnSaveRename, t.onAccent(), 10);

            auto *btnCancelRename = new QPushButton(rowHost);
            btnCancelRename->setFixedSize(36, 40);
            btnCancelRename->setCursor(Qt::PointingHandCursor);
            btnCancelRename->setToolTip(QStringLiteral("取消重命名"));
            btnCancelRename->setIcon(VectorIcons::icon(VectorIcons::Close, t.textMuted(), 14, dpr));
            btnCancelRename->setIconSize(QSize(14, 14));
            UiFx::setRippleRadius(btnCancelRename, 10);
            btnCancelRename->setStyleSheet(QStringLiteral(
                "QPushButton { border-radius: 10px; border: 1px solid %1; background: %2; padding: 0; }"
                "QPushButton:hover { background: %3; border-color: %4; }"
                "QPushButton:pressed { padding-top: 1px; }")
                .arg(t.borderNormal().name(), t.bgCanvas().name(), t.bgSubtle().name(), t.borderStrong().name()));
            UiFx::attachRipple(btnCancelRename, t.accent, 10);

            auto commitRename = [this, proj, editBox]() {
                const QString clean = StorageManager::sanitizeName(editBox->text());
                if (clean.isEmpty()) {
                    emit toastRequested(QStringLiteral("请输入合法的项目名称（不含特殊路径字符）"), true);
                    editBox->setFocus();
                    return;
                }
                if (clean == proj) {
                    m_editingProject.clear();
                    rebuildProjectList();
                    return;
                }
                if (m_storage && m_storage->listProjects().contains(clean)) {
                    emit toastRequested(QStringLiteral("已存在同名项目分组「%1」").arg(clean), true);
                    editBox->setFocus();
                    editBox->selectAll();
                    return;
                }
                QStringList movedIds;
                qint64 ts = 0;
                if (m_storage && m_storage->renameProject(proj, clean, &movedIds, &ts)) {
                    if (m_currentProject == proj)
                        m_currentProject = clean;
                    m_editingProject.clear();
                    emit projectRenamed(proj, clean, movedIds, ts);
                    emit toastRequested(QStringLiteral("已将分组「%1」重命名为「%2」").arg(proj, clean), false);
                    rebuildProjectList();
                } else {
                    emit toastRequested(QStringLiteral("重命名项目分组失败（名称可能与现有目录冲突）"), true);
                }
            };
            auto cancelRename = [this]() {
                m_editingProject.clear();
                rebuildProjectList();
            };

            connect(editBox, &QLineEdit::returnPressed, this, commitRename);
            connect(btnSaveRename, &QPushButton::clicked, this, commitRename);
            connect(btnCancelRename, &QPushButton::clicked, this, cancelRename);
            auto *scCancel = new QShortcut(QKeySequence(Qt::Key_Escape), editBox, nullptr, nullptr, Qt::WidgetShortcut);
            connect(scCancel, &QShortcut::activated, this, cancelRename);

            rowLayout->addWidget(editBox, 1);
            rowLayout->addWidget(btnSaveRename);
            rowLayout->addWidget(btnCancelRename);
            m_listVBox->addWidget(rowHost);

            QPointer<QLineEdit> safeEdit(editBox);
            QTimer::singleShot(0, rowHost, [safeEdit]() {
                if (safeEdit) {
                    safeEdit->setFocus();
                    safeEdit->selectAll();
                }
            });
            continue;
        }

        auto *btn = new QPushButton(rowHost);
        QFont bf = btn->font();
        bf.setPixelSize(13);
        bf.setWeight(active ? QFont::Bold : QFont::Normal);
        btn->setFont(bf);
        const QString elidedProj = QFontMetrics(bf).elidedText(proj, Qt::ElideRight, narrow ? 124 : 178);
        btn->setText(QStringLiteral("%1  %2   ·   %3 篇").arg(active ? QStringLiteral("●") : QStringLiteral("○"), elidedProj).arg(count));
        btn->setToolTip(QStringLiteral("%1（共 %2 篇便签）").arg(proj).arg(count));
        btn->setMinimumWidth(80);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFixedHeight(40);
        UiFx::setRippleRadius(btn, 10);
        UiFx::setRippleColor(btn, t.accent);
        btn->setStyleSheet(QStringLiteral(
            "QPushButton { text-align: left; padding: 0 12px; border-radius: 10px; border: 1px solid %1; background: %2; color: %3; font-weight: %4; font-size: 13px; }"
            "QPushButton:hover { background: %5; border-color: %6; }"
            "QPushButton:pressed { padding-top: 1px; }")
            .arg(active ? t.accent.name() : t.borderNormal().name(),
                 active ? t.accentSoftBg().name() : t.bgCanvas().name(),
                 active ? t.accent.name() : t.textPrimary().name(),
                 active ? QStringLiteral("bold") : QStringLiteral("normal"),
                 active ? t.accentSoftBg().name() : t.bgSubtle().name(),
                 t.hoverBorder().name()));
        connect(btn, &QPushButton::clicked, this, [this, proj]() {
            emit projectSelected(proj);
            close();
        });
        UiFx::attachRipple(btn, t.accent, 10);

        auto *btnRename = new QPushButton(rowHost);
        btnRename->setFixedSize(36, 40);
        btnRename->setCursor(Qt::PointingHandCursor);
        btnRename->setToolTip(QStringLiteral("重命名项目分组「%1」").arg(proj));
        btnRename->setIcon(VectorIcons::icon(VectorIcons::Edit, t.textMuted(), 14, dpr));
        btnRename->setIconSize(QSize(14, 14));
        UiFx::setRippleRadius(btnRename, 10);
        UiFx::setRippleColor(btnRename, t.accent);
        btnRename->setStyleSheet(QStringLiteral(
            "QPushButton { border-radius: 10px; border: 1px solid %1; background: %2; padding: 0; }"
            "QPushButton:hover { background: %3; border-color: %4; }"
            "QPushButton:pressed { padding-top: 1px; }")
            .arg(t.borderNormal().name(), t.bgCanvas().name(), t.accentSoftBg().name(), t.accent.name()));
        UiFx::attachRipple(btnRename, t.accent, 10);
        connect(btnRename, &QPushButton::clicked, this, [this, proj]() {
            m_editingProject = proj;
            rebuildProjectList();
        });

        auto *btnDel = new QPushButton(rowHost);
        btnDel->setFixedSize(36, 40);
        btnDel->setEnabled(canDelete);
        btnDel->setCursor(canDelete ? Qt::PointingHandCursor : Qt::ArrowCursor);
        btnDel->setToolTip(canDelete ? QStringLiteral("删除项目分组「%1」").arg(proj)
                                     : QStringLiteral("至少需要保留一个项目分组"));
        btnDel->setIcon(VectorIcons::icon(
            VectorIcons::Trash,
            canDelete ? t.textMuted() : UiFx::withAlpha(t.textMuted(), 90),
            14,
            dpr));
        btnDel->setIconSize(QSize(14, 14));
        UiFx::setRippleRadius(btnDel, 10);
        UiFx::setRippleColor(btnDel, t.dangerColor());
        btnDel->setStyleSheet(QStringLiteral(
            "QPushButton { border-radius: 10px; border: 1px solid %1; background: %2; padding: 0; }"
            "QPushButton:hover:enabled { background: %3; border-color: %4; }"
            "QPushButton:pressed:enabled { padding-top: 1px; }"
            "QPushButton:disabled { background: %2; border-color: %5; }")
            .arg(t.borderNormal().name(),
                 t.bgCanvas().name(),
                 t.dangerSoftBg().name(),
                 t.dangerColor().name(),
                 UiFx::withAlpha(t.borderNormal(), 85).name(QColor::HexArgb)));
        UiFx::attachRipple(btnDel, t.dangerColor(), 10);

        connect(btnDel, &QPushButton::clicked, this, [this, proj]() {
            if (!m_storage || m_storage->listProjects().size() <= 1) {
                emit toastRequested(QStringLiteral("至少需要保留一个项目分组"), true);
                return;
            }
            const int noteCount = m_storage->projectNoteCount(proj);
            const QString msg = noteCount > 0
                                    ? QStringLiteral("确定删除项目分组「%1」及其中全部 %2 篇便签和历史版本吗？\n（全局共享图片池 assets/ 不会被删除，此操作不可撤销）")
                                          .arg(proj)
                                          .arg(noteCount)
                                    : QStringLiteral("确定删除空项目分组「%1」吗？").arg(proj);
            QPointer<ProjectSwitcherOverlay> safeThis(this);
            new ConfirmOverlay(
                QStringLiteral("确认删除项目分组"),
                msg,
                QStringLiteral("删除分组"),
                true,
                [safeThis, proj]() {
                    if (!safeThis || !safeThis->m_storage)
                        return;
                    QStringList removedNoteIds;
                    const qint64 ts = QDateTime::currentMSecsSinceEpoch();
                    if (safeThis->m_storage->deleteProject(proj, ts, &removedNoteIds)) {
                        const QString fallback = safeThis->m_storage->currentProject();
                        safeThis->m_currentProject = fallback;
                        safeThis->m_editingProject.clear();
                        emit safeThis->projectDeleted(proj, fallback, removedNoteIds, ts);
                        emit safeThis->toastRequested(QStringLiteral("已删除项目分组「%1」").arg(proj), false);
                        safeThis->rebuildProjectList();
                    } else {
                        emit safeThis->toastRequested(QStringLiteral("删除项目分组失败（至少保留一个分组）"), true);
                    }
                },
                parentWidget());
        });

        rowLayout->addWidget(btn, 1);
        rowLayout->addWidget(btnRename);
        rowLayout->addWidget(btnDel);
        m_listVBox->addWidget(rowHost);
    }
    m_listVBox->addStretch(1);

    const int h = qBound(348, 274 + projects.size() * 46, 520);
    setCardTargetSize(404, h);
}

// ============================================================================
// 3. NotePreviewOverlay (Detail Modal with clickable checkboxes & 210x132 gallery)
// ============================================================================
NotePreviewOverlay::NotePreviewOverlay(StorageManager *storage,
                                       LanSyncManager *sync,
                                       const QString &projectName,
                                       const QString &noteId,
                                       QWidget *parentWindow)
    : InWindowModalOverlay(parentWindow)
    , m_storage(storage)
    , m_sync(sync)
    , m_projectName(projectName)
    , m_noteId(noteId)
{
    const ThemeTokens &t = ThemeTokens::instance();
    m_isPinned = m_storage ? m_storage->isNotePinned(m_projectName, m_noteId) : false;
    const qint64 updMs = m_storage ? m_storage->noteUpdatedMs(m_projectName, m_noteId) : 0;
    const QString fullTimeStr = QDateTime::fromMSecsSinceEpoch(updMs > 0 ? updMs : QDateTime::currentMSecsSinceEpoch())
                                    .toString(QStringLiteral("yyyy/MM/dd HH:mm"));

    const bool narrow = isNarrowHost(parentWindow);
    m_narrowLayout = narrow;
    setNarrowLayoutMode(InWindowModalOverlay::NarrowLayoutMode::TallSheet);

    auto *card = new QWidget(this);
    auto *vbox = new QVBoxLayout(card);
    vbox->setContentsMargins(narrow ? 12 : 26, narrow ? 12 : 18, narrow ? 12 : 26, narrow ? 14 : 22);
    vbox->setSpacing(narrow ? 8 : 12);

    // 1. Top Bar (single row on both mobile and desktop)
    auto *topBar = new QHBoxLayout();
    topBar->setSpacing(narrow ? 1 : 6);

    auto *projPill = new ProjectBadgeLabel(m_projectName, t.accentSoftBg(), t.accent, narrow, card);

    QLabel *timeLbl = nullptr;
    if (!narrow) {
        timeLbl = new QLabel(fullTimeStr, card);
        timeLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; background: transparent;").arg(t.textMuted().name()));
    }

    const int iconBtnSz = narrow ? 26 : 30;
    m_btnPin = new TopIconButton(VectorIcons::Pin, false, QStringLiteral("置顶 / 取消置顶"), card);
    m_btnPin->setFixedSize(iconBtnSz, iconBtnSz);
    if (m_isPinned)
        m_btnPin->setCustomColor(t.pinBadgeText(), t.pinBadgeBg());

    m_btnCommits = new QPushButton(narrow ? QString() : QStringLiteral("0 提交"), card);
    m_btnCommits->setIcon(VectorIcons::icon(VectorIcons::GitNode, t.accent, narrow ? 13 : 14, devicePixelRatioF()));
    m_btnCommits->setIconSize(QSize(narrow ? 13 : 14, narrow ? 13 : 14));
    m_btnCommits->setCursor(Qt::PointingHandCursor);
    m_btnCommits->setToolTip(QStringLiteral("查看历史版本与 Diff"));
    UiFx::setRippleRadius(m_btnCommits, 8);
    if (narrow) {
        m_btnCommits->setFixedSize(iconBtnSz, iconBtnSz);
        m_btnCommits->setStyleSheet(QStringLiteral(
            "QPushButton { border: none; background: transparent; padding: 0; border-radius: 8px; }"
            "QPushButton:hover { background: %1; }"
            "QPushButton:pressed { padding-top: 1px; }")
            .arg(t.accentSoftBg().name()));
    } else {
        m_btnCommits->setStyleSheet(QStringLiteral(
            "QPushButton { border: none; background: transparent; color: %1; font-weight: bold; font-size: 12px; padding: 5px 9px; border-radius: 8px; }"
            "QPushButton:hover { background: %2; }"
            "QPushButton:pressed { padding-top: 6px; }")
            .arg(t.accent.name(), t.accentSoftBg().name()));
    }

    auto *btnShare = new TopIconButton(VectorIcons::Share, false, QStringLiteral("导出与分享"), card);
    btnShare->setFixedSize(iconBtnSz, iconBtnSz);
    auto *btnCopy = new TopIconButton(VectorIcons::Copy, false, QStringLiteral("克隆副本"), card);
    btnCopy->setFixedSize(iconBtnSz, iconBtnSz);

    auto *btnEdit = new QPushButton(QStringLiteral("编辑"), card);
    btnEdit->setIcon(VectorIcons::icon(VectorIcons::Edit, t.accent, narrow ? 12 : 13, devicePixelRatioF()));
    btnEdit->setIconSize(QSize(narrow ? 12 : 13, narrow ? 12 : 13));
    btnEdit->setCursor(Qt::PointingHandCursor);
    btnEdit->setFixedHeight(iconBtnSz);
    UiFx::setRippleRadius(btnEdit, 8);
    btnEdit->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; border: 1px solid %2; border-radius: 8px; color: %3; font-weight: bold; font-size: %5px; padding: %6; }"
        "QPushButton:hover { border-color: %3; background: %4; }"
        "QPushButton:pressed { padding-top: 1px; }")
        .arg(t.bgSurface().name(), t.borderNormal().name(), t.accent.name(), t.accentSoftBg().name())
        .arg(narrow ? 11 : 12)
        .arg(narrow ? QStringLiteral("0 7px") : QStringLiteral("0 12px")));

    auto *btnTrash = new TopIconButton(VectorIcons::Trash, false, QStringLiteral("永久删除"), card);
    btnTrash->setFixedSize(iconBtnSz, iconBtnSz);
    btnTrash->setToolTip(QStringLiteral("删除便签"));

    auto *pipeLbl = new QLabel(QStringLiteral("|"), card);
    pipeLbl->setStyleSheet(QStringLiteral("color: %1; background: transparent; padding: 0 %2px;")
                               .arg(t.borderNormal().name()).arg(narrow ? 1 : 2));

    auto *btnClose = new TopIconButton(VectorIcons::Close, false, QStringLiteral("关闭"), card);
    btnClose->setFixedSize(iconBtnSz, iconBtnSz);

    connect(m_btnPin, &QPushButton::clicked, this, [this]() {
        if (!m_storage)
            return;
        m_isPinned = !m_isPinned;
        m_storage->setNotePinned(m_projectName, m_noteId, m_isPinned);
        if (m_sync)
            m_sync->notifyLocalNoteSaved(m_projectName, m_noteId);
        if (m_isPinned) {
            const ThemeTokens &curT = ThemeTokens::instance();
            m_btnPin->setCustomColor(curT.pinBadgeText(), curT.pinBadgeBg());
        } else {
            m_btnPin->setUseAccent(false);
        }
        emit noteUpdated(m_projectName, m_noteId);
        emit toastRequested(m_isPinned ? QStringLiteral("已置顶便签") : QStringLiteral("已取消置顶"), false);
    });
    connect(m_btnCommits, &QPushButton::clicked, this, [this]() {
        const QString p = m_projectName;
        const QString id = m_noteId;
        close();
        emit historyRequested(p, id);
    });
    connect(btnShare, &QPushButton::clicked, this, [this]() {
        const QString p = m_projectName;
        const QString id = m_noteId;
        close();
        emit exportRequested(p, id);
    });
    connect(btnCopy, &QPushButton::clicked, this, [this]() {
        emit cloneRequested(m_projectName, m_noteId);
        close();
    });
    connect(btnEdit, &QPushButton::clicked, this, [this]() {
        const QString p = m_projectName;
        const QString id = m_noteId;
        close();
        emit editRequested(p, id);
    });
    connect(btnTrash, &QPushButton::clicked, this, [this]() {
        const QString p = m_projectName;
        const QString id = m_noteId;
        close();
        emit deleteRequested(p, id);
    });
    connect(btnClose, &QPushButton::clicked, this, &QWidget::close);

    topBar->addWidget(projPill);
    if (timeLbl)
        topBar->addWidget(timeLbl);
    topBar->addStretch(1);
    topBar->addWidget(m_btnPin);
    topBar->addWidget(m_btnCommits);
    topBar->addWidget(btnShare);
    topBar->addWidget(btnCopy);
    topBar->addWidget(btnEdit);
    topBar->addWidget(btnTrash);
    topBar->addWidget(pipeLbl);
    topBar->addWidget(btnClose);
    vbox->addLayout(topBar);

    auto *sep1 = new QFrame(card);
    sep1->setFixedHeight(1);
    sep1->setStyleSheet(QStringLiteral("background: %1; border: none;").arg(t.bgSubtle().name()));
    vbox->addWidget(sep1);

    // 2. Title + interactive Markdown viewer
    m_titleLabel = new QLabel(card);
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setStyleSheet(QStringLiteral(
        "color: %1; font-size: 21px; font-weight: bold; padding-bottom: 8px; border-bottom: 1px solid %2; background: transparent;")
        .arg(t.textPrimary().name(), t.bgSubtle().name()));
    vbox->addWidget(m_titleLabel);

    m_browser = makeTransparentBrowser(card, QStringLiteral("notePreviewBrowser"), t.textPrimary());
    connect(m_browser, &QTextBrowser::anchorClicked, this, &NotePreviewOverlay::onAnchorClicked);
    vbox->addWidget(m_browser, 1);

    // 3. Bidirectional links / Backlinks shelf
    m_linksContainer = new QWidget(card);
    m_linksContainer->setAutoFillBackground(false);
    m_linksVBox = new QVBoxLayout(m_linksContainer);
    m_linksVBox->setContentsMargins(0, 0, 0, 0);
    m_linksVBox->setSpacing(6);
    vbox->addWidget(m_linksContainer);

    // 4. Attachment thumbnails shelf
    m_attContainer = new QWidget(card);
    m_attContainer->setAutoFillBackground(false);
    m_attVBox = new QVBoxLayout(m_attContainer);
    m_attVBox->setContentsMargins(0, 0, 0, 0);
    m_attVBox->setSpacing(8);
    vbox->addWidget(m_attContainer);

    reloadContent();
    setCenterCard(card, 700, 620);
}

QString NotePreviewOverlay::buildMarkdownHtml(const QString &bodyMarkdown) const
{
    const ThemeTokens &t = ThemeTokens::instance();
    const MarkdownRenderOptions opt = makeMarkdownOptions(
        t,
        true,
        true,
        480,
        qMax<qreal>(1.0, devicePixelRatioF()),
        QStringLiteral("（暂无正文内容，点击右上角「编辑」开始书写）"));
    if (m_storage)
        return m_storage->buildMarkdownHtml(bodyMarkdown, opt);
    StorageManager fallback;
    return fallback.buildMarkdownHtml(bodyMarkdown, opt);
}

void NotePreviewOverlay::reloadContent()
{
    if (!m_storage)
        return;

    const ThemeTokens &t = ThemeTokens::instance();
    const QString raw = m_storage->readNote(m_projectName, m_noteId);
    const QPair<QString, QString> split = StorageManager::splitTitleAndBody(raw);
    const QString displayTitle = split.first.isEmpty() ? StorageManager::extractTitle(raw, m_noteId) : split.first;
    m_titleLabel->setText(displayTitle);

    const int commitCount = m_storage->listSnapshots(m_noteId).size();
    m_btnCommits->setToolTip(QStringLiteral("查看历史版本与 Diff (%1 次提交)").arg(commitCount));
    m_btnCommits->setText(m_narrowLayout ? QString() : QStringLiteral("%1 提交").arg(commitCount));
    m_btnCommits->setIcon(VectorIcons::icon(VectorIcons::GitNode, t.accent, 14, devicePixelRatioF()));

    const qsizetype rawLen = raw.size();
    qsizetype sliceEnd = rawLen;
    bool truncated = false;
    if (m_previewLimitChars > 0 && rawLen > m_previewLimitChars) {
        sliceEnd = raw.lastIndexOf(QLatin1Char('\n'), m_previewLimitChars);
        if (sliceEnd < m_previewLimitChars / 2)
            sliceEnd = m_previewLimitChars;
        truncated = (sliceEnd < rawLen);
    }

    // Render body HTML using exact line indices from full file start so `todo://lineIdx` maps 1:1
    const QString headRaw = truncated ? raw.left(sliceEnd) : raw;
    QStringList bodyLinesWithOriginalIndices = headRaw.split(QLatin1Char('\n'));
    static const QRegularExpression headingRx(QStringLiteral("^#{1,6}\\s+(.+)$"));
    for (int i = 0; i < bodyLinesWithOriginalIndices.size(); ++i) {
        const QString tr = bodyLinesWithOriginalIndices.at(i).trimmed();
        if (tr.isEmpty())
            continue;
        if (!split.first.isEmpty() && tr.startsWith(QLatin1Char('#')) && headingRx.match(tr).hasMatch())
            bodyLinesWithOriginalIndices[i].clear(); // skip top heading already shown above
        break;
    }

    const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
    const int scrollVal = m_browser->verticalScrollBar() ? m_browser->verticalScrollBar()->value() : 0;
    const QString bodyWithIndices = bodyLinesWithOriginalIndices.join(QLatin1Char('\n'));
    const MarkdownRenderOptions opt = makeMarkdownOptions(
        t,
        true,
        true,
        480,
        dpr,
        QStringLiteral("（暂无正文内容，点击右上角「编辑」开始书写）"));
    if (QTextDocument *doc = m_browser->document())
        m_storage->registerMarkdownResources(doc, bodyWithIndices, opt);
    QString html = m_storage->buildMarkdownHtml(bodyWithIndices, opt);
    if (truncated) {
        const qsizetype remainChars = rawLen - sliceEnd;
        const double remainKb = static_cast<double>(remainChars) / 1024.0;
        const QString moreBar = QStringLiteral(
            "<div style=\"margin:14px 0 6px 0; padding:10px 14px; background:%1; border:1px solid %2; border-radius:8px;\">"
            "<span style=\"color:%3; font-size:12px;\">正文较长，已展示前 %4 KB（剩余约 %5 KB）&nbsp;&nbsp;</span>"
            "<a href=\"preview://more\" style=\"color:%6; font-weight:bold; text-decoration:underline; font-size:12.5px;\">继续加载下一段 (+64 KB)</a>"
            "&nbsp;&nbsp;&nbsp;"
            "<a href=\"preview://all\" style=\"color:%3; font-size:12px; text-decoration:underline;\">加载全部</a>"
            "</div>")
            .arg(t.bgSubtle().name(),
                 t.borderNormal().name(),
                 t.textMuted().name(),
                 QString::number(qMax<qsizetype>(1, sliceEnd / 1024)),
                 QString::number(qMax(1.0, remainKb), 'f', remainKb >= 10.0 ? 0 : 1),
                 t.accent.name());
        if (html.endsWith(QStringLiteral("</div>")))
            html.insert(html.size() - 6, moreBar);
        else
            html += moreBar;
    }
    m_browser->setHtml(html);
    if (m_browser->verticalScrollBar())
        m_browser->verticalScrollBar()->setValue(scrollVal);

    // Rebuild Bidirectional Links & Backlinks shelf
    clearLayoutItems(m_linksVBox);
    const QList<NoteLinkRef> links = m_storage->relatedLinksForNote(m_projectName, m_noteId);
    if (links.isEmpty()) {
        m_linksContainer->hide();
    } else {
        auto *sepLinks = new QFrame(m_linksContainer);
        sepLinks->setFixedHeight(1);
        sepLinks->setStyleSheet(QStringLiteral("background: %1; border: none;").arg(t.bgSubtle().name()));
        m_linksVBox->addWidget(sepLinks);

        m_linksVBox->addLayout(makeIconLabelRow(
            VectorIcons::Link, t.accent, 14, dpr,
            QStringLiteral("双向链接与反向引用 (%1 篇)").arg(links.size()),
            QStringLiteral("color: %1; font-size: 12px; font-weight: bold; background: transparent;").arg(t.accent.name()),
            m_linksContainer));

        auto *linksScroll = new QScrollArea(m_linksContainer);
        linksScroll->setObjectName(QStringLiteral("linksScroll"));
        linksScroll->setFixedHeight(40);
        linksScroll->setWidgetResizable(true);
        linksScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        linksScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        linksScroll->setStyleSheet(QStringLiteral("QScrollArea#linksScroll { background: transparent; border: none; }"));

        auto *linksHost = new QWidget(linksScroll);
        auto *linksRow = new QHBoxLayout(linksHost);
        linksRow->setContentsMargins(0, 2, 0, 2);
        linksRow->setSpacing(8);

        for (const NoteLinkRef &ref : links) {
            const QString tag = (ref.isOutgoing && ref.isIncoming)
                                    ? QStringLiteral("互联")
                                    : (ref.isOutgoing ? QStringLiteral("引用") : QStringLiteral("反向引用"));
            auto *lb = new QPushButton(QStringLiteral("%1 · %2").arg(tag, ref.title), linksHost);
            lb->setIcon(VectorIcons::icon(VectorIcons::Link, t.accent, 13, dpr));
            lb->setIconSize(QSize(13, 13));
            lb->setCursor(Qt::PointingHandCursor);
            lb->setFixedHeight(32);
            UiFx::setRippleRadius(lb, 9);
            UiFx::setRippleColor(lb, t.accent);
            lb->setStyleSheet(QStringLiteral(
                "QPushButton { background: %1; color: %2; border: 1px solid %3; border-radius: 9px; padding: 0 12px; font-size: 12px; font-weight: 600; }"
                "QPushButton:hover { border-color: %2; background: %4; }"
                "QPushButton:pressed { padding-top: 1px; }")
                .arg(t.accentSoftBg().name(), t.accent.name(),
                     UiFx::withAlpha(t.accent, 90).name(QColor::HexArgb),
                     UiFx::withAlpha(t.accent, t.isDark ? 65 : 32).name(QColor::HexArgb)));
            UiFx::attachRipple(lb, t.accent, 9);
            const QString targetId = ref.noteId;
            connect(lb, &QPushButton::clicked, this, [this, targetId]() {
                if (!m_storage)
                    return;
                m_noteId = targetId;
                m_isPinned = m_storage->isNotePinned(m_projectName, m_noteId);
                if (m_isPinned)
                    m_btnPin->setCustomColor(ThemeTokens::instance().pinBadgeText(), ThemeTokens::instance().pinBadgeBg());
                else
                    m_btnPin->setUseAccent(false);
                reloadContent();
            });
            linksRow->addWidget(lb);
        }
        linksRow->addStretch(1);
        UiFx::attachTransparentScrollWidget(linksScroll, linksHost, true, false);
        m_linksVBox->addWidget(linksScroll);
        m_linksContainer->show();
    }

    // Rebuild rounded image attachment gallery
    clearLayoutItems(m_attVBox);

    const QStringList assetNames = StorageManager::extractAssetNames(raw);
    QStringList validAbsPaths;
    for (const QString &name : assetNames) {
        const QString abs = m_storage->resolveAssetFileNamePath(name);
        if (!abs.isEmpty() && QFileInfo::exists(abs))
            validAbsPaths << abs;
    }

    if (validAbsPaths.isEmpty()) {
        m_attContainer->hide();
        return;
    }

    auto *sep2 = new QFrame(m_attContainer);
    sep2->setFixedHeight(1);
    sep2->setStyleSheet(QStringLiteral("background: %1; border: none;").arg(t.bgSubtle().name()));
    m_attVBox->addWidget(sep2);

    m_attVBox->addLayout(makeIconLabelRow(
        VectorIcons::Image, t.accent, 14, dpr,
        QStringLiteral("图片附件 (%1 张)").arg(validAbsPaths.size()),
        QStringLiteral("color: %1; font-size: 12px; font-weight: bold; background: transparent;").arg(t.textMuted().name()),
        m_attContainer));

    const QSize cardSz = m_narrowLayout ? QSize(176, 112) : QSize(214, 136);
    const QSize imgSz = m_narrowLayout ? QSize(172, 108) : QSize(210, 132);

    auto *galleryScroll = new QScrollArea(m_attContainer);
    galleryScroll->setObjectName(QStringLiteral("galleryScroll"));
    galleryScroll->setFixedHeight(m_narrowLayout ? 120 : 144);
    galleryScroll->setWidgetResizable(true);
    galleryScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
#ifdef Q_OS_ANDROID
    galleryScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
#endif
    galleryScroll->setStyleSheet(QStringLiteral("QScrollArea#galleryScroll { background: transparent; border: none; }"));

    auto *galleryHost = new QWidget(galleryScroll);
    auto *galleryRow = new QHBoxLayout(galleryHost);
    galleryRow->setContentsMargins(0, 0, 0, 0);
    galleryRow->setSpacing(10);

    for (const QString &abs : validAbsPaths) {
        auto *thumbBtn = new QPushButton(galleryHost);
        thumbBtn->setFixedSize(cardSz);
        thumbBtn->setCursor(Qt::PointingHandCursor);
        thumbBtn->setToolTip(QStringLiteral("点击查看大图"));
        UiFx::setRippleRadius(thumbBtn, 12);
        UiFx::setRippleColor(thumbBtn, Qt::white);
        thumbBtn->setStyleSheet(QStringLiteral(
            "QPushButton { border: 2px solid transparent; border-radius: 13px; background: transparent; padding: 0; }"
            "QPushButton:hover { border-color: %1; }"
            "QPushButton:pressed { padding-top: 1px; }")
            .arg(t.accent.name()));

        const QPixmap pm = NoteCardWidget::loadSmartThumbnail(abs, imgSz, devicePixelRatioF());
        if (!pm.isNull()) {
            QPixmap rounded(pm.size());
            rounded.setDevicePixelRatio(pm.devicePixelRatio());
            rounded.fill(Qt::transparent);
            QPainter ip(&rounded);
            ip.setRenderHint(QPainter::Antialiasing, true);
            QPainterPath clip;
            clip.addRoundedRect(QRectF(0, 0, imgSz.width(), imgSz.height()), 11, 11);
            ip.setClipPath(clip);
            ip.drawPixmap(0, 0, pm);
            ip.end();
            thumbBtn->setIcon(QIcon(rounded));
            thumbBtn->setIconSize(imgSz);
        }
        UiFx::attachRipple(thumbBtn, Qt::white, 12);
        connect(thumbBtn, &QPushButton::clicked, this, [this, abs]() {
            emit imagePreviewRequested(abs);
        });
        galleryRow->addWidget(thumbBtn);
    }
    galleryRow->addStretch(1);
    UiFx::attachTransparentScrollWidget(galleryScroll, galleryHost, true, false);
    m_attVBox->addWidget(galleryScroll);
    m_attContainer->show();
}

void NotePreviewOverlay::onAnchorClicked(const QUrl &url)
{
    if (UiFx::consumeBrakingPress(m_browser ? m_browser->viewport() : this))
        return;

    const QString scheme = url.scheme().toLower();
    if (scheme == QLatin1String("preview")) {
        const QString cmd = url.host().isEmpty() ? url.path().mid(1) : url.host();
        if (cmd == QLatin1String("all"))
            m_previewLimitChars = std::numeric_limits<int>::max() / 2;
        else
            m_previewLimitChars += 64 * 1024;
        reloadContent();
        return;
    }

    if (scheme == QLatin1String("todo") && m_storage) {
        bool ok = false;
        const int lineIdx = url.host().isEmpty() ? url.path().mid(1).toInt(&ok) : url.host().toInt(&ok);
        if (ok && m_storage->toggleTodoAtLine(m_projectName, m_noteId, lineIdx)) {
            if (m_sync)
                m_sync->notifyLocalNoteSaved(m_projectName, m_noteId);
            reloadContent();
            emit noteUpdated(m_projectName, m_noteId);
        }
        return;
    }

    if ((scheme == QLatin1String("http") || scheme == QLatin1String("https")) && url.isValid()) {
        QDesktopServices::openUrl(url);
        return;
    }

    if (scheme == QLatin1String("note") && m_storage) {
        const QString targetTitle = (url.host().isEmpty() ? url.path().mid(1) : url.host()).trimmed();
        const QList<NoteInfo> notes = m_storage->listNotes(m_projectName);
        int matchedIdx = -1;
        for (int pass = 0; pass < 2 && matchedIdx < 0; ++pass) {
            for (int i = 0; i < notes.size(); ++i) {
                const NoteInfo &ni = notes.at(i);
                const QString fullHeading = StorageManager::splitTitleAndBody(m_storage->readNoteHead(m_projectName, ni.id, 2048)).first;
                const bool hit = (pass == 0)
                                     ? (ni.title.compare(targetTitle, Qt::CaseInsensitive) == 0
                                        || (!fullHeading.isEmpty() && fullHeading.compare(targetTitle, Qt::CaseInsensitive) == 0))
                                     : (ni.title.contains(targetTitle, Qt::CaseInsensitive)
                                        || (!fullHeading.isEmpty() && fullHeading.contains(targetTitle, Qt::CaseInsensitive)));
                if (hit) {
                    matchedIdx = i;
                    break;
                }
            }
        }
        if (matchedIdx >= 0) {
            m_noteId = notes.at(matchedIdx).id;
            m_previewLimitChars = 64 * 1024;
            m_isPinned = m_storage->isNotePinned(m_projectName, m_noteId);
            if (m_isPinned)
                m_btnPin->setCustomColor(ThemeTokens::instance().pinBadgeText(), ThemeTokens::instance().pinBadgeBg());
            else
                m_btnPin->setUseAccent(false);
            reloadContent();
            return;
        }
        emit toastRequested(QStringLiteral("未在当前项目中找到便签「%1」").arg(targetTitle), true);
    }
}

// ============================================================================
// 4. NoteEditorOverlay (Rich Toolbar Markdown Editor + Inline Drawers)
// ============================================================================
NoteEditorOverlay::NoteEditorOverlay(StorageManager *storage,
                                     LanSyncManager *sync,
                                     const QString &projectName,
                                     const QString &noteId,
                                     QWidget *parentWindow)
    : InWindowModalOverlay(parentWindow)
    , m_storage(storage)
    , m_sync(sync)
    , m_projectName(projectName)
    , m_noteId(noteId)
{
    const ThemeTokens &t = ThemeTokens::instance();
    m_initialContent = m_storage ? m_storage->readNote(m_projectName, m_noteId) : QString();
    m_initialContent.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    m_initialContent.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    m_isPinned = m_storage ? m_storage->isNotePinned(m_projectName, m_noteId) : false;
    m_initialPinned = m_isPinned;

    const QPair<QString, QString> split = StorageManager::splitTitleAndBody(m_initialContent);
    const QString baseTitle = split.first.isEmpty() ? QStringLiteral("新建便签") : split.first;
    m_commitRemark = QStringLiteral("更新便签「%1」").arg(baseTitle);

    const bool narrow = isNarrowHost(parentWindow);
    m_narrowLayout = narrow;
    setNarrowLayoutMode(InWindowModalOverlay::NarrowLayoutMode::FullScreen);
    auto *card = new QWidget(this);
    auto *vbox = new QVBoxLayout(card);
    vbox->setContentsMargins(narrow ? 14 : 24, narrow ? 10 : 16, narrow ? 14 : 24, narrow ? 12 : 20);
    vbox->setSpacing(narrow ? 8 : 10);

    // 1. Top Bar: ✕ close | [👁 预览] [✓ 保存]
    auto *topBar = new QHBoxLayout();
    auto *btnClose = new TopIconButton(VectorIcons::Close, false, QStringLiteral("保存并关闭"), card);
    btnClose->setFixedSize(32, 32);
    connect(btnClose, &QPushButton::clicked, this, &NoteEditorOverlay::saveAndClose);

    auto *btnPreview = new QPushButton(QStringLiteral("预览"), card);
    btnPreview->setIcon(VectorIcons::icon(VectorIcons::Eye, t.textPrimary(), 14, devicePixelRatioF()));
    btnPreview->setIconSize(QSize(14, 14));
    btnPreview->setMinimumWidth(narrow ? 76 : 86);
    btnPreview->setFixedHeight(35);
    btnPreview->setCursor(Qt::PointingHandCursor);
    UiFx::setRippleRadius(btnPreview, 10);
    btnPreview->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; border: 1px solid %2; border-radius: 10px; padding: 0 12px; color: %3; font-weight: bold; font-size: 12px; }"
        "QPushButton:hover { background: %4; border-color: %5; }"
        "QPushButton:pressed { padding-top: 1px; }")
        .arg(t.bgSubtle().name(), t.borderNormal().name(), t.textPrimary().name(),
             t.borderNormal().name(), t.borderStrong().name()));
    connect(btnPreview, &QPushButton::clicked, this, &NoteEditorOverlay::saveAndPreview);

    auto *btnSave = new QPushButton(QStringLiteral("保存"), card);
    btnSave->setIcon(VectorIcons::icon(VectorIcons::Check, t.onAccent(), 13, devicePixelRatioF()));
    btnSave->setIconSize(QSize(13, 13));
    btnSave->setMinimumWidth(narrow ? 80 : 88);
    btnSave->setFixedHeight(35);
    btnSave->setCursor(Qt::PointingHandCursor);
    UiFx::setRippleRadius(btnSave, 10);
    UiFx::setRippleColor(btnSave, t.onAccent());
    btnSave->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; border: none; border-radius: 10px; padding: 0 14px; color: %2; font-weight: bold; font-size: 12px; }"
        "QPushButton:hover { background: %3; }"
        "QPushButton:pressed { background: %4; padding-top: 1px; }")
        .arg(t.accent.name(), t.onAccent().name(), t.accentHover().name(), t.accentPressed().name()));
    connect(btnSave, &QPushButton::clicked, this, &NoteEditorOverlay::saveAndClose);

    auto *scSave = new QShortcut(QKeySequence::Save, card);
    connect(scSave, &QShortcut::activated, this, &NoteEditorOverlay::saveAndClose);

    m_lockBadge = new QLabel(card);
    m_lockBadge->setStyleSheet(QStringLiteral(
        "background: %1; color: %2; border-radius: 8px; padding: 3px 8px; font-size: 11px; font-weight: bold;")
        .arg(t.pinBadgeBg().name(), t.pinBadgeText().name()));
    m_lockBadge->hide();

    topBar->addWidget(btnClose);
    topBar->addSpacing(8);
    topBar->addWidget(m_lockBadge);
    topBar->addStretch(1);
    topBar->addWidget(btnPreview);
    topBar->addSpacing(6);
    topBar->addWidget(btnSave);
    vbox->addLayout(topBar);

    // 2. Secondary Pill Bar: [Folder 项目] [Pin 已置顶] [GitNode 修改备注]
    auto *pillScroll = new QScrollArea(card);
    pillScroll->setObjectName(QStringLiteral("pillScroll"));
    pillScroll->setFixedHeight(34);
    pillScroll->setWidgetResizable(true);
    pillScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    pillScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    pillScroll->setStyleSheet(QStringLiteral("QScrollArea#pillScroll { background: transparent; border: none; }"));

    auto *pillHost = new QWidget(pillScroll);
    auto *pillRow = new QHBoxLayout(pillHost);
    pillRow->setContentsMargins(0, 0, 0, 0);
    pillRow->setSpacing(narrow ? 6 : 8);

    const QString pillBaseStyle = QStringLiteral(
        "QPushButton { background: %1; border: 1px solid %2; border-radius: 13px; padding: 0 11px; color: %3; font-size: 12px; }"
        "QPushButton:hover { background: %4; border-color: %5; }"
        "QPushButton:pressed { padding-top: 1px; }")
        .arg(t.bgCanvas().name(), t.borderNormal().name(), t.textPrimary().name(), t.bgSubtle().name(), t.accent.name());

    m_btnProjPill = new DropdownPillButton(QStringLiteral(" %1").arg(m_projectName), t.textMuted(), pillHost);
    m_btnProjPill->setIcon(VectorIcons::icon(VectorIcons::Folder, t.accent, 13, devicePixelRatioF()));
    m_btnProjPill->setIconSize(QSize(13, 13));
    m_btnProjPill->setFixedHeight(28);
    m_btnProjPill->setCursor(Qt::PointingHandCursor);
    UiFx::setRippleRadius(m_btnProjPill, 13);
    m_btnProjPill->setStyleSheet(pillBaseStyle + QStringLiteral(" QPushButton { padding: 0 24px 0 11px; }"));

    m_btnPinPill = new QPushButton(pillHost);
    m_btnPinPill->setFixedHeight(28);
    m_btnPinPill->setCursor(Qt::PointingHandCursor);
    UiFx::setRippleRadius(m_btnPinPill, 13);
    updatePinPillStyle();

    m_btnRemarkPill = new QPushButton(QStringLiteral("修改备注"), pillHost);
    m_btnRemarkPill->setIcon(VectorIcons::icon(VectorIcons::GitNode, t.textMuted(), 14, devicePixelRatioF()));
    m_btnRemarkPill->setIconSize(QSize(14, 14));
    m_btnRemarkPill->setFixedHeight(28);
    m_btnRemarkPill->setCursor(Qt::PointingHandCursor);
    UiFx::setRippleRadius(m_btnRemarkPill, 13);
    m_btnRemarkPill->setStyleSheet(pillBaseStyle);

    pillRow->addWidget(m_btnProjPill);
    pillRow->addWidget(m_btnPinPill);
    pillRow->addWidget(m_btnRemarkPill);
    pillRow->addStretch(1);
    UiFx::attachTransparentScrollWidget(pillScroll, pillHost, true, false);
    vbox->addWidget(pillScroll);

    // Inline project switcher drawer (horizontally scrollable for mobile safety)
    m_projectDrawer = new QWidget(card);
    m_projectDrawer->setObjectName(QStringLiteral("projDrawer"));
    m_projectDrawer->hide();
    m_projectDrawer->setStyleSheet(QStringLiteral(
        "QWidget#projDrawer { background: %1; border: 1px solid %2; border-radius: 10px; }")
        .arg(t.bgCanvas().name(), t.borderNormal().name()));
    auto *projDrawerOuter = new QHBoxLayout(m_projectDrawer);
    projDrawerOuter->setContentsMargins(10, 5, 10, 5);
    projDrawerOuter->setSpacing(6);
    auto *projHint = new QLabel(QStringLiteral("归属项目："), m_projectDrawer);
    projHint->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; border: none; background: transparent;").arg(t.textMuted().name()));
    projDrawerOuter->addWidget(projHint);

    auto *projListScroll = new QScrollArea(m_projectDrawer);
    projListScroll->setObjectName(QStringLiteral("projDrawerScroll"));
    projListScroll->setFixedHeight(28);
    projListScroll->setWidgetResizable(true);
    projListScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    projListScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    projListScroll->setStyleSheet(QStringLiteral("QScrollArea#projDrawerScroll { background: transparent; border: none; }"));
    auto *projScrollHost = new QWidget(projListScroll);
    auto *projDrawerRow = new QHBoxLayout(projScrollHost);
    projDrawerRow->setContentsMargins(0, 0, 0, 0);
    projDrawerRow->setSpacing(6);
    if (m_storage) {
        for (const QString &proj : m_storage->listProjects()) {
            const bool isCur = (proj == m_projectName);
            auto *pb = new QPushButton(proj, projScrollHost);
            pb->setProperty("projName", proj);
            pb->setCursor(Qt::PointingHandCursor);
            UiFx::setRippleRadius(pb, 6);
            UiFx::setRippleColor(pb, t.accent);
            auto styleProjBtn = [](QPushButton *btn, bool cur) {
                const ThemeTokens &tk = ThemeTokens::instance();
                btn->setStyleSheet(QStringLiteral(
                    "QPushButton { background: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 3px 10px; font-size: 11px; font-weight: %4; }"
                    "QPushButton:hover { border-color: %5; background: %6; }"
                    "QPushButton:pressed { padding-top: 4px; }")
                    .arg(cur ? tk.accentSoftBg().name() : tk.bgSurface().name(),
                         cur ? tk.accent.name() : tk.textPrimary().name(),
                         cur ? tk.accent.name() : tk.borderNormal().name(),
                         cur ? QStringLiteral("bold") : QStringLiteral("normal"),
                         tk.accent.name(),
                         cur ? tk.accentSoftBg().name() : tk.bgSubtle().name()));
            };
            styleProjBtn(pb, isCur);
            connect(pb, &QPushButton::clicked, this, [this, proj, projScrollHost, styleProjBtn]() {
                if (proj != m_projectName && m_storage) {
                    saveToDisk(false, false);
                    if (m_storage->moveNoteProject(m_projectName, proj, m_noteId)) {
                        const QString oldProj = m_projectName;
                        m_projectName = proj;
                        m_btnProjPill->setText(QStringLiteral(" %1").arg(proj));
                        for (QPushButton *btn : projScrollHost->findChildren<QPushButton *>())
                            styleProjBtn(btn, btn->property("projName").toString() == m_projectName);
                        if (m_sync) {
                            m_sync->sendFocusLock(oldProj, m_noteId, false);
                            m_sync->sendFocusLock(m_projectName, m_noteId, true);
                            const qint64 ts = QDateTime::currentMSecsSinceEpoch();
                            m_sync->notifyLocalNoteDeleted(oldProj, m_noteId, ts);
                            m_sync->notifyLocalNoteSaved(m_projectName, m_noteId);
                        }
                        emit noteCommitted(oldProj, m_noteId);
                        emit noteCommitted(m_projectName, m_noteId);
                        emit toastRequested(QStringLiteral("已移至项目「%1」").arg(proj), false);
                    }
                }
                animateHeight(m_projectDrawer, false);
            });
            projDrawerRow->addWidget(pb);
        }
    }
    projDrawerRow->addStretch(1);
    UiFx::attachTransparentScrollWidget(projListScroll, projScrollHost, true, false);
    projDrawerOuter->addWidget(projListScroll, 1);
    vbox->addWidget(m_projectDrawer);

    // Inline commit remark editor drawer (replaces QInputDialog)
    m_remarkDrawer = new QWidget(card);
    m_remarkDrawer->setObjectName(QStringLiteral("remarkDrawer"));
    m_remarkDrawer->hide();
    m_remarkDrawer->setStyleSheet(QStringLiteral(
        "QWidget#remarkDrawer { background: %1; border: 1px solid %2; border-radius: 10px; }")
        .arg(t.bgCanvas().name(), t.borderNormal().name()));
    auto *remRow = new QHBoxLayout(m_remarkDrawer);
    remRow->setContentsMargins(10, 6, 10, 6);
    remRow->setSpacing(8);
    auto *remLbl = new QLabel(QStringLiteral("版本备注："), m_remarkDrawer);
    remLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; border: none; background: transparent;").arg(t.textMuted().name()));
    m_remarkEdit = new QLineEdit(m_commitRemark, m_remarkDrawer);
    m_remarkEdit->setPlaceholderText(QStringLiteral("输入本次提交备注（保存至 .history 快照）..."));
    m_remarkEdit->setStyleSheet(QStringLiteral(
        "QLineEdit { background: %1; border: 1px solid %2; border-radius: 6px; padding: 4px 8px; color: %3; font-size: 12px; }")
        .arg(t.bgSurface().name(), t.borderNormal().name(), t.textPrimary().name()));
    auto *btnRemOk = makeActionButton(QStringLiteral("确认"), true, false, m_remarkDrawer, 10);
    btnRemOk->setFixedHeight(28);
    auto applyRemark = [this]() {
        const QString val = m_remarkEdit->text().trimmed();
        if (!val.isEmpty())
            m_commitRemark = val;
        m_btnRemarkPill->setText(QStringLiteral("备注：%1").arg(m_commitRemark.left(12)));
        animateHeight(m_remarkDrawer, false);
    };
    connect(m_remarkEdit, &QLineEdit::returnPressed, this, applyRemark);
    connect(btnRemOk, &QPushButton::clicked, this, applyRemark);
    remRow->addWidget(remLbl);
    remRow->addWidget(m_remarkEdit, 1);
    remRow->addWidget(btnRemOk);
    vbox->addWidget(m_remarkDrawer);

    connect(m_btnProjPill, &QPushButton::clicked, this, [this]() { toggleInlineDrawer(m_projectDrawer); });
    connect(m_btnPinPill, &QPushButton::clicked, this, [this]() {
        m_isPinned = !m_isPinned;
        updatePinPillStyle();
    });
    connect(m_btnRemarkPill, &QPushButton::clicked, this, [this]() {
        toggleInlineDrawer(m_remarkDrawer);
        if (m_remarkDrawer->property("fxDrawerOpen").toBool())
            m_remarkEdit->setFocus();
    });

    // 3. Large Borderless Title Input
    m_titleEdit = new QLineEdit(split.first, card);
    m_titleEdit->setPlaceholderText(QStringLiteral("输入便签标题..."));
    m_titleEdit->setStyleSheet(QStringLiteral(
        "QLineEdit { border: none; background: transparent; color: %1; font-size: 21px; font-weight: bold; padding: 2px 0; }")
        .arg(t.textPrimary().name()));
    vbox->addWidget(m_titleEdit);

    // 4. Rich Format Toolbar
    m_editor = new NoteEditor(m_storage, card);
    m_editor->setPlainTextNoUndo(split.second);
    m_editor->setPlaceholderText(QStringLiteral("支持 Markdown (# 标题、**粗体**、- [ ] 待办) 与 Ctrl+V 截图 SHA-1 去重入池..."));
    if (narrow) {
        m_editor->setStyleSheet(QStringLiteral(
            "QPlainTextEdit { background: transparent; color: %1; border: none; padding: 6px 2px; font-size: 15px; selection-background-color: %2; }")
            .arg(t.textPrimary().name(), t.accent.name()));
    } else {
        m_editor->setStyleSheet(QStringLiteral(
            "QPlainTextEdit { background: %1; color: %2; border: 1px solid %3; border-radius: 12px; padding: 14px; font-size: 13px; selection-background-color: %4; }"
            "QPlainTextEdit:hover { border-color: %5; }"
            "QPlainTextEdit:focus { border: 1.5px solid %4; }")
            .arg(t.bgCanvas().name(), t.textPrimary().name(), t.borderNormal().name(), t.accent.name(), t.borderStrong().name()));
    }

    auto *toolScroll = new QScrollArea(card);
    toolScroll->setObjectName(QStringLiteral("editorToolScroll"));
    toolScroll->setFixedHeight(34);
    toolScroll->setWidgetResizable(true);
    toolScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    toolScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    toolScroll->setStyleSheet(QStringLiteral("QScrollArea#editorToolScroll { background: transparent; border: none; }"));

    auto *toolHost = new QWidget(toolScroll);
    auto *toolRow = new QHBoxLayout(toolHost);
    toolRow->setContentsMargins(0, 0, 0, 0);
    toolRow->setSpacing(2);

    auto addFmtBtn = [&](const QString &label, const QString &tip, bool accentCol, std::function<void()> onClick) {
        auto *b = new QPushButton(label, toolHost);
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(tip);
        b->setFixedHeight(28);
        UiFx::setRippleRadius(b, 7);
        UiFx::setRippleColor(b, accentCol ? t.accent : t.textPrimary());
        b->setStyleSheet(QStringLiteral(
            "QPushButton { border: none; background: transparent; color: %1; font-weight: %2; font-size: 12px; padding: 3px 7px; border-radius: 7px; }"
            "QPushButton:hover { background: %3; color: %4; }"
            "QPushButton:pressed { background: %5; padding-top: 4px; }")
            .arg(accentCol ? t.accent.name() : t.textMuted().name(),
                 accentCol ? QStringLiteral("bold") : QStringLiteral("600"),
                 t.bgSubtle().name(),
                 t.textPrimary().name(),
                 t.borderNormal().name()));
        connect(b, &QPushButton::clicked, this, [this, fn = std::move(onClick)]() {
            fn();
            m_editor->setFocus();
        });
        toolRow->addWidget(b);
        return b;
    };

    auto addDividerPipe = [&]() {
        auto *p = new QLabel(QStringLiteral("|"), toolHost);
        p->setStyleSheet(QStringLiteral("color: %1; background: transparent; padding: 0 3px;").arg(t.borderNormal().name()));
        toolRow->addWidget(p);
    };

    addFmtBtn(QStringLiteral("H1"), QStringLiteral("插入一级标题"), false, [this]() { insertLinePrefix(QStringLiteral("# ")); });
    addFmtBtn(QStringLiteral("H2"), QStringLiteral("插入二级标题"), false, [this]() { insertLinePrefix(QStringLiteral("## ")); });
    addDividerPipe();
    addFmtBtn(QStringLiteral("B"), QStringLiteral("加粗"), false, [this]() { wrapSelection(QStringLiteral("**"), QStringLiteral("**"), QStringLiteral("粗体")); });
    addFmtBtn(QStringLiteral("I"), QStringLiteral("斜体"), false, [this]() { wrapSelection(QStringLiteral("*"), QStringLiteral("*"), QStringLiteral("斜体")); });
    addFmtBtn(QStringLiteral("S"), QStringLiteral("删除线"), false, [this]() { wrapSelection(QStringLiteral("~~"), QStringLiteral("~~"), QStringLiteral("删除线")); });
    addDividerPipe();
    auto *btnTodo = addFmtBtn(QString(), QStringLiteral("插入待办事项"), true, [this]() { insertLinePrefix(QStringLiteral("- [ ] ")); });
    btnTodo->setIcon(VectorIcons::icon(VectorIcons::CheckSquare, t.accent, 14, devicePixelRatioF()));
    btnTodo->setIconSize(QSize(14, 14));
    btnTodo->setFixedSize(28, 28);
    auto *btnList = addFmtBtn(QString(), QStringLiteral("插入无序列表"), false, [this]() { insertLinePrefix(QStringLiteral("- ")); });
    btnList->setIcon(VectorIcons::icon(VectorIcons::BulletList, t.textMuted(), 13, devicePixelRatioF()));
    btnList->setIconSize(QSize(13, 13));
    btnList->setFixedSize(28, 28);
    auto *btnQuote = addFmtBtn(QString(), QStringLiteral("插入引用块"), false, [this]() { insertLinePrefix(QStringLiteral("> ")); });
    btnQuote->setIcon(VectorIcons::icon(VectorIcons::Quote, t.textMuted(), 13, devicePixelRatioF()));
    btnQuote->setIconSize(QSize(13, 13));
    btnQuote->setFixedSize(28, 28);
    addFmtBtn(QStringLiteral("<>"), QStringLiteral("行内代码"), false, [this]() { wrapSelection(QStringLiteral("`"), QStringLiteral("`"), QStringLiteral("代码")); });
    addDividerPipe();

    // Note Ref inline drawer (horizontally scrollable for mobile & many notes)
    m_refDrawer = new QWidget(card);
    m_refDrawer->setObjectName(QStringLiteral("refDrawer"));
    m_refDrawer->hide();
    m_refDrawer->setStyleSheet(QStringLiteral(
        "QWidget#refDrawer { background: %1; border: 1px solid %2; border-radius: 10px; }")
        .arg(t.bgCanvas().name(), t.borderNormal().name()));
    auto *refOuter = new QHBoxLayout(m_refDrawer);
    refOuter->setContentsMargins(10, 5, 10, 5);
    refOuter->setSpacing(6);
    auto *refLbl = new QLabel(QStringLiteral("引用便签："), m_refDrawer);
    refLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; border: none; background: transparent;").arg(t.textMuted().name()));
    refOuter->addWidget(refLbl);

    auto *refScroll = new QScrollArea(m_refDrawer);
    refScroll->setObjectName(QStringLiteral("refDrawerScroll"));
    refScroll->setFixedHeight(28);
    refScroll->setWidgetResizable(true);
    refScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    refScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    refScroll->setStyleSheet(QStringLiteral("QScrollArea#refDrawerScroll { background: transparent; border: none; }"));
    auto *refHost = new QWidget(refScroll);
    auto *refLayout = new QHBoxLayout(refHost);
    refLayout->setContentsMargins(0, 0, 0, 0);
    refLayout->setSpacing(6);
    if (m_storage) {
        int addedRef = 0;
        for (const NoteInfo &ni : m_storage->listNotes(m_projectName)) {
            if (ni.id == m_noteId)
                continue;
            auto *rb = new QPushButton(ni.title, refHost);
            rb->setCursor(Qt::PointingHandCursor);
            UiFx::setRippleRadius(rb, 6);
            UiFx::setRippleColor(rb, t.accent);
            rb->setStyleSheet(QStringLiteral(
                "QPushButton { background: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 3px 9px; font-size: 11px; }"
                "QPushButton:hover { border-color: %2; background: %4; }"
                "QPushButton:pressed { padding-top: 4px; }")
                .arg(t.bgSurface().name(), t.accent.name(), t.borderNormal().name(), t.accentSoftBg().name()));
            const QString refTitle = ni.title;
            connect(rb, &QPushButton::clicked, this, [this, refTitle]() {
                m_editor->insertPlainText(QStringLiteral("[[%1]]").arg(refTitle));
                animateHeight(m_refDrawer, false);
                m_editor->setFocus();
            });
            refLayout->addWidget(rb);
            ++addedRef;
        }
        if (addedRef == 0) {
            auto *noneLbl = new QLabel(QStringLiteral("暂无其他可引用便签"), refHost);
            noneLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; border: none; background: transparent;").arg(t.textMuted().name()));
            refLayout->addWidget(noneLbl);
        }
    }
    refLayout->addStretch(1);
    UiFx::attachTransparentScrollWidget(refScroll, refHost, true, false);
    refOuter->addWidget(refScroll, 1);

    auto *btnRefNote = addFmtBtn(QStringLiteral("引用便签"), QStringLiteral("插入同项目便签双链"), true, [this]() {
        toggleInlineDrawer(m_refDrawer);
    });
    btnRefNote->setIcon(VectorIcons::icon(VectorIcons::Link, t.accent, 13, devicePixelRatioF()));
    btnRefNote->setIconSize(QSize(13, 13));
    auto *btnAddImg = addFmtBtn(QStringLiteral("添加图片"), QStringLiteral("选择图片存入 SHA-1 去重池"), false, [this]() {
        pickAndInsertImage();
    });
    btnAddImg->setIcon(VectorIcons::icon(VectorIcons::Image, t.textMuted(), 13, devicePixelRatioF()));
    btnAddImg->setIconSize(QSize(13, 13));

    auto *btnImpMd = addFmtBtn(QStringLiteral("导入 .md"), QStringLiteral("从外部 Markdown/文本追加内容"), false, [this]() {
        QPointer<NoteEditorOverlay> self(this);
        const QString docPath = QFileDialog::getOpenFileName(
            this, QStringLiteral("选择导入 Markdown"), QString(),
            QStringLiteral("Markdown / Text (*.md *.markdown *.txt);;All Files (*)"));
        if (!self || docPath.isEmpty())
            return;
        if (self->m_editorImportThread) {
            emit self->toastRequested(QStringLiteral("正在后台读取文档，请稍候…"), false);
            return;
        }

        struct EditorReadResult {
            QString decoded;
            QString error;
        };
        auto out = std::make_shared<EditorReadResult>();
        QThread *th = QThread::create([docPath, out]() {
            out->decoded = StorageManager::readExternalTextFile(docPath, &out->error);
        });
        self->m_editorImportThread = th;

        connect(th, &QThread::finished, self, [self, th, out]() {
            th->wait();
            if (self && self->m_editorImportThread == th)
                self->m_editorImportThread = nullptr;
            th->deleteLater();
            if (!self || self->m_savedOrClosing)
                return;
            if (!out->error.isEmpty() || out->decoded.isNull()) {
                emit self->toastRequested(
                    out->error.isEmpty() ? QStringLiteral("无法读取所选文档") : out->error,
                    true);
                return;
            }
            if (self->m_editor)
                self->m_editor->insertPlainText(out->decoded);
            emit self->toastRequested(QStringLiteral("已导入并插入到光标位置"), false);
        }, Qt::QueuedConnection);

        th->start();

        QPointer<QThread> thGuard(th);
        QTimer::singleShot(200, self, [self, thGuard]() {
            if (self && thGuard && thGuard == self->m_editorImportThread)
                emit self->toastRequested(QStringLiteral("正在后台读取文档，请稍候…"), false);
        });
    });
    btnImpMd->setIcon(VectorIcons::icon(VectorIcons::FileText, t.textMuted(), 13, devicePixelRatioF()));
    btnImpMd->setIconSize(QSize(13, 13));
    toolRow->addStretch(1);
    UiFx::attachTransparentScrollWidget(toolScroll, toolHost, true, false);
    vbox->addWidget(toolScroll);
    vbox->addWidget(m_refDrawer);

    auto *sep = new QFrame(card);
    sep->setFixedHeight(1);
    sep->setStyleSheet(QStringLiteral("background: %1; border: none;").arg(t.bgSubtle().name()));
    vbox->addWidget(sep);

    vbox->addWidget(m_editor, 1);

    // Attachment header + rounded thumbnail cards gallery (matches mobile sheet)
    m_attachBar = new QWidget(card);
    m_attachBar->setAutoFillBackground(false);
    auto *attachBarVBox = new QVBoxLayout(m_attachBar);
    attachBarVBox->setContentsMargins(0, 2, 0, 0);
    attachBarVBox->setSpacing(6);

    auto *attachSep = new QFrame(m_attachBar);
    attachSep->setFixedHeight(1);
    attachSep->setStyleSheet(QStringLiteral("background: %1; border: none;").arg(t.bgSubtle().name()));
    attachBarVBox->addWidget(attachSep);

    auto *attachHdr = new QHBoxLayout();
    attachHdr->setContentsMargins(0, 2, 0, 0);
    attachHdr->setSpacing(6);
    auto *attIcon = new QLabel(m_attachBar);
    attIcon->setPixmap(VectorIcons::pixmap(VectorIcons::Image, t.accent, 14, devicePixelRatioF()));
    attIcon->setFixedSize(16, 16);
    attIcon->setAlignment(Qt::AlignCenter);
    attIcon->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    m_attachCountLabel = new QLabel(QStringLiteral("图片附件 (0 张)"), m_attachBar);
    m_attachCountLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; font-weight: bold; background: transparent;")
                                          .arg(t.textMuted().name()));
    m_btnAttachAdd = new QPushButton(QStringLiteral("+ 继续添加"), m_attachBar);
    m_btnAttachAdd->setCursor(Qt::PointingHandCursor);
    m_btnAttachAdd->setFixedHeight(26);
    UiFx::setRippleRadius(m_btnAttachAdd, 7);
    UiFx::setRippleColor(m_btnAttachAdd, t.accent);
    m_btnAttachAdd->setStyleSheet(QStringLiteral(
        "QPushButton { border: none; background: transparent; color: %1; font-size: 12px; font-weight: bold; padding: 0 8px; border-radius: 7px; }"
        "QPushButton:hover { background: %2; }"
        "QPushButton:pressed { padding-top: 1px; }")
        .arg(t.accent.name(), t.accentSoftBg().name()));
    connect(m_btnAttachAdd, &QPushButton::clicked, this, [this]() {
        pickAndInsertImage();
        m_editor->setFocus();
    });
    attachHdr->addWidget(attIcon);
    attachHdr->addWidget(m_attachCountLabel);
    attachHdr->addStretch(1);
    attachHdr->addWidget(m_btnAttachAdd);
    attachBarVBox->addLayout(attachHdr);

    m_attachScroll = new QScrollArea(m_attachBar);
    m_attachScroll->setObjectName(QStringLiteral("attachChipScroll"));
    m_attachScroll->setFixedHeight(84);
    m_attachScroll->setWidgetResizable(true);
    m_attachScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_attachScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_attachScroll->setStyleSheet(QStringLiteral("QScrollArea#attachChipScroll { background: transparent; border: none; }"));
    auto *attachHost = new QWidget(m_attachScroll);
    m_attachLayout = new QHBoxLayout(attachHost);
    m_attachLayout->setContentsMargins(0, 2, 0, 2);
    m_attachLayout->setSpacing(10);
    UiFx::attachTransparentScrollWidget(m_attachScroll, attachHost, true, false);
    attachBarVBox->addWidget(m_attachScroll);
    vbox->addWidget(m_attachBar);
    rebuildAttachmentChips();

    connect(m_titleEdit, &QLineEdit::textChanged, this, &NoteEditorOverlay::onEditorTextChanged);
    connect(m_editor, &QPlainTextEdit::textChanged, this, &NoteEditorOverlay::onEditorTextChanged);
    connect(m_editor, &NoteEditor::imagePreviewRequested, this, &NoteEditorOverlay::imagePreviewRequested);
    connect(m_editor, &NoteEditor::filesDropped, this, &NoteEditorOverlay::filesDroppedRequested);

    m_attachDebounceTimer = new QTimer(this);
    m_attachDebounceTimer->setSingleShot(true);
    m_attachDebounceTimer->setInterval(250);
    connect(m_attachDebounceTimer, &QTimer::timeout, this, &NoteEditorOverlay::rebuildAttachmentChips);

    m_liveSyncTimer = new QTimer(this);
    m_liveSyncTimer->setSingleShot(true);
    m_liveSyncTimer->setInterval(150);
    connect(m_liveSyncTimer, &QTimer::timeout, this, [this]() {
        if (m_sync && m_editor && m_editor->document()
            && m_editor->document()->characterCount() <= 128 * 1024) {
            m_sync->sendLiveEditText(m_projectName, m_noteId, assembledMarkdown());
        }
    });

    m_snapshotTimer = new QTimer(this);
    m_snapshotTimer->setSingleShot(true);
    m_snapshotTimer->setInterval(30000);
    connect(m_snapshotTimer, &QTimer::timeout, this, &NoteEditorOverlay::onAutoSnapshot);

    if (m_sync) {
        m_sync->sendFocusLock(m_projectName, m_noteId, true);
        connect(m_sync, &LanSyncManager::remoteFocusLockChanged, this,
                [this](const QString &proj, const QString &nId, const QString &locker, bool locked) {
                    if (proj != m_projectName || nId != m_noteId)
                        return;
                    if (locked) {
                        m_lockBadge->setText(QStringLiteral("%1 正在编辑").arg(locker));
                        m_lockBadge->show();
                    } else {
                        m_lockBadge->hide();
                    }
                });
        connect(m_sync, &LanSyncManager::remoteLiveTextReceived, this,
                [this](const QString &proj, const QString &nId, const QString &content) {
                    if (proj != m_projectName || nId != m_noteId)
                        return;
                    const QPair<QString, QString> p = StorageManager::splitTitleAndBody(content);
                    const bool blockTitle = m_titleEdit->blockSignals(true);
                    if (!p.first.isEmpty() || !m_titleEdit->hasFocus())
                        m_titleEdit->setText(p.first);
                    m_titleEdit->blockSignals(blockTitle);
                    m_editor->setPlainTextNoUndo(p.second);
                    rebuildAttachmentChips();
                });
    }

    setCenterCard(card, 720, 560);
    m_editor->setFocus();
}

NoteEditorOverlay::~NoteEditorOverlay()
{
    if (m_editorImportThread) {
        m_editorImportThread->requestInterruption();
        m_editorImportThread->wait();
        delete m_editorImportThread;
        m_editorImportThread = nullptr;
    }
    if (m_sync)
        m_sync->sendFocusLock(m_projectName, m_noteId, false);
}

void NoteEditorOverlay::updatePinPillStyle()
{
    const ThemeTokens &t = ThemeTokens::instance();
    m_btnPinPill->setIcon(VectorIcons::icon(VectorIcons::Pin, m_isPinned ? t.pinBadgeText() : t.textMuted(), 13, devicePixelRatioF()));
    m_btnPinPill->setIconSize(QSize(13, 13));
    if (m_isPinned) {
        UiFx::setRippleColor(m_btnPinPill, t.pinBadgeText());
        m_btnPinPill->setText(QStringLiteral("已置顶"));
        m_btnPinPill->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; border: 1px solid %2; border-radius: 13px; padding: 0 12px; color: %3; font-weight: bold; font-size: 12px; }"
            "QPushButton:pressed { padding-top: 1px; }")
            .arg(t.pinBadgeBg().name(), t.pinBadgeBorder().name(), t.pinBadgeText().name()));
    } else {
        UiFx::setRippleColor(m_btnPinPill, t.accent);
        m_btnPinPill->setText(QStringLiteral("置顶"));
        m_btnPinPill->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; border: 1px solid %2; border-radius: 13px; padding: 0 12px; color: %3; font-size: 12px; }"
            "QPushButton:hover { background: %4; border-color: %5; }"
            "QPushButton:pressed { padding-top: 1px; }")
            .arg(t.bgCanvas().name(), t.borderNormal().name(), t.textMuted().name(), t.bgSubtle().name(), t.borderStrong().name()));
    }
}

void NoteEditorOverlay::toggleInlineDrawer(QWidget *drawer)
{
    const bool nextVis = !drawer->property("fxDrawerOpen").toBool();
    for (QWidget *d : {m_projectDrawer, m_remarkDrawer, m_refDrawer}) {
        if (d != drawer)
            animateHeight(d, false);
    }
    animateHeight(drawer, nextVis);
}

void NoteEditorOverlay::wrapSelection(const QString &prefix, const QString &suffix, const QString &placeholder)
{
    QTextCursor tc = m_editor->textCursor();
    const QString sel = tc.selectedText();
    if (sel.isEmpty()) {
        tc.insertText(prefix + placeholder + suffix);
        tc.movePosition(QTextCursor::Left, QTextCursor::MoveAnchor, suffix.size());
        tc.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, placeholder.size());
    } else {
        tc.insertText(prefix + sel + suffix);
    }
    m_editor->setTextCursor(tc);
}

void NoteEditorOverlay::insertLinePrefix(const QString &prefix)
{
    QTextCursor tc = m_editor->textCursor();
    if (!tc.atBlockStart())
        tc.insertText(QStringLiteral("\n"));
    tc.insertText(prefix);
    m_editor->setTextCursor(tc);
}

QString NoteEditorOverlay::assembledMarkdown() const
{
    return StorageManager::joinTitleAndBody(m_titleEdit->text(), m_editor->toPlainText());
}

void NoteEditorOverlay::onEditorTextChanged()
{
    if (m_attachDebounceTimer)
        m_attachDebounceTimer->start();
    if (m_editor && m_editor->document() && m_editor->document()->characterCount() <= 128 * 1024)
        m_liveSyncTimer->start();
    else if (m_liveSyncTimer)
        m_liveSyncTimer->stop();
    m_snapshotTimer->start();
}

void NoteEditorOverlay::pickAndInsertImage()
{
    if (!m_storage)
        return;
    QPointer<NoteEditorOverlay> self(this);
    const QString imgPath = QFileDialog::getOpenFileName(
        this, QStringLiteral("选择插入图片"), QString(),
        QStringLiteral("Images (*.png *.jpg *.jpeg *.bmp *.webp *.gif);;All Files (*)"));
    if (!self || imgPath.isEmpty() || !self->m_storage)
        return;
    const QString rel = self->m_storage->importImageFileToPool(imgPath);
    if (!rel.isEmpty())
        self->m_editor->insertPlainText(QStringLiteral("\n![](%1)\n").arg(rel));
    else
        emit self->toastRequested(QStringLiteral("无法读取或解码所选图片"), true);
}

void NoteEditorOverlay::removeAssetReferences(const QString &assetName)
{
    if (!m_editor || assetName.isEmpty())
        return;
    const QString escaped = QRegularExpression::escape(assetName);
    const QRegularExpression refRx(QStringLiteral("!\\[[^\\]]*\\]\\((?:\\./)?assets/%1(?:\\s+\"[^\"]*\")?\\)\\s*\\n?").arg(escaped));
    QString text = m_editor->toPlainText();
    if (!refRx.match(text).hasMatch())
        return;
    text.replace(refRx, QString());
    text.replace(QRegularExpression(QStringLiteral("\\n{3,}")), QStringLiteral("\n\n"));

    QTextCursor tc = m_editor->textCursor();
    tc.select(QTextCursor::Document);
    tc.beginEditBlock();
    tc.insertText(text);
    tc.endEditBlock();
    m_editor->setTextCursor(tc);
}

void NoteEditorOverlay::rebuildAttachmentChips()
{
    if (!m_storage) {
        clearLayoutItems(m_attachLayout);
        m_lastAttachmentAssets.clear();
        m_attachmentsInitialized = true;
        if (m_attachBar)
            m_attachBar->hide();
        return;
    }

    const QStringList assets = StorageManager::extractAssetNames(m_editor->toPlainText());
    struct ValidAsset { QString name; QString abs; };
    QList<ValidAsset> valid;
    QStringList validNames;
    for (const QString &name : assets) {
        const QString abs = m_storage->resolveAssetFileNamePath(name);
        if (!abs.isEmpty() && QFileInfo::exists(abs)) {
            valid.append({name, abs});
            validNames.append(name);
        }
    }

    if (m_attachmentsInitialized && validNames == m_lastAttachmentAssets)
        return;

    m_lastAttachmentAssets = validNames;
    m_attachmentsInitialized = true;
    clearLayoutItems(m_attachLayout);

    if (m_attachCountLabel)
        m_attachCountLabel->setText(QStringLiteral("图片附件 (%1 张)").arg(valid.size()));
    if (m_btnAttachAdd)
        m_btnAttachAdd->setText(valid.isEmpty() ? QStringLiteral("+ 添加图片") : QStringLiteral("+ 继续添加"));

    if (valid.isEmpty()) {
        if (m_attachScroll)
            m_attachScroll->hide();
        if (m_attachBar)
            m_attachBar->setVisible(m_narrowLayout);
        m_attachLayout->addStretch(1);
        return;
    }

    const ThemeTokens &t = ThemeTokens::instance();
    const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
    constexpr int kCardSz = 76;
    constexpr int kImgSz = 74;

    for (const ValidAsset &va : std::as_const(valid)) {
        auto *card = new QWidget(m_attachScroll);
        card->setFixedSize(kCardSz, kCardSz);

        auto *thumbBtn = new QPushButton(card);
        thumbBtn->setGeometry(0, 0, kCardSz, kCardSz);
        thumbBtn->setCursor(Qt::PointingHandCursor);
        thumbBtn->setToolTip(QStringLiteral("点击查看大图"));
        UiFx::setRippleRadius(thumbBtn, 12);
        UiFx::setRippleColor(thumbBtn, Qt::white);
        thumbBtn->setStyleSheet(QStringLiteral(
            "QPushButton { border: 1px solid %1; border-radius: 12px; background: %2; padding: 0; }"
            "QPushButton:hover { border-color: %3; }"
            "QPushButton:pressed { padding-top: 1px; }")
            .arg(t.borderNormal().name(), t.bgCanvas().name(), t.accent.name()));

        const QPixmap pm = NoteCardWidget::loadSmartThumbnail(va.abs, QSize(kImgSz, kImgSz), dpr);
        if (!pm.isNull()) {
            QPixmap rounded(pm.size());
            rounded.setDevicePixelRatio(pm.devicePixelRatio());
            rounded.fill(Qt::transparent);
            QPainter ip(&rounded);
            ip.setRenderHint(QPainter::Antialiasing, true);
            QPainterPath clip;
            clip.addRoundedRect(QRectF(0, 0, kImgSz, kImgSz), 11, 11);
            ip.setClipPath(clip);
            ip.drawPixmap(0, 0, pm);
            ip.end();
            thumbBtn->setIcon(QIcon(rounded));
            thumbBtn->setIconSize(QSize(kImgSz, kImgSz));
        }
        UiFx::attachRipple(thumbBtn, Qt::white, 12);
        const QString absPath = va.abs;
        connect(thumbBtn, &QPushButton::clicked, this, [this, absPath]() {
            emit imagePreviewRequested(absPath);
        });

        auto *delBtn = new QPushButton(card);
        delBtn->setGeometry(kCardSz - 26, 4, 22, 22);
        delBtn->setCursor(Qt::PointingHandCursor);
        delBtn->setToolTip(QStringLiteral("从当前便签移除图片"));
        delBtn->setIcon(VectorIcons::icon(VectorIcons::Trash, Qt::white, 12, dpr));
        delBtn->setIconSize(QSize(12, 12));
        delBtn->setProperty("fxNoRipple", true);
        delBtn->setStyleSheet(QStringLiteral(
            "QPushButton { background: rgba(15, 23, 42, 0.72); border: none; border-radius: 6px; padding: 0; }"
            "QPushButton:hover { background: rgba(220, 38, 38, 0.90); }"));
        delBtn->raise();
        const QString assetName = va.name;
        connect(delBtn, &QPushButton::clicked, this, [this, assetName]() {
            removeAssetReferences(assetName);
        });

        m_attachLayout->addWidget(card);
    }
    m_attachLayout->addStretch(1);
    if (m_attachScroll)
        m_attachScroll->show();
    if (m_attachBar)
        m_attachBar->show();
}

bool NoteEditorOverlay::saveToDisk(bool createSnapshot, bool notifySync)
{
    if (!m_storage)
        return false;

    const QString full = assembledMarkdown();
    const bool contentChanged = (full != m_initialContent);
    const bool pinChanged = (m_isPinned != m_initialPinned);
    if (!contentChanged && !pinChanged)
        return false;

    if (contentChanged) {
        if (!m_storage->writeNote(m_projectName, m_noteId, full))
            return false;
        if (createSnapshot)
            m_storage->saveSnapshotIfChanged(m_noteId, full, m_commitRemark);
        m_initialContent = full;
    }
    if (pinChanged) {
        m_storage->setNotePinned(m_projectName, m_noteId, m_isPinned);
        m_initialPinned = m_isPinned;
    }
    if (notifySync && m_sync)
        m_sync->notifyLocalNoteSaved(m_projectName, m_noteId);
    emit noteCommitted(m_projectName, m_noteId);
    return true;
}

void NoteEditorOverlay::onAutoSnapshot()
{
    saveToDisk(true, true);
}

void NoteEditorOverlay::saveAndClose()
{
    m_savedOrClosing = true;
    saveToDisk(true, true);
    close();
}

void NoteEditorOverlay::saveAndPreview()
{
    m_savedOrClosing = true;
    saveToDisk(true, true);
    const QString proj = m_projectName;
    const QString id = m_noteId;
    close();
    emit previewRequested(proj, id);
}

void NoteEditorOverlay::closeEvent(QCloseEvent *event)
{
    if (!m_savedOrClosing) {
        m_savedOrClosing = true;
        saveToDisk(true, true);
    }
    if (m_sync)
        m_sync->sendFocusLock(m_projectName, m_noteId, false);
    InWindowModalOverlay::closeEvent(event);
}

// ============================================================================
// 5. HistoryOverlay (Version Cards + Dual-Line-Number Diff + 1-Click Rollback)
// ============================================================================
HistoryOverlay::HistoryOverlay(StorageManager *storage,
                               LanSyncManager *sync,
                               const QString &projectName,
                               const QString &noteId,
                               const QString &noteTitle,
                               QWidget *parentWindow)
    : InWindowModalOverlay(parentWindow)
    , m_storage(storage)
    , m_sync(sync)
    , m_projectName(projectName)
    , m_noteId(noteId)
{
    const ThemeTokens &t = ThemeTokens::instance();
    m_currentContent = m_storage ? m_storage->readNote(m_projectName, m_noteId) : QString();
    m_versions = m_storage ? m_storage->listHistoryVersions(m_noteId) : QList<HistoryVersion>();

    const bool narrow = isNarrowHost(parentWindow);
    auto *card = new QWidget(this);
    auto *vbox = new QVBoxLayout(card);
    vbox->setContentsMargins(narrow ? 14 : 24, narrow ? 12 : 18, narrow ? 14 : 24, narrow ? 14 : 20);
    vbox->setSpacing(narrow ? 8 : 10);

    // Header
    auto *topHBox = new QHBoxLayout();
    topHBox->setSpacing(8);
    auto *gitIconLbl = new QLabel(card);
    gitIconLbl->setPixmap(VectorIcons::pixmap(VectorIcons::GitNode, t.accent, 18, devicePixelRatioF()));
    gitIconLbl->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *titleLbl = new QLabel(narrow ? QStringLiteral("历史版本与差异") : QStringLiteral("修改历史与 Git 差异查看"), card);
    titleLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 16px; font-weight: bold; background: transparent;").arg(t.textPrimary().name()));

    auto *cntBadge = new QLabel(QStringLiteral(" %1 版 ").arg(m_versions.size()), card);
    cntBadge->setStyleSheet(QStringLiteral(
        "background: %1; color: %2; border-radius: 10px; padding: 2px 8px; font-size: 11px; font-weight: bold;")
        .arg(t.bgSubtle().name(), t.textMuted().name()));

    auto *btnClose = new TopIconButton(VectorIcons::Close, false, QStringLiteral("关闭"), card);
    connect(btnClose, &QPushButton::clicked, this, &QWidget::close);

    topHBox->addWidget(gitIconLbl);
    topHBox->addWidget(titleLbl);
    topHBox->addSpacing(6);
    topHBox->addWidget(cntBadge);
    topHBox->addStretch(1);
    topHBox->addWidget(btnClose);
    vbox->addLayout(topHBox);

    auto *subLbl = new QLabel(card);
    const QString shownSub = narrow
                                 ? subLbl->fontMetrics().elidedText(QStringLiteral("便签：%1").arg(noteTitle), Qt::ElideRight, 290)
                                 : QStringLiteral("便签：%1").arg(noteTitle);
    subLbl->setText(shownSub);
    subLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; background: transparent;").arg(t.textMuted().name()));
    vbox->addWidget(subLbl);

    // Split body (side-by-side on desktop, stacked on mobile portrait)
    QBoxLayout *splitBox = narrow
        ? static_cast<QBoxLayout *>(new QVBoxLayout())
        : static_cast<QBoxLayout *>(new QHBoxLayout());
    splitBox->setSpacing(narrow ? 8 : 14);

    // Left / Top Column: Version commit cards
    auto *leftCol = new QWidget(card);
    if (narrow)
        leftCol->setFixedHeight(150);
    else
        leftCol->setFixedWidth(252);
    leftCol->setAutoFillBackground(false);
    auto *leftVBox = new QVBoxLayout(leftCol);
    leftVBox->setContentsMargins(0, 6, 0, 0);
    leftVBox->setSpacing(8);

    leftVBox->addLayout(makeIconLabelRow(
        VectorIcons::Clock, t.textMuted(), 14, devicePixelRatioF(),
        QStringLiteral("版本提交历史"),
        QStringLiteral("color: %1; font-size: 12px; font-weight: bold; background: transparent;").arg(t.textMuted().name()),
        leftCol));

    auto *verScroll = new QScrollArea(leftCol);
    verScroll->setObjectName(QStringLiteral("verScroll"));
    verScroll->setWidgetResizable(true);
    verScroll->setStyleSheet(QStringLiteral("QScrollArea#verScroll { background: transparent; border: none; }"));
    auto *verHost = new QWidget(verScroll);
    auto *verListVBox = new QVBoxLayout(verHost);
    verListVBox->setContentsMargins(0, 0, 4, 0);
    verListVBox->setSpacing(8);

    for (int i = 0; i < m_versions.size(); ++i) {
        const HistoryVersion &hv = m_versions.at(i);
        auto *vCard = new QPushButton(verHost);
        vCard->setCursor(Qt::PointingHandCursor);
        vCard->setFixedHeight(84);
        UiFx::setRippleRadius(vCard, 10);
        UiFx::setRippleColor(vCard, t.accent);

        auto *vl = new QVBoxLayout(vCard);
        vl->setContentsMargins(10, 8, 10, 8);
        vl->setSpacing(3);

        auto *r1 = new QHBoxLayout();
        auto *vTag = new QLabel(QStringLiteral(" v%1 ").arg(hv.version), vCard);
        vTag->setObjectName(QStringLiteral("vTag"));
        auto *tTag = new QLabel(hv.timeStr, vCard);
        tTag->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; background: transparent; border: none;").arg(t.textMuted().name()));
        r1->addWidget(vTag);
        r1->addStretch(1);
        r1->addWidget(tTag);

        auto *msgLbl = new QLabel(hv.message, vCard);
        msgLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; font-weight: 500; background: transparent; border: none;").arg(t.textPrimary().name()));

        auto *charLbl = new QLabel(QStringLiteral("%1 字符").arg(hv.charCount), vCard);
        charLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; background: transparent; border: none;").arg(t.textMuted().name()));

        vl->addLayout(r1);
        vl->addWidget(msgLbl);
        vl->addWidget(charLbl);

        connect(vCard, &QPushButton::clicked, this, [this, i]() { selectVersionIndex(i); });
        verListVBox->addWidget(vCard);
        m_versionCards.append(vCard);
    }
    verListVBox->addStretch(1);
    UiFx::attachTransparentScrollWidget(verScroll, verHost, false, true);
    leftVBox->addWidget(verScroll, 1);
    splitBox->addWidget(leftCol);

    // Right Column: Diff Header + Compare Segmented Switch + Rollback + Dual-Line-Number Diff
    auto *rightCol = new QWidget(card);
    rightCol->setAutoFillBackground(false);
    auto *rightVBox = new QVBoxLayout(rightCol);
    rightVBox->setContentsMargins(0, narrow ? 2 : 6, 0, 0);
    rightVBox->setSpacing(8);

    auto *rTop = new QHBoxLayout();
    rTop->setSpacing(6);

    m_diffHeaderLabel = new QLabel(rightCol);
    m_diffHeaderLabel->setStyleSheet(QStringLiteral("color: %1; font-weight: bold; font-size: 13px; background: transparent;").arg(t.textPrimary().name()));

    m_plusBadge = new QLabel(QStringLiteral(" +0 "), rightCol);
    m_plusBadge->setStyleSheet(QStringLiteral(
        "background: %1; color: %2; border-radius: 6px; font-size: 11px; font-weight: bold; padding: 2px 6px;")
        .arg(t.isDark ? QStringLiteral("#064E3B") : QStringLiteral("#DCFCE7"),
             t.isDark ? QStringLiteral("#34D399") : QStringLiteral("#16A34A")));

    m_minusBadge = new QLabel(QStringLiteral(" -0 "), rightCol);
    m_minusBadge->setStyleSheet(QStringLiteral(
        "background: %1; color: %2; border-radius: 6px; font-size: 11px; font-weight: bold; padding: 2px 6px;")
        .arg(t.isDark ? QStringLiteral("#450A0A") : QStringLiteral("#FEE2E2"),
             t.isDark ? QStringLiteral("#F87171") : QStringLiteral("#EF4444")));

    m_compareSeg = new SegmentedControl({QStringLiteral("对比上一版"), QStringLiteral("对比最新版")}, rightCol);
    connect(m_compareSeg, &SegmentedControl::currentChanged, this, [this](int idx) {
        m_compareWithLatest = (idx == 1);
        refreshDiffView();
    });

    m_btnRestore = makeActionButton(narrow ? QStringLiteral("回退") : QStringLiteral("回退到此版本"), true, false, rightCol, narrow ? 10 : 16);
    m_btnRestore->setIcon(VectorIcons::icon(VectorIcons::Undo, t.onAccent(), 13, devicePixelRatioF()));
    m_btnRestore->setIconSize(QSize(13, 13));
    m_btnRestore->setFixedHeight(34);
    connect(m_btnRestore, &QPushButton::clicked, this, &HistoryOverlay::onRestoreClicked);

    rTop->addWidget(m_diffHeaderLabel);
    rTop->addWidget(m_plusBadge);
    rTop->addWidget(m_minusBadge);
    rTop->addStretch(1);
    rightVBox->addLayout(rTop);

    auto *rActRow = new QHBoxLayout();
    rActRow->setSpacing(6);
    rActRow->addWidget(m_compareSeg);
    rActRow->addStretch(1);
    rActRow->addWidget(m_btnRestore);
    rightVBox->addLayout(rActRow);

    m_diffEdit = new QPlainTextEdit(rightCol);
    m_diffEdit->setReadOnly(true);
    m_diffEdit->setFont(UiFx::monoFont(9.5));
    m_diffEdit->setStyleSheet(QStringLiteral(
        "QPlainTextEdit { background: %1; border: 1px solid %2; border-radius: 10px; padding: 10px; color: %3; font-size: 12px; }")
        .arg(t.bgCanvas().name(), t.borderNormal().name(), t.textPrimary().name()));
    enableReadOnlyPlainTextKineticScroll(m_diffEdit);
    rightVBox->addWidget(m_diffEdit, 1);

    splitBox->addWidget(rightCol, 1);
    vbox->addLayout(splitBox, 1);

    if (!m_versions.isEmpty()) {
        selectVersionIndex(0);
    } else {
        m_diffHeaderLabel->setText(QStringLiteral("暂无历史版本"));
        m_diffEdit->setPlainText(QStringLiteral("当前便签暂无历史快照（停止编辑 30 秒或保存后将自动生成，最多保留最近 20 版）。"));
        m_btnRestore->setEnabled(false);
    }

    setCenterCard(card, 880, 560);
}

void HistoryOverlay::selectVersionIndex(int idx)
{
    if (idx < 0 || idx >= m_versions.size())
        return;
    m_selectedIndex = idx;

    const ThemeTokens &t = ThemeTokens::instance();
    for (int i = 0; i < m_versionCards.size(); ++i) {
        QPushButton *vCard = m_versionCards.at(i);
        const bool sel = (i == m_selectedIndex);
        vCard->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; border: %2px solid %3; border-radius: 10px; text-align: left; }"
            "QPushButton:hover { border-color: %4; background: %5; }"
            "QPushButton:pressed { padding-top: 1px; }")
            .arg(sel ? t.accentSoftBg().name() : t.bgSurface().name(),
                 sel ? QStringLiteral("1.5") : QStringLiteral("1"),
                 sel ? t.accent.name() : t.borderNormal().name(),
                 sel ? t.accent.name() : t.hoverBorder().name(),
                 sel ? t.accentSoftBg().name() : t.bgSubtle().name()));
        if (auto *vTag = vCard->findChild<QLabel *>(QStringLiteral("vTag"))) {
            vTag->setStyleSheet(QStringLiteral(
                "background: %1; color: %2; border-radius: 5px; font-weight: bold; font-size: 11px; padding: 1px 6px; border: none;")
                .arg(sel ? t.accent.name() : t.bgSubtle().name(),
                     sel ? t.onAccent().name() : t.textPrimary().name()));
        }
    }
    refreshDiffView();
}

void HistoryOverlay::refreshDiffView()
{
    if (m_selectedIndex < 0 || m_selectedIndex >= m_versions.size() || !m_storage)
        return;

    const HistoryVersion &selVer = m_versions.at(m_selectedIndex);
    const QString selText = m_storage->readSnapshot(m_noteId, selVer.fileName);

    QString fromText;
    QString toText;
    if (m_compareWithLatest) {
        // Compare Selected Version -> Current Latest Workspace
        fromText = selText;
        toText = m_currentContent;
        m_diffHeaderLabel->setText(
            QStringLiteral("对比：版本 v%1 -> 最新正文 (v%2)").arg(selVer.version).arg(m_versions.first().version));
    } else {
        // Compare Previous Version -> Selected Version (or initial empty if oldest)
        if (m_selectedIndex + 1 < m_versions.size()) {
            const HistoryVersion &prevVer = m_versions.at(m_selectedIndex + 1);
            fromText = m_storage->readSnapshot(m_noteId, prevVer.fileName);
            toText = selText;
            m_diffHeaderLabel->setText(
                QStringLiteral("对比：版本 v%1 -> 版本 v%2").arg(prevVer.version).arg(selVer.version));
        } else {
            fromText.clear();
            toText = selText;
            m_diffHeaderLabel->setText(QStringLiteral("初始创建：版本 v%1").arg(selVer.version));
        }
    }

    const QList<DiffLine> diff = StorageManager::buildSnapshotDiff(fromText, toText);
    const ThemeTokens &t = ThemeTokens::instance();

    m_diffEdit->setUndoRedoEnabled(false);
    m_diffEdit->clear();

    int addedCount = 0;
    int removedCount = 0;
    QTextCursor tc(m_diffEdit->document());

    QTextCharFormat ctxFmt;
    ctxFmt.setForeground(t.textMuted());

    QTextCharFormat addFmt;
    addFmt.setForeground(t.isDark ? QColor(QStringLiteral("#34D399")) : QColor(QStringLiteral("#047857")));
    addFmt.setBackground(t.isDark ? QColor(16, 185, 129, 36) : QColor(16, 185, 129, 26));

    QTextCharFormat remFmt;
    remFmt.setForeground(t.isDark ? QColor(QStringLiteral("#F87171")) : QColor(QStringLiteral("#B91C1C")));
    remFmt.setBackground(t.isDark ? QColor(239, 68, 68, 36) : QColor(239, 68, 68, 24));

    tc.beginEditBlock();
    for (int i = 0; i < diff.size(); ++i) {
        const DiffLine &dl = diff.at(i);
        if (i > 0)
            tc.insertText(QStringLiteral("\n"), ctxFmt);

        const QString oldNum = dl.oldLineNum > 0
                                   ? QString::number(dl.oldLineNum).rightJustified(3, QLatin1Char(' '))
                                   : QStringLiteral("   ");
        const QString newNum = dl.newLineNum > 0
                                   ? QString::number(dl.newLineNum).rightJustified(3, QLatin1Char(' '))
                                   : QStringLiteral("   ");

        if (dl.kind == DiffLine::Added) {
            ++addedCount;
            tc.insertText(QStringLiteral("%1 %2  + %3").arg(oldNum, newNum, dl.text), addFmt);
        } else if (dl.kind == DiffLine::Removed) {
            ++removedCount;
            tc.insertText(QStringLiteral("%1 %2  - %3").arg(oldNum, newNum, dl.text), remFmt);
        } else {
            tc.insertText(QStringLiteral("%1 %2    %3").arg(oldNum, newNum, dl.text), ctxFmt);
        }
    }
    tc.endEditBlock();

    m_plusBadge->setText(QStringLiteral(" +%1 ").arg(addedCount));
    m_minusBadge->setText(QStringLiteral(" -%1 ").arg(removedCount));
}

void HistoryOverlay::onRestoreClicked()
{
    if (m_selectedIndex < 0 || m_selectedIndex >= m_versions.size() || !m_storage)
        return;

    const HistoryVersion &hv = m_versions.at(m_selectedIndex);
    if (m_storage->restoreSnapshot(m_projectName, m_noteId, hv.fileName)) {
        if (m_sync)
            m_sync->notifyLocalNoteSaved(m_projectName, m_noteId);
        emit noteRestored(m_projectName, m_noteId);
        emit toastRequested(QStringLiteral("已回滚到版本 v%1 (%2)").arg(hv.version).arg(hv.timeStr), false);
        close();
    } else {
        emit toastRequested(QStringLiteral("恢复快照失败"), true);
    }
}

// ============================================================================
// 6. ExportOverlay (.md / 2x PNG / clipboard text & image / raw Markdown drawer)
// ============================================================================
ExportOverlay::ExportOverlay(StorageManager *storage,
                             const QString &projectName,
                             const QString &noteId,
                             QWidget *parentWindow)
    : InWindowModalOverlay(parentWindow)
{
    const ThemeTokens &t = ThemeTokens::instance();
    const QString content = storage ? storage->readNote(projectName, noteId) : QString();
    const QPair<QString, QString> split = StorageManager::splitTitleAndBody(content);
    const QString title = split.first.isEmpty() ? StorageManager::extractTitle(content, noteId) : split.first;
    QString safeTitle = StorageManager::sanitizeName(title);
    if (safeTitle.isEmpty())
        safeTitle = QStringLiteral("note");
    const qint64 updMs = storage ? storage->noteUpdatedMs(projectName, noteId) : 0;
    const QString fullTimeStr = QDateTime::fromMSecsSinceEpoch(updMs > 0 ? updMs : QDateTime::currentMSecsSinceEpoch())
                                    .toString(QStringLiteral("yyyy/MM/dd HH:mm"));
    const QStringList assetNames = StorageManager::extractAssetNames(content);

    const bool narrow = isNarrowHost(parentWindow);
    auto *card = new QWidget(this);
    auto *vbox = new QVBoxLayout(card);
    vbox->setContentsMargins(narrow ? 14 : 24, narrow ? 14 : 18, narrow ? 14 : 24, narrow ? 14 : 22);
    vbox->setSpacing(narrow ? 10 : 14);

    // Top bar
    auto *topHBox = new QHBoxLayout();
    topHBox->setSpacing(8);
    auto *dlIconLbl = new QLabel(card);
    dlIconLbl->setPixmap(VectorIcons::pixmap(VectorIcons::Download, t.accent, 18, devicePixelRatioF()));
    dlIconLbl->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *titleLbl = new QLabel(narrow ? QStringLiteral("导出与本地保存") : QStringLiteral("便签导出与本地保存"), card);
    titleLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 16px; font-weight: bold; background: transparent;").arg(t.textPrimary().name()));
    auto *btnClose = new TopIconButton(VectorIcons::Close, false, QStringLiteral("关闭"), card);
    connect(btnClose, &QPushButton::clicked, this, &QWidget::close);
    topHBox->addWidget(dlIconLbl);
    topHBox->addWidget(titleLbl, 1);
    topHBox->addWidget(btnClose);
    vbox->addLayout(topHBox);

    // Top 3 Action Buttons (3-in-row on desktop, 2+1 grid on narrow mobile so nothing clips)
    auto *btnSaveMd = new QPushButton(narrow ? QStringLiteral(" 保存 .md") : QStringLiteral(" 保存 .md 文件"), card);
    btnSaveMd->setIcon(VectorIcons::icon(VectorIcons::FileText, t.onAccent(), 15, devicePixelRatioF()));
    btnSaveMd->setIconSize(QSize(15, 15));

    auto *btnSaveImg = new QPushButton(narrow ? QStringLiteral(" 保存长图") : QStringLiteral(" 保存卡片长图"), card);
    btnSaveImg->setIcon(VectorIcons::icon(VectorIcons::Image, t.textPrimary(), 15, devicePixelRatioF()));
    btnSaveImg->setIconSize(QSize(15, 15));

    auto *btnCopyTxt = new QPushButton(narrow ? QStringLiteral(" 复制 Markdown 文本") : QStringLiteral(" 复制文本"), card);
    btnCopyTxt->setIcon(VectorIcons::icon(VectorIcons::Copy, t.textPrimary(), 14, devicePixelRatioF()));
    btnCopyTxt->setIconSize(QSize(14, 14));

    for (QPushButton *b : {btnSaveMd, btnSaveImg, btnCopyTxt}) {
        b->setFixedHeight(38);
        b->setCursor(Qt::PointingHandCursor);
        UiFx::setRippleRadius(b, 10);
    }

    UiFx::setRippleColor(btnSaveMd, t.onAccent());
    btnSaveMd->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; color: %2; border: none; border-radius: 10px; font-weight: bold; font-size: 12px; padding: 0 12px; }"
        "QPushButton:hover { background: %3; }"
        "QPushButton:pressed { background: %4; padding-top: 1px; }")
        .arg(t.accent.name(), t.onAccent().name(), t.accentHover().name(), t.accentPressed().name()));
    btnSaveImg->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; color: %2; border: 1px solid %3; border-radius: 10px; font-weight: bold; font-size: 12px; padding: 0 12px; }"
        "QPushButton:hover { background: %4; border-color: %5; }"
        "QPushButton:pressed { padding-top: 1px; }")
        .arg(t.bgSubtle().name(), t.textPrimary().name(), t.borderNormal().name(), t.borderNormal().name(), t.borderStrong().name()));
    btnCopyTxt->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; color: %2; border: 1px solid %3; border-radius: 10px; font-weight: bold; font-size: 12px; padding: 0 12px; }"
        "QPushButton:hover { background: %4; border-color: %5; }"
        "QPushButton:pressed { padding-top: 1px; }")
        .arg(t.bgSurface().name(), t.textPrimary().name(), t.borderNormal().name(), t.bgSubtle().name(), t.borderStrong().name()));

    const bool dark = t.isDark;
    const QColor accent = t.accent;

    connect(btnSaveMd, &QPushButton::clicked, this, [this, storage, content, safeTitle]() {
        QPointer<ExportOverlay> self(this);
        QWidget *host = parentWidget();
        hide();
        const QString dest = QFileDialog::getSaveFileName(
            host, QStringLiteral("保存 Markdown"), safeTitle + QStringLiteral(".md"), QStringLiteral("Markdown (*.md);;All Files (*)"));
        if (!self)
            return;
        if (!dest.isEmpty() && storage) {
            if (storage->exportMarkdown(content, dest))
                emit self->toastRequested(QStringLiteral("已导出 Markdown 及引用图片"), false);
            else
                emit self->toastRequested(QStringLiteral("导出 Markdown 失败"), true);
        }
        self->close();
    });

    connect(btnSaveImg, &QPushButton::clicked, this, [this, storage, content, safeTitle, dark, accent]() {
        QPointer<ExportOverlay> self(this);
        QWidget *host = parentWidget();
        hide();
        const QString dest = QFileDialog::getSaveFileName(
            host, QStringLiteral("保存高清卡片长图"), safeTitle + QStringLiteral(".png"), QStringLiteral("PNG Image (*.png);;All Files (*)"));
        if (!self)
            return;
        if (!dest.isEmpty() && storage) {
            if (storage->exportLongPng(content, dark, accent, dest)) {
                const QString shownName = dest.startsWith(QLatin1String("content://"), Qt::CaseInsensitive)
                                              ? (safeTitle + QStringLiteral(".png"))
                                              : QFileInfo(dest).fileName();
                emit self->toastRequested(QStringLiteral("2x 超采样长图已保存：%1").arg(shownName), false);
            } else {
                emit self->toastRequested(QStringLiteral("保存卡片长图失败"), true);
            }
        }
        self->close();
    });

    connect(btnCopyTxt, &QPushButton::clicked, this, [this, btnCopyTxt, content]() {
        if (QGuiApplication::clipboard())
            QGuiApplication::clipboard()->setText(content);
        btnCopyTxt->setIcon(VectorIcons::icon(VectorIcons::Check, ThemeTokens::instance().accent, 14, devicePixelRatioF()));
        btnCopyTxt->setText(QStringLiteral(" 已复制"));
        emit toastRequested(QStringLiteral("已复制 Markdown 文本到剪贴板"), false);
    });

    if (narrow) {
        auto *btnGrid = new QGridLayout();
        btnGrid->setSpacing(8);
        btnGrid->addWidget(btnSaveMd, 0, 0);
        btnGrid->addWidget(btnSaveImg, 0, 1);
        btnGrid->addWidget(btnCopyTxt, 1, 0, 1, 2);
        btnGrid->setColumnStretch(0, 1);
        btnGrid->setColumnStretch(1, 1);
        vbox->addLayout(btnGrid);
    } else {
        auto *btnRow = new QHBoxLayout();
        btnRow->setSpacing(8);
        btnRow->addWidget(btnSaveMd, 2);
        btnRow->addWidget(btnSaveImg, 2);
        btnRow->addWidget(btnCopyTxt, 1);
        vbox->addLayout(btnRow);
    }

    // Middle rounded preview card
    auto *previewCard = new QFrame(card);
    previewCard->setStyleSheet(QStringLiteral(
        "QFrame#exportPreviewCard { background: %1; border: 1px solid %2; border-radius: 14px; }")
        .arg(t.bgSurface().name(), t.borderNormal().name()));
    previewCard->setObjectName(QStringLiteral("exportPreviewCard"));
    auto *pvBox = new QVBoxLayout(previewCard);
    pvBox->setContentsMargins(narrow ? 14 : 18, narrow ? 12 : 16, narrow ? 14 : 18, narrow ? 12 : 16);
    pvBox->setSpacing(6);

    auto *pvHeader = new QHBoxLayout();
    auto *pProj = new QLabel(previewCard);
    const QString elidedProj = pProj->fontMetrics().elidedText(projectName, Qt::ElideRight, narrow ? 100 : 220);
    pProj->setText(QStringLiteral("● ") + elidedProj);
    pProj->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; font-weight: bold; background: transparent;").arg(t.accent.name()));
    auto *btnCopyPng = new QPushButton(narrow ? QStringLiteral("复制 2x 长图") : QStringLiteral("复制 2x 长图到剪贴板"), previewCard);
    btnCopyPng->setIcon(VectorIcons::icon(VectorIcons::Copy, t.textMuted(), 13, devicePixelRatioF()));
    btnCopyPng->setIconSize(QSize(13, 13));
    btnCopyPng->setCursor(Qt::PointingHandCursor);
    btnCopyPng->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; color: %2; border: none; border-radius: 6px; padding: 3px 9px; font-size: 11px; }"
        "QPushButton:hover { color: %3; }")
        .arg(t.bgSubtle().name(), t.textMuted().name(), t.accent.name()));
    connect(btnCopyPng, &QPushButton::clicked, this, [this, storage, content, dark, accent]() {
        if (storage && storage->exportLongPngToClipboard(content, dark, accent))
            emit toastRequested(QStringLiteral("2x 高清长图已复制，临时缓存已即时释放"), false);
        else
            emit toastRequested(QStringLiteral("生成长图失败"), true);
    });
    pvHeader->addWidget(pProj);
    pvHeader->addStretch(1);
    pvHeader->addWidget(btnCopyPng);

    auto *pTitle = new QLabel(title, previewCard);
    pTitle->setStyleSheet(QStringLiteral("color: %1; font-size: 19px; font-weight: bold; background: transparent;").arg(t.textPrimary().name()));

    auto *pTime = new QLabel(QStringLiteral("更新时间：%1").arg(fullTimeStr), previewCard);
    pTime->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; background: transparent;").arg(t.textMuted().name()));

    QString previewBody = split.first.isEmpty() ? content : split.second;
    constexpr qsizetype kMaxExportPreviewChars = 24 * 1024;
    if (previewBody.size() > kMaxExportPreviewChars) {
        qsizetype cut = previewBody.lastIndexOf(QLatin1Char('\n'), kMaxExportPreviewChars);
        if (cut < kMaxExportPreviewChars / 2)
            cut = kMaxExportPreviewChars;
        previewBody = previewBody.left(cut)
                      + QStringLiteral("\n\n---\n\n> 正文较长，预览卡片仅展示前 24 KB，导出 .md 与复制全文仍包含完整内容。");
    }
    const int maxImgW = narrow ? 240 : 440;
    const MarkdownRenderOptions previewOpt = makeMarkdownOptions(
        t,
        false,
        false,
        maxImgW,
        qMax<qreal>(1.0, devicePixelRatioF()),
        QStringLiteral("（暂无正文内容）"));
    m_previewBrowser = makeTransparentBrowser(previewCard, QStringLiteral("exportPreviewBrowser"), t.textPrimary());
    m_previewBrowser->setMinimumHeight(narrow ? 140 : 170);
    if (storage && m_previewBrowser->document())
        storage->registerMarkdownResources(m_previewBrowser->document(), previewBody, previewOpt);
    if (storage) {
        m_previewBrowser->setHtml(storage->buildMarkdownHtml(previewBody, previewOpt));
    } else {
        StorageManager fallback;
        m_previewBrowser->setHtml(fallback.buildMarkdownHtml(previewBody, previewOpt));
    }

    pvBox->addLayout(pvHeader);
    pvBox->addWidget(pTitle);
    pvBox->addWidget(pTime);
    pvBox->addWidget(m_previewBrowser, 1);

    if (!assetNames.isEmpty()) {
        auto *imgNote = new QLabel(QStringLiteral("共包含 %1 张关联图片（导出 .md / 长图将自动随文件保存）").arg(assetNames.size()), previewCard);
        imgNote->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; background: transparent;").arg(t.textMuted().name()));
        pvBox->addWidget(imgNote);
    }
    vbox->addWidget(previewCard, 1);

    // Collapsible raw Markdown drawer
    auto *rawBar = new QFrame(card);
    rawBar->setObjectName(QStringLiteral("rawBar"));
    rawBar->setStyleSheet(QStringLiteral(
        "QFrame#rawBar { background: %1; border: 1px solid %2; border-radius: 12px; }")
        .arg(t.bgCanvas().name(), t.borderNormal().name()));
    auto *rawVBox = new QVBoxLayout(rawBar);
    rawVBox->setContentsMargins(14, 8, 14, 8);
    rawVBox->setSpacing(6);

    auto *rawHBox = makeIconLabelRow(
        VectorIcons::FileText, t.accent, 14, devicePixelRatioF(),
        QStringLiteral("查看 / 复制原始 Markdown 全文"),
        QStringLiteral("color: %1; font-weight: bold; font-size: 12px; background: transparent;").arg(t.textPrimary().name()),
        rawBar);
    m_btnExpandRaw = new QPushButton(QStringLiteral("展开文本框"), rawBar);
    m_btnExpandRaw->setCursor(Qt::PointingHandCursor);
    m_btnExpandRaw->setStyleSheet(QStringLiteral(
        "QPushButton { color: %1; border: none; background: transparent; font-weight: bold; font-size: 12px; }")
        .arg(t.accent.name()));

    rawHBox->addWidget(m_btnExpandRaw);
    rawVBox->addLayout(rawHBox);

    m_rawEdit = new QPlainTextEdit(rawBar);
    m_rawEdit->setReadOnly(true);
    m_rawEdit->setMinimumHeight(0);
    m_rawEdit->setFont(UiFx::monoFont(9));
    m_rawEdit->setStyleSheet(QStringLiteral(
        "QPlainTextEdit { background: %1; border: 1px solid %2; border-radius: 8px; padding: 6px; color: %3; }")
        .arg(t.bgSurface().name(), t.borderNormal().name(), t.textPrimary().name()));
    enableReadOnlyPlainTextKineticScroll(m_rawEdit);
    m_rawEdit->hide();
    rawVBox->addWidget(m_rawEdit);

    connect(m_btnExpandRaw, &QPushButton::clicked, this, [this, content]() {
        m_rawExpanded = !m_rawExpanded;
        if (m_rawExpanded && !m_rawLoaded) {
            m_rawLoaded = true;
            constexpr qsizetype kMaxRawDisplayChars = 256 * 1024;
            if (content.size() > kMaxRawDisplayChars) {
                qsizetype cut = content.lastIndexOf(QLatin1Char('\n'), kMaxRawDisplayChars);
                if (cut < kMaxRawDisplayChars / 2)
                    cut = kMaxRawDisplayChars;
                m_rawEdit->setPlainText(
                    content.left(cut)
                    + QStringLiteral("\n\n…（原文共 %1 KB，此处仅展示前 256 KB；导出 .md 与复制文本包含完整内容）")
                          .arg(qMax<qsizetype>(1, content.size() / 1024)));
            } else {
                m_rawEdit->setPlainText(content);
            }
        }
        animateHeight(m_rawEdit, m_rawExpanded, 114, 180);
        m_btnExpandRaw->setText(m_rawExpanded ? QStringLiteral("收起文本框") : QStringLiteral("展开文本框"));
    });

    vbox->addWidget(rawBar);

    setCenterCard(card, 580, narrow ? 580 : 560);
}

// ============================================================================
// 7. ThemeOverlay (Appearance Mode + 2x4 Accent Grid + Custom HEX)
// ============================================================================
ThemeOverlay::ThemeOverlay(StorageManager *storage, QWidget *parentWindow)
    : InWindowModalOverlay(parentWindow)
    , m_storage(storage)
{
    const bool narrow = isNarrowHost(parentWindow);
    m_card = new QWidget(this);
    m_rootVBox = new QVBoxLayout(m_card);
    m_rootVBox->setContentsMargins(narrow ? 14 : 26, narrow ? 14 : 20, narrow ? 14 : 26, narrow ? 14 : 24);
    m_rootVBox->setSpacing(narrow ? 10 : 14);

    rebuildUi();
    setCenterCard(m_card, 520, narrow ? 560 : 580);
}

void ThemeOverlay::rebuildUi()
{
    clearLayoutItems(m_rootVBox);
    m_scrollHost = nullptr;
    m_scrollVBox = nullptr;

    const ThemeTokens &t = ThemeTokens::instance();
    const bool narrow = isNarrowHost(parentWidget());
    const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());

    QPalette cardPal = m_card->palette();
    cardPal.setColor(QPalette::Window, Qt::transparent);
    cardPal.setColor(QPalette::WindowText, t.textPrimary());
    cardPal.setColor(QPalette::Base, t.bgCanvas());
    cardPal.setColor(QPalette::Text, t.textPrimary());
    cardPal.setColor(QPalette::PlaceholderText, t.textMuted());
    m_card->setPalette(cardPal);

    // Header
    auto *topHBox = makeIconLabelRow(
        VectorIcons::Palette, t.accent, 18, dpr,
        QStringLiteral("个性化主题与色彩"),
        QStringLiteral("color: %1; font-size: 16px; font-weight: bold; background: transparent;").arg(t.textPrimary().name()),
        m_card);
    auto *btnClose = new TopIconButton(VectorIcons::Close, false, QStringLiteral("关闭"), m_card);
    connect(btnClose, &QPushButton::clicked, this, &QWidget::close);
    topHBox->addWidget(btnClose);
    m_rootVBox->addLayout(topHBox);

    auto *bodyScroll = new QScrollArea(m_card);
    bodyScroll->setObjectName(QStringLiteral("themeBodyScroll"));
    bodyScroll->setWidgetResizable(true);
    bodyScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
#ifdef Q_OS_ANDROID
    bodyScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
#endif
    bodyScroll->setStyleSheet(QStringLiteral("QScrollArea#themeBodyScroll { background: transparent; border: none; }"));

    m_scrollHost = new QWidget(bodyScroll);
    m_scrollVBox = new QVBoxLayout(m_scrollHost);
    m_scrollVBox->setContentsMargins(0, 0, narrow ? 0 : 2, 0);
    m_scrollVBox->setSpacing(narrow ? 10 : 12);

    auto makeTileContent = [narrow](QPushButton *btn, QWidget *topGlyph, const QString &caption, const QColor &textColor) {
        auto *tileBox = new QVBoxLayout(btn);
        tileBox->setContentsMargins(4, narrow ? 7 : 10, 4, narrow ? 7 : 10);
        tileBox->setSpacing(narrow ? 3 : 5);
        tileBox->addStretch(1);
        topGlyph->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        tileBox->addWidget(topGlyph, 0, Qt::AlignHCenter);
        auto *capLbl = new QLabel(caption, btn);
        capLbl->setAlignment(Qt::AlignCenter);
        capLbl->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        capLbl->setStyleSheet(QStringLiteral("color: %1; font-weight: bold; font-size: %2; background: transparent; border: none;")
                                  .arg(textColor.name(), narrow ? QStringLiteral("11.5px") : QStringLiteral("12.5px")));
        tileBox->addWidget(capLbl, 0, Qt::AlignHCenter);
        tileBox->addStretch(1);
    };

    // 1. Appearance Mode 3-card row
    auto *modeLbl = new QLabel(QStringLiteral("外观模式"), m_scrollHost);
    modeLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; font-weight: bold; background: transparent;").arg(t.textMuted().name()));
    m_scrollVBox->addWidget(modeLbl);

    auto *modeRow = new QHBoxLayout();
    modeRow->setSpacing(narrow ? 7 : 10);
    struct ModeDef {
        VectorIcons::Type icon;
        QString label;
    };
    const QList<ModeDef> modeDefs = {
        {VectorIcons::Sun, QStringLiteral("浅色模式")},
        {VectorIcons::Moon, QStringLiteral("纯黑深色")},
        {VectorIcons::Monitor, QStringLiteral("跟随系统")}
    };
    const int btnH = narrow ? 58 : 74;
    for (int i = 0; i < modeDefs.size(); ++i) {
        auto *mb = new QPushButton(m_scrollHost);
        mb->setFixedHeight(btnH);
        mb->setCursor(Qt::PointingHandCursor);
        UiFx::setRippleRadius(mb, 12);
        UiFx::setRippleColor(mb, t.accent);
        const bool active = (t.themeMode == i);
        const QColor fg = active ? t.accent : t.textMuted();
        mb->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; border: %2px solid %3; border-radius: 12px; }"
            "QPushButton:hover { border-color: %4; background: %5; }"
            "QPushButton:pressed { padding-top: 2px; }")
            .arg(active ? t.accentSoftBg().name() : t.bgSurface().name(),
                 active ? QStringLiteral("2") : QStringLiteral("1"),
                 active ? t.accent.name() : t.borderNormal().name(),
                 t.accent.name(),
                 active ? t.accentSoftBg().name() : t.bgSubtle().name()));

        auto *iconLbl = new QLabel(mb);
        iconLbl->setFixedSize(18, 18);
        iconLbl->setAlignment(Qt::AlignCenter);
        iconLbl->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
        iconLbl->setPixmap(VectorIcons::pixmap(modeDefs.at(i).icon, fg, 16, dpr));
        makeTileContent(mb, iconLbl, modeDefs.at(i).label, fg);

        connect(mb, &QPushButton::clicked, this, [this, i]() {
            ThemeTokens::instance().applyThemeMode(i);
            if (m_storage)
                m_storage->setThemeMode(i);
            emit themeChanged();
            rebuildUi();
        });
        modeRow->addWidget(mb);
    }
    m_scrollVBox->addLayout(modeRow);

    // 2. Accent Color 2x4 Grid
    auto *accHeadRow = new QHBoxLayout();
    auto *accLbl = new QLabel(QStringLiteral("主题强调色"), m_scrollHost);
    accLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; font-weight: bold; background: transparent;").arg(t.textMuted().name()));
    auto *hexDot = new QLabel(m_scrollHost);
    hexDot->setFixedSize(8, 8);
    hexDot->setStyleSheet(QStringLiteral("background: %1; border-radius: 4px; border: none;").arg(t.accent.name()));
    auto *hexBadge = new QLabel(t.accentHex(), m_scrollHost);
    hexBadge->setStyleSheet(QStringLiteral("color: %1; font-weight: bold; font-size: 12px; background: transparent;").arg(t.accent.name()));
    accHeadRow->addWidget(accLbl);
    accHeadRow->addStretch(1);
    accHeadRow->addWidget(hexDot, 0, Qt::AlignVCenter);
    accHeadRow->addSpacing(5);
    accHeadRow->addWidget(hexBadge);
    m_scrollVBox->addLayout(accHeadRow);

    auto *colorGrid = new QGridLayout();
    colorGrid->setSpacing(narrow ? 7 : 10);
    const auto &presets = ThemeTokens::presets();
    for (int i = 0; i < presets.size(); ++i) {
        const AccentPreset &ap = presets.at(i);
        const QColor presetCol(ap.hex);
        const bool sel = (t.accent.name().compare(ap.hex, Qt::CaseInsensitive) == 0);
        const QColor cardBg = sel ? UiFx::mix(t.bgSurface(), presetCol, t.isDark ? 0.18 : 0.10) : t.bgSurface();
        const QColor hoverBg = UiFx::mix(t.bgSurface(), presetCol, t.isDark ? 0.12 : 0.06);
        auto *cb = new QPushButton(m_scrollHost);
        cb->setFixedHeight(btnH);
        cb->setCursor(Qt::PointingHandCursor);
        UiFx::setRippleRadius(cb, 12);
        UiFx::setRippleColor(cb, presetCol);
        cb->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; border: %2px solid %3; border-radius: 12px; }"
            "QPushButton:hover { border-color: %4; background: %5; }"
            "QPushButton:pressed { padding-top: 2px; }")
            .arg(cardBg.name(),
                 sel ? QStringLiteral("2") : QStringLiteral("1"),
                 sel ? ap.hex : t.borderNormal().name(),
                 ap.hex,
                 hoverBg.name()));

        auto *glyph = new QLabel(cb);
        if (sel) {
            glyph->setFixedSize(16, 16);
            glyph->setAlignment(Qt::AlignCenter);
            glyph->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
            glyph->setPixmap(VectorIcons::pixmap(VectorIcons::Check, presetCol, 14, dpr));
        } else {
            glyph->setFixedSize(10, 10);
            glyph->setStyleSheet(QStringLiteral("background: %1; border-radius: 5px; border: none;").arg(ap.hex));
        }
        makeTileContent(cb, glyph, ap.name, presetCol);

        connect(cb, &QPushButton::clicked, this, [this, i]() {
            ThemeTokens::instance().applyPaletteIndex(i);
            if (m_storage) {
                m_storage->setPaletteIndex(i);
                m_storage->setAccentHex(ThemeTokens::instance().accentHex());
            }
            emit themeChanged();
            rebuildUi();
        });
        colorGrid->addWidget(cb, i / 4, i % 4);
    }
    m_scrollVBox->addLayout(colorGrid);

    // 3. Custom Any HEX Color Row
    auto *customRow = new QHBoxLayout();
    customRow->setSpacing(narrow ? 6 : 8);
    auto *cLbl = new QLabel(narrow ? QStringLiteral("自定义 HEX") : QStringLiteral("自定义任意颜色"), m_scrollHost);
    cLbl->setStyleSheet(QStringLiteral("color: %1; font-weight: 500; font-size: 13px; background: transparent;").arg(t.textPrimary().name()));

    auto *swatch = new QLabel(m_scrollHost);
    swatch->setFixedSize(22, 22);
    swatch->setStyleSheet(QStringLiteral("background: %1; border-radius: 6px; border: 1px solid %2;")
                              .arg(t.accent.name(), t.borderNormal().name()));

    auto *hexEdit = new QLineEdit(t.accentHex(), m_scrollHost);
    hexEdit->setFixedWidth(narrow ? 82 : 96);
    hexEdit->setFixedHeight(34);
    hexEdit->setFont(UiFx::monoFont(9.5));
    hexEdit->setStyleSheet(QStringLiteral(
        "QLineEdit { background: %1; border: 1px solid %2; border-radius: 8px; padding: 0 8px; color: %3; font-size: 12px; }"
        "QLineEdit:hover { border-color: %4; }"
        "QLineEdit:focus { border: 1.5px solid %5; background: %6; }")
        .arg(t.bgCanvas().name(), t.borderNormal().name(), t.textPrimary().name(),
             t.borderStrong().name(), t.accent.name(), t.bgSurface().name()));

    auto *btnApplyHex = makeActionButton(QStringLiteral("应用"), false, false, m_scrollHost, narrow ? 10 : 14);
    btnApplyHex->setMinimumWidth(narrow ? 56 : 64);
    btnApplyHex->setFixedHeight(34);

    auto applyCustom = [this, hexEdit]() {
        const QColor c(hexEdit->text().trimmed());
        if (!c.isValid()) {
            emit toastRequested(QStringLiteral("请输入合法的十六进制颜色值，例如 #3B82F6"), true);
            return;
        }
        ThemeTokens::instance().applyCustomColor(c);
        if (m_storage) {
            m_storage->setPaletteIndex(ThemeTokens::instance().paletteIndex);
            m_storage->setAccentHex(c.name().toUpper());
        }
        emit themeChanged();
        rebuildUi();
    };
    connect(hexEdit, &QLineEdit::returnPressed, this, applyCustom);
    connect(btnApplyHex, &QPushButton::clicked, this, applyCustom);

    customRow->addWidget(cLbl);
    customRow->addStretch(1);
    customRow->addWidget(swatch);
    customRow->addWidget(hexEdit);
    customRow->addWidget(btnApplyHex);
    m_scrollVBox->addLayout(customRow);

    UiFx::attachTransparentScrollWidget(bodyScroll, m_scrollHost, false, true);
    m_rootVBox->addWidget(bodyScroll, 1);

    // 4. Full-width Done button
    auto *btnDone = new QPushButton(QStringLiteral("完成"), m_card);
    btnDone->setFixedHeight(42);
    btnDone->setCursor(Qt::PointingHandCursor);
    UiFx::setRippleRadius(btnDone, 12);
    UiFx::setRippleColor(btnDone, t.onAccent());
    btnDone->setStyleSheet(QStringLiteral(
        "QPushButton { background: %1; color: %2; border: none; border-radius: 12px; font-size: 15px; font-weight: bold; }"
        "QPushButton:hover { background: %3; }"
        "QPushButton:pressed { background: %4; padding-top: 2px; }")
        .arg(t.accent.name(), t.onAccent().name(), t.accentHover().name(), t.accentPressed().name()));
    connect(btnDone, &QPushButton::clicked, this, &QWidget::close);
    m_rootVBox->addWidget(btnDone);
    UiFx::attachRippleToAll(m_card);
}

// ============================================================================
// 8. ConfirmOverlay
// ============================================================================
ConfirmOverlay::ConfirmOverlay(const QString &title,
                               const QString &message,
                               const QString &confirmText,
                               bool danger,
                               std::function<void()> onConfirm,
                               QWidget *parentWindow)
    : InWindowModalOverlay(parentWindow)
{
    const ThemeTokens &t = ThemeTokens::instance();
    const bool narrow = isNarrowHost(parentWindow);
    auto *card = new QWidget(this);
    auto *vbox = new QVBoxLayout(card);
    vbox->setContentsMargins(narrow ? 16 : 24, narrow ? 16 : 22, narrow ? 16 : 24, narrow ? 16 : 20);
    vbox->setSpacing(narrow ? 12 : 14);

    auto *titleRow = new QHBoxLayout();
    titleRow->setSpacing(10);
    auto *iconChip = new QLabel(card);
    iconChip->setFixedSize(30, 30);
    iconChip->setAlignment(Qt::AlignCenter);
    iconChip->setPixmap(VectorIcons::pixmap(danger ? VectorIcons::Trash : VectorIcons::Alert,
                                            danger ? t.dangerColor() : t.accent, 16, devicePixelRatioF()));
    iconChip->setStyleSheet(QStringLiteral("background: %1; border-radius: 15px;")
                                .arg(danger ? t.dangerSoftBg().name() : t.accentSoftBg().name()));

    auto *titleLbl = new QLabel(title, card);
    titleLbl->setWordWrap(true);
    titleLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 15px; font-weight: bold; background: transparent;").arg(t.textPrimary().name()));
    titleRow->addWidget(iconChip);
    titleRow->addWidget(titleLbl, 1);

    auto *msgLbl = new QLabel(message, card);
    msgLbl->setWordWrap(true);
    msgLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 13px; line-height: 1.5; background: transparent;").arg(t.textMuted().name()));

    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);
    btnRow->addStretch(1);
    auto *btnCancel = makeActionButton(QStringLiteral("取消"), false, false, card);
    auto *btnOk = makeActionButton(confirmText, !danger, danger, card);

    connect(btnCancel, &QPushButton::clicked, this, &QWidget::close);
    connect(btnOk, &QPushButton::clicked, this, [this, fn = std::move(onConfirm)]() {
        if (fn)
            fn();
        close();
    });

    btnRow->addWidget(btnCancel);
    btnRow->addWidget(btnOk);

    vbox->addLayout(titleRow);
    vbox->addWidget(msgLbl, 1);
    vbox->addLayout(btnRow);

    setCenterCard(card, 400, narrow ? 224 : 198);
}

// ============================================================================
// 9. LanSyncOverlay (LAN UDP+TCP + Vercel Web Sync)
// ============================================================================
LanSyncOverlay::LanSyncOverlay(LanSyncManager *sync, WebSyncManager *webSync, QWidget *parentWindow)
    : InWindowModalOverlay(parentWindow)
    , m_sync(sync)
    , m_webSync(webSync)
    , m_pendingEnabled(sync ? sync->isEnabled() : false)
    , m_pendingWebEnabled(webSync ? webSync->isEnabled() : false)
{
    const ThemeTokens &t = ThemeTokens::instance();
    const bool narrow = isNarrowHost(parentWindow);
    auto *card = new QWidget(this);
    auto *vbox = new QVBoxLayout(card);
    vbox->setContentsMargins(narrow ? 14 : 24, narrow ? 14 : 20, narrow ? 14 : 24, narrow ? 14 : 20);
    vbox->setSpacing(narrow ? 10 : 12);

    auto *topBar = new QHBoxLayout();
    auto *lblTitle = new QLabel(QStringLiteral("多端安全同步设置"), card);
    lblTitle->setWordWrap(true);
    lblTitle->setStyleSheet(QStringLiteral("color: %1; font-size: 15px; font-weight: bold; background: transparent;").arg(t.textPrimary().name()));
    auto *btnClose = new TopIconButton(VectorIcons::Close, false, QStringLiteral("关闭"), card);
    connect(btnClose, &QPushButton::clicked, this, &QWidget::close);
    topBar->addWidget(lblTitle, 1);
    topBar->addWidget(btnClose);
    vbox->addLayout(topBar);

    auto *modeSeg = new SegmentedControl(
        {QStringLiteral("局域网 UDP+TCP"), QStringLiteral("Vercel 网页端")},
        card);
    const int initialTab = (m_webSync && m_webSync->isEnabled() && (!m_sync || !m_sync->isEnabled())) ? 1 : 0;
    modeSeg->setCurrentIndex(initialTab, false);
    vbox->addWidget(modeSeg);

    auto *bodyScroll = new QScrollArea(card);
    bodyScroll->setObjectName(QStringLiteral("lanSyncBodyScroll"));
    bodyScroll->setFrameShape(QFrame::NoFrame);
    bodyScroll->setWidgetResizable(true);
    bodyScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    bodyScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    bodyScroll->setStyleSheet(QStringLiteral("QScrollArea#lanSyncBodyScroll { background: transparent; border: none; }"));
    auto *bodyHost = new QWidget(bodyScroll);
    auto *bodyVBox = new QVBoxLayout(bodyHost);
    bodyVBox->setContentsMargins(0, 0, 0, 0);
    bodyVBox->setSpacing(narrow ? 10 : 12);

    const QString inputStyle = QStringLiteral(
        "QLineEdit { background: %1; border: 1px solid %2; border-radius: 8px; padding: 6px 10px; color: %3; font-size: 12px; }"
        "QLineEdit:hover { border-color: %4; }"
        "QLineEdit:focus { border: 1.5px solid %5; background: %6; }")
        .arg(t.bgCanvas().name(), t.borderNormal().name(), t.textPrimary().name(),
             t.borderStrong().name(), t.accent.name(), t.bgSurface().name());

    // ------------------------------------------------------------------------
    // Tab 0: LAN Sync Page
    // ------------------------------------------------------------------------
    m_lanPage = new QWidget(bodyHost);
    auto *lanVBox = new QVBoxLayout(m_lanPage);
    lanVBox->setContentsMargins(0, 0, 0, 0);
    lanVBox->setSpacing(narrow ? 10 : 12);

    auto *toggleRow = new QHBoxLayout();
    m_toggleBtn = new QPushButton(m_lanPage);
    m_toggleBtn->setCursor(Qt::PointingHandCursor);
    m_toggleBtn->setFixedHeight(34);
    UiFx::setRippleRadius(m_toggleBtn, 9);

    auto styleToggle = [this, narrow]() {
        const ThemeTokens &tk = ThemeTokens::instance();
        UiFx::setRippleColor(m_toggleBtn, tk.accent);
        m_toggleBtn->setText(m_pendingEnabled ? QStringLiteral("● 局域网同步：已开启") : QStringLiteral("○ 局域网同步：未开启"));
        m_toggleBtn->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; color: %2; border: 1px solid %3; border-radius: 9px; padding: 0 %6; font-weight: bold; font-size: 12px; }"
            "QPushButton:hover { border-color: %4; background: %5; }"
            "QPushButton:pressed { padding-top: 1px; }")
            .arg(m_pendingEnabled ? tk.accentSoftBg().name() : tk.bgCanvas().name(),
                 m_pendingEnabled ? tk.accent.name() : tk.textMuted().name(),
                 m_pendingEnabled ? tk.accent.name() : tk.borderNormal().name(),
                 tk.accent.name(),
                 m_pendingEnabled ? tk.accentSoftBg().name() : tk.bgSubtle().name(),
                 narrow ? QStringLiteral("10px") : QStringLiteral("14px")));
    };
    styleToggle();

    connect(m_toggleBtn, &QPushButton::clicked, this, [this, styleToggle]() {
        m_pendingEnabled = !m_pendingEnabled;
        styleToggle();
        if (!m_pendingEnabled)
            onApplyClicked();
        else if (!m_passwordEdit->text().trimmed().isEmpty())
            onApplyClicked();
        else {
            m_warnLabel->setText(QStringLiteral("请先设置同步配对口令后点击“应用”"));
            m_warnLabel->show();
            m_passwordEdit->setFocus();
        }
    });

    m_btnSyncNow = makeActionButton(QStringLiteral("立即同步"), false, false, m_lanPage);
    connect(m_btnSyncNow, &QPushButton::clicked, this, [this]() {
        if (m_sync)
            m_sync->syncNow();
        refreshStatusAndPeers();
    });

    toggleRow->addWidget(m_toggleBtn);
    toggleRow->addStretch(1);
    toggleRow->addWidget(m_btnSyncNow);
    lanVBox->addLayout(toggleRow);

    auto *devRow = new QHBoxLayout();
    auto *devLbl = new QLabel(QStringLiteral("本机名称"), m_lanPage);
    devLbl->setFixedWidth(narrow ? 56 : 68);
    devLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; background: transparent;").arg(t.textMuted().name()));
    m_deviceNameEdit = new QLineEdit(m_sync ? m_sync->deviceName() : QString(), m_lanPage);
    m_deviceNameEdit->setStyleSheet(inputStyle);
    devRow->addWidget(devLbl);
    devRow->addWidget(m_deviceNameEdit, 1);
    lanVBox->addLayout(devRow);

    auto *pwdRow = new QHBoxLayout();
    auto *pwdLbl = new QLabel(QStringLiteral("配对口令"), m_lanPage);
    pwdLbl->setFixedWidth(narrow ? 56 : 68);
    pwdLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; background: transparent;").arg(t.textMuted().name()));
    m_passwordEdit = new QLineEdit(m_sync ? m_sync->password() : QString(), m_lanPage);
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    m_passwordEdit->setPlaceholderText(QStringLiteral("输入共享配对口令（各设备一致）"));
    m_passwordEdit->setStyleSheet(inputStyle);

    auto *btnEye = makeActionButton(QStringLiteral("显示"), false, false, m_lanPage, narrow ? 10 : 12);
    btnEye->setMinimumWidth(narrow ? 56 : 64);
    btnEye->setFixedHeight(34);
    connect(btnEye, &QPushButton::clicked, this, [this, btnEye]() {
        const bool isHidden = (m_passwordEdit->echoMode() == QLineEdit::Password);
        m_passwordEdit->setEchoMode(isHidden ? QLineEdit::Normal : QLineEdit::Password);
        btnEye->setText(isHidden ? QStringLiteral("隐藏") : QStringLiteral("显示"));
    });

    auto *btnApply = makeActionButton(QStringLiteral("应用"), true, false, m_lanPage, narrow ? 12 : 16);
    btnApply->setMinimumWidth(narrow ? 60 : 72);
    btnApply->setFixedHeight(34);
    connect(btnApply, &QPushButton::clicked, this, &LanSyncOverlay::onApplyClicked);

    pwdRow->addWidget(pwdLbl);
    pwdRow->addWidget(m_passwordEdit, 1);
    pwdRow->addWidget(btnEye);
    pwdRow->addWidget(btnApply);
    lanVBox->addLayout(pwdRow);

    m_warnLabel = new QLabel(m_lanPage);
    m_warnLabel->setWordWrap(true);
    m_warnLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; background: transparent;").arg(t.dangerColor().name()));
    m_warnLabel->hide();
    lanVBox->addWidget(m_warnLabel);

    m_statusLabel = new QLabel(m_lanPage);
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; background: transparent;").arg(t.textMuted().name()));
    lanVBox->addWidget(m_statusLabel);

    auto *peersHdr = new QLabel(QStringLiteral("已验证的同口令局域网设备（HMAC-SHA256 防篡改签名）："), m_lanPage);
    peersHdr->setWordWrap(true);
    peersHdr->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; font-weight: bold; background: transparent;").arg(t.textPrimary().name()));
    lanVBox->addWidget(peersHdr);

    m_peerList = new QListWidget(m_lanPage);
    m_peerList->setMinimumHeight(narrow ? 110 : 140);
    m_peerList->setStyleSheet(QStringLiteral(
        "QListWidget { background: %1; border: 1px solid %2; border-radius: 10px; padding: 6px; color: %3; font-size: 12px; outline: none; }"
        "QListWidget::item { padding: 8px 10px; border-radius: 6px; }"
        "QListWidget::item:hover { background: %4; }")
        .arg(t.bgCanvas().name(), t.borderNormal().name(), t.textPrimary().name(), t.bgSubtle().name()));
    UiFx::enableKineticScroll(m_peerList, false, true);
    lanVBox->addWidget(m_peerList, 1);
    bodyVBox->addWidget(m_lanPage);

    // ------------------------------------------------------------------------
    // Tab 1: Vercel Private Web Sync Page
    // ------------------------------------------------------------------------
    m_webPage = new QWidget(bodyHost);
    auto *webVBox = new QVBoxLayout(m_webPage);
    webVBox->setContentsMargins(0, 0, 0, 0);
    webVBox->setSpacing(narrow ? 10 : 12);

    auto *webToggleRow = new QHBoxLayout();
    m_webToggleBtn = new QPushButton(m_webPage);
    m_webToggleBtn->setCursor(Qt::PointingHandCursor);
    m_webToggleBtn->setFixedHeight(34);
    UiFx::setRippleRadius(m_webToggleBtn, 9);

    auto styleWebToggle = [this, narrow]() {
        const ThemeTokens &tk = ThemeTokens::instance();
        UiFx::setRippleColor(m_webToggleBtn, tk.accent);
        m_webToggleBtn->setText(m_pendingWebEnabled ? QStringLiteral("● 网页端同步：已开启") : QStringLiteral("○ 网页端同步：未开启"));
        m_webToggleBtn->setStyleSheet(QStringLiteral(
            "QPushButton { background: %1; color: %2; border: 1px solid %3; border-radius: 9px; padding: 0 %6; font-weight: bold; font-size: 12px; }"
            "QPushButton:hover { border-color: %4; background: %5; }"
            "QPushButton:pressed { padding-top: 1px; }")
            .arg(m_pendingWebEnabled ? tk.accentSoftBg().name() : tk.bgCanvas().name(),
                 m_pendingWebEnabled ? tk.accent.name() : tk.textMuted().name(),
                 m_pendingWebEnabled ? tk.accent.name() : tk.borderNormal().name(),
                 tk.accent.name(),
                 m_pendingWebEnabled ? tk.accentSoftBg().name() : tk.bgSubtle().name(),
                 narrow ? QStringLiteral("10px") : QStringLiteral("14px")));
    };
    styleWebToggle();

    connect(m_webToggleBtn, &QPushButton::clicked, this, [this, styleWebToggle]() {
        m_pendingWebEnabled = !m_pendingWebEnabled;
        styleWebToggle();
        if (!m_pendingWebEnabled)
            onApplyWebClicked();
        else if (!m_webUrlEdit->text().trimmed().isEmpty() && !m_webPasswordEdit->text().isEmpty())
            onApplyWebClicked();
        else {
            m_webWarnLabel->setText(QStringLiteral("请先填写 Vercel 网址和访问密码，再点击“保存并同步”"));
            m_webWarnLabel->show();
        }
    });

    m_webBtnSyncNow = makeActionButton(QStringLiteral("立即补缺同步"), false, false, m_webPage);
    connect(m_webBtnSyncNow, &QPushButton::clicked, this, [this]() {
        if (m_webSync)
            m_webSync->syncNow();
        refreshWebSyncStatus();
    });

    webToggleRow->addWidget(m_webToggleBtn);
    webToggleRow->addStretch(1);
    webToggleRow->addWidget(m_webBtnSyncNow);
    webVBox->addLayout(webToggleRow);

    auto *urlRow = new QHBoxLayout();
    auto *urlLbl = new QLabel(QStringLiteral("网页地址"), m_webPage);
    urlLbl->setFixedWidth(narrow ? 56 : 68);
    urlLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; background: transparent;").arg(t.textMuted().name()));
    m_webUrlEdit = new QLineEdit(m_webSync ? m_webSync->baseUrl() : QString(), m_webPage);
    m_webUrlEdit->setPlaceholderText(QStringLiteral("例如 https://your-project-note.vercel.app"));
    m_webUrlEdit->setStyleSheet(inputStyle);
    urlRow->addWidget(urlLbl);
    urlRow->addWidget(m_webUrlEdit, 1);
    webVBox->addLayout(urlRow);

    auto *webPwdRow = new QHBoxLayout();
    auto *webPwdLbl = new QLabel(QStringLiteral("访问密码"), m_webPage);
    webPwdLbl->setFixedWidth(narrow ? 56 : 68);
    webPwdLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; background: transparent;").arg(t.textMuted().name()));
    m_webPasswordEdit = new QLineEdit(m_webSync ? m_webSync->password() : QString(), m_webPage);
    m_webPasswordEdit->setEchoMode(QLineEdit::Password);
    m_webPasswordEdit->setPlaceholderText(QStringLiteral("与 Vercel APP_PASSWORD 一致"));
    m_webPasswordEdit->setStyleSheet(inputStyle);

    auto *webBtnEye = makeActionButton(QStringLiteral("显示"), false, false, m_webPage, narrow ? 10 : 12);
    webBtnEye->setMinimumWidth(narrow ? 56 : 64);
    webBtnEye->setFixedHeight(34);
    connect(webBtnEye, &QPushButton::clicked, this, [this, webBtnEye]() {
        const bool isHidden = (m_webPasswordEdit->echoMode() == QLineEdit::Password);
        m_webPasswordEdit->setEchoMode(isHidden ? QLineEdit::Normal : QLineEdit::Password);
        webBtnEye->setText(isHidden ? QStringLiteral("隐藏") : QStringLiteral("显示"));
    });

    auto *webBtnApply = makeActionButton(QStringLiteral("保存并同步"), true, false, m_webPage, narrow ? 10 : 14);
    webBtnApply->setMinimumWidth(narrow ? 76 : 92);
    webBtnApply->setFixedHeight(34);
    connect(webBtnApply, &QPushButton::clicked, this, &LanSyncOverlay::onApplyWebClicked);

    webPwdRow->addWidget(webPwdLbl);
    webPwdRow->addWidget(m_webPasswordEdit, 1);
    webPwdRow->addWidget(webBtnEye);
    webPwdRow->addWidget(webBtnApply);
    webVBox->addLayout(webPwdRow);

    m_webWarnLabel = new QLabel(m_webPage);
    m_webWarnLabel->setWordWrap(true);
    m_webWarnLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; background: transparent;").arg(t.dangerColor().name()));
    m_webWarnLabel->hide();
    webVBox->addWidget(m_webWarnLabel);

    m_webStatusLabel = new QLabel(m_webPage);
    m_webStatusLabel->setWordWrap(true);
    m_webStatusLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 12px; background: transparent;").arg(t.textMuted().name()));
    webVBox->addWidget(m_webStatusLabel);

    auto *policyBox = new QLabel(
        QStringLiteral("同步与安全说明：\n"
                       "1. 采用 HTTPS + HMAC-SHA256 防重放签名鉴权，密码不以明文附带在同步头中。\n"
                       "2. 仅双向补齐双方“没有的便签及图片”，已有便签互不覆盖。\n"
                       "3. 绝不同步任何删除操作：无论网页端还是客户端删除，都不会删掉另一端保留的便签。"),
        m_webPage);
    policyBox->setWordWrap(true);
    policyBox->setStyleSheet(QStringLiteral(
        "background: %1; border: 1px solid %2; border-radius: 10px; padding: 10px 12px; color: %3; font-size: 11.5px;")
        .arg(t.bgCanvas().name(), t.borderNormal().name(), t.textPrimary().name()));
    webVBox->addWidget(policyBox);
    webVBox->addStretch(1);
    bodyVBox->addWidget(m_webPage);

    auto switchPage = [this](int idx) {
        m_lanPage->setVisible(idx == 0);
        m_webPage->setVisible(idx == 1);
    };
    switchPage(initialTab);
    connect(modeSeg, &SegmentedControl::currentChanged, this, switchPage);

    UiFx::attachTransparentScrollWidget(bodyScroll, bodyHost, false, true);
    vbox->addWidget(bodyScroll, 1);

    connect(m_peerList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const QString devId = item->data(Qt::UserRole).toString();
        if (!devId.isEmpty() && m_sync) {
            m_sync->connectToPeer(devId);
            emit toastRequested(QStringLiteral("正在尝试连接设备 %1...").arg(item->text()), false);
        }
    });

    if (m_sync) {
        connect(m_sync, &LanSyncManager::peersChanged, this, &LanSyncOverlay::refreshStatusAndPeers);
        connect(m_sync, &LanSyncManager::stateChanged, this, &LanSyncOverlay::refreshStatusAndPeers);
    }
    if (m_webSync) {
        connect(m_webSync, &WebSyncManager::stateChanged, this, &LanSyncOverlay::refreshWebSyncStatus);
        connect(m_webSync, &WebSyncManager::syncFinished, this, [this](bool, int, int, const QString &) {
            refreshWebSyncStatus();
        });
    }

    refreshStatusAndPeers();
    refreshWebSyncStatus();
    setCenterCard(card, 560, 465);
}

void LanSyncOverlay::onApplyClicked()
{
    if (!m_sync)
        return;

    const QString pwd = m_passwordEdit->text();
    const QString devName = m_deviceNameEdit->text().trimmed();

    if (m_pendingEnabled && pwd.trimmed().isEmpty()) {
        m_warnLabel->setText(QStringLiteral("同步口令不能为空：请至少输入 1 个字符后再启用同步"));
        m_warnLabel->show();
        return;
    }

    m_warnLabel->hide();
    m_sync->applyConfig(m_pendingEnabled, pwd, devName);
    refreshStatusAndPeers();

    if (m_pendingEnabled)
        emit toastRequested(QStringLiteral("已应用同步口令并开启局域网发现 (TCP %1)").arg(m_sync->listeningTcpPort()), false);
    else
        emit toastRequested(QStringLiteral("已关闭局域网同步"), false);
}

void LanSyncOverlay::refreshStatusAndPeers()
{
    if (!m_sync)
        return;

    if (m_btnSyncNow)
        m_btnSyncNow->setEnabled(m_sync->isEnabled());

    QString summary = m_sync->statusSummary();
    if (m_sync->rejectedPacketCount() > 0)
        summary += QStringLiteral(" · 已拦截 %1 条异口令探测包").arg(m_sync->rejectedPacketCount());
    m_statusLabel->setText(summary);

    m_peerList->clear();
    const QList<LanSyncManager::PeerInfo> peers = m_sync->peers();
    if (peers.isEmpty()) {
        auto *emptyItem = new QListWidgetItem(
            m_sync->isEnabled()
                ? QStringLiteral("暂未发现使用相同配对口令的局域网设备，每 5 秒自动广播一次...")
                : QStringLiteral("同步尚未开启。开启并填写相同配对口令后将自动发现同网段设备。"));
        emptyItem->setFlags(Qt::NoItemFlags);
        m_peerList->addItem(emptyItem);
        return;
    }

    for (const LanSyncManager::PeerInfo &p : peers) {
        const QString statusStr = p.connected ? QStringLiteral("● 已加密连接") : QStringLiteral("○ 已发现 · 点击连接");
        const QString rowText = QStringLiteral("%1   %2 (%3:%4)")
                                    .arg(statusStr, p.deviceName, p.address.toString())
                                    .arg(p.tcpPort);
        auto *item = new QListWidgetItem(rowText);
        item->setData(Qt::UserRole, p.deviceId);
        m_peerList->addItem(item);
    }
}

void LanSyncOverlay::refreshWebSyncStatus()
{
    if (!m_webSync || !m_webStatusLabel)
        return;
    if (m_webBtnSyncNow)
        m_webBtnSyncNow->setEnabled(m_webSync->isEnabled() && !m_webSync->isSyncing());
    m_webStatusLabel->setText(m_webSync->statusSummary());
}

void LanSyncOverlay::onApplyWebClicked()
{
    if (!m_webSync)
        return;
    const QString rawUrl = m_webUrlEdit->text().trimmed();
    const QString pwd = m_webPasswordEdit->text();

    if (m_pendingWebEnabled) {
        QString urlErr;
        const QString cleanUrl = WebSyncManager::normalizeAndValidateUrl(rawUrl, &urlErr);
        if (cleanUrl.isEmpty()) {
            m_webWarnLabel->setText(urlErr.isEmpty() ? QStringLiteral("请输入合法的 Vercel 网页端根地址") : urlErr);
            m_webWarnLabel->show();
            return;
        }
        if (pwd.isEmpty()) {
            m_webWarnLabel->setText(QStringLiteral("访问密码不能为空，需与 Vercel APP_PASSWORD 一致"));
            m_webWarnLabel->show();
            return;
        }
        m_webUrlEdit->setText(cleanUrl);
    }

    m_webWarnLabel->hide();
    m_webSync->applyConfig(m_pendingWebEnabled, m_webUrlEdit->text().trimmed(), pwd);
    refreshWebSyncStatus();

    if (!m_pendingWebEnabled)
        emit toastRequested(QStringLiteral("已关闭 Vercel 网页端同步"), false);
}

// ============================================================================
// 10. StorageLocationOverlay
// ============================================================================
StorageLocationOverlay::StorageLocationOverlay(StorageManager *storage,
                                               bool isStartupOnboarding,
                                               QWidget *parentWindow)
    : InWindowModalOverlay(parentWindow)
    , m_storage(storage)
    , m_isStartupOnboarding(isStartupOnboarding)
{
    const ThemeTokens &t = ThemeTokens::instance();
    const bool narrow = isNarrowHost(parentWindow);
    const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());

    m_card = new QWidget(this);
    auto *vbox = new QVBoxLayout(m_card);
    vbox->setContentsMargins(20, 18, 20, 18);
    vbox->setSpacing(12);

    // Header row with soft folder badge
    auto *headerRow = new QHBoxLayout();
    headerRow->setSpacing(10);

    auto *iconBadge = new QLabel(m_card);
    iconBadge->setFixedSize(38, 38);
    iconBadge->setAlignment(Qt::AlignCenter);
    iconBadge->setPixmap(VectorIcons::pixmap(VectorIcons::Folder, t.accent, 20, dpr));
    iconBadge->setStyleSheet(QStringLiteral(
        "background: %1; border: 1px solid %2; border-radius: 11px;")
        .arg(t.accentSoftBg().name(), UiFx::withAlpha(t.accent, 68).name(QColor::HexArgb)));

    auto *titleCol = new QVBoxLayout();
    titleCol->setContentsMargins(0, 0, 0, 0);
    titleCol->setSpacing(2);
    auto *titleLbl = new QLabel(
        m_isStartupOnboarding
            ? QStringLiteral("欢迎使用 · 便签存在哪里")
            : QStringLiteral("便签数据存储位置"),
        m_card);
    titleLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 15px; font-weight: bold; background: transparent;")
                                .arg(t.textPrimary().name()));
    auto *subLbl = new QLabel(
        m_isStartupOnboarding
            ? QStringLiteral("先向你说明一下保存位置~ 不强制修改，随时可调整")
            : QStringLiteral("支持自由选择目录，默认位置与自定义目录均安全保留"),
        m_card);
    subLbl->setWordWrap(true);
    subLbl->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; background: transparent;")
                              .arg(t.textMuted().name()));
    titleCol->addWidget(titleLbl);
    titleCol->addWidget(subLbl);

    auto *btnClose = new TopIconButton(VectorIcons::Close, false, QStringLiteral("关闭"), m_card);
    connect(btnClose, &QPushButton::clicked, this, &QWidget::close);

    headerRow->addWidget(iconBadge);
    headerRow->addLayout(titleCol, 1);
    headerRow->addWidget(btnClose, 0, Qt::AlignTop);
    vbox->addLayout(headerRow);

    // Scrollable center body so small phone screens never crowd buttons
    auto *scroll = new QScrollArea(m_card);
    scroll->setObjectName(QStringLiteral("storageInfoScroll"));
    scroll->setWidgetResizable(true);
    scroll->setStyleSheet(QStringLiteral("QScrollArea#storageInfoScroll { background: transparent; border: none; }"));
    auto *bodyHost = new QWidget(scroll);
    auto *bodyVBox = new QVBoxLayout(bodyHost);
    bodyVBox->setContentsMargins(0, 0, 0, 0);
    bodyVBox->setSpacing(10);

    auto *pathBox = new QFrame(bodyHost);
    pathBox->setObjectName(QStringLiteral("storagePathCard"));
    pathBox->setStyleSheet(QStringLiteral(
        "QFrame#storagePathCard { background: %1; border: 1px solid %2; border-radius: 12px; }")
        .arg(t.bgCanvas().name(), t.borderNormal().name()));
    auto *pathBoxVBox = new QVBoxLayout(pathBox);
    pathBoxVBox->setContentsMargins(12, 10, 12, 10);
    pathBoxVBox->setSpacing(6);

    auto *pillRow = new QHBoxLayout();
    pillRow->setSpacing(8);
    m_statusPill = new QLabel(pathBox);
    m_statusPill->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);

    auto *btnCopyPath = makeActionButton(QStringLiteral("复制路径"), false, false, pathBox, 9);
    btnCopyPath->setFixedHeight(24);
    connect(btnCopyPath, &QPushButton::clicked, this, [this]() {
        if (!m_storage)
            return;
        const QString loc = m_storage->displayStorageLocation();
        if (QClipboard *cb = QGuiApplication::clipboard())
            cb->setText(loc);
        emit toastRequested(QStringLiteral("已复制当前路径：%1").arg(loc), false);
    });

    pillRow->addWidget(m_statusPill);
    pillRow->addStretch(1);
    pillRow->addWidget(btnCopyPath);
    pathBoxVBox->addLayout(pillRow);

    m_pathValueLabel = new QLabel(pathBox);
    m_pathValueLabel->setWordWrap(true);
    m_pathValueLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_pathValueLabel->setStyleSheet(QStringLiteral(
        "color: %1; font-size: 12px; font-weight: 500; background: transparent;")
        .arg(t.textPrimary().name()));
    pathBoxVBox->addWidget(m_pathValueLabel);
    bodyVBox->addWidget(pathBox);

    m_detailHintLabel = new QLabel(bodyHost);
    m_detailHintLabel->setWordWrap(true);
    m_detailHintLabel->setStyleSheet(QStringLiteral(
        "color: %1; font-size: 12px; line-height: 1.5; background: transparent;")
        .arg(t.textMuted().name()));
    bodyVBox->addWidget(m_detailHintLabel);
    bodyVBox->addStretch(1);

    UiFx::attachTransparentScrollWidget(scroll, bodyHost, false, true);
    vbox->addWidget(scroll, 1);

    // Action buttons
    m_btnPick = makeActionButton(QString(), true, false, m_card);
    m_btnPick->setFixedHeight(38);
    m_btnPick->setIcon(VectorIcons::icon(VectorIcons::Folder, t.onAccent(), 15, dpr));
    m_btnPick->setIconSize(QSize(15, 15));
    connect(m_btnPick, &QPushButton::clicked, this, &StorageLocationOverlay::onPrimaryActionClicked);
    vbox->addWidget(m_btnPick);

    auto *bottomRow = new QHBoxLayout();
    bottomRow->setSpacing(8);
    m_btnReset = makeActionButton(QString(), false, false, m_card, 10);
    m_btnReset->setFixedHeight(36);
    connect(m_btnReset, &QPushButton::clicked, this, &StorageLocationOverlay::onResetDefaultClicked);

    m_btnKeepDefault = makeActionButton(QString(), false, false, m_card, 12);
    m_btnKeepDefault->setFixedHeight(36);
    connect(m_btnKeepDefault, &QPushButton::clicked, this, &QWidget::close);

    bottomRow->addWidget(m_btnReset, 1);
    bottomRow->addWidget(m_btnKeepDefault, 1);
    vbox->addLayout(bottomRow);

    connect(StorageEvents::instance(), &StorageEvents::safFolderPickFinished, this,
            [this](bool ok, const QString &, const QString &displayPath, const QString &errorMsg) {
                if (!m_picking)
                    return;
                m_picking = false;
                if (m_btnPick)
                    m_btnPick->setEnabled(true);
                refreshDisplay();
                if (ok) {
                    emit storageLocationChanged(false, false);
                    emit toastRequested(
                        QStringLiteral("已关联存储目录「%1」，正在自动同步便签...").arg(displayPath),
                        false);
                    if (m_isStartupOnboarding)
                        close();
                } else if (!errorMsg.isEmpty()) {
                    emit toastRequested(errorMsg, true);
                }
            });

    refreshDisplay();
    setCenterCard(m_card, 438, narrow ? 428 : 408);
}

void StorageLocationOverlay::closeEvent(QCloseEvent *event)
{
    if (!m_storage || !m_storage->hasOverrideRoot())
        StorageManager::setAcknowledgedStoragePrompt(true);
    InWindowModalOverlay::closeEvent(event);
}

void StorageLocationOverlay::refreshDisplay()
{
    const ThemeTokens &t = ThemeTokens::instance();
    const bool isCustom = m_storage && m_storage->isUsingCustomStorage();
    const QString loc = m_storage ? m_storage->displayStorageLocation() : QString();

    m_pathValueLabel->setText(loc);

    const QColor pillBg = isCustom ? t.accentSoftBg() : t.bgSubtle();
    const QColor pillFg = isCustom ? t.accent : t.textMuted();
    m_statusPill->setStyleSheet(QStringLiteral(
        "background: %1; color: %2; border-radius: 6px; padding: 3px 8px; font-size: 11px; font-weight: bold;")
        .arg(pillBg.name(), pillFg.name()));

#ifdef Q_OS_ANDROID
    m_statusPill->setText(isCustom
                              ? QStringLiteral("已关联外部存储（自动镜像同步）")
                              : QStringLiteral("当前：应用默认私有目录"));
    m_btnPick->setText(isCustom
                           ? QStringLiteral("更换外部存储目录（系统「使用此文件夹」）")
                           : QStringLiteral("调用系统存储 · 选择文件夹"));
    m_btnReset->setText(QStringLiteral("仅使用默认位置"));
    m_btnReset->setVisible(isCustom);
    m_btnKeepDefault->setText(
        m_isStartupOnboarding
            ? (isCustom ? QStringLiteral("保持当前设置") : QStringLiteral("继续使用默认位置"))
            : QStringLiteral("完成"));

    if (isCustom) {
        m_detailHintLabel->setText(
            QStringLiteral("• 你的便签 Markdown、图片资源与历史版本会自动镜像同步到上述外部目录，即使卸载重装也能在系统文件夹中找到或一键恢复。\n"
                           "• 本地高速缓存目录仍会保持可用，不强制修改或删除任何现有便签。"));
    } else {
        m_detailHintLabel->setText(
            QStringLiteral("• 目前便签保存在应用默认私有空间，开箱即用；若卸载重装，系统可能会清理私有目录。\n"
                           "• 点击上方「调用系统存储 · 选择文件夹」后，只需在系统界面选定目录并点「使用此文件夹」，即可把全部便签安全保存在你可见的文件夹里。\n"
                           "• 如果暂不需要，可直接点「继续使用默认位置」，绝不强制更改。"));
    }
#else
    m_statusPill->setText(isCustom
                              ? QStringLiteral("当前：自定义存储文件夹")
                              : QStringLiteral("当前：默认存储文件夹（文档目录）"));
    m_btnPick->setText(QStringLiteral("更改存储文件夹..."));
    m_btnReset->setText(QStringLiteral("恢复默认位置"));
    m_btnReset->setVisible(isCustom);
    m_btnKeepDefault->setText(
        m_isStartupOnboarding
            ? (isCustom ? QStringLiteral("保持当前设置") : QStringLiteral("继续使用默认位置"))
            : QStringLiteral("完成"));

    if (isCustom) {
        m_detailHintLabel->setText(
            QStringLiteral("• 当前所有项目分组、Markdown 便签、图片及历史快照均直接读写在上方目录中。\n"
                           "• 若需切换回系统文档目录或迁移到其他位置，原有文件夹的数据都会完好保留，不会自动删除。"));
    } else {
        m_detailHintLabel->setText(
            QStringLiteral("• 便签默认存放在你的系统「文档 / ProjectNote / StickyNotes」目录下，包含明文 Markdown 与图片池，方便直接查看或备份。\n"
                           "• 若你想放到云盘同步目录或其他磁盘分区，可点击「更改存储文件夹...」无损迁移并保留原目录备份；也可直接点击「继续使用默认位置」。"));
    }
#endif
}

void StorageLocationOverlay::onPrimaryActionClicked()
{
    if (!m_storage)
        return;

#ifdef Q_OS_ANDROID
    if (m_picking)
        return;
    m_picking = true;
    m_btnPick->setEnabled(false);
    m_btnPick->setText(QStringLiteral("正在调起系统文件夹选择..."));
    if (!m_storage->requestAndroidSafFolderPicker()) {
        m_picking = false;
        m_btnPick->setEnabled(true);
        refreshDisplay();
        emit toastRequested(QStringLiteral("未能打开系统文件夹选择器"), true);
    }
#else
    const QString startDir = m_storage->rootDir();
    const QString chosen = QFileDialog::getExistingDirectory(
        parentWidget() ? parentWidget() : this,
        QStringLiteral("选择便签存储文件夹"),
        startDir,
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
    if (chosen.trimmed().isEmpty())
        return;

    QString err;
    if (!m_storage->switchRootDirectory(chosen, false, &err)) {
        emit toastRequested(err.isEmpty() ? QStringLiteral("切换存储位置失败") : err, true);
        return;
    }

    refreshDisplay();
    emit storageLocationChanged(false, true);
    emit toastRequested(
        QStringLiteral("已切换存储目录至：%1").arg(m_storage->displayStorageLocation()),
        false);
    if (m_isStartupOnboarding)
        close();
#endif
}

void StorageLocationOverlay::onResetDefaultClicked()
{
    if (!m_storage)
        return;

#ifdef Q_OS_ANDROID
    m_storage->resetAndroidSafFolder();
    refreshDisplay();
    emit storageLocationChanged(true, false);
    emit toastRequested(QStringLiteral("已取消外部目录关联，继续使用默认位置"), false);
#else
    QString err;
    if (!m_storage->switchRootDirectory(QString(), true, &err)) {
        emit toastRequested(err.isEmpty() ? QStringLiteral("恢复默认目录失败") : err, true);
        return;
    }
    refreshDisplay();
    emit storageLocationChanged(true, true);
    emit toastRequested(
        QStringLiteral("已恢复默认存储目录：%1").arg(m_storage->displayStorageLocation()),
        false);
#endif
}
