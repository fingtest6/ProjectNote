#ifndef VECTORICONS_H
#define VECTORICONS_H

#include <QColor>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPolygonF>
#include <QRectF>

#include <cmath>

namespace VectorIcons {

enum Type {
    Pin,
    GitNode,
    Share,
    Copy,
    Edit,
    Trash,
    Search,
    Moon,
    Palette,
    Sync,
    Close,
    Check,
    ChevronLeft,
    ChevronRight,
    ChevronDown,
    Folder,
    Lock,
    Download,
    Sun,
    Plus,
    FileText,
    Image,
    Alert,
    Link,
    Monitor,
    Clock,
    Undo,
    BulletList,
    Quote,
    Eye,
    CheckSquare
};

inline void draw(QPainter &p, Type type, const QRectF &r, const QColor &col, const QColor &bgFill = Qt::white)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(col, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    const QPointF c = r.center();

    switch (type) {
    case Pin:
        p.drawLine(QPointF(c.x() - 3, c.y() - 5), QPointF(c.x() + 3, c.y() - 5));
        p.drawLine(QPointF(c.x() - 2, c.y() - 5), QPointF(c.x() - 4, c.y() + 1));
        p.drawLine(QPointF(c.x() + 2, c.y() - 5), QPointF(c.x() + 4, c.y() + 1));
        p.drawLine(QPointF(c.x() - 5, c.y() + 1), QPointF(c.x() + 5, c.y() + 1));
        p.drawLine(QPointF(c.x(), c.y() + 1), QPointF(c.x(), c.y() + 6));
        break;
    case GitNode:
        p.drawEllipse(c, 2.5, 2.5);
        p.drawLine(QPointF(c.x() - 7, c.y()), QPointF(c.x() - 2.5, c.y()));
        p.drawLine(QPointF(c.x() + 2.5, c.y()), QPointF(c.x() + 7, c.y()));
        break;
    case Share: {
        const QPointF p1(c.x() + 4, c.y() - 4.5);
        const QPointF p2(c.x() - 4, c.y());
        const QPointF p3(c.x() + 4, c.y() + 4.5);
        p.drawLine(p2, p1);
        p.drawLine(p2, p3);
        p.setBrush(bgFill);
        p.drawEllipse(p1, 2.0, 2.0);
        p.drawEllipse(p2, 2.0, 2.0);
        p.drawEllipse(p3, 2.0, 2.0);
        break;
    }
    case Copy: {
        p.drawRoundedRect(QRectF(c.x() - 2, c.y() - 2, 7.5, 7.5), 1.5, 1.5);
        QPainterPath path;
        path.moveTo(c.x() - 2, c.y() + 2.5);
        path.lineTo(c.x() - 5, c.y() + 2.5);
        path.lineTo(c.x() - 5, c.y() - 5);
        path.lineTo(c.x() + 2.5, c.y() - 5);
        path.lineTo(c.x() + 2.5, c.y() - 2);
        p.drawPath(path);
        break;
    }
    case Edit: {
        QPolygonF poly;
        poly << QPointF(c.x() + 3, c.y() - 5.5) << QPointF(c.x() + 5.5, c.y() - 3)
             << QPointF(c.x() - 2, c.y() + 4.5) << QPointF(c.x() - 5.5, c.y() + 5.5)
             << QPointF(c.x() - 4.5, c.y() + 2);
        p.drawPolygon(poly);
        break;
    }
    case Trash:
        p.drawLine(QPointF(c.x() - 5.5, c.y() - 3.5), QPointF(c.x() + 5.5, c.y() - 3.5));
        p.drawLine(QPointF(c.x() - 2, c.y() - 5.5), QPointF(c.x() + 2, c.y() - 5.5));
        p.drawRoundedRect(QRectF(c.x() - 4, c.y() - 3.5, 8, 9), 1.0, 1.0);
        p.drawLine(QPointF(c.x() - 1.5, c.y() - 1), QPointF(c.x() - 1.5, c.y() + 3));
        p.drawLine(QPointF(c.x() + 1.5, c.y() - 1), QPointF(c.x() + 1.5, c.y() + 3));
        break;
    case Search:
        p.drawEllipse(QPointF(c.x() - 1, c.y() - 1), 4.8, 4.8);
        p.drawLine(QPointF(c.x() + 2.5, c.y() + 2.5), QPointF(c.x() + 6, c.y() + 6));
        break;
    case Moon: {
        QPainterPath moon;
        moon.addEllipse(QRectF(c.x() - 5.5, c.y() - 5.5, 11, 11));
        QPainterPath cut;
        cut.addEllipse(QRectF(c.x() - 1.5, c.y() - 7.5, 10, 10));
        p.drawPath(moon.subtracted(cut));
        break;
    }
    case Palette: {
        QPainterPath pal;
        pal.moveTo(c.x(), c.y() - 6.0);
        pal.cubicTo(c.x() + 4.5, c.y() - 6.0, c.x() + 6.5, c.y() - 2.5, c.x() + 6.2, c.y() + 1.0);
        pal.cubicTo(c.x() + 5.8, c.y() + 3.2, c.x() + 3.5, c.y() + 2.5, c.x() + 2.4, c.y() + 2.8);
        pal.cubicTo(c.x() + 1.2, c.y() + 3.2, c.x() + 2.5, c.y() + 5.8, c.x() - 0.5, c.y() + 6.0);
        pal.cubicTo(c.x() - 4.5, c.y() + 6.2, c.x() - 6.5, c.y() + 2.5, c.x() - 6.2, c.y() - 1.0);
        pal.cubicTo(c.x() - 5.8, c.y() - 4.2, c.x() - 3.2, c.y() - 6.0, c.x(), c.y() - 6.0);
        p.drawPath(pal);
        p.setBrush(col);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(c.x() - 2.6, c.y() - 1.6), 1.0, 1.0);
        p.drawEllipse(QPointF(c.x() + 0.2, c.y() - 3.0), 1.0, 1.0);
        p.drawEllipse(QPointF(c.x() + 3.0, c.y() - 1.3), 1.0, 1.0);
        p.drawEllipse(QPointF(c.x() - 1.8, c.y() + 1.8), 1.0, 1.0);
        break;
    }
    case Sync:
        p.drawLine(QPointF(c.x() - 5.5, c.y() - 2.5), QPointF(c.x() + 5.5, c.y() - 2.5));
        p.drawLine(QPointF(c.x() + 2.5, c.y() - 5), QPointF(c.x() + 5.5, c.y() - 2.5));
        p.drawLine(QPointF(c.x() + 2.5, c.y()), QPointF(c.x() + 5.5, c.y() - 2.5));

        p.drawLine(QPointF(c.x() + 5.5, c.y() + 2.5), QPointF(c.x() - 5.5, c.y() + 2.5));
        p.drawLine(QPointF(c.x() - 2.5, c.y()), QPointF(c.x() - 5.5, c.y() + 2.5));
        p.drawLine(QPointF(c.x() - 2.5, c.y() + 5), QPointF(c.x() - 5.5, c.y() + 2.5));
        break;
    case Close:
        p.drawLine(QPointF(c.x() - 4.5, c.y() - 4.5), QPointF(c.x() + 4.5, c.y() + 4.5));
        p.drawLine(QPointF(c.x() + 4.5, c.y() - 4.5), QPointF(c.x() - 4.5, c.y() + 4.5));
        break;
    case Check:
        p.drawLine(QPointF(c.x() - 3.5, c.y() + 0.2), QPointF(c.x() - 0.8, c.y() + 3.0));
        p.drawLine(QPointF(c.x() - 0.8, c.y() + 3.0), QPointF(c.x() + 4.0, c.y() - 3.0));
        break;
    case ChevronLeft:
        p.drawLine(QPointF(c.x() + 2.0, c.y() - 4.5), QPointF(c.x() - 2.5, c.y()));
        p.drawLine(QPointF(c.x() - 2.5, c.y()), QPointF(c.x() + 2.0, c.y() + 4.5));
        break;
    case ChevronRight:
        p.drawLine(QPointF(c.x() - 2.0, c.y() - 4.5), QPointF(c.x() + 2.5, c.y()));
        p.drawLine(QPointF(c.x() + 2.5, c.y()), QPointF(c.x() - 2.0, c.y() + 4.5));
        break;
    case ChevronDown:
        p.drawLine(QPointF(c.x() - 4.0, c.y() - 2.0), QPointF(c.x(), c.y() + 2.2));
        p.drawLine(QPointF(c.x(), c.y() + 2.2), QPointF(c.x() + 4.0, c.y() - 2.0));
        break;
    case Folder: {
        QPainterPath path;
        path.moveTo(c.x() - 6, c.y() - 4);
        path.lineTo(c.x() - 1.5, c.y() - 4);
        path.lineTo(c.x(), c.y() - 2.5);
        path.lineTo(c.x() + 6, c.y() - 2.5);
        path.lineTo(c.x() + 6, c.y() + 4.5);
        path.lineTo(c.x() - 6, c.y() + 4.5);
        path.closeSubpath();
        p.drawPath(path);
        break;
    }
    case Lock:
        p.drawRoundedRect(QRectF(c.x() - 4.5, c.y() - 1, 9, 6.5), 1.5, 1.5);
        p.drawArc(QRectF(c.x() - 3.0, c.y() - 6.0, 6.0, 6.5), 0, 180 * 16);
        break;
    case Download:
        p.drawLine(QPointF(c.x(), c.y() - 5.5), QPointF(c.x(), c.y() + 2.0));
        p.drawLine(QPointF(c.x() - 3.5, c.y() - 1.2), QPointF(c.x(), c.y() + 2.2));
        p.drawLine(QPointF(c.x() + 3.5, c.y() - 1.2), QPointF(c.x(), c.y() + 2.2));
        p.drawLine(QPointF(c.x() - 5.0, c.y() + 5.0), QPointF(c.x() + 5.0, c.y() + 5.0));
        break;
    case Sun:
        p.drawEllipse(c, 3.2, 3.2);
        for (int i = 0; i < 8; ++i) {
            const qreal a = i * 3.14159265358979 / 4.0;
            const qreal ca = std::cos(a);
            const qreal sa = std::sin(a);
            p.drawLine(QPointF(c.x() + ca * 5.4, c.y() + sa * 5.4), QPointF(c.x() + ca * 7.0, c.y() + sa * 7.0));
        }
        break;
    case Plus:
        p.drawLine(QPointF(c.x() - 5.5, c.y()), QPointF(c.x() + 5.5, c.y()));
        p.drawLine(QPointF(c.x(), c.y() - 5.5), QPointF(c.x(), c.y() + 5.5));
        break;
    case FileText: {
        QPainterPath path;
        path.moveTo(c.x() - 4.5, c.y() - 6);
        path.lineTo(c.x() + 1.5, c.y() - 6);
        path.lineTo(c.x() + 4.5, c.y() - 3);
        path.lineTo(c.x() + 4.5, c.y() + 6);
        path.lineTo(c.x() - 4.5, c.y() + 6);
        path.closeSubpath();
        p.drawPath(path);
        p.drawLine(QPointF(c.x() - 2, c.y() + 0.5), QPointF(c.x() + 2, c.y() + 0.5));
        p.drawLine(QPointF(c.x() - 2, c.y() + 3), QPointF(c.x() + 2, c.y() + 3));
        break;
    }
    case Image:
        p.drawRoundedRect(QRectF(c.x() - 6, c.y() - 5, 12, 10), 2, 2);
        p.drawEllipse(QPointF(c.x() - 2.4, c.y() - 1.6), 1.2, 1.2);
        p.drawLine(QPointF(c.x() - 5, c.y() + 4), QPointF(c.x() - 0.5, c.y() + 0.5));
        p.drawLine(QPointF(c.x() - 0.5, c.y() + 0.5), QPointF(c.x() + 1.8, c.y() + 2.6));
        p.drawLine(QPointF(c.x() + 1.8, c.y() + 2.6), QPointF(c.x() + 3.2, c.y() + 1.2));
        p.drawLine(QPointF(c.x() + 3.2, c.y() + 1.2), QPointF(c.x() + 5.2, c.y() + 3.6));
        break;
    case Alert:
        p.drawLine(QPointF(c.x(), c.y() - 4.5), QPointF(c.x(), c.y() + 1.0));
        p.setBrush(col);
        p.drawEllipse(QPointF(c.x(), c.y() + 4.2), 0.6, 0.6);
        break;
    case Link: {
        p.translate(c);
        p.rotate(-45.0);
        p.drawRoundedRect(QRectF(-6.2, -2.2, 5.4, 4.4), 2.2, 2.2);
        p.drawRoundedRect(QRectF(0.8, -2.2, 5.4, 4.4), 2.2, 2.2);
        p.drawLine(QPointF(-2.2, 0.0), QPointF(2.2, 0.0));
        break;
    }
    case Monitor:
        p.drawRoundedRect(QRectF(c.x() - 6.0, c.y() - 5.0, 12.0, 7.6), 1.4, 1.4);
        p.drawLine(QPointF(c.x(), c.y() + 2.6), QPointF(c.x(), c.y() + 5.2));
        p.drawLine(QPointF(c.x() - 3.2, c.y() + 5.2), QPointF(c.x() + 3.2, c.y() + 5.2));
        break;
    case Clock:
        p.drawEllipse(c, 5.8, 5.8);
        p.drawLine(c, QPointF(c.x(), c.y() - 3.2));
        p.drawLine(c, QPointF(c.x() + 2.6, c.y() + 1.4));
        break;
    case Undo: {
        QPainterPath path;
        path.moveTo(c.x() - 4.5, c.y() - 2.5);
        path.lineTo(c.x() + 1.2, c.y() - 2.5);
        path.cubicTo(c.x() + 5.2, c.y() - 2.5, c.x() + 5.2, c.y() + 4.5, c.x() + 1.2, c.y() + 4.5);
        path.lineTo(c.x() - 3.2, c.y() + 4.5);
        p.drawPath(path);
        p.drawLine(QPointF(c.x() - 4.5, c.y() - 2.5), QPointF(c.x() - 1.8, c.y() - 5.2));
        p.drawLine(QPointF(c.x() - 4.5, c.y() - 2.5), QPointF(c.x() - 1.8, c.y() + 0.2));
        break;
    }
    case BulletList:
        p.setBrush(col);
        for (int i = -1; i <= 1; ++i) {
            const qreal y = c.y() + i * 3.8;
            p.drawEllipse(QPointF(c.x() - 4.5, y), 0.75, 0.75);
            p.drawLine(QPointF(c.x() - 1.5, y), QPointF(c.x() + 5.2, y));
        }
        break;
    case Quote:
        for (qreal dx : {-3.2, 2.2}) {
            p.setBrush(col);
            p.drawRoundedRect(QRectF(c.x() + dx - 1.0, c.y() - 2.2, 2.6, 2.6), 0.7, 0.7);
            p.setBrush(Qt::NoBrush);
            p.drawLine(QPointF(c.x() + dx + 1.4, c.y() + 0.3), QPointF(c.x() + dx + 0.1, c.y() + 3.2));
        }
        break;
    case Eye: {
        QPainterPath eye;
        eye.moveTo(c.x() - 6.8, c.y());
        eye.cubicTo(c.x() - 3.6, c.y() - 4.6, c.x() + 3.6, c.y() - 4.6, c.x() + 6.8, c.y());
        eye.cubicTo(c.x() + 3.6, c.y() + 4.6, c.x() - 3.6, c.y() + 4.6, c.x() - 6.8, c.y());
        p.drawPath(eye);
        p.drawEllipse(c, 2.0, 2.0);
        break;
    }
    case CheckSquare:
        p.drawRoundedRect(QRectF(c.x() - 5.5, c.y() - 5.5, 11.0, 11.0), 2.5, 2.5);
        p.drawLine(QPointF(c.x() - 2.9, c.y() + 0.3), QPointF(c.x() - 0.7, c.y() + 2.5));
        p.drawLine(QPointF(c.x() - 0.7, c.y() + 2.5), QPointF(c.x() + 3.1, c.y() - 2.2));
        break;
    }
    p.restore();
}

inline QPixmap pixmap(Type type, const QColor &col, int logicalSize = 16, qreal dpr = 2.0, const QColor &bgFill = Qt::transparent)
{
    QPixmap pm(qRound(logicalSize * dpr), qRound(logicalSize * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    draw(p, type, QRectF(0, 0, logicalSize, logicalSize), col, bgFill);
    p.end();
    return pm;
}

inline QIcon icon(Type type, const QColor &col, int logicalSize = 16, qreal dpr = 2.0, const QColor &bgFill = Qt::transparent)
{
    return QIcon(pixmap(type, col, logicalSize, dpr, bgFill));
}

} // namespace VectorIcons

#endif // VECTORICONS_H
