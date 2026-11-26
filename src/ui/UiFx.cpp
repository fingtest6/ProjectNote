#include "UiFx.h"

#include "ThemeTokens.h"

#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QChildEvent>
#include <QElapsedTimer>
#include <QEvent>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QInputMethod>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QScroller>
#include <QScrollerProperties>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTimer>
#include <QVariantAnimation>
#include <QWindow>
#include <QtMath>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#endif

namespace UiFx {

QColor mix(const QColor &a, const QColor &b, qreal t)
{
    t = clamp01(t);
    return QColor::fromRgbF(
        float(a.redF() + (b.redF() - a.redF()) * t),
        float(a.greenF() + (b.greenF() - a.greenF()) * t),
        float(a.blueF() + (b.blueF() - a.blueF()) * t),
        float(a.alphaF() + (b.alphaF() - a.alphaF()) * t));
}

QColor withAlpha(const QColor &c, int alpha)
{
    QColor out = c;
    out.setAlpha(qBound(0, alpha, 255));
    return out;
}

QColor withAlphaF(const QColor &c, qreal alphaF)
{
    QColor out = c;
    out.setAlphaF(float(clamp01(alphaF)));
    return out;
}

qreal clamp01(qreal t)
{
    return t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
}

qreal easeOutCubic(qreal t)
{
    t = clamp01(t);
    const qreal f = 1.0 - t;
    return 1.0 - f * f * f;
}

qreal easeInOutCubic(qreal t)
{
    t = clamp01(t);
    return t < 0.5 ? 4.0 * t * t * t : 1.0 - qPow(-2.0 * t + 2.0, 3.0) / 2.0;
}

qreal easeOutBack(qreal t, qreal overshoot)
{
    t = clamp01(t);
    const qreal c3 = overshoot + 1.0;
    const qreal f = t - 1.0;
    return 1.0 + c3 * f * f * f + overshoot * f * f;
}

void drawSoftShadow(QPainter &p, const QRectF &r, qreal radius, int layers,
                    qreal strength, qreal yOffset, const QColor &tint)
{
    if (layers <= 0 || strength <= 0.0)
        return;
#ifdef Q_OS_ANDROID
    const int effLayers = qMin(layers, 2);
#else
    const int effLayers = layers;
#endif
    const qreal scaleRatio = qreal(layers) / effLayers;
    p.save();
    p.setPen(Qt::NoPen);
    for (int i = 1; i <= effLayers; ++i) {
        const qreal k = qreal(i) / effLayers;
        const qreal spread = i * 1.6 * scaleRatio;
        int alpha = qRound(strength * 15.0 * scaleRatio * (1.0 - (i - 1.0) / effLayers));
        if (effLayers != layers)
            alpha = qMin(84, alpha);
        if (alpha <= 0)
            continue;
        p.setBrush(withAlpha(tint, alpha));
        p.drawRoundedRect(r.adjusted(-spread, -spread + yOffset * k, spread, spread + yOffset * k),
                          radius + spread, radius + spread);
    }
    p.restore();
}

void setRippleColor(QWidget *btn, const QColor &color)
{
    if (btn)
        btn->setProperty("fxRippleColor", color);
}

void setRippleRadius(QWidget *btn, qreal radius)
{
    if (btn)
        btn->setProperty("fxRippleRadius", radius);
}

void attachRipple(QAbstractButton *btn, const QColor &color, qreal radius)
{
    if (!btn || btn->property("fxRippleAttached").toBool() || btn->property("fxNoRipple").toBool())
        return;
    btn->setProperty("fxRippleAttached", true);
    new RippleOverlay(btn, color, radius);
}

void attachRippleToAll(QWidget *root)
{
    if (!root)
        return;
    const auto buttons = root->findChildren<QPushButton *>();
    for (QPushButton *b : buttons)
        attachRipple(b);
}

int ptToPx(qreal pt)
{
    return qMax(1, qRound(pt * 96.0 / 72.0));
}

QFont uiFont(qreal pt, QFont::Weight weight)
{
    QFont f;
#ifdef Q_OS_WIN
    f.setFamilies({
        QStringLiteral("Microsoft YaHei UI"),
        QStringLiteral("Segoe UI"),
        QStringLiteral("sans-serif")
    });
    f.setStyleHint(QFont::SansSerif);
#else
    f.setFamilies({
        QStringLiteral("MiSans"),
        QStringLiteral("Noto Sans CJK SC"),
        QStringLiteral("Noto Sans SC"),
        QStringLiteral("Source Han Sans SC"),
        QStringLiteral("PingFang SC"),
        QStringLiteral("sans-serif"),
        QStringLiteral("Droid Sans Fallback"),
        QStringLiteral("Roboto")
    });
    f.setStyleHint(QFont::SansSerif);
#endif
#ifdef Q_OS_ANDROID
    // Qt Android QPA uses 72 DPI for point sizes while QSS uses logical px, causing pt widgets to look 25% smaller.
    f.setPixelSize(ptToPx(pt));
#else
    f.setPointSizeF(pt);
#endif
    f.setWeight(weight);
    f.setHintingPreference(QFont::PreferNoHinting);
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}

QFont monoFont(qreal pt, QFont::Weight weight)
{
    QFont f;
#ifdef Q_OS_WIN
    f.setFamilies({
        QStringLiteral("Consolas"),
        QStringLiteral("Cascadia Mono"),
        QStringLiteral("Microsoft YaHei UI"),
        QStringLiteral("monospace")
    });
    f.setStyleHint(QFont::Monospace);
#else
    f.setFamilies({
        QStringLiteral("Roboto Mono"),
        QStringLiteral("Noto Sans Mono"),
        QStringLiteral("Noto Sans Mono CJK SC"),
        QStringLiteral("Droid Sans Mono"),
        QStringLiteral("Courier New"),
        QStringLiteral("monospace")
    });
    f.setStyleHint(QFont::Monospace);
#endif
#ifdef Q_OS_ANDROID
    f.setPixelSize(ptToPx(pt));
#else
    f.setPointSizeF(pt);
#endif
    f.setWeight(weight);
    f.setHintingPreference(QFont::PreferNoHinting);
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}

namespace {

#ifdef Q_OS_ANDROID
struct AndroidInsetsDp {
    QMargins board;
    int headerCutLeft = 0;
    int headerCutRight = 0;
    int imeBottom = 0;
    bool valid = false;
};

AndroidInsetsDp queryAndroidInsetsDp()
{
    AndroidInsetsDp res;
    QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid())
        return res;
    QJniEnvironment env;
    QJniObject arr = QJniObject::callStaticObjectMethod(
        "top/rdu/stzr/projectnote/ProjectNoteActivity",
        "getEffectiveSafeInsetsDp",
        "(Landroid/content/Context;)[I",
        ctx.object());
    if (env.checkAndClearExceptions() || !arr.isValid())
        return res;
    jintArray jArr = static_cast<jintArray>(arr.object());
    const int len = jArr ? env->GetArrayLength(jArr) : 0;
    if (len >= 6) {
        jint buf[7]{};
        const int copyCount = qMin(len, 7);
        env->GetIntArrayRegion(jArr, 0, copyCount, buf);
        if (!env.checkAndClearExceptions()) {
            res.board = QMargins(buf[0], buf[1], buf[2], buf[3]);
            res.headerCutLeft = buf[4];
            res.headerCutRight = buf[5];
            res.imeBottom = (copyCount >= 7) ? qMax(0, int(buf[6])) : 0;
            res.valid = true;
        }
    }
    return res;
}
#endif

} // namespace

QMargins safeAreaMargins(const QWidget *w)
{
#ifdef Q_OS_ANDROID
    const AndroidInsetsDp dp = queryAndroidInsetsDp();
    if (dp.valid)
        return dp.board;
    if (w && w->window() && w->window()->windowHandle())
        return w->window()->windowHandle()->safeAreaMargins();
#else
    Q_UNUSED(w);
#endif
    return QMargins();
}

QMargins headerSafeAreaMargins(const QWidget *w)
{
#ifdef Q_OS_ANDROID
    const AndroidInsetsDp dp = queryAndroidInsetsDp();
    if (dp.valid)
        return QMargins(dp.headerCutLeft, dp.board.top(), dp.headerCutRight, dp.board.bottom());
    return safeAreaMargins(w);
#else
    Q_UNUSED(w);
    return QMargins();
#endif
}

int imeBottomInset(const QWidget *w)
{
#ifdef Q_OS_ANDROID
    int bottom = queryAndroidInsetsDp().imeBottom;
    if (QInputMethod *im = QGuiApplication::inputMethod()) {
        if (im->isVisible()) {
            const QRectF kb = im->keyboardRectangle();
            if (kb.isValid() && kb.height() > 0.0) {
                const qreal dpr = (w && w->devicePixelRatioF() > 0.0) ? w->devicePixelRatioF() : 1.0;
                const int kbH = qRound(kb.height());
                // Qt Android may report keyboardRectangle either in logical or device pixels; clamp sanity.
                const int logicalKb = (w && kbH > w->window()->height()) ? qRound(kb.height() / dpr) : kbH;
                if (w && w->window() && logicalKb < w->window()->height() * 0.75)
                    bottom = qMax(bottom, logicalKb);
            }
        }
    }
    return qMax(0, bottom);
#else
    Q_UNUSED(w);
    return 0;
#endif
}

void syncAndroidSystemBars(bool isDark, const QColor &canvasColor)
{
#ifdef Q_OS_ANDROID
    QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid())
        return;
    QJniEnvironment env;
    QJniObject::callStaticMethod<void>(
        "top/rdu/stzr/projectnote/ProjectNoteActivity",
        "syncSystemBarTheme",
        "(Landroid/content/Context;ZI)V",
        ctx.object(),
        static_cast<jboolean>(isDark ? JNI_TRUE : JNI_FALSE),
        static_cast<jint>(canvasColor.rgba()));
    env.checkAndClearExceptions();
#else
    Q_UNUSED(isDark);
    Q_UNUSED(canvasColor);
#endif
}

namespace {

class KineticScrollGuard;
KineticScrollGuard *findKineticGuard(const QAbstractScrollArea *area);

class KineticScrollGuard : public QObject
{
public:
    explicit KineticScrollGuard(QAbstractScrollArea *area, bool touchOnly = false)
        : QObject(area)
        , m_area(area)
        , m_touchOnly(touchOnly)
    {
        m_clock.start();
        if (QWidget *vp = area->viewport()) {
            vp->installEventFilter(this);
            installRecursive(vp);
        }
        if (QScrollArea *sa = qobject_cast<QScrollArea *>(area)) {
            if (QWidget *w = sa->widget())
                installRecursive(w);
        }
    }

    void setTouchOnly(bool touchOnly) { m_touchOnly = touchOnly; }

    void attachHost(QWidget *host)
    {
        if (host)
            installRecursive(host);
    }

    bool canScrollAnyAxis() const
    {
        if (!m_area)
            return false;
        if (const QScrollBar *vs = m_area->verticalScrollBar(); vs && vs->maximum() > vs->minimum())
            return true;
        if (const QScrollBar *hs = m_area->horizontalScrollBar(); hs && hs->maximum() > hs->minimum())
            return true;
        return false;
    }

    bool consumeBrake()
    {
        if (m_brakeAbsorb)
            return true;
        if (!m_brakePending)
            return false;
        m_brakePending = false;
        return m_brakeClock.isValid() && m_brakeClock.elapsed() <= 160;
    }

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
        switch (ev->type()) {
        case QEvent::ChildAdded:
        case QEvent::ChildPolished: {
            auto *ce = static_cast<QChildEvent *>(ev);
            if (QWidget *cw = qobject_cast<QWidget *>(ce->child()))
                installRecursive(cw);
            return false;
        }
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick: {
            auto *w = qobject_cast<QWidget *>(obj);
            auto *me = static_cast<QMouseEvent *>(ev);
            if (!w || !m_area || !m_area->viewport() || me->button() != Qt::LeftButton)
                break;
            if (shouldYieldToNestedOrAncestor(w))
                break;
            QScroller *sc = QScroller::scroller(m_area->viewport());
            if (!sc)
                break;
            const bool scScrolling = (sc->state() == QScroller::Scrolling);
            if (!shouldHandleMouseDrag(me) && !scScrolling)
                break;

            if (m_brakeAbsorb)
                return true;
            if (m_dragActive) {
                if (m_scrollerFed) {
                    sc->handleInput(QScroller::InputRelease, m_lastGlobal, m_clock.elapsed());
                    m_scrollerFed = false;
                }
                m_dragActive = false;
            }

            m_pressWidget = w;
            m_pressGlobal = me->globalPosition();
            m_lastGlobal = m_pressGlobal;
            m_dragActive = false;
            m_scrollerFed = false;

            if (scScrolling) {
                m_brakeAbsorb = true;
                m_brakePending = true;
                m_brakeClock.restart();
                sc->handleInput(QScroller::InputPress, m_pressGlobal, m_clock.elapsed());
                m_scrollerFed = true;
                return true;
            }
            return false;
        }
        case QEvent::MouseMove: {
            auto *w = qobject_cast<QWidget *>(obj);
            auto *me = static_cast<QMouseEvent *>(ev);
            if (!w || !m_area || !m_area->viewport() || !(me->buttons() & Qt::LeftButton))
                break;
            QScroller *sc = QScroller::scroller(m_area->viewport());
            if (!sc)
                break;

            if (m_brakeAbsorb) {
                m_lastGlobal = me->globalPosition();
                if (m_scrollerFed)
                    sc->handleInput(QScroller::InputMove, m_lastGlobal, m_clock.elapsed());
                return true;
            }
            if (!m_pressWidget || !shouldHandleMouseDrag(me) || shouldYieldToNestedOrAncestor(w))
                break;

            m_lastGlobal = me->globalPosition();
            if (!m_dragActive
                && (m_lastGlobal - m_pressGlobal).manhattanLength() > QApplication::startDragDistance()) {
                m_dragActive = true;
                cancelChildPress(m_pressWidget);
                if (!m_scrollerFed) {
                    sc->handleInput(QScroller::InputPress, m_pressGlobal, m_clock.elapsed());
                    m_scrollerFed = true;
                }
            }
            if (m_dragActive) {
                if (m_scrollerFed)
                    sc->handleInput(QScroller::InputMove, m_lastGlobal, m_clock.elapsed());
                return true;
            }
            break;
        }
        case QEvent::MouseButtonRelease: {
            auto *me = static_cast<QMouseEvent *>(ev);
            if (!m_area || !m_area->viewport() || me->button() != Qt::LeftButton)
                break;
            QScroller *sc = QScroller::scroller(m_area->viewport());
            if (m_brakeAbsorb || m_dragActive) {
                const QPointF relPos = me->globalPosition();
                if (sc && m_scrollerFed) {
                    sc->handleInput(QScroller::InputRelease, relPos, m_clock.elapsed());
                    m_scrollerFed = false;
                }
                if (m_dragActive)
                    cancelChildPress(m_pressWidget);
                m_pressWidget = nullptr;
                m_brakeAbsorb = false;
                m_dragActive = false;
                m_brakePending = false;
                return true;
            }
            if (obj == m_pressWidget)
                m_pressWidget = nullptr;
            break;
        }
        case QEvent::Hide:
        case QEvent::UngrabMouse:
        case QEvent::TouchCancel:
            if (!m_selfCancelling && obj == m_pressWidget) {
                if (m_area && m_area->viewport()) {
                    if (QScroller *sc = QScroller::hasScroller(m_area->viewport())
                                          ? QScroller::scroller(m_area->viewport())
                                          : nullptr) {
                        if (m_scrollerFed) {
                            sc->handleInput(QScroller::InputRelease, m_lastGlobal, m_clock.elapsed());
                            m_scrollerFed = false;
                        }
                    }
                }
                m_pressWidget = nullptr;
                m_brakeAbsorb = false;
                m_dragActive = false;
                m_brakePending = false;
            }
            break;
        default:
            break;
        }
        return QObject::eventFilter(obj, ev);
    }

private:
    bool shouldHandleMouseDrag(const QMouseEvent *me) const
    {
        return !m_touchOnly || me->source() != Qt::MouseEventNotSynthesized;
    }

    bool shouldYieldToNestedOrAncestor(QWidget *w) const
    {
        for (QWidget *p = w; p && p != m_area; p = p->parentWidget()) {
            if (auto *inner = qobject_cast<QAbstractScrollArea *>(p)) {
                if (auto *ig = findKineticGuard(inner); ig && ig->canScrollAnyAxis())
                    return true;
            }
        }
        if (!canScrollAnyAxis() && m_area) {
            for (QWidget *p = m_area->parentWidget(); p; p = p->parentWidget()) {
                if (auto *outer = qobject_cast<QAbstractScrollArea *>(p)) {
                    if (auto *og = findKineticGuard(outer); og && og->canScrollAnyAxis())
                        return true;
                }
            }
        }
        return false;
    }

    void cancelChildPress(QWidget *w)
    {
        if (w) {
            if (auto *btn = qobject_cast<QAbstractButton *>(w)) {
                btn->setDown(false);
                btn->update();
            }
            m_selfCancelling = true;
            QEvent ungrab(QEvent::UngrabMouse);
            QApplication::sendEvent(w, &ungrab);
            m_selfCancelling = false;
        }
        if (auto *te = qobject_cast<QPlainTextEdit *>(m_area)) {
            QTextCursor tc = te->textCursor();
            if (tc.hasSelection()) {
                tc.clearSelection();
                te->setTextCursor(tc);
            }
        }
        if (auto *tb = qobject_cast<QTextBrowser *>(m_area)) {
            QTextCursor tc = tb->textCursor();
            if (tc.hasSelection()) {
                tc.clearSelection();
                tb->setTextCursor(tc);
            }
        }
    }

    void installRecursive(QWidget *w)
    {
        if (!w || w->inherits("RippleOverlay"))
            return;
        w->installEventFilter(this);
        const QObjectList &kids = w->children();
        for (QObject *c : kids) {
            if (QWidget *cw = qobject_cast<QWidget *>(c))
                installRecursive(cw);
        }
    }

    QPointer<QAbstractScrollArea> m_area;
    bool m_touchOnly = false;
    QElapsedTimer m_clock;
    QElapsedTimer m_brakeClock;
    bool m_brakePending = false;
    bool m_brakeAbsorb = false;
    QPointer<QWidget> m_pressWidget;
    QPointF m_pressGlobal;
    QPointF m_lastGlobal;
    bool m_dragActive = false;
    bool m_scrollerFed = false;
    bool m_selfCancelling = false;
};

KineticScrollGuard *findKineticGuard(const QAbstractScrollArea *area)
{
    if (!area)
        return nullptr;
    for (QObject *c : area->children()) {
        if (auto *g = dynamic_cast<KineticScrollGuard *>(c))
            return g;
    }
    return nullptr;
}

} // namespace

void enableKineticScroll(QAbstractScrollArea *area,
                         bool allowHorizontalOvershoot,
                         bool allowVerticalOvershoot,
                         bool touchOnly)
{
    if (!area || !area->viewport())
        return;
    QWidget *vp = area->viewport();
    QPalette pal = area->palette();
    pal.setColor(QPalette::Window, Qt::transparent);
    pal.setColor(QPalette::Base, Qt::transparent);
    area->setPalette(pal);
    area->setAutoFillBackground(false);
    vp->setPalette(pal);
    vp->setAutoFillBackground(false);
    if (vp->objectName().isEmpty())
        vp->setObjectName(QStringLiteral("fxScrollViewport"));
    if (vp->styleSheet().isEmpty()) {
        vp->setStyleSheet(QStringLiteral("QWidget#%1 { background: transparent; border: none; }")
                              .arg(vp->objectName()));
    }
    QScroller *scroller = QScroller::scroller(vp);
    if (!scroller)
        return;
    QScrollerProperties props = scroller->scrollerProperties();
    props.setScrollMetric(QScrollerProperties::DragStartDistance, 0.0022);
    props.setScrollMetric(QScrollerProperties::HorizontalOvershootPolicy,
                          allowHorizontalOvershoot
                              ? QScrollerProperties::OvershootWhenScrollable
                              : QScrollerProperties::OvershootAlwaysOff);
    props.setScrollMetric(QScrollerProperties::VerticalOvershootPolicy,
                          allowVerticalOvershoot
                              ? QScrollerProperties::OvershootWhenScrollable
                              : QScrollerProperties::OvershootAlwaysOff);
    scroller->setScrollerProperties(props);

    KineticScrollGuard *guard = findKineticGuard(area);
    if (!guard)
        guard = new KineticScrollGuard(area, touchOnly);
    else
        guard->setTouchOnly(touchOnly);
}

void attachTransparentScrollWidget(QScrollArea *area,
                                   QWidget *host,
                                   bool allowHorizontalOvershoot,
                                   bool allowVerticalOvershoot)
{
    if (!area)
        return;
    area->setFrameShape(QFrame::NoFrame);
    if (host) {
        area->setWidget(host);
        // QScrollArea::setWidget() forces autoFillBackground(true); undo it after attaching.
        QPalette hostPal = host->palette();
        hostPal.setColor(QPalette::Window, Qt::transparent);
        hostPal.setColor(QPalette::Base, Qt::transparent);
        host->setPalette(hostPal);
        host->setAutoFillBackground(false);
        if (host->objectName().isEmpty())
            host->setObjectName(QStringLiteral("fxScrollHost"));
        if (host->styleSheet().isEmpty()) {
            host->setStyleSheet(QStringLiteral("QWidget#%1 { background: transparent; border: none; }")
                                    .arg(host->objectName()));
        }
    }
    enableKineticScroll(area, allowHorizontalOvershoot, allowVerticalOvershoot);
    if (host) {
        if (auto *guard = findKineticGuard(area))
            guard->attachHost(host);
    }
}

bool consumeBrakingPress(const QWidget *child)
{
    for (const QWidget *p = child; p; p = p->parentWidget()) {
        if (auto *area = qobject_cast<const QAbstractScrollArea *>(p)) {
            if (auto *guard = findKineticGuard(area))
                return guard->consumeBrake();
        }
    }
    return false;
}

} // namespace UiFx

// ============================================================================
// InteractionState
// ============================================================================
InteractionState::InteractionState(QWidget *watched, QWidget *repaintTarget)
    : QObject(watched)
    , m_watched(watched)
    , m_repaintTarget(repaintTarget ? repaintTarget : watched)
{
    m_hoverAnim = new QVariantAnimation(this);
    m_hoverAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_hoverAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_hover = v.toReal();
        requestRepaint();
    });

    m_pressAnim = new QVariantAnimation(this);
    m_pressAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_pressAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_press = v.toReal();
        requestRepaint();
    });

    m_tick = new QTimer(this);
    m_tick->setInterval(16);
    connect(m_tick, &QTimer::timeout, this, [this]() {
        // Prune ripples whose fade-out has completed
        for (int i = m_ripples.size() - 1; i >= 0; --i) {
            const Ripple &r = m_ripples.at(i);
            const qint64 el = r.clock.elapsed();
            const qint64 fadeStart = r.released ? qMax<qint64>(r.releasedAt, 220) : qMax<qint64>(1500, el + 1);
            if (el > fadeStart + 320)
                m_ripples.removeAt(i);
        }
        if (m_ripples.isEmpty())
            m_tick->stop();
        requestRepaint();
    });

    if (watched)
        watched->installEventFilter(this);
}

void InteractionState::requestRepaint()
{
    if (m_repaintTarget)
        m_repaintTarget->update();
}

void InteractionState::animateTo(QVariantAnimation *anim, qreal from, qreal to, int ms)
{
    anim->stop();
    anim->setDuration(ms);
    anim->setStartValue(from);
    anim->setEndValue(to);
    anim->start();
}

void InteractionState::ensureTick()
{
    if (!m_tick->isActive())
        m_tick->start();
}

void InteractionState::setHovered(bool hovered)
{
    const qreal target = hovered ? 1.0 : 0.0;
    if (qFuzzyCompare(m_hover + 1.0, target + 1.0) && m_hoverAnim->state() != QAbstractAnimation::Running)
        return;
    animateTo(m_hoverAnim, m_hover, target, hovered ? UiFx::kDurBase - 40 : UiFx::kDurBase);
}

void InteractionState::triggerRipple(const QPointF &pos)
{
    if (!m_rippleEnabled)
        return;
    Ripple r;
    r.center = pos;
    r.clock.start();
    if (m_ripples.size() >= 4)
        m_ripples.removeFirst();
    m_ripples.append(r);
    ensureTick();
}

void InteractionState::paintRipples(QPainter &p, const QPainterPath &clip, const QColor &color, qreal maxAlpha) const
{
    if (m_ripples.isEmpty())
        return;
    const QRectF bounds = clip.boundingRect();
    p.save();
    p.setClipPath(clip, Qt::IntersectClip);
    p.setPen(Qt::NoPen);
    for (const Ripple &r : m_ripples) {
        const qint64 el = r.clock.elapsed();
        const qreal dx = qMax(qAbs(r.center.x() - bounds.left()), qAbs(bounds.right() - r.center.x()));
        const qreal dy = qMax(qAbs(r.center.y() - bounds.top()), qAbs(bounds.bottom() - r.center.y()));
        const qreal maxR = qSqrt(dx * dx + dy * dy) + 2.0;
        const qreal radius = qMax<qreal>(4.0, maxR * UiFx::easeOutCubic(el / 400.0));

        const qint64 fadeStart = r.released ? qMax<qint64>(r.releasedAt, 220) : qMax<qint64>(1500, el + 1);
        qreal alpha = maxAlpha * qMin<qreal>(1.0, el / 60.0);
        if (el > fadeStart)
            alpha *= 1.0 - UiFx::clamp01((el - fadeStart) / 320.0);
        if (alpha <= 0.002)
            continue;
        p.setBrush(UiFx::withAlphaF(color, alpha));
        p.drawEllipse(r.center, radius, radius);
    }
    p.restore();
}

void InteractionState::cancelPress()
{
    if (m_pressed) {
        m_pressed = false;
        animateTo(m_pressAnim, m_press, 0.0, UiFx::kDurBase + 40);
    }
    bool anyActive = false;
    for (Ripple &r : m_ripples) {
        if (!r.released) {
            r.released = true;
            r.releasedAt = r.clock.elapsed();
            anyActive = true;
        }
    }
    if (anyActive)
        ensureTick();
}

bool InteractionState::eventFilter(QObject *obj, QEvent *ev)
{
    if (obj != m_watched)
        return QObject::eventFilter(obj, ev);

    switch (ev->type()) {
    case QEvent::Enter:
#ifdef Q_OS_ANDROID
        break;
#else
        if (m_watched->isEnabled() && !m_touchSource)
            setHovered(true);
        break;
#endif
    case QEvent::Leave:
        setHovered(false);
        break;
    case QEvent::MouseMove: {
        auto *me = static_cast<QMouseEvent *>(ev);
        if (m_pressed
            && (me->globalPosition() - m_pressGlobalPos).manhattanLength() > QApplication::startDragDistance()) {
            cancelPress();
        }
#ifndef Q_OS_ANDROID
        if (me->source() == Qt::MouseEventNotSynthesized) {
            m_touchSource = false;
            if (!m_pressed && m_watched->isEnabled() && m_hover <= 0.01)
                setHovered(true);
        }
#endif
        break;
    }
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        auto *me = static_cast<QMouseEvent *>(ev);
#ifdef Q_OS_ANDROID
        m_touchSource = true;
        setHovered(false);
#else
        m_touchSource = (me->source() != Qt::MouseEventNotSynthesized);
        if (m_touchSource)
            setHovered(false);
#endif
        if (me->button() == Qt::LeftButton && m_watched->isEnabled()) {
            m_pressed = true;
            m_pressGlobalPos = me->globalPosition();
            animateTo(m_pressAnim, m_press, 1.0, 90);
            triggerRipple(me->position());
        }
        break;
    }
    case QEvent::MouseButtonRelease: {
        auto *me = static_cast<QMouseEvent *>(ev);
        if (me->button() == Qt::LeftButton && m_pressed)
            cancelPress();
        if (m_touchSource)
            setHovered(false);
        break;
    }
    case QEvent::UngrabMouse:
    case QEvent::TouchCancel:
    case QEvent::WindowDeactivate:
        cancelPress();
        setHovered(false);
        break;
    case QEvent::EnabledChange:
        if (!m_watched->isEnabled()) {
            cancelPress();
            setHovered(false);
        }
        break;
    case QEvent::Hide:
        m_pressed = false;
        m_hoverAnim->stop();
        m_pressAnim->stop();
        m_hover = 0.0;
        m_press = 0.0;
        m_ripples.clear();
        m_tick->stop();
        break;
    default:
        break;
    }
    return QObject::eventFilter(obj, ev);
}

// ============================================================================
// RippleOverlay
// ============================================================================
RippleOverlay::RippleOverlay(QAbstractButton *host, const QColor &color, qreal radius)
    : QWidget(host)
    , m_host(host)
    , m_color(color)
    , m_radius(radius)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);
    setGeometry(host->rect());
    m_state = new InteractionState(host, this);
    host->installEventFilter(this);
    show();
    raise();
}

QColor RippleOverlay::effectiveColor() const
{
    if (m_host) {
        const QVariant v = m_host->property("fxRippleColor");
        if (v.isValid()) {
            const QColor c = v.value<QColor>();
            if (c.isValid())
                return c;
        }
    }
    if (m_color.isValid())
        return m_color;
    return ThemeTokens::instance().accent;
}

qreal RippleOverlay::effectiveRadius() const
{
    if (m_host) {
        const QVariant v = m_host->property("fxRippleRadius");
        if (v.isValid() && v.toReal() >= 0)
            return v.toReal();
    }
    if (m_radius >= 0)
        return m_radius;
    return qMin<qreal>(height() / 2.0, 12.0);
}

bool RippleOverlay::eventFilter(QObject *obj, QEvent *ev)
{
    if (obj == m_host) {
        if (ev->type() == QEvent::Resize) {
            setGeometry(m_host->rect());
        } else if (ev->type() == QEvent::ChildAdded || ev->type() == QEvent::Show) {
            raise();
        }
    }
    return QWidget::eventFilter(obj, ev);
}

void RippleOverlay::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    const qreal press = m_state->press();
    if (press <= 0.001 && !m_state->hasActiveRipples())
        return;

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal rad = effectiveRadius();
    QPainterPath clip;
    clip.addRoundedRect(QRectF(rect()), rad, rad);

    const QColor col = effectiveColor();
    if (press > 0.001) {
        p.setPen(Qt::NoPen);
        p.setBrush(UiFx::withAlphaF(col, 0.08 * press));
        p.drawPath(clip);
    }
    m_state->paintRipples(p, clip, col, 0.20);
}

// ============================================================================
// CrossfadeOverlay
// ============================================================================
void CrossfadeOverlay::start(QWidget *host, int durationMs)
{
#ifdef Q_OS_ANDROID
    // Avoid synchronous full-screen 3x DPR grab() + CPU alpha blend stalls on mobile
    Q_UNUSED(host);
    Q_UNUSED(durationMs);
    return;
#else
    if (!host || !host->isVisible() || host->width() <= 0 || host->height() <= 0)
        return;

    const auto existing = host->findChildren<CrossfadeOverlay *>(QString(), Qt::FindDirectChildrenOnly);
    for (CrossfadeOverlay *o : existing) {
        o->hide();
        o->deleteLater();
    }

    const QPixmap snap = host->grab();
    if (snap.isNull())
        return;
    new CrossfadeOverlay(host, snap, durationMs);
#endif
}

CrossfadeOverlay::CrossfadeOverlay(QWidget *host, const QPixmap &snapshot, int durationMs)
    : QWidget(host)
    , m_snapshot(snapshot)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);
    setGeometry(host->rect());
    host->installEventFilter(this);
    show();
    raise();

    auto *anim = new QVariantAnimation(this);
    anim->setDuration(durationMs);
    anim->setStartValue(1.0);
    anim->setEndValue(0.0);
    anim->setEasingCurve(QEasingCurve::InOutCubic);
    connect(anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_opacity = v.toReal();
        update();
    });
    connect(anim, &QVariantAnimation::finished, this, [this]() {
        hide();
        deleteLater();
    });
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

bool CrossfadeOverlay::eventFilter(QObject *obj, QEvent *ev)
{
    if (obj == parentWidget()) {
        if (ev->type() == QEvent::Resize)
            setGeometry(parentWidget()->rect());
        else if (ev->type() == QEvent::ChildAdded)
            QTimer::singleShot(0, this, [this]() { raise(); });
    }
    return QWidget::eventFilter(obj, ev);
}

void CrossfadeOverlay::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    if (m_opacity <= 0.003)
        return;
    QPainter p(this);
    p.setOpacity(m_opacity);
    p.drawPixmap(0, 0, m_snapshot);
}
