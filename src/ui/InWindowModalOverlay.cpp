#include "InWindowModalOverlay.h"

#include "ThemeTokens.h"
#include "UiFx.h"

#include <QAbstractAnimation>
#include <QApplication>
#include <QCloseEvent>
#include <QEasingCurve>
#include <QEvent>
#include <QGraphicsOpacityEffect>
#include <QGuiApplication>
#include <QInputMethod>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QScrollArea>
#include <QTimer>
#include <QVariantAnimation>

namespace {
#ifdef Q_OS_ANDROID
constexpr qreal kSlideDistance = 14.0;
constexpr int kEnterMs = 165;
constexpr int kExitMs = 110;
#else
constexpr qreal kSlideDistance = 22.0;
constexpr int kEnterMs = 280;
constexpr int kExitMs = 170;
#endif
} // namespace

InWindowModalOverlay::InWindowModalOverlay(QWidget *parentWindow)
    : QWidget(parentWindow)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setFocusPolicy(Qt::StrongFocus);
    if (parentWindow) {
        setGeometry(parentWindow->rect());
        parentWindow->installEventFilter(this);
    }

    m_anim = new QVariantAnimation(this);
    m_anim->setDuration(kEnterMs);
    m_anim->setStartValue(0.0);
    m_anim->setEndValue(1.0);
    m_anim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_progress = v.toReal();
        applyProgress();
    });
    connect(m_anim, &QVariantAnimation::finished, this, [this]() {
        if (m_closing) {
            m_closeAccepted = true;
            close();
        } else {
            dropCardEffect();
        }
    });
    m_anim->start();

    if (QInputMethod *im = QGuiApplication::inputMethod()) {
        auto scheduleImeSync = [this]() {
            syncCardBounds();
            QPointer<InWindowModalOverlay> self(this);
            QTimer::singleShot(80, this, [self]() { if (self) self->syncCardBounds(); });
            QTimer::singleShot(200, this, [self]() { if (self) self->syncCardBounds(); });
        };
        connect(im, &QInputMethod::visibleChanged, this, scheduleImeSync);
        connect(im, &QInputMethod::keyboardRectangleChanged, this, scheduleImeSync);
    }

    show();
    raise();
    setFocus();
}

void InWindowModalOverlay::setCenterCard(QWidget *card, int w, int h)
{
    m_cardWidget = card;
    m_targetW = w;
    m_targetH = h;
    const ThemeTokens &t = ThemeTokens::instance();
    QPalette cardPal = card->palette();
    cardPal.setColor(QPalette::Window, Qt::transparent);
    cardPal.setColor(QPalette::WindowText, t.textPrimary());
    cardPal.setColor(QPalette::Base, t.bgCanvas());
    cardPal.setColor(QPalette::Text, t.textPrimary());
    cardPal.setColor(QPalette::PlaceholderText, t.textMuted());
    card->setPalette(cardPal);
    card->setAutoFillBackground(false);
    card->setParent(this);
    card->show();
    if (m_anim->state() == QAbstractAnimation::Running)
        ensureCardEffect();
    syncCardBounds();
    UiFx::attachRippleToAll(card);
}

void InWindowModalOverlay::setNarrowLayoutMode(NarrowLayoutMode mode)
{
    if (m_narrowMode == mode)
        return;
    m_narrowMode = mode;
    syncCardBounds();
    update();
}

void InWindowModalOverlay::setCardTargetSize(int w, int h)
{
    m_targetW = w;
    m_targetH = h;
    syncCardBounds();
}

void InWindowModalOverlay::ensureCardEffect()
{
#ifdef Q_OS_ANDROID
    // Software QGraphicsOpacityEffect allocates and blends a full-modal offscreen pixmap every frame.
    // On Android CPU rasterizer, animate the backdrop scrim + smooth sheet slide instead.
    return;
#else
    if (!m_cardWidget || m_cardFx)
        return;
    auto *fx = new QGraphicsOpacityEffect(m_cardWidget);
    fx->setOpacity(m_progress);
    m_cardWidget->setGraphicsEffect(fx);
    m_cardFx = fx;
#endif
}

void InWindowModalOverlay::dropCardEffect()
{
    if (m_cardWidget && m_cardFx)
        m_cardWidget->setGraphicsEffect(nullptr); // deletes the effect
    m_cardFx = nullptr;
}

void InWindowModalOverlay::applyProgress()
{
    if (m_cardFx)
        m_cardFx->setOpacity(UiFx::clamp01(m_progress));
    syncCardBounds();
    update();
}

void InWindowModalOverlay::syncCardBounds()
{
    if (!m_cardWidget)
        return;
    const QMargins safe = UiFx::safeAreaMargins(this);
    const int imeBottom = UiFx::imeBottomInset(this);
    const int bottomReserve = qMax(safe.bottom(), imeBottom);
    const int availW = qMax(260, width() - safe.left() - safe.right());
    const int availH = qMax(180, height() - safe.top() - bottomReserve);
    const bool narrow = (availW < 600);
    const qreal slide = (1.0 - UiFx::clamp01(m_progress)) * (m_closing ? kSlideDistance * 0.5 : kSlideDistance);
    int w = 0;
    int h = 0;
    int x = 0;
    int y = 0;
    if (narrow && m_narrowMode == NarrowLayoutMode::FullScreen) {
        w = availW;
        h = availH;
        x = safe.left();
        y = safe.top() + qRound(slide);
    } else if (narrow && m_narrowMode == NarrowLayoutMode::TallSheet) {
        const int padH = 12;
        const int padV = (imeBottom > 0) ? 12 : 20;
        w = qMax(260, availW - padH);
        h = qMax(160, availH - padV);
        x = safe.left() + (availW - w) / 2;
        y = safe.top() + (availH - h) / 2 + qRound(slide);
    } else {
        const int padH = narrow ? 24 : 40;
        const int padV = (imeBottom > 0) ? 16 : (narrow ? 48 : 40);
        w = qMin(m_targetW, qMax(260, availW - padH));
        h = qMin(m_targetH, qMax(160, availH - padV));
        x = safe.left() + (availW - w) / 2;
        y = safe.top() + (availH - h) / 2 + qRound(slide);
    }
    if (m_cardWidget->size() != QSize(w, h))
        m_cardWidget->setFixedSize(w, h);
    m_cardWidget->move(x, y);

    if (imeBottom > 0) {
        if (QWidget *fw = QApplication::focusWidget()) {
            if (m_cardWidget->isAncestorOf(fw)) {
                for (QWidget *p = fw->parentWidget(); p && p != m_cardWidget; p = p->parentWidget()) {
                    if (auto *sa = qobject_cast<QScrollArea *>(p)) {
                        QPointer<QScrollArea> safeSa(sa);
                        QPointer<QWidget> safeFw(fw);
                        QTimer::singleShot(0, this, [safeSa, safeFw]() {
                            if (safeSa && safeFw)
                                safeSa->ensureWidgetVisible(safeFw, 16, 20);
                        });
                        break;
                    }
                }
            }
        }
    }
}

void InWindowModalOverlay::closeEvent(QCloseEvent *event)
{
    if (m_closeAccepted || !isVisible() || !m_cardWidget) {
        QWidget::closeEvent(event);
        return;
    }
    event->ignore();
    if (m_closing)
        return;

    m_closing = true;
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    ensureCardEffect();
    m_anim->stop();
    m_anim->setDuration(kExitMs);
    m_anim->setStartValue(m_progress);
    m_anim->setEndValue(0.0);
    m_anim->setEasingCurve(QEasingCurve::InCubic);
    m_anim->start();
}

bool InWindowModalOverlay::eventFilter(QObject *obj, QEvent *ev)
{
    if (obj == parentWidget() && ev->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    return QWidget::eventFilter(obj, ev);
}

void InWindowModalOverlay::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    syncCardBounds();
}

void InWindowModalOverlay::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const ThemeTokens &t = ThemeTokens::instance();
    const qreal prog = UiFx::clamp01(m_progress);

    p.fillRect(rect(), UiFx::withAlpha(t.scrim(), qRound(t.scrimAlpha() * prog)));

    if (m_cardWidget) {
        const QMargins safe = UiFx::safeAreaMargins(this);
        const int availW = qMax(260, width() - safe.left() - safe.right());
        const bool isFullScreenNarrow = (m_narrowMode == NarrowLayoutMode::FullScreen && availW < 600);
        if (isFullScreenNarrow) {
            const qreal slide = (1.0 - prog) * (m_closing ? kSlideDistance * 0.5 : kSlideDistance);
#ifndef Q_OS_ANDROID
            p.setOpacity(prog);
#else
            p.setOpacity(1.0);
#endif
            p.setPen(Qt::NoPen);
            p.setBrush(t.bgSurface());
            p.drawRect(QRectF(0.0, slide, qreal(width()), qMax<qreal>(0.0, qreal(height()) - slide)));
            return;
        }

        const QRectF cr = m_cardWidget->geometry();
#ifdef Q_OS_ANDROID
        UiFx::drawSoftShadow(p, cr, 18, 8, (t.isDark ? 1.6 : 1.1) * prog, 8.0, QColor(0, 0, 0));
        p.setOpacity(1.0);
#else
        p.setOpacity(prog);
        UiFx::drawSoftShadow(p, cr, 18, 8, t.isDark ? 1.6 : 1.1, 8.0, QColor(0, 0, 0));
#endif
        p.setBrush(t.bgSurface());
        p.setPen(QPen(t.isDark ? t.borderStrong() : t.borderNormal(), 1.0));
        p.drawRoundedRect(cr.adjusted(0.5, 0.5, -0.5, -0.5), 18, 18);
    }
}

void InWindowModalOverlay::mousePressEvent(QMouseEvent *event)
{
    if (m_closing)
        return;
    if (m_dismissOnOutsideClick && m_cardWidget && !m_cardWidget->geometry().contains(event->pos())) {
        close();
        return;
    }
    QWidget::mousePressEvent(event);
}

void InWindowModalOverlay::keyPressEvent(QKeyEvent *event)
{
    if (m_closing)
        return;
    if (event->key() == Qt::Key_Escape || event->key() == Qt::Key_Back) {
        event->accept();
        close();
        return;
    }
    QWidget::keyPressEvent(event);
}
