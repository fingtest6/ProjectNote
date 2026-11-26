#include "NoteCardWidget.h"

#include "ThemeTokens.h"
#include "UiFx.h"
#include "VectorIcons.h"

#include <QApplication>
#include <QEnterEvent>
#include <QFontMetrics>
#include <QImageReader>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>
#include <QResizeEvent>
#include <QTimer>
#include <QToolTip>
#include <QtMath>

namespace {

#ifdef Q_OS_ANDROID
constexpr int kEnterMs = 240;
constexpr int kExitMs = 170;
#else
constexpr int kEnterMs = 460;
constexpr int kExitMs = 240;
#endif
constexpr int kTodoPopMs = 380;
constexpr int kImgSlideMs = 300;
constexpr qreal kCardRadius = 16.0;

QFont uiFont(qreal pt, int weight = QFont::Normal)
{
    return UiFx::uiFont(pt, static_cast<QFont::Weight>(weight));
}

void scaleAround(QPainter &p, const QPointF &c, qreal s)
{
    p.translate(c);
    p.scale(s, s);
    p.translate(-c);
}

} // namespace

NoteCardWidget::NoteCardWidget(const NoteCardData &data, QWidget *parent)
    : QWidget(parent)
    , m_data(data)
{
    static quint64 s_nextCardId = 0;
    m_instanceId = ++s_nextCardId;

    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setMinimumWidth(240);
    setMaximumWidth(520);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    updateCardHeight();

    m_tick = new QTimer(this);
    m_tick->setInterval(16);
#ifndef Q_OS_ANDROID
    m_tick->setTimerType(Qt::PreciseTimer);
#endif
    connect(m_tick, &QTimer::timeout, this, &NoteCardWidget::onTick);
}

void NoteCardWidget::invalidateCardCache()
{
    ++m_paintEpoch;
}

bool NoteCardWidget::hasAnyButtonHover() const
{
    for (int i = 0; i < 6; ++i) {
        if (m_btnHover[i] > 0.001)
            return true;
    }
    return false;
}

void NoteCardWidget::ensureTextLayoutCache(int titleW, int contentW, qreal dpr) const
{
    const int dprPct = qRound(qMax<qreal>(1.0, dpr) * 100);
    if (m_cachedLayoutEpoch == m_paintEpoch
        && m_cachedTitleW == titleW
        && m_cachedContentW == contentW
        && m_cachedDprPct == dprPct) {
        return;
    }

    m_cachedLayoutEpoch = m_paintEpoch;
    m_cachedTitleW = titleW;
    m_cachedContentW = contentW;
    m_cachedDprPct = dprPct;

    const QFont titleFont = uiFont(12, QFont::Bold);
    m_cachedElidedTitle = QFontMetrics(titleFont).elidedText(m_data.title, Qt::ElideRight, qMax(10, titleW));

    const QFont bodyFont = uiFont(9.5);
    QFont strikeFont = bodyFont;
    strikeFont.setStrikeOut(true);
    const QFontMetrics bodyFm(bodyFont);
    const QFontMetrics strikeFm(strikeFont);

    const int count = qMin(maxPreviewRows(), m_data.previewRows.size());
    m_cachedElidedRows.clear();
    m_cachedElidedRows.reserve(count);
    for (int i = 0; i < count; ++i) {
        const CardPreviewRow &row = m_data.previewRows.at(i);
        if (row.isTodo) {
            const QFontMetrics &fm = row.checked ? strikeFm : bodyFm;
            m_cachedElidedRows.append(fm.elidedText(row.text, Qt::ElideRight, qMax(10, contentW - 24)));
        } else {
            m_cachedElidedRows.append(bodyFm.elidedText(row.text, Qt::ElideRight, qMax(10, contentW)));
        }
    }
}

void NoteCardWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    invalidateCardCache();
}

void NoteCardWidget::setCompactMobile(bool mobileSingleCol)
{
    if (m_compactMobile == mobileSingleCol)
        return;
    m_compactMobile = mobileSingleCol;
    setMaximumWidth(mobileSingleCol ? 960 : 520);
    updateCardHeight();
    invalidateCardCache();
    update();
}

void NoteCardWidget::updateCardHeight()
{
    const bool hasImg = !m_data.imagePaths.isEmpty() || m_data.imageCount > 0;
    int targetH = 380;
    if (m_compactMobile) {
        if (hasImg) {
            targetH = 354;
        } else {
            const int rows = qMax(1, qMin(maxPreviewRows(), m_data.previewRows.size()));
            const int rowsH = rows * qRound(previewRowStep());
            const int linksH = m_data.linkedNotes.isEmpty() ? 0 : 32;
            const int bodyH = qBound(172, 54 + rowsH + linksH + 14 + 44, 250);
            targetH = bodyH + 12;
        }
    }
    if (height() != targetH)
        setFixedHeight(targetH);
}

void NoteCardWidget::setCardData(const NoteCardData &data)
{
    m_data = data;
    if (m_data.imagePaths.isEmpty())
        m_imageIndex = 0;
    else
        m_imageIndex = qBound(0, m_imageIndex, m_data.imagePaths.size() - 1);
    updateCardHeight();
    invalidateCardCache();
    update();
}

void NoteCardWidget::setCurrentImageIndex(int idx)
{
    if (m_data.imagePaths.isEmpty())
        m_imageIndex = 0;
    else
        m_imageIndex = qBound(0, idx, m_data.imagePaths.size() - 1);
    invalidateCardCache();
    update();
}

// ---------------------------------------------------------------------------
// Motion
// ---------------------------------------------------------------------------
void NoteCardWidget::playTodoPop(int sourceLineIdx)
{
    m_todoPopLine = sourceLineIdx;
    m_todoPopClock.start();
    ensureTicking();
    update();
}

void NoteCardWidget::playEntrance(int delayMs)
{
    m_entering = true;
    m_enterDelay = qMax(0, delayMs);
    m_enterClock.start();
    ensureTicking();
    update();
}

void NoteCardWidget::playExit()
{
    if (m_exiting)
        return;
    m_exiting = true;
    m_exitSignalled = false;
    m_exitClock.start();
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    QToolTip::hideText();
    ensureTicking();
}

qreal NoteCardWidget::appearProgress() const
{
    if (m_exiting)
        return 1.0 - UiFx::easeInOutCubic(m_exitClock.elapsed() / qreal(kExitMs));
    if (m_entering) {
        const qint64 el = m_enterClock.elapsed() - m_enterDelay;
        return UiFx::easeOutCubic(el / qreal(kEnterMs));
    }
    return 1.0;
}

void NoteCardWidget::ensureTicking()
{
    if (!m_tick->isActive())
        m_tick->start();
}

void NoteCardWidget::onTick()
{
    bool active = false;
    auto approach = [&active](qreal &v, qreal target, qreal rate) {
        if (qAbs(v - target) < 0.004) {
            v = target;
            return;
        }
        v += (target - v) * rate;
        active = true;
    };

    approach(m_hoverProg, m_isHovered ? 1.0 : 0.0, 0.20);
    const bool bodyPressed = m_pressed && m_pressKind == HoverNone;
    approach(m_pressProg, bodyPressed ? 1.0 : 0.0, bodyPressed ? 0.35 : 0.18);
    for (int i = 0; i < 6; ++i)
        approach(m_btnHover[i], (m_hoverKind == HoverFooterBtn && m_hoverIndex == i) ? 1.0 : 0.0, 0.28);

    if (m_entering) {
        if (m_enterClock.elapsed() - m_enterDelay >= kEnterMs)
            m_entering = false;
        else
            active = true;
    }

    if (m_exiting) {
        if (m_exitClock.elapsed() >= kExitMs) {
            if (!m_exitSignalled) {
                m_exitSignalled = true;
                emit exitFinished(m_data.id);
            }
        } else {
            active = true;
        }
    }

    if (m_rippleActive) {
        const qint64 el = m_rippleClock.elapsed();
        const qint64 fadeStart = m_rippleReleased ? qMax<qint64>(m_rippleReleasedAt, 220) : qMax<qint64>(1500, el + 1);
        if (el > fadeStart + 340)
            m_rippleActive = false;
        else
            active = true;
    }

    if (m_todoPopLine >= 0) {
        if (m_todoPopClock.elapsed() > kTodoPopMs)
            m_todoPopLine = -1;
        else
            active = true;
    }

    if (m_imgSlideDir != 0) {
        if (m_imgSlideClock.elapsed() > kImgSlideMs)
            m_imgSlideDir = 0;
        else
            active = true;
    }

    update();
    if (!active)
        m_tick->stop();
}

// ---------------------------------------------------------------------------
// Geometry
// ---------------------------------------------------------------------------
QRectF NoteCardWidget::cardBodyRect() const
{
    const qreal yOffset = -3.0 * m_hoverProg;
    const qreal padV = m_compactMobile ? 6.0 : 9.0;
    return QRectF(rect()).adjusted(6, padV + yOffset, -6, -padV + yOffset);
}

QRectF NoteCardWidget::actionButtonRect(int index, const QRectF &cardRect) const
{
    const bool compact = (cardRect.width() < 340.0);
    const qreal rightPad = compact ? 12.0 : 20.0;
    const qreal step = compact ? 28.0 : 32.0;
    const qreal x = cardRect.right() - rightPad - (6 - index) * step;
    const qreal y = cardRect.bottom() - (m_compactMobile ? 35.0 : 37.0);
    return QRectF(x, y, 28, 28);
}

QRectF NoteCardWidget::imageBannerRect(const QRectF &cardRect) const
{
    const qreal pad = (cardRect.width() < 340.0) ? 16.0 : 22.0;
    const qreal topOff = m_compactMobile ? 116.0 : 128.0;
    const qreal h = m_compactMobile ? 118.0 : 124.0;
    return QRectF(cardRect.left() + pad, cardRect.top() + topOff, cardRect.width() - pad * 2.0, h);
}

QRectF NoteCardWidget::prevArrowRect(const QRectF &imgRect) const
{
    return QRectF(imgRect.left() + 8, imgRect.center().y() - 14, 28, 28);
}

QRectF NoteCardWidget::nextArrowRect(const QRectF &imgRect) const
{
    return QRectF(imgRect.right() - 36, imgRect.center().y() - 14, 28, 28);
}

QRectF NoteCardWidget::imageTagRect(const QRectF &imgRect) const
{
    const QString label = m_data.imagePaths.size() > 1
                              ? QStringLiteral("图集 %1/%2 张").arg(m_imageIndex + 1).arg(m_data.imagePaths.size())
                              : QStringLiteral("共 %1 张图片").arg(m_data.imagePaths.size());
    const QFontMetrics fm(uiFont(8.5));
    const qreal w = qBound(90.0, fm.horizontalAdvance(label) + 38.0, 168.0);
    return QRectF(imgRect.left(), imgRect.bottom() + 9, w, 24);
}

QRectF NoteCardWidget::linkPillRect(const QRectF &cardRect) const
{
    if (m_data.linkedNotes.isEmpty())
        return QRectF();
    const qreal pad = (cardRect.width() < 340.0) ? 16.0 : 22.0;
    const QString label = QStringLiteral("引用 %1 处").arg(m_data.linkedNotes.size());
    const QFontMetrics fm(uiFont(8.5, QFont::Bold));
    const qreal pillW = qBound(92.0, fm.horizontalAdvance(label) + 34.0, cardRect.width() - pad * 2.0);
    if (!m_data.imagePaths.isEmpty()) {
        const QRectF imgTag = imageTagRect(imageBannerRect(cardRect));
        qreal px = imgTag.right() + 8.0;
        if (px + pillW > cardRect.right() - pad)
            px = qMax(cardRect.left() + pad, cardRect.right() - pad - pillW);
        return QRectF(px, imgTag.top(), pillW, 24.0);
    }
    const qreal footerY = cardRect.bottom() - (m_compactMobile ? 44.0 : 46.0);
    return QRectF(cardRect.left() + pad, footerY - 31.0, pillW, 24.0);
}

int NoteCardWidget::maxPreviewRows() const
{
    const bool hasBanner = !m_data.imagePaths.isEmpty();
    const bool hasLinks = !m_data.linkedNotes.isEmpty();
    if (hasBanner)
        return 3;
    if (m_compactMobile)
        return hasLinks ? 4 : 5;
    return hasLinks ? 8 : 9;
}

qreal NoteCardWidget::previewRowStep() const
{
    const bool hasBanner = !m_data.imagePaths.isEmpty();
    if (hasBanner)
        return m_compactMobile ? 20.0 : 21.0;
    return m_compactMobile ? 23.0 : 25.0;
}

QList<NoteCardWidget::TodoHit> NoteCardWidget::computeTodoHits(const QRectF &cardRect) const
{
    QList<TodoHit> hits;
    const bool hasBanner = !m_data.imagePaths.isEmpty();
    const int maxRows = maxPreviewRows();
    const qreal rowStep = previewRowStep();
    const qreal startY = cardRect.top() + (m_compactMobile ? (hasBanner ? 52.0 : 54.0) : 58.0);
    const qreal pad = (cardRect.width() < 340.0) ? 16.0 : 22.0;
    const qreal leftX = cardRect.left() + pad;
    const qreal contentW = cardRect.width() - pad * 2.0;

    const int count = qMin(maxRows, m_data.previewRows.size());
    for (int i = 0; i < count; ++i) {
        const CardPreviewRow &row = m_data.previewRows.at(i);
        if (!row.isTodo || row.sourceLineIdx < 0)
            continue;
        const qreal y = startY + i * rowStep;
        TodoHit hit;
        hit.sourceLineIdx = row.sourceLineIdx;
        hit.boxRect = QRectF(leftX, y + 3.0, 15.0, 15.0);
        hit.rowRect = QRectF(leftX - 4, y, qMin(contentW, 260.0), rowStep - 1.0);
        hits.append(hit);
    }
    return hits;
}

QPixmap NoteCardWidget::loadSmartThumbnail(const QString &imgPath, const QSize &targetSize, qreal dpr)
{
    if (imgPath.isEmpty() || targetSize.width() <= 0 || targetSize.height() <= 0)
        return QPixmap();

    const qreal scale = qMax<qreal>(1.0, dpr);
    const QString cacheKey = QStringLiteral("thumb_%1_%2x%3_%4")
                                 .arg(imgPath)
                                 .arg(targetSize.width())
                                 .arg(targetSize.height())
                                 .arg(qRound(scale * 100));

    QPixmap pm;
    if (QPixmapCache::find(cacheKey, &pm))
        return pm;

    QImageReader reader(imgPath);
    reader.setAutoTransform(true);
    if (!reader.canRead())
        return QPixmap();

    const QSize realSize(qMax(1, qRound(targetSize.width() * scale)),
                         qMax(1, qRound(targetSize.height() * scale)));
    const QSize origSize = reader.size();
    if (origSize.isValid() && !origSize.isEmpty())
        reader.setScaledSize(origSize.scaled(realSize, Qt::KeepAspectRatioByExpanding));

    QImage img = reader.read();
    if (img.isNull())
        return QPixmap();

    if (img.width() < realSize.width() || img.height() < realSize.height()
        || !origSize.isValid() || origSize.isEmpty()) {
        img = img.scaled(realSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    }

    const int x = qMax(0, (img.width() - realSize.width()) / 2);
    const int y = qMax(0, (img.height() - realSize.height()) / 2);
    const int w = qMin(realSize.width(), img.width() - x);
    const int h = qMin(realSize.height(), img.height() - y);
    img = img.copy(x, y, w, h);
    img.setDevicePixelRatio(scale);

    pm = QPixmap::fromImage(img);
    QPixmapCache::insert(cacheKey, pm);
    return pm;
}

QPixmap NoteCardWidget::fetchBannerThumbnail(const QString &imgPath, const QSize &targetSize) const
{
    return loadSmartThumbnail(imgPath, targetSize, devicePixelRatioF());
}

QString NoteCardWidget::tooltipForAction(int index, bool isPinned)
{
    switch (index) {
    case ActionPin:
        return isPinned ? QStringLiteral("取消置顶") : QStringLiteral("置顶便签卡片");
    case ActionHistory:
        return QStringLiteral("历史版本对比与回滚");
    case ActionShare:
        return QStringLiteral("分享 / 导出长图与 Markdown");
    case ActionClone:
        return QStringLiteral("复制 / 克隆便签");
    case ActionEdit:
        return QStringLiteral("编辑 Markdown 便签");
    case ActionDelete:
        return QStringLiteral("永久删除便签");
    default:
        return QString();
    }
}

// ---------------------------------------------------------------------------
// Painting
// ---------------------------------------------------------------------------
void NoteCardWidget::paintRippleOverlay(QPainter &p) const
{
    if (!m_rippleActive)
        return;
    const ThemeTokens &t = ThemeTokens::instance();
    const qint64 el = m_rippleClock.elapsed();
    const QRectF b = m_rippleClip;
    const qreal dx = qMax(qAbs(m_rippleCenter.x() - b.left()), qAbs(b.right() - m_rippleCenter.x()));
    const qreal dy = qMax(qAbs(m_rippleCenter.y() - b.top()), qAbs(b.bottom() - m_rippleCenter.y()));
    const qreal maxR = qSqrt(dx * dx + dy * dy) + 2.0;
    const qreal rr = qMax<qreal>(4.0, maxR * UiFx::easeOutCubic(el / 420.0));
    const qint64 fadeStart = m_rippleReleased ? qMax<qint64>(m_rippleReleasedAt, 220) : qMax<qint64>(1500, el + 1);
    qreal a = 0.12 * qMin<qreal>(1.0, el / 60.0);
    if (el > fadeStart)
        a *= 1.0 - UiFx::clamp01((el - fadeStart) / 340.0);
    if (a > 0.002) {
        p.save();
        QPainterPath clip;
        clip.addRoundedRect(b, m_rippleClipRadius, m_rippleClipRadius);
        p.setClipPath(clip);
        p.setPen(Qt::NoPen);
        p.setBrush(UiFx::withAlphaF(t.accent, a));
        p.drawEllipse(m_rippleCenter, rr, rr);
        p.restore();
    }
}

void NoteCardWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    const qreal appear = UiFx::clamp01(appearProgress());
    if (appear <= 0.001)
        return;

    const bool useHoverOrLiveContent = (m_hoverProg > 0.001)
        || (m_pressed && m_pressKind != HoverNone)
        || (m_todoPopLine >= 0)
        || (m_imgSlideDir != 0)
        || hasAnyButtonHover();

    auto applyMotionTransform = [this, appear](QPainter &p) {
        p.setOpacity(appear);
        if (!m_exiting)
            p.translate(0, (1.0 - appear) * 22.0);
        const qreal baseScale = m_exiting ? (0.92 + 0.08 * appear) : (0.965 + 0.035 * appear);
        scaleAround(p, QRectF(rect()).center(), baseScale * (1.0 - 0.014 * m_pressProg));
    };

    if (!useHoverOrLiveContent && width() > 0 && height() > 0) {
        const ThemeTokens &t = ThemeTokens::instance();
        const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
        const QString cacheKey = QStringLiteral("ncard_%1_%2_%3x%4_%5_%6_%7")
                                     .arg(m_instanceId)
                                     .arg(m_paintEpoch)
                                     .arg(width())
                                     .arg(height())
                                     .arg(qRound(dpr * 100))
                                     .arg(t.isDark ? 1 : 0)
                                     .arg(t.accent.rgba(), 0, 16);
        QPixmap cardPm;
        if (!QPixmapCache::find(cacheKey, &cardPm)) {
            const QSize pxSize(qMax(1, qCeil(width() * dpr)), qMax(1, qCeil(height() * dpr)));
            cardPm = QPixmap(pxSize);
            cardPm.setDevicePixelRatio(dpr);
            cardPm.fill(Qt::transparent);
            {
                QPainter cp(&cardPm);
                cp.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
                paintCardBody(cp, 0.0, false);
            }
            QPixmapCache::insert(cacheKey, cardPm);
        }

        QPainter p(this);
        const bool hasTransform = (appear < 0.9995) || (m_pressProg > 0.0005);
        if (hasTransform) {
            p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
            applyMotionTransform(p);
        } else if (m_rippleActive) {
            p.setRenderHint(QPainter::Antialiasing, true);
        }
        p.drawPixmap(0, 0, cardPm);
        if (m_rippleActive)
            paintRippleOverlay(p);
        return;
    }

    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    applyMotionTransform(p);
    paintCardBody(p, m_hoverProg, true);
}

void NoteCardWidget::paintCardBody(QPainter &p, qreal hover, bool drawInlineRipple) const
{
    const ThemeTokens &t = ThemeTokens::instance();
    const QRectF cardRect = cardBodyRect();

    // 1. Diffused shadow, deepens as the card lifts
    UiFx::drawSoftShadow(p, cardRect, kCardRadius, 5,
                         t.shadowStrength() * (0.55 + 0.9 * hover), 1.5 + 4.5 * hover, t.shadowTint());

    // 2. Card base + pinned gradient
    QPainterPath cardPath;
    cardPath.addRoundedRect(cardRect, kCardRadius, kCardRadius);
    const QColor cardBg = t.bgSurface();
    if (m_data.isPinned) {
        QLinearGradient grad(cardRect.topLeft(), QPointF(cardRect.left(), cardRect.top() + 110));
        grad.setColorAt(0.0, t.bgPinGradTop());
        grad.setColorAt(1.0, cardBg);
        p.fillPath(cardPath, grad);
        const QColor pinBorder = UiFx::mix(t.pinBadgeBorder(), t.borderPin(), 0.45);
        p.setPen(QPen(UiFx::mix(pinBorder, t.pinBadgeText(), hover * 0.5), 1.15));
    } else {
        p.fillPath(cardPath, cardBg);
        p.setPen(QPen(UiFx::mix(t.borderNormal(), t.hoverBorder(), hover), 1.05));
    }
    p.drawPath(cardPath);

    // Ripple (body or sub-target)
    if (drawInlineRipple)
        paintRippleOverlay(p);

    const bool compact = (cardRect.width() < 340.0);
    const qreal padX = compact ? 16.0 : 22.0;

    // 3. Pinned badge (vector pin + label)
    if (m_data.isPinned) {
        const QRectF badgeRect(cardRect.right() - padX - 56, cardRect.top() + (m_compactMobile ? 16 : 19), 56, 22);
        p.setPen(QPen(t.pinBadgeBorder(), 1.0));
        p.setBrush(t.pinBadgeBg());
        p.drawRoundedRect(badgeRect, 11, 11);
        VectorIcons::draw(p, VectorIcons::Pin, QRectF(badgeRect.left() + 4, badgeRect.top() + 1, 20, 20),
                          t.pinBadgeText(), t.pinBadgeBg());
        p.setPen(t.pinBadgeText());
        p.setFont(uiFont(8.5, QFont::Bold));
        p.drawText(badgeRect.adjusted(23, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("置顶"));
    }

    // 4. Accent bar + title
    const qreal titleRightMargin = m_data.isPinned ? (padX + 64.0) : padX;
    const qreal titleTopOff = m_compactMobile ? 19.0 : 22.0;
    const QRectF barRect(cardRect.left() + padX, cardRect.top() + titleTopOff + 5.0, 3.5, 17);
    p.setPen(Qt::NoPen);
    p.setBrush(m_data.isPinned ? t.pinBadgeText() : t.accent);
    p.drawRoundedRect(barRect.adjusted(0, -hover * 1.5, 0, hover * 1.5), 2, 2);

    const QRectF titleRect(cardRect.left() + padX + 11, cardRect.top() + titleTopOff,
                           cardRect.width() - padX - 11 - titleRightMargin, 28);
    const qreal contentW = cardRect.width() - padX * 2.0;
    ensureTextLayoutCache(qRound(titleRect.width()), qRound(contentW), devicePixelRatioF());

    const QFont titleFont = uiFont(12, QFont::Bold);
    p.setFont(titleFont);
    p.setPen(t.textPrimary());
    p.drawText(titleRect, Qt::AlignLeft | Qt::AlignVCenter, m_cachedElidedTitle);

    // 5. Preview rows + interactive Todo checkboxes
    const bool hasBanner = !m_data.imagePaths.isEmpty();
    const int maxRows = maxPreviewRows();
    const qreal rowStep = previewRowStep();
    const qreal startY = cardRect.top() + (m_compactMobile ? (hasBanner ? 52.0 : 54.0) : 58.0);
    const qreal leftX = cardRect.left() + padX;

    const QFont bodyFont = uiFont(9.5);
    const int count = qMin(maxRows, qMin(m_data.previewRows.size(), m_cachedElidedRows.size()));
    for (int i = 0; i < count; ++i) {
        const CardPreviewRow &row = m_data.previewRows.at(i);
        const QString &elided = m_cachedElidedRows.at(i);
        const qreal y = startY + i * rowStep;

        if (row.isTodo) {
            const QRectF boxR(leftX, y + 3.0, 15.0, 15.0);
            const bool isTodoHovered = (m_hoverKind == HoverTodo && m_hoverIndex == row.sourceLineIdx);
            const bool isTodoPressed = (m_pressed && m_pressKind == HoverTodo && m_pressIndex == row.sourceLineIdx);

            if (isTodoHovered) {
                p.setPen(Qt::NoPen);
                p.setBrush(UiFx::withAlphaF(t.accent, t.isDark ? 0.10 : 0.06));
                p.drawRoundedRect(QRectF(leftX - 4, y, qMin(contentW, 260.0), rowStep - 1.0), 6, 6);
            }

            qreal boxScale = isTodoPressed ? 0.82 : 1.0;
            if (m_todoPopLine == row.sourceLineIdx)
                boxScale = 0.7 + 0.3 * UiFx::easeOutBack(m_todoPopClock.elapsed() / qreal(kTodoPopMs), 2.6);

            p.save();
            scaleAround(p, boxR.center(), boxScale);
            if (row.checked) {
                p.setPen(Qt::NoPen);
                p.setBrush(t.successColor());
                p.drawRoundedRect(boxR, 4.5, 4.5);
                VectorIcons::draw(p, VectorIcons::Check, boxR, Qt::white, t.successColor());
            } else {
                p.setBrush(isTodoHovered ? t.accentSoftBg() : t.bgCanvas());
                p.setPen(QPen(isTodoHovered ? t.accent : t.borderStrong(), 1.4));
                p.drawRoundedRect(boxR.adjusted(0.5, 0.5, -0.5, -0.5), 4.5, 4.5);
            }
            p.restore();

            QFont rowFont = bodyFont;
            rowFont.setStrikeOut(row.checked);
            p.setFont(rowFont);
            p.setPen(row.checked ? t.textTime() : t.textPrimary());
            p.drawText(QRectF(leftX + 23, y, contentW - 23, 21), Qt::AlignLeft | Qt::AlignVCenter, elided);
        } else {
            p.setFont(bodyFont);
            p.setPen(t.textMuted());
            p.drawText(QRectF(leftX, y, contentW, 21), Qt::AlignLeft | Qt::AlignVCenter, elided);
        }
    }

    // 6. Rounded image banner + carousel + image badge
    if (hasBanner) {
        const int activeIdx = qBound(0, m_imageIndex, m_data.imagePaths.size() - 1);
        const QRectF imgRect = imageBannerRect(cardRect);
        const QPixmap banner = fetchBannerThumbnail(m_data.imagePaths.at(activeIdx), imgRect.size().toSize());

        p.save();
        QPainterPath clip;
        clip.addRoundedRect(imgRect, 12, 12);
        p.setClipPath(clip, Qt::IntersectClip);
        p.fillPath(clip, t.bgSubtle());
        if (!banner.isNull()) {
            qreal slide = 0.0;
            qreal fade = 1.0;
            if (m_imgSlideDir != 0) {
                const qreal k = UiFx::easeOutCubic(m_imgSlideClock.elapsed() / qreal(kImgSlideMs));
                slide = m_imgSlideDir * (1.0 - k) * 36.0;
                fade = 0.35 + 0.65 * k;
            }
            const qreal prevOpacity = p.opacity();
            p.save();
            p.setOpacity(prevOpacity * fade);
            // Subtle zoom on hover
            const qreal zoom = 1.0 + 0.03 * hover;
            p.translate(imgRect.center() + QPointF(slide, 0));
            p.scale(zoom, zoom);
            p.translate(-imgRect.center());
            p.drawPixmap(imgRect.topLeft(), banner);
            p.restore();
        }
        p.restore();

        if (!banner.isNull() && m_data.imagePaths.size() > 1) {
            p.save();
            p.setPen(Qt::NoPen);
            const QRectF prevR = prevArrowRect(imgRect);
            const QRectF nextR = nextArrowRect(imgRect);
            auto arrowAlpha = [&](HoverKind k) {
                const bool pressedThis = m_pressed && m_pressKind == k;
                if (pressedThis)
                    return 230;
                return (m_hoverKind == k) ? 200 : qRound(70 + 80 * hover);
            };
            auto drawArrow = [&](const QRectF &r, HoverKind k, VectorIcons::Type icon) {
                const bool pressedThis = m_pressed && m_pressKind == k;
                p.save();
                scaleAround(p, r.center(), pressedThis ? 0.88 : 1.0);
                p.setBrush(QColor(15, 23, 42, arrowAlpha(k)));
                p.drawEllipse(r);
                VectorIcons::draw(p, icon, r, Qt::white);
                p.restore();
            };
            drawArrow(prevR, HoverPrevImg, VectorIcons::ChevronLeft);
            drawArrow(nextR, HoverNextImg, VectorIcons::ChevronRight);

            const int dotCount = qMin(m_data.imagePaths.size(), 6);
            const qreal dotsY = imgRect.bottom() - 11.0;
            const int curDot = qMin(activeIdx, 5);
            qreal totalW = 0;
            for (int d = 0; d < dotCount; ++d)
                totalW += (d == curDot ? 14.0 : 5.0) + (d + 1 < dotCount ? 5.0 : 0.0);
            qreal x = imgRect.center().x() - totalW / 2.0;
            p.setBrush(QColor(15, 23, 42, 90));
            p.drawRoundedRect(QRectF(x - 6, dotsY - 6, totalW + 12, 12), 6, 6);
            for (int d = 0; d < dotCount; ++d) {
                const bool current = (d == curDot);
                const qreal w = current ? 14.0 : 5.0;
                p.setBrush(current ? QColor(Qt::white) : QColor(255, 255, 255, 140));
                p.drawRoundedRect(QRectF(x, dotsY - 2.5, w, 5.0), 2.5, 2.5);
                x += w + 5.0;
            }
            p.restore();
        }

        const QRectF imgTag = imageTagRect(imgRect);
        const bool tagHovered = (m_hoverKind == HoverImgTag);
        p.setPen(Qt::NoPen);
        p.setBrush(tagHovered ? t.accentSoftBg() : t.bgSubtle());
        p.drawRoundedRect(imgTag, 12, 12);
        VectorIcons::draw(p, VectorIcons::Image, QRectF(imgTag.left() + 6, imgTag.top() + 2, 20, 20),
                          tagHovered ? t.accent : t.textMuted(), tagHovered ? t.accentSoftBg() : t.bgSubtle());
        p.setPen(tagHovered ? t.accent : t.textMuted());
        p.setFont(uiFont(8.5, tagHovered ? QFont::DemiBold : QFont::Normal));
        const QString imgLabel = m_data.imagePaths.size() > 1
                                     ? QStringLiteral("图集 %1/%2 张").arg(activeIdx + 1).arg(m_data.imagePaths.size())
                                     : QStringLiteral("共 %1 张图片").arg(m_data.imagePaths.size());
        p.drawText(imgTag.adjusted(26, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, imgLabel);
    }

    // 6b. Bidirectional Links / Backlinks pill (crisp vector Link + "引用 N 处")
    if (!m_data.linkedNotes.isEmpty()) {
        const QRectF linkR = linkPillRect(cardRect);
        const bool linkHovered = (m_hoverKind == HoverLinkPill);
        const bool linkPressed = (m_pressed && m_pressKind == HoverLinkPill);
        p.save();
        scaleAround(p, linkR.center(), linkPressed ? 0.94 : 1.0);
        p.setPen(QPen(UiFx::withAlphaF(t.accent, linkHovered ? 0.65 : 0.36), 1.0));
        p.setBrush(UiFx::withAlphaF(t.accent, linkHovered ? (t.isDark ? 0.28 : 0.15) : (t.isDark ? 0.18 : 0.08)));
        p.drawRoundedRect(linkR, 7, 7);
        const QColor linkCol = t.isDark ? t.accent.lighter(120) : t.accent.darker(115);
        VectorIcons::draw(p, VectorIcons::Link, QRectF(linkR.left() + 8, linkR.center().y() - 7, 14, 14), linkCol);
        p.setPen(linkCol);
        p.setFont(uiFont(8.5, QFont::Bold));
        p.drawText(linkR.adjusted(24, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   QStringLiteral("引用 %1 处").arg(m_data.linkedNotes.size()));
        p.restore();
    }

    // 7. Footer divider & timestamp
    const qreal footerY = cardRect.bottom() - (m_compactMobile ? 44.0 : 46.0);
    p.setPen(QPen(t.isDark ? t.borderNormal() : t.bgSubtle(), 1.0));
    p.drawLine(QPointF(cardRect.left() + padX, footerY), QPointF(cardRect.right() - padX, footerY));

    p.setPen(t.textTime());
    p.setFont(UiFx::monoFont(9));
    const qreal timeMaxW = qMax<qreal>(60.0, actionButtonRect(0, cardRect).left() - (cardRect.left() + padX) - 6.0);
    p.drawText(QRectF(cardRect.left() + padX, footerY + (m_compactMobile ? 8.0 : 9.0), qMin<qreal>(110.0, timeMaxW), 28),
               Qt::AlignLeft | Qt::AlignVCenter, m_data.timeStr);

    // 8. Six vector action buttons with animated hover wash & press squish
    static const VectorIcons::Type icons[6] = {
        VectorIcons::Pin, VectorIcons::GitNode, VectorIcons::Share,
        VectorIcons::Copy, VectorIcons::Edit, VectorIcons::Trash
    };
    // Footer icons fade in more strongly when the card is hovered
    for (int i = 0; i < 6; ++i) {
        const QRectF btnR = actionButtonRect(i, cardRect);
        const qreal bh = m_btnHover[i];
        const bool pressedThis = (m_pressed && m_pressKind == HoverFooterBtn && m_pressIndex == i);
        const bool danger = (i == ActionDelete);

        QColor iconCol = UiFx::mix(t.textTime(), t.textMuted(), hover);
        QColor btnBg = cardBg;
        p.save();
        scaleAround(p, btnR.center(), pressedThis ? 0.86 : (1.0 + 0.04 * bh));
        if (i == ActionPin && m_data.isPinned) {
            btnBg = t.pinBadgeBg();
            p.setPen(Qt::NoPen);
            p.setBrush(btnBg);
            p.drawRoundedRect(btnR, 8, 8);
            iconCol = t.pinBadgeText();
        } else if (bh > 0.001) {
            const QColor washTarget = danger ? t.dangerSoftBg() : t.bgSubtle();
            btnBg = UiFx::mix(cardBg, washTarget, bh);
            p.setPen(Qt::NoPen);
            p.setBrush(btnBg);
            p.drawRoundedRect(btnR, 8, 8);
            iconCol = UiFx::mix(iconCol, danger ? t.dangerColor() : t.textPrimary(), bh);
        }
        VectorIcons::draw(p, icons[i], btnR, iconCol, btnBg);
        p.restore();
    }
}

// ---------------------------------------------------------------------------
// Interaction
// ---------------------------------------------------------------------------
void NoteCardWidget::enterEvent(QEnterEvent *event)
{
#ifndef Q_OS_ANDROID
    m_isHovered = true;
    ensureTicking();
#endif
    QWidget::enterEvent(event);
}

void NoteCardWidget::leaveEvent(QEvent *event)
{
    m_isHovered = false;
    m_hoverKind = HoverNone;
    m_hoverIndex = -1;
    QToolTip::hideText();
    ensureTicking();
    QWidget::leaveEvent(event);
}

void NoteCardWidget::hitTest(const QPointF &pos, HoverKind &outKind, int &outIdx, QString &outTip) const
{
    const QRectF cardRect = cardBodyRect();
    outKind = HoverNone;
    outIdx = -1;
    outTip.clear();

    auto expandTouch = [this](const QRectF &r, qreal dx, qreal dy) {
        return m_compactMobile ? r.adjusted(-dx, -dy, dx, dy) : r;
    };

    for (int i = 0; i < 6; ++i) {
        if (expandTouch(actionButtonRect(i, cardRect), 0.0, 6.0).contains(pos)) {
            outKind = HoverFooterBtn;
            outIdx = i;
            outTip = tooltipForAction(i, m_data.isPinned);
            return;
        }
    }

    if (!m_data.linkedNotes.isEmpty() && expandTouch(linkPillRect(cardRect), 3.0, 5.0).contains(pos)) {
        outKind = HoverLinkPill;
        outTip = m_data.linkedNotes.size() == 1
                     ? QStringLiteral("跳转到关联便签「%1」").arg(m_data.linkedNotes.first().title)
                     : QStringLiteral("查看全部 %1 条双向引用与反向链接").arg(m_data.linkedNotes.size());
        return;
    }

    for (const TodoHit &hit : computeTodoHits(cardRect)) {
        if (expandTouch(hit.rowRect, 6.0, 0.0).contains(pos)) {
            outKind = HoverTodo;
            outIdx = hit.sourceLineIdx;
            outTip = QStringLiteral("点击切换待办完成状态");
            return;
        }
    }

    if (!m_data.imagePaths.isEmpty()) {
        const QRectF imgRect = imageBannerRect(cardRect);
        if (m_data.imagePaths.size() > 1 && expandTouch(prevArrowRect(imgRect), 6.0, 8.0).contains(pos)) {
            outKind = HoverPrevImg;
            outTip = QStringLiteral("上一张图片");
            return;
        }
        if (m_data.imagePaths.size() > 1 && expandTouch(nextArrowRect(imgRect), 6.0, 8.0).contains(pos)) {
            outKind = HoverNextImg;
            outTip = QStringLiteral("下一张图片");
            return;
        }
        if (expandTouch(imageTagRect(imgRect), 3.0, 5.0).contains(pos)) {
            outKind = HoverImgTag;
            outTip = QStringLiteral("查看大图预览");
            return;
        }
    }
}

bool NoteCardWidget::event(QEvent *ev)
{
    switch (ev->type()) {
    case QEvent::UngrabMouse:
    case QEvent::TouchCancel:
    case QEvent::Hide:
        if (m_pressed || m_rippleActive) {
            m_pressed = false;
            m_dragCancelled = false;
            m_pressKind = HoverNone;
            m_pressIndex = -1;
            if (m_rippleActive && !m_rippleReleased) {
                m_rippleReleased = true;
                m_rippleReleasedAt = m_rippleClock.elapsed();
            }
            ensureTicking();
            update();
        }
        break;
    default:
        break;
    }
    return QWidget::event(ev);
}

void NoteCardWidget::mouseMoveEvent(QMouseEvent *event)
{
    if (m_pressed && !m_dragCancelled) {
        if ((event->globalPosition() - m_pressGlobalPos).manhattanLength() > QApplication::startDragDistance()) {
            m_dragCancelled = true;
            m_pressed = false;
            m_isHovered = false;
            m_hoverKind = HoverNone;
            m_hoverIndex = -1;
            if (m_rippleActive && !m_rippleReleased) {
                m_rippleReleased = true;
                m_rippleReleasedAt = m_rippleClock.elapsed();
            }
            ensureTicking();
            update();
        }
    }

#ifdef Q_OS_ANDROID
    Q_UNUSED(event);
    return;
#else
    if (event->source() != Qt::MouseEventNotSynthesized || m_pressed) {
        QWidget::mouseMoveEvent(event);
        return;
    }

    HoverKind nextKind = HoverNone;
    int nextIdx = -1;
    QString tip;
    hitTest(event->position(), nextKind, nextIdx, tip);

    if (nextKind != m_hoverKind || nextIdx != m_hoverIndex) {
        m_hoverKind = nextKind;
        m_hoverIndex = nextIdx;
        if (!tip.isEmpty())
            QToolTip::showText(event->globalPosition().toPoint(), tip, this);
        else
            QToolTip::hideText();
        ensureTicking();
        update();
    }
    QWidget::mouseMoveEvent(event);
#endif
}

void NoteCardWidget::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || m_exiting) {
        QWidget::mousePressEvent(event);
        return;
    }

    const bool fromTouch =
#ifdef Q_OS_ANDROID
        true;
#else
        (event->source() != Qt::MouseEventNotSynthesized);
#endif
    if (fromTouch) {
        m_isHovered = false;
        m_hoverKind = HoverNone;
        m_hoverIndex = -1;
    }

    if (UiFx::consumeBrakingPress(this)) {
        m_pressed = false;
        m_dragCancelled = true;
        m_pressKind = HoverNone;
        m_pressIndex = -1;
        event->accept();
        return;
    }

    HoverKind kind = HoverNone;
    int idx = -1;
    QString unusedTip;
    hitTest(event->position(), kind, idx, unusedTip);

    m_pressed = true;
    m_dragCancelled = false;
    m_pressGlobalPos = event->globalPosition();
    m_pressKind = kind;
    m_pressIndex = idx;

    // Start a ripple clipped to the pressed target
    const QRectF cardRect = cardBodyRect();
    m_rippleActive = true;
    m_rippleReleased = false;
    m_rippleClock.start();
    m_rippleCenter = event->position();
    m_rippleClip = cardRect;
    m_rippleClipRadius = kCardRadius;
    if (kind == HoverFooterBtn && idx >= 0) {
        m_rippleClip = actionButtonRect(idx, cardRect);
        m_rippleClipRadius = 8.0;
        m_rippleCenter = m_rippleClip.center();
    } else if (kind == HoverLinkPill) {
        m_rippleClip = linkPillRect(cardRect);
        m_rippleClipRadius = 8.0;
        m_rippleCenter = m_rippleClip.center();
    } else if (kind == HoverTodo) {
        for (const TodoHit &hit : computeTodoHits(cardRect)) {
            if (hit.sourceLineIdx == idx) {
                m_rippleClip = hit.rowRect;
                m_rippleClipRadius = 6.0;
                break;
            }
        }
    } else if (kind == HoverImgTag && !m_data.imagePaths.isEmpty()) {
        m_rippleClip = imageTagRect(imageBannerRect(cardRect));
        m_rippleClipRadius = 12.0;
    } else if (kind == HoverPrevImg || kind == HoverNextImg) {
        m_rippleActive = false; // arrows use their own squish feedback
    }

    ensureTicking();
    update();
}

void NoteCardWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }

    if (m_dragCancelled || !m_pressed) {
        m_dragCancelled = false;
        m_pressed = false;
        m_pressKind = HoverNone;
        m_pressIndex = -1;
        return;
    }

    HoverKind kind = HoverNone;
    int idx = -1;
    QString unusedTip;
    hitTest(event->position(), kind, idx, unusedTip);

    const bool sameTarget = (kind == m_pressKind && idx == m_pressIndex) && rect().contains(event->position().toPoint());
    const HoverKind firedKind = m_pressKind;
    const int firedIdx = m_pressIndex;

    m_pressed = false;
    m_pressKind = HoverNone;
    m_pressIndex = -1;
#ifdef Q_OS_ANDROID
    m_isHovered = false;
    m_hoverKind = HoverNone;
    m_hoverIndex = -1;
#else
    if (event->source() != Qt::MouseEventNotSynthesized) {
        m_isHovered = false;
        m_hoverKind = HoverNone;
        m_hoverIndex = -1;
    }
#endif
    if (m_rippleActive && !m_rippleReleased) {
        m_rippleReleased = true;
        m_rippleReleasedAt = m_rippleClock.elapsed();
    }
    ensureTicking();
    update();

    if (!sameTarget)
        return;

    switch (firedKind) {
    case HoverFooterBtn:
        if (firedIdx >= 0)
            emit cardActionTriggered(m_data.id, firedIdx);
        return;
    case HoverLinkPill:
        emit linkPillClicked(m_data.id);
        return;
    case HoverTodo:
        if (firedIdx >= 0) {
            m_todoPopLine = firedIdx;
            m_todoPopClock.start();
            ensureTicking();
            emit todoToggled(m_data.id, firedIdx);
        }
        return;
    case HoverPrevImg:
        if (m_data.imagePaths.size() > 1) {
            m_imageIndex = (m_imageIndex - 1 + m_data.imagePaths.size()) % m_data.imagePaths.size();
            m_imgSlideDir = -1;
            m_imgSlideClock.start();
            invalidateCardCache();
            ensureTicking();
        }
        return;
    case HoverNextImg:
        if (m_data.imagePaths.size() > 1) {
            m_imageIndex = (m_imageIndex + 1) % m_data.imagePaths.size();
            m_imgSlideDir = 1;
            m_imgSlideClock.start();
            invalidateCardCache();
            ensureTicking();
        }
        return;
    case HoverImgTag:
        if (!m_data.imagePaths.isEmpty()) {
            const int activeIdx = qBound(0, m_imageIndex, m_data.imagePaths.size() - 1);
            emit imagePreviewRequested(m_data.imagePaths.at(activeIdx));
        }
        return;
    case HoverNone:
        emit cardClicked(m_data.id);
        return;
    }
}

void NoteCardWidget::mouseDoubleClickEvent(QMouseEvent *event)
{
    // Carousel arrows, rapid todo toggles, and pin button accept fast repeated taps
    HoverKind kind = HoverNone;
    int idx = -1;
    QString unusedTip;
    hitTest(event->position(), kind, idx, unusedTip);
    const bool allowDouble = (kind == HoverPrevImg || kind == HoverNextImg || kind == HoverTodo
                              || (kind == HoverFooterBtn && idx == ActionPin));
    if (event->button() == Qt::LeftButton) {
        if (allowDouble) {
            mousePressEvent(event);
        } else {
            m_pressed = false;
            m_dragCancelled = false;
            event->accept();
        }
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}
