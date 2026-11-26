#ifndef BOARDWIDGETS_H
#define BOARDWIDGETS_H

#include "VectorIcons.h"

#include <QColor>
#include <QPushButton>
#include <QString>
#include <QStringList>
#include <QWidget>

class InteractionState;
class QVariantAnimation;

// ============================================================================
// ProjectPillSelector — header pill showing current project
// ============================================================================
class ProjectPillSelector : public QPushButton
{
    Q_OBJECT

public:
    explicit ProjectPillSelector(QWidget *parent = nullptr);
    void setProjectName(const QString &name);
    QString projectName() const { return m_projectName; }
    void setCompact(bool compact);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString m_projectName;
    bool m_compact = false;
    InteractionState *m_fx = nullptr;
    QVariantAnimation *m_swapAnim = nullptr;
    qreal m_swap = 1.0;
};

// ============================================================================
// TopIconButton — animated hover / press / ripple icon button
// ============================================================================
class TopIconButton : public QPushButton
{
    Q_OBJECT

public:
    TopIconButton(VectorIcons::Type type, bool useAccent, const QString &tip, QWidget *parent = nullptr);

    void setUseAccent(bool accent);
    void setCustomColor(const QColor &col, const QColor &fillCol = QColor());
    void setStatusDot(bool visible, const QColor &dotColor = QColor());
    void setStatusPulse(bool pulsing);
    // Swap the glyph with a rotate + fade transition
    void setIconType(VectorIcons::Type type, bool animated = true);
    // Spin the glyph continuously (e.g. while syncing)
    void setSpinning(bool spinning);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    VectorIcons::Type m_type;
    VectorIcons::Type m_prevType;
    bool m_useAccent = false;
    bool m_hasCustomColor = false;
    QColor m_customColor;
    bool m_hasCustomFill = false;
    QColor m_customFill;
    bool m_showDot = false;
    QColor m_dotColor;

    InteractionState *m_fx = nullptr;
    QVariantAnimation *m_swapAnim = nullptr;
    qreal m_swap = 1.0;
    QVariantAnimation *m_pulseAnim = nullptr;
    qreal m_pulse = 0.0;
    QVariantAnimation *m_spinAnim = nullptr;
    qreal m_spin = 0.0;
};

// ============================================================================
// FloatingAddButton — gradient FAB with lift, rotate and ripple
// ============================================================================
class FloatingAddButton : public QPushButton
{
    Q_OBJECT

public:
    explicit FloatingAddButton(QWidget *parent = nullptr);
    void setCompact(bool compact);
    bool isCompact() const { return m_compact; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    bool m_compact = false;
    InteractionState *m_fx = nullptr;
};

// ============================================================================
// SegmentedControl — pill track with sliding animated thumb
// ============================================================================
class SegmentedControl : public QWidget
{
    Q_OBJECT

public:
    explicit SegmentedControl(const QStringList &labels, QWidget *parent = nullptr);

    int currentIndex() const { return m_current; }
    void setCurrentIndex(int idx, bool animated = true);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

signals:
    void currentChanged(int index);

protected:
    bool event(QEvent *ev) override;
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QList<QRectF> segmentRects() const;
    int indexAt(const QPointF &pos) const;
    QFont labelFont(bool bold) const;

    QStringList m_labels;
    int m_current = 0;
    int m_hoverIdx = -1;
    int m_pressIdx = -1;
    bool m_dragCancelled = false;
    QPointF m_pressGlobalPos;
    qreal m_thumbPos = 0.0; // fractional index
    QVariantAnimation *m_thumbAnim = nullptr;
    InteractionState *m_fx = nullptr;
};

// ============================================================================
// EmptyStateWidget — friendly illustrated empty board placeholder
// ============================================================================
class EmptyStateWidget : public QWidget
{
    Q_OBJECT

public:
    EmptyStateWidget(const QString &title, const QString &subtitle, bool searchMode, QWidget *parent = nullptr);
    QString titleText() const { return m_title; }
    QString subtitleText() const { return m_subtitle; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString m_title;
    QString m_subtitle;
    bool m_searchMode = false;
    qreal m_appear = 0.0;
    qreal m_float = 0.0;
};

// ============================================================================
// ToastOverlay — non-blocking in-window toast pill
// ============================================================================
class ToastOverlay : public QWidget
{
    Q_OBJECT

public:
    static void showMessage(QWidget *hostWindow, const QString &message, bool isError = false);
    void reposition();

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override;
    void paintEvent(QPaintEvent *event) override;

private:
    ToastOverlay(QWidget *hostWindow, const QString &message, bool isError);
    void dismiss(int durationMs = 220);

    QString m_message;
    bool m_isError = false;
    bool m_dismissing = false;
    qreal m_progress = 0.0;
    QVariantAnimation *m_anim = nullptr;
};

#endif // BOARDWIDGETS_H
