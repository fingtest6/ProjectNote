#ifndef NOTECARDWIDGET_H
#define NOTECARDWIDGET_H

#include "NoteTypes.h"

#include <QElapsedTimer>
#include <QList>
#include <QPixmap>
#include <QRectF>
#include <QStringList>
#include <QWidget>

class QTimer;

class NoteCardWidget : public QWidget
{
    Q_OBJECT

public:
    enum Action {
        ActionPin = 0,
        ActionHistory = 1,
        ActionShare = 2,
        ActionClone = 3,
        ActionEdit = 4,
        ActionDelete = 5
    };

    explicit NoteCardWidget(const NoteCardData &data, QWidget *parent = nullptr);

    QString noteId() const { return m_data.id; }
    void setCardData(const NoteCardData &data);
    void setCompactMobile(bool mobileSingleCol);
    int currentImageIndex() const { return m_imageIndex; }
    void setCurrentImageIndex(int idx);
    static QPixmap loadSmartThumbnail(const QString &imgPath, const QSize &targetSize, qreal dpr = 1.0);

    // Motion
    void playEntrance(int delayMs);
    void playExit();
    void playTodoPop(int sourceLineIdx);
    bool isExiting() const { return m_exiting; }

signals:
    void cardClicked(const QString &noteId);
    void cardActionTriggered(const QString &noteId, int actionIdx);
    void todoToggled(const QString &noteId, int sourceLineIdx);
    void imagePreviewRequested(const QString &absImagePath);
    void linkPillClicked(const QString &noteId);
    void exitFinished(const QString &noteId);

protected:
    bool event(QEvent *ev) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    struct TodoHit {
        QRectF boxRect;
        QRectF rowRect;
        int sourceLineIdx = -1;
    };

    enum HoverKind {
        HoverNone = 0,
        HoverFooterBtn,
        HoverTodo,
        HoverPrevImg,
        HoverNextImg,
        HoverImgTag,
        HoverLinkPill
    };

    void updateCardHeight();
    QPixmap fetchBannerThumbnail(const QString &imgPath, const QSize &targetSize) const;
    QRectF cardBodyRect() const;
    QRectF actionButtonRect(int index, const QRectF &cardRect) const;
    QRectF imageBannerRect(const QRectF &cardRect) const;
    QRectF prevArrowRect(const QRectF &imgRect) const;
    QRectF nextArrowRect(const QRectF &imgRect) const;
    QRectF imageTagRect(const QRectF &imgRect) const;
    QRectF linkPillRect(const QRectF &cardRect) const;
    int maxPreviewRows() const;
    qreal previewRowStep() const;
    QList<TodoHit> computeTodoHits(const QRectF &cardRect) const;
    void hitTest(const QPointF &pos, HoverKind &outKind, int &outIdx, QString &outTip) const;
    static QString tooltipForAction(int index, bool isPinned);

    void ensureTicking();
    void onTick();
    qreal appearProgress() const;
    void invalidateCardCache();
    bool hasAnyButtonHover() const;
    void ensureTextLayoutCache(int titleW, int contentW, qreal dpr) const;
    void paintRippleOverlay(QPainter &p) const;
    void paintCardBody(QPainter &p, qreal hover, bool drawInlineRipple) const;

    NoteCardData m_data;
    quint64 m_instanceId = 0;
    quint64 m_paintEpoch = 1;
    mutable quint64 m_cachedLayoutEpoch = 0;
    mutable int m_cachedTitleW = -1;
    mutable int m_cachedContentW = -1;
    mutable int m_cachedDprPct = -1;
    mutable QString m_cachedElidedTitle;
    mutable QStringList m_cachedElidedRows;
    bool m_compactMobile = false;
    int m_imageIndex = 0;
    bool m_isHovered = false;
    HoverKind m_hoverKind = HoverNone;
    int m_hoverIndex = -1;

    // Press tracking (click fires on release over same target)
    bool m_pressed = false;
    bool m_dragCancelled = false;
    QPointF m_pressGlobalPos;
    HoverKind m_pressKind = HoverNone;
    int m_pressIndex = -1;

    // Animated values
    QTimer *m_tick = nullptr;
    qreal m_hoverProg = 0.0;
    qreal m_pressProg = 0.0;
    qreal m_btnHover[6] = {0, 0, 0, 0, 0, 0};
    qreal m_todoHoverProg = 0.0;

    // Entrance / exit
    bool m_entering = false;
    int m_enterDelay = 0;
    QElapsedTimer m_enterClock;
    bool m_exiting = false;
    bool m_exitSignalled = false;
    QElapsedTimer m_exitClock;

    // Ripple
    bool m_rippleActive = false;
    QPointF m_rippleCenter;
    QRectF m_rippleClip;
    qreal m_rippleClipRadius = 16.0;
    bool m_rippleReleased = false;
    qint64 m_rippleReleasedAt = 0;
    QElapsedTimer m_rippleClock;

    // Todo checkbox pop
    int m_todoPopLine = -1;
    QElapsedTimer m_todoPopClock;

    // Image carousel slide
    int m_imgSlideDir = 0;
    QElapsedTimer m_imgSlideClock;
};

#endif // NOTECARDWIDGET_H
