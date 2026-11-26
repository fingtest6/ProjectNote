#include "BoardWidgets.h"

#include "ThemeTokens.h"
#include "UiFx.h"

#include <QAbstractAnimation>
#include <QApplication>
#include <QEasingCurve>
#include <QEvent>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QTimer>
#include <QVariantAnimation>
#include <QtMath>

namespace {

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

// ============================================================================
// ProjectPillSelector
// ============================================================================
ProjectPillSelector::ProjectPillSelector(QWidget *parent)
    : QPushButton(parent)
{
    setFixedSize(150, 44);
    setCursor(Qt::PointingHandCursor);
    setToolTip(QStringLiteral("切换或新建项目"));
    setProperty("fxNoRipple", true);
    m_fx = new InteractionState(this);

    m_swapAnim = new QVariantAnimation(this);
    m_swapAnim->setDuration(UiFx::kDurSlow);
    m_swapAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_swapAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_swap = v.toReal();
        update();
    });
}

void ProjectPillSelector::setProjectName(const QString &name)
{
    const bool changed = !m_projectName.isEmpty() && m_projectName != name;
    m_projectName = name;
    if (changed && isVisible()) {
        m_swapAnim->stop();
        m_swapAnim->setStartValue(0.0);
        m_swapAnim->setEndValue(1.0);
        m_swapAnim->start();
    }
    update();
}

void ProjectPillSelector::setCompact(bool compact)
{
    if (m_compact == compact)
        return;
    m_compact = compact;
    setFixedSize(compact ? 124 : 150, compact ? 40 : 44);
    update();
}

void ProjectPillSelector::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    const ThemeTokens &t = ThemeTokens::instance();
    const qreal hover = m_fx->hover();
    const qreal press = m_fx->press();

    const QRectF r = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
    scaleAround(p, r.center(), 1.0 - 0.03 * press);

    QPainterPath shape;
    shape.addRoundedRect(r, 13, 13);
    p.setPen(QPen(UiFx::mix(t.borderNormal(), t.hoverBorder(), hover * 0.8), 1.0));
    p.setBrush(UiFx::mix(t.bgCanvas(), t.bgSubtle(), hover));
    p.drawPath(shape);
    m_fx->paintRipples(p, shape, t.accent, 0.16);

    // Accent dot with soft halo
    const QPointF dotC(18, height() / 2.0);
    p.setPen(Qt::NoPen);
    p.setBrush(UiFx::withAlphaF(t.accent, 0.18 + 0.12 * hover));
    p.drawEllipse(dotC, 8.0, 8.0);
    p.setBrush(t.accent);
    p.drawEllipse(dotC, 4.3, 4.3);

    const qreal textLeft = 32.0;
    const qreal textW = qMax<qreal>(40.0, width() - textLeft - 24.0);
    p.setPen(t.textMuted());
    p.setFont(uiFont(8.0));
    p.drawText(QRectF(textLeft, m_compact ? 2 : 4, textW, 15), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("当前项目"));

    const QFont projFont = uiFont(m_compact ? 9.5 : 10.0, QFont::Bold);
    p.setFont(projFont);
    const QString elided = QFontMetrics(projFont).elidedText(m_projectName, Qt::ElideRight, qRound(textW));
    p.save();
    p.setOpacity(m_swap);
    p.setPen(t.textPrimary());
    p.drawText(QRectF(textLeft, (m_compact ? 17 : 19) + (1.0 - m_swap) * 7.0, textW, 19), Qt::AlignLeft | Qt::AlignVCenter, elided);
    p.restore();

    // Chevron nudges down on hover
    const qreal cy = height() / 2.0 + 0.5 + hover * 1.5;
    const qreal cx = width() - 16.0;
    p.setPen(QPen(UiFx::mix(t.textMuted(), t.accent, hover), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawLine(QPointF(cx - 4, cy - 2), QPointF(cx, cy + 2));
    p.drawLine(QPointF(cx, cy + 2), QPointF(cx + 4, cy - 2));
}

// ============================================================================
// TopIconButton
// ============================================================================
TopIconButton::TopIconButton(VectorIcons::Type type, bool useAccent, const QString &tip, QWidget *parent)
    : QPushButton(parent)
    , m_type(type)
    , m_prevType(type)
    , m_useAccent(useAccent)
{
    setFixedSize(36, 36);
    setCursor(Qt::PointingHandCursor);
    setToolTip(tip);
    setProperty("fxNoRipple", true);
    m_fx = new InteractionState(this);

    m_swapAnim = new QVariantAnimation(this);
    m_swapAnim->setDuration(UiFx::kDurSlow + 60);
    m_swapAnim->setEasingCurve(QEasingCurve::OutBack);
    connect(m_swapAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_swap = v.toReal();
        update();
    });
}

void TopIconButton::setUseAccent(bool accent)
{
    m_useAccent = accent;
    m_hasCustomColor = false;
    m_hasCustomFill = false;
    update();
}

void TopIconButton::setCustomColor(const QColor &col, const QColor &fillCol)
{
    m_customColor = col;
    m_hasCustomColor = col.isValid();
    m_customFill = fillCol;
    m_hasCustomFill = fillCol.isValid();
    update();
}

void TopIconButton::setStatusDot(bool visible, const QColor &dotColor)
{
    m_showDot = visible;
    m_dotColor = dotColor;
    if (!visible)
        setStatusPulse(false);
    update();
}

void TopIconButton::setStatusPulse(bool pulsing)
{
#ifdef Q_OS_ANDROID
    // Avoid permanent 60fps idle repaints while LAN sync stays connected on mobile
    Q_UNUSED(pulsing);
    if (m_pulseAnim) {
        m_pulseAnim->stop();
        m_pulse = 0.0;
        update();
    }
    return;
#else
    if (pulsing) {
        if (!m_pulseAnim) {
            m_pulseAnim = new QVariantAnimation(this);
            m_pulseAnim->setDuration(1400);
            m_pulseAnim->setStartValue(0.0);
            m_pulseAnim->setEndValue(1.0);
            m_pulseAnim->setLoopCount(-1);
            m_pulseAnim->setEasingCurve(QEasingCurve::OutCubic);
            connect(m_pulseAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
                m_pulse = v.toReal();
                update();
            });
        }
        if (m_pulseAnim->state() != QAbstractAnimation::Running)
            m_pulseAnim->start();
    } else if (m_pulseAnim) {
        m_pulseAnim->stop();
        m_pulse = 0.0;
        update();
    }
#endif
}

void TopIconButton::setSpinning(bool spinning)
{
    if (spinning) {
        if (!m_spinAnim) {
            m_spinAnim = new QVariantAnimation(this);
            m_spinAnim->setDuration(1100);
            m_spinAnim->setStartValue(0.0);
            m_spinAnim->setEndValue(360.0);
            m_spinAnim->setLoopCount(-1);
            connect(m_spinAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
                m_spin = v.toReal();
                update();
            });
        }
        if (m_spinAnim->state() != QAbstractAnimation::Running)
            m_spinAnim->start();
    } else if (m_spinAnim) {
        m_spinAnim->stop();
        m_spin = 0.0;
        update();
    }
}

void TopIconButton::setIconType(VectorIcons::Type type, bool animated)
{
    if (type == m_type)
        return;
    m_prevType = m_type;
    m_type = type;
    if (animated && isVisible()) {
        m_swapAnim->stop();
        m_swapAnim->setStartValue(0.0);
        m_swapAnim->setEndValue(1.0);
        m_swapAnim->start();
    } else {
        m_swap = 1.0;
    }
    update();
}

void TopIconButton::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const ThemeTokens &t = ThemeTokens::instance();
    const qreal hover = m_fx->hover();
    const qreal press = m_fx->press();

    const QRectF bgR = QRectF(rect()).adjusted(2, 2, -2, -2);
    const qreal rad = qMin<qreal>(10.0, bgR.height() / 2.0 - 2.0);
    QPainterPath shape;
    shape.addRoundedRect(bgR, rad, rad);

    p.save();
    scaleAround(p, bgR.center(), 1.0 - 0.06 * press);
    const QColor hoverBg = UiFx::mix(t.bgSubtle(), t.borderNormal(), press * 0.7);
    if (m_hasCustomFill) {
        p.setPen(Qt::NoPen);
        p.setBrush(UiFx::mix(m_customFill, hoverBg, hover * 0.35 + press * 0.45));
        p.drawPath(shape);
    } else if (hover > 0.001 || press > 0.001) {
        p.setPen(Qt::NoPen);
        p.setBrush(UiFx::withAlphaF(hoverBg, qMax(hover, press)));
        p.drawPath(shape);
    }
    m_fx->paintRipples(p, shape, m_useAccent || m_hasCustomColor ? (m_hasCustomColor ? m_customColor : t.accent) : t.textPrimary(), 0.14);

    QColor iconCol = UiFx::mix(t.textMuted(), t.textPrimary(), hover);
    if (m_hasCustomColor)
        iconCol = m_customColor;
    else if (m_useAccent)
        iconCol = t.accent;
    const QColor baseBg = m_hasCustomFill ? m_customFill : t.bgSurface();
    const QColor bgFill = UiFx::mix(baseBg, hoverBg, hover);

    const QPointF c = bgR.center();
    const qreal iconScale = 1.0 - 0.10 * press + 0.04 * hover;
    auto drawGlyph = [&](VectorIcons::Type type, qreal rotation, qreal opacity, qreal scale) {
        if (opacity <= 0.01)
            return;
        p.save();
        p.setOpacity(opacity);
        p.translate(c);
        p.rotate(rotation);
        p.scale(scale, scale);
        p.translate(-c);
        VectorIcons::draw(p, type, QRectF(rect()), iconCol, bgFill);
        p.restore();
    };

    if (m_swap < 0.999) {
        const qreal s = UiFx::clamp01(m_swap);
        drawGlyph(m_prevType, 90.0 * s, 1.0 - s, iconScale * (1.0 - 0.4 * s));
        drawGlyph(m_type, -90.0 * (1.0 - m_swap), s, iconScale * (0.6 + 0.4 * m_swap));
    } else {
        drawGlyph(m_type, m_spin, 1.0, iconScale);
    }
    p.restore();

    if (m_showDot && m_dotColor.isValid()) {
        const QPointF dotC(width() - 8.5, 8.5);
        if (m_pulse > 0.001) {
            p.setPen(Qt::NoPen);
            p.setBrush(UiFx::withAlphaF(m_dotColor, 0.45 * (1.0 - m_pulse)));
            const qreal pr = 3.5 + 6.0 * m_pulse;
            p.drawEllipse(dotC, pr, pr);
        }
        p.setPen(QPen(t.bgSurface(), 1.6));
        p.setBrush(m_dotColor);
        p.drawEllipse(dotC, 3.6, 3.6);
    }
}

// ============================================================================
// FloatingAddButton
// ============================================================================
FloatingAddButton::FloatingAddButton(QWidget *parent)
    : QPushButton(parent)
{
    setFixedSize(76, 76);
    setCursor(Qt::PointingHandCursor);
    setToolTip(QStringLiteral("新建便签 (Ctrl+N)"));
    setProperty("fxNoRipple", true);
    m_fx = new InteractionState(this);
}

void FloatingAddButton::setCompact(bool compact)
{
    if (m_compact == compact)
        return;
    m_compact = compact;
    setFixedSize(compact ? 66 : 76, compact ? 66 : 76);
    update();
}

void FloatingAddButton::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const ThemeTokens &t = ThemeTokens::instance();
    const qreal hover = m_fx->hover();
    const qreal press = m_fx->press();

    const qreal lift = hover * 2.5 - press * 1.5;
    const QPointF c(width() / 2.0, height() / 2.0 - 2.0 - lift);
    const qreal baseR = m_compact ? 23.0 : 26.0;
    const qreal R = baseR + hover * 1.5 - press * 2.5;

    // Colored diffused shadow (stronger + further when lifted)
    const QPointF sc(width() / 2.0, height() / 2.0 + 2.0);
    const qreal shadowSpan = m_compact ? 9.5 : 12.0;
    QRadialGradient shadow(sc, R + shadowSpan);
    QColor s0 = t.accent;
    s0.setAlphaF(float(0.34 + 0.16 * hover - 0.12 * press));
    QColor s1 = t.accent;
    s1.setAlpha(0);
    shadow.setColorAt(0.55, s0);
    shadow.setColorAt(1.0, s1);
    p.setPen(Qt::NoPen);
    p.setBrush(shadow);
    p.drawEllipse(sc, R + shadowSpan, R + shadowSpan);

    // Gradient body
    QLinearGradient body(QPointF(c.x(), c.y() - R), QPointF(c.x(), c.y() + R));
    const QColor top = UiFx::mix(t.accentGradTop(), t.accentPressed(), press);
    const QColor bottom = UiFx::mix(t.accent, t.accentPressed(), press);
    body.setColorAt(0.0, top);
    body.setColorAt(1.0, bottom);
    p.setBrush(body);
    p.drawEllipse(c, R, R);

    // Inner top gloss
    QLinearGradient gloss(QPointF(c.x(), c.y() - R), QPointF(c.x(), c.y()));
    gloss.setColorAt(0.0, QColor(255, 255, 255, 60));
    gloss.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.setBrush(gloss);
    p.drawEllipse(c, R - 1.0, R - 1.0);

    QPainterPath circle;
    circle.addEllipse(c, R, R);
    m_fx->paintRipples(p, circle, Qt::white, 0.28);

    // Plus glyph rotates a quarter turn on hover
    p.save();
    p.translate(c);
    p.rotate(90.0 * UiFx::easeInOutCubic(hover));
    const qreal arm = 7.5 - press * 0.8;
    p.setPen(QPen(t.onAccent(), 2.4, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(-arm, 0), QPointF(arm, 0));
    p.drawLine(QPointF(0, -arm), QPointF(0, arm));
    p.restore();
}

// ============================================================================
// SegmentedControl
// ============================================================================
SegmentedControl::SegmentedControl(const QStringList &labels, QWidget *parent)
    : QWidget(parent)
    , m_labels(labels)
{
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setFixedHeight(32);
    m_fx = new InteractionState(this);

    m_thumbAnim = new QVariantAnimation(this);
    m_thumbAnim->setDuration(UiFx::kDurSlow + 40);
    m_thumbAnim->setEasingCurve(QEasingCurve::OutBack);
    connect(m_thumbAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_thumbPos = v.toReal();
        update();
    });
}

QFont SegmentedControl::labelFont(bool bold) const
{
    return uiFont(9, bold ? QFont::Bold : QFont::Medium);
}

QSize SegmentedControl::sizeHint() const
{
    const QFontMetricsF fm(labelFont(true), this);
    qreal w = 6.0;
    for (const QString &l : m_labels)
        w += fm.horizontalAdvance(l) + 28.0;
    return QSize(qCeil(w) + 2, 32);
}

QList<QRectF> SegmentedControl::segmentRects() const
{
    QList<QRectF> rects;
    const QFontMetricsF fm(labelFont(true), this);
    QList<qreal> widths;
    widths.reserve(m_labels.size());
    qreal totalPref = 0.0;
    for (const QString &l : m_labels) {
        const qreal w = fm.horizontalAdvance(l) + 28.0;
        widths.append(w);
        totalPref += w;
    }
    const qreal avail = width() - 6.0;
    const qreal scale = (avail > 1.0 && totalPref > avail) ? (avail / totalPref) : 1.0;
    qreal x = 3.0;
    for (const qreal prefW : widths) {
        const qreal w = prefW * scale;
        rects.append(QRectF(x, 3.0, w, height() - 6.0));
        x += w;
    }
    return rects;
}

int SegmentedControl::indexAt(const QPointF &pos) const
{
    const QList<QRectF> rects = segmentRects();
    for (int i = 0; i < rects.size(); ++i) {
        if (rects.at(i).adjusted(0, -3, 0, 3).contains(pos))
            return i;
    }
    return -1;
}

void SegmentedControl::setCurrentIndex(int idx, bool animated)
{
    if (idx < 0 || idx >= m_labels.size())
        return;
    const bool changed = (idx != m_current);
    m_current = idx;
    m_thumbAnim->stop();
    if (animated && isVisible()) {
        m_thumbAnim->setStartValue(m_thumbPos);
        m_thumbAnim->setEndValue(qreal(idx));
        m_thumbAnim->start();
    } else {
        m_thumbPos = idx;
        update();
    }
    if (changed)
        emit currentChanged(idx);
}

void SegmentedControl::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    const ThemeTokens &t = ThemeTokens::instance();
    const QList<QRectF> rects = segmentRects();
    if (rects.isEmpty())
        return;

    // Track
    const QRectF track = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(Qt::NoPen);
    p.setBrush(t.segmentTrack());
    p.drawRoundedRect(track, track.height() / 2.0, track.height() / 2.0);

    // Hover wash on non-current segments
    if (m_hoverIdx >= 0 && m_hoverIdx != m_current) {
        const QRectF hr = rects.at(m_hoverIdx);
        p.setBrush(UiFx::withAlphaF(t.textMuted(), t.isDark ? 0.10 : 0.08));
        p.drawRoundedRect(hr, hr.height() / 2.0, hr.height() / 2.0);
    }

    // Sliding thumb (interpolated between neighbouring segments)
    const qreal pos = qBound<qreal>(-0.2, m_thumbPos, rects.size() - 0.8);
    const int i0 = qBound(0, int(qFloor(pos)), rects.size() - 1);
    const int i1 = qBound(0, i0 + 1, rects.size() - 1);
    const qreal f = pos - i0;
    const QRectF a = rects.at(i0);
    const QRectF b = rects.at(i1);
    QRectF thumb(a.left() + (b.left() - a.left()) * f, a.top(),
                 a.width() + (b.width() - a.width()) * f, a.height());
    if (m_pressIdx == m_current && m_fx->press() > 0.0)
        thumb = thumb.adjusted(1.2 * m_fx->press(), 0.8 * m_fx->press(), -1.2 * m_fx->press(), -0.8 * m_fx->press());

    UiFx::drawSoftShadow(p, thumb, thumb.height() / 2.0, 3, t.isDark ? 0.9 : 0.55, 1.0, t.shadowTint());
    QPainterPath thumbPath;
    thumbPath.addRoundedRect(thumb, thumb.height() / 2.0, thumb.height() / 2.0);
    p.setBrush(t.segmentThumb());
    p.drawPath(thumbPath);

    if (m_pressIdx >= 0) {
        QPainterPath clip;
        const QRectF pr = rects.at(m_pressIdx);
        clip.addRoundedRect(pr, pr.height() / 2.0, pr.height() / 2.0);
        m_fx->paintRipples(p, clip, t.accent, 0.16);
    }

    // Labels: color blends toward accent as the thumb approaches
    for (int i = 0; i < rects.size(); ++i) {
        const qreal near = UiFx::clamp01(1.0 - qAbs(i - m_thumbPos));
        QColor col = UiFx::mix(i == m_hoverIdx ? t.textPrimary() : t.textMuted(), t.accent, near);
        p.setPen(col);
        p.setFont(labelFont(near > 0.5));
        p.drawText(rects.at(i), Qt::AlignCenter, m_labels.at(i));
    }
}

bool SegmentedControl::event(QEvent *ev)
{
    switch (ev->type()) {
    case QEvent::UngrabMouse:
    case QEvent::TouchCancel:
    case QEvent::Hide:
        if (m_pressIdx != -1 || m_hoverIdx != -1 || m_dragCancelled) {
            m_pressIdx = -1;
            m_hoverIdx = -1;
            m_dragCancelled = false;
            update();
        }
        break;
    default:
        break;
    }
    return QWidget::event(ev);
}

void SegmentedControl::mouseMoveEvent(QMouseEvent *event)
{
    if (m_pressIdx >= 0 && !m_dragCancelled
        && (event->globalPosition() - m_pressGlobalPos).manhattanLength() > QApplication::startDragDistance()) {
        m_dragCancelled = true;
        m_pressIdx = -1;
        update();
    }
#ifdef Q_OS_ANDROID
    QWidget::mouseMoveEvent(event);
    return;
#else
    if (event->source() != Qt::MouseEventNotSynthesized) {
        QWidget::mouseMoveEvent(event);
        return;
    }
    const int idx = indexAt(event->position());
    if (idx != m_hoverIdx) {
        m_hoverIdx = idx;
        update();
    }
    QWidget::mouseMoveEvent(event);
#endif
}

void SegmentedControl::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        if (UiFx::consumeBrakingPress(this)) {
            m_pressIdx = -1;
            m_dragCancelled = true;
            event->accept();
            return;
        }
        m_dragCancelled = false;
        m_pressGlobalPos = event->globalPosition();
        m_pressIdx = indexAt(event->position());
        update();
        return;
    }
    QWidget::mousePressEvent(event);
}

void SegmentedControl::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const int idx = indexAt(event->position());
        if (!m_dragCancelled && m_pressIdx >= 0 && idx >= 0 && idx == m_pressIdx
            && rect().contains(event->position().toPoint())) {
            setCurrentIndex(idx, true);
        }
        m_pressIdx = -1;
        m_dragCancelled = false;
#ifdef Q_OS_ANDROID
        m_hoverIdx = -1;
#else
        if (event->source() != Qt::MouseEventNotSynthesized)
            m_hoverIdx = -1;
#endif
        update();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void SegmentedControl::leaveEvent(QEvent *event)
{
    m_hoverIdx = -1;
    m_pressIdx = -1;
    m_dragCancelled = false;
    update();
    QWidget::leaveEvent(event);
}

// ============================================================================
// EmptyStateWidget
// ============================================================================
EmptyStateWidget::EmptyStateWidget(const QString &title, const QString &subtitle, bool searchMode, QWidget *parent)
    : QWidget(parent)
    , m_title(title)
    , m_subtitle(subtitle)
    , m_searchMode(searchMode)
{
    setFixedHeight(320);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAttribute(Qt::WA_TransparentForMouseEvents);

    auto *appear = new QVariantAnimation(this);
    appear->setDuration(520);
    appear->setStartValue(0.0);
    appear->setEndValue(1.0);
    appear->setEasingCurve(QEasingCurve::OutCubic);
    connect(appear, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_appear = v.toReal();
        update();
    });
    appear->start(QAbstractAnimation::DeleteWhenStopped);

#ifndef Q_OS_ANDROID
    auto *bob = new QVariantAnimation(this);
    bob->setDuration(3600);
    bob->setStartValue(0.0);
    bob->setEndValue(1.0);
    bob->setLoopCount(-1);
    connect(bob, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_float = qSin(v.toReal() * 2.0 * M_PI);
        update();
    });
    bob->start();
#endif
}

void EmptyStateWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    const ThemeTokens &t = ThemeTokens::instance();

    p.setOpacity(m_appear);
    p.translate(0, (1.0 - m_appear) * 16.0);

    const QPointF c(width() / 2.0, 108.0 + m_float * 4.0);

    // Back card (tilted)
    auto drawCard = [&](const QPointF &center, qreal angle, bool front) {
        p.save();
        p.translate(center);
        p.rotate(angle);
        const QRectF r(-46, -56, 92, 112);
        UiFx::drawSoftShadow(p, r, 14, 5, t.shadowStrength() * (front ? 1.0 : 0.6), 3.0, t.shadowTint());
        p.setPen(QPen(t.borderNormal(), 1.0));
        p.setBrush(front ? t.bgSurface() : t.bgSubtle());
        p.drawRoundedRect(r, 14, 14);
        if (front) {
            p.setPen(Qt::NoPen);
            p.setBrush(t.accent);
            p.drawRoundedRect(QRectF(-32, -40, 36, 7), 3.5, 3.5);
            p.setBrush(t.bgSubtle());
            for (int i = 0; i < 4; ++i)
                p.drawRoundedRect(QRectF(-32, -22 + i * 14, i == 3 ? 38 : 64, 6), 3, 3);
        }
        p.restore();
    };
    drawCard(c + QPointF(-22, 6), -9.0, false);
    drawCard(c + QPointF(10, -2), 5.0 + m_float * 1.2, true);

    // Accent badge
    const QPointF badge = c + QPointF(48, 44);
    p.setPen(Qt::NoPen);
    p.setBrush(UiFx::withAlphaF(t.accent, 0.20));
    p.drawEllipse(badge, 22, 22);
    p.setBrush(t.accent);
    p.drawEllipse(badge, 16, 16);
    VectorIcons::draw(p, m_searchMode ? VectorIcons::Search : VectorIcons::Plus,
                      QRectF(badge.x() - 8, badge.y() - 8, 16, 16), t.onAccent(), t.accent);

    // Texts
    const qreal textW = qMin<qreal>(width() - 40.0, 440.0);
    const QRectF titleR(width() / 2.0 - textW / 2.0, 212, textW, 28);
    p.setPen(t.textPrimary());
    p.setFont(uiFont(12.5, QFont::Bold));
    p.drawText(titleR, Qt::AlignCenter, m_title);

    p.setPen(t.textMuted());
    p.setFont(uiFont(10.0));
    p.drawText(QRectF(titleR.left(), titleR.bottom() + 8, textW, 60),
               Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, m_subtitle);
}

// ============================================================================
// ToastOverlay
// ============================================================================
void ToastOverlay::showMessage(QWidget *hostWindow, const QString &message, bool isError)
{
    if (!hostWindow || message.isEmpty())
        return;

    const auto existing = hostWindow->findChildren<ToastOverlay *>(QString(), Qt::FindDirectChildrenOnly);
    for (ToastOverlay *t : existing)
        t->dismiss(120);

    auto *toast = new ToastOverlay(hostWindow, message, isError);
    toast->show();
    toast->raise();
}

ToastOverlay::ToastOverlay(QWidget *hostWindow, const QString &message, bool isError)
    : QWidget(hostWindow)
    , m_message(message)
    , m_isError(isError)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hostWindow->installEventFilter(this);

    const QFontMetrics fm(uiFont(9, QFont::Medium));
    const int textW = fm.horizontalAdvance(m_message);
    const int maxAvail = qMin(560, qMax(240, hostWindow->width() - 24));
    setFixedSize(qBound(qMin(200, maxAvail), textW + 72, maxAvail), 58);
    reposition();

    m_anim = new QVariantAnimation(this);
    connect(m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_progress = v.toReal();
        update();
    });
    m_anim->setDuration(320);
    m_anim->setStartValue(0.0);
    m_anim->setEndValue(1.0);
    m_anim->setEasingCurve(QEasingCurve::OutBack);
    m_anim->start();

    QTimer::singleShot(2600, this, [this]() { dismiss(); });
}

void ToastOverlay::dismiss(int durationMs)
{
    if (m_dismissing)
        return;
    m_dismissing = true;
    m_anim->stop();
    disconnect(m_anim, &QVariantAnimation::finished, nullptr, nullptr);
    m_anim->setDuration(durationMs);
    m_anim->setStartValue(m_progress);
    m_anim->setEndValue(0.0);
    m_anim->setEasingCurve(QEasingCurve::InCubic);
    connect(m_anim, &QVariantAnimation::finished, this, &QWidget::close);
    m_anim->start();
}

bool ToastOverlay::eventFilter(QObject *obj, QEvent *ev)
{
    if (obj == parentWidget() && ev->type() == QEvent::Resize)
        reposition();
    return QWidget::eventFilter(obj, ev);
}

void ToastOverlay::reposition()
{
    if (!parentWidget())
        return;
    const QMargins safe = UiFx::safeAreaMargins(parentWidget());
    const int bottomReserve = qMax(safe.bottom(), UiFx::imeBottomInset(parentWidget()));
    const int x = safe.left() + (parentWidget()->width() - safe.left() - safe.right() - width()) / 2;
    const int y = qMax(16 + safe.top(), parentWidget()->height() - bottomReserve - height() - 22);
    move(x, y);
}

void ToastOverlay::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    const qreal prog = qMax<qreal>(0.0, m_progress);
    if (prog <= 0.01)
        return;

    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    const ThemeTokens &t = ThemeTokens::instance();

    p.setOpacity(UiFx::clamp01(prog));
    p.translate(0, (1.0 - prog) * 16.0);

    const QRectF pill = QRectF(rect()).adjusted(8, 6, -8, -10);
    const qreal rad = pill.height() / 2.0;
    UiFx::drawSoftShadow(p, pill, rad, 5, t.isDark ? 1.4 : 1.1, 3.0, QColor(0, 0, 0));

    const QColor bg = t.isDark ? t.bgElevated() : QColor(QStringLiteral("#111827"));
    p.setBrush(bg);
    p.setPen(t.isDark ? QPen(t.borderStrong(), 1.0) : Qt::NoPen);
    p.drawRoundedRect(pill, rad, rad);

    // Status icon chip
    const QColor statusCol = m_isError ? t.dangerColor() : t.successColor();
    const QPointF ic(pill.left() + 21, pill.center().y());
    p.setPen(Qt::NoPen);
    p.setBrush(UiFx::withAlphaF(statusCol, 0.22));
    p.drawEllipse(ic, 12, 12);
    p.setBrush(statusCol);
    const qreal pop = UiFx::easeOutBack(UiFx::clamp01(prog));
    p.drawEllipse(ic, 8.5 * pop, 8.5 * pop);
    VectorIcons::draw(p, m_isError ? VectorIcons::Alert : VectorIcons::Check,
                      QRectF(ic.x() - 8, ic.y() - 8, 16, 16), Qt::white, statusCol);

    p.setPen(QColor(QStringLiteral("#F1F5F9")));
    const QFont f = uiFont(9, QFont::Medium);
    p.setFont(f);
    const QRectF textRect = pill.adjusted(42, 0, -16, 0);
    const QString elided = QFontMetrics(f).elidedText(m_message, Qt::ElideMiddle, qMax(40, qRound(textRect.width())));
    p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, elided);
}
