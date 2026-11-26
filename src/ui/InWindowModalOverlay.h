#ifndef INWINDOWMODALOVERLAY_H
#define INWINDOWMODALOVERLAY_H

#include <QPointer>
#include <QWidget>

class QGraphicsOpacityEffect;
class QVariantAnimation;

// In-window modal: animated scrim + centered card that slides / fades in,
// and animates out on close() before being deleted.
class InWindowModalOverlay : public QWidget
{
    Q_OBJECT

public:
    enum class NarrowLayoutMode {
        FloatingCard = 0,
        TallSheet = 1,
        FullScreen = 2
    };

    explicit InWindowModalOverlay(QWidget *parentWindow);

    void setDismissOnOutsideClick(bool enabled) { m_dismissOnOutsideClick = enabled; }
    void setNarrowLayoutMode(NarrowLayoutMode mode);
    NarrowLayoutMode narrowLayoutMode() const { return m_narrowMode; }
    void setCenterCard(QWidget *card, int w, int h);
    void setCardTargetSize(int w, int h);
    QWidget *centerCard() const { return m_cardWidget; }
    bool isClosing() const { return m_closing; }

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override;
    void resizeEvent(QResizeEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    void syncCardBounds();
    void applyProgress();
    void ensureCardEffect();
    void dropCardEffect();

    QPointer<QWidget> m_cardWidget;
    QPointer<QGraphicsOpacityEffect> m_cardFx;
    QVariantAnimation *m_anim = nullptr;
    int m_targetW = 480;
    int m_targetH = 360;
    qreal m_progress = 0.0;
    bool m_closing = false;
    bool m_closeAccepted = false;
    bool m_dismissOnOutsideClick = true;
    bool m_shakeGuard = false;
    NarrowLayoutMode m_narrowMode = NarrowLayoutMode::FloatingCard;
};

#endif // INWINDOWMODALOVERLAY_H
