#ifndef UIFX_H
#define UIFX_H

// ============================================================================
// UiFx — shared motion & tactile-feedback toolkit
//   * InteractionState : hover / press progress + Material-style ripples for
//                        custom-painted widgets
//   * RippleOverlay    : drop-in ripple + press-dim layer for any stylesheet
//                        QPushButton (attachRipple / attachRippleToAll)
//   * CrossfadeOverlay : snapshot crossfade used for theme switching
//   * Paint helpers    : soft layered shadows, color mixing, easing
// ============================================================================

#include <QColor>
#include <QElapsedTimer>
#include <QFont>
#include <QList>
#include <QMargins>
#include <QObject>
#include <QPainterPath>
#include <QPixmap>
#include <QPointF>
#include <QPointer>
#include <QRectF>
#include <QWidget>

class QAbstractButton;
class QAbstractScrollArea;
class QPainter;
class QScrollArea;
class QTimer;
class QVariantAnimation;

namespace UiFx {

// --- Motion tokens (ms) -----------------------------------------------------
constexpr int kDurFast = 120;
constexpr int kDurBase = 180;
constexpr int kDurSlow = 260;
constexpr int kDurRipple = 560;

// --- Color helpers ------------------------------------------------------------
QColor mix(const QColor &a, const QColor &b, qreal t);
QColor withAlpha(const QColor &c, int alpha);
QColor withAlphaF(const QColor &c, qreal alphaF);

// --- Easing helpers (input t in [0,1]) ----------------------------------------
qreal easeOutCubic(qreal t);
qreal easeInOutCubic(qreal t);
qreal easeOutBack(qreal t, qreal overshoot = 1.70158);
qreal clamp01(qreal t);

// --- Paint helpers ------------------------------------------------------------
// Layered, diffused drop shadow behind a rounded rect.
void drawSoftShadow(QPainter &p, const QRectF &r, qreal radius, int layers,
                    qreal strength, qreal yOffset, const QColor &tint = QColor(15, 23, 42));

// --- Platform typography, safe-area & touch scrolling ------------------------
QFont uiFont(qreal pt, QFont::Weight weight = QFont::Normal);
QFont monoFont(qreal pt, QFont::Weight weight = QFont::Normal);
int ptToPx(qreal pt);
QMargins safeAreaMargins(const QWidget *w);
QMargins headerSafeAreaMargins(const QWidget *w);
int imeBottomInset(const QWidget *w);
void syncAndroidSystemBars(bool isDark, const QColor &canvasColor);
void enableKineticScroll(QAbstractScrollArea *area,
                         bool allowHorizontalOvershoot = false,
                         bool allowVerticalOvershoot = true,
                         bool touchOnly = false);
void attachTransparentScrollWidget(QScrollArea *area,
                                   QWidget *host,
                                   bool allowHorizontalOvershoot = false,
                                   bool allowVerticalOvershoot = true);
bool consumeBrakingPress(const QWidget *child);

// --- Ripple attachment for stylesheet buttons ----------------------------------
// color invalid => auto (accent). radius < 0 => auto (min(h/2, 12)).
void attachRipple(QAbstractButton *btn, const QColor &color = QColor(), qreal radius = -1);
// Walk every QPushButton below root (skipping custom-painted ones) and attach ripples.
void attachRippleToAll(QWidget *root);
// Per-button overrides honoured by attachRipple / attachRippleToAll.
void setRippleColor(QWidget *btn, const QColor &color);
void setRippleRadius(QWidget *btn, qreal radius);

} // namespace UiFx

// ============================================================================
// InteractionState: tracks hover / press with smooth progress values and
// time-based ripples. Repaints `repaintTarget` (defaults to the watched widget).
// ============================================================================
class InteractionState : public QObject
{
    Q_OBJECT

public:
    explicit InteractionState(QWidget *watched, QWidget *repaintTarget = nullptr);

    qreal hover() const { return m_hover; }
    qreal press() const { return m_press; }
    bool isPressed() const { return m_pressed; }
    bool hasActiveRipples() const { return !m_ripples.isEmpty(); }

    void setRippleEnabled(bool on) { m_rippleEnabled = on; }
    void triggerRipple(const QPointF &pos);
    void paintRipples(QPainter &p, const QPainterPath &clip, const QColor &color, qreal maxAlpha = 0.20) const;

    // Force hover state (e.g. when the widget is re-created under the cursor).
    void setHovered(bool hovered);

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override;

private:
    void cancelPress();
    void animateTo(QVariantAnimation *anim, qreal from, qreal to, int ms);
    void ensureTick();
    void requestRepaint();

    struct Ripple {
        QPointF center;
        QElapsedTimer clock;
        bool released = false;
        qint64 releasedAt = 0;
    };

    QPointer<QWidget> m_watched;
    QPointer<QWidget> m_repaintTarget;
    QVariantAnimation *m_hoverAnim = nullptr;
    QVariantAnimation *m_pressAnim = nullptr;
    QTimer *m_tick = nullptr;
    qreal m_hover = 0.0;
    qreal m_press = 0.0;
    bool m_pressed = false;
    QPointF m_pressGlobalPos;
    bool m_touchSource = false;
    bool m_rippleEnabled = true;
    QList<Ripple> m_ripples;
};

// ============================================================================
// RippleOverlay: transparent child layer painting press-dim + ripples above a
// stylesheet button. Mouse-transparent; follows the host's geometry.
// ============================================================================
class RippleOverlay : public QWidget
{
    Q_OBJECT

public:
    RippleOverlay(QAbstractButton *host, const QColor &color, qreal radius);

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override;
    void paintEvent(QPaintEvent *event) override;

private:
    QColor effectiveColor() const;
    qreal effectiveRadius() const;

    QPointer<QAbstractButton> m_host;
    InteractionState *m_state = nullptr;
    QColor m_color;
    qreal m_radius = -1;
};

// ============================================================================
// CrossfadeOverlay: grabs a snapshot of `host`, sits on top and fades out.
// Call start() BEFORE mutating the UI (e.g. switching theme).
// ============================================================================
class CrossfadeOverlay : public QWidget
{
    Q_OBJECT

public:
    static void start(QWidget *host, int durationMs = 340);

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override;
    void paintEvent(QPaintEvent *event) override;

private:
    CrossfadeOverlay(QWidget *host, const QPixmap &snapshot, int durationMs);

    QPixmap m_snapshot;
    qreal m_opacity = 1.0;
};

#endif // UIFX_H
