#ifndef THEMETOKENS_H
#define THEMETOKENS_H

#include <QColor>
#include <QList>
#include <QString>

struct AccentPreset {
    QString name;
    QString hex;
};

struct ThemeTokens
{
    enum ThemeMode {
        LightMode = 0,
        DarkMode = 1,
        SystemMode = 2
    };

    int themeMode = LightMode;
    bool isDark = false;
    int paletteIndex = 1; // 默认克莱因蓝 #3B82F6
    QColor accent = QColor(QStringLiteral("#3B82F6"));
    QColor accentLight = QColor(QStringLiteral("#EFF6FF"));
    QColor accentDarkTint = QColor(QStringLiteral("#1E3A8A"));

    static ThemeTokens &instance();
    static const QList<AccentPreset> &presets();
    static bool detectSystemDark();

    void applyThemeMode(int mode);
    void applyPaletteIndex(int idx);
    void applyCustomColor(const QColor &color);
    void cycleAccent();
    int paletteCount() const;
    QString currentPaletteName() const;
    QString accentHex() const { return accent.name().toUpper(); }

    // --- Surfaces ---------------------------------------------------------------
    QColor bgCanvas() const     { return isDark ? QColor(QStringLiteral("#0A0E16")) : QColor(QStringLiteral("#F4F6FA")); }
    QColor bgSurface() const    { return isDark ? QColor(QStringLiteral("#121826")) : QColor(QStringLiteral("#FFFFFF")); }
    QColor bgElevated() const   { return isDark ? QColor(QStringLiteral("#1A2233")) : QColor(QStringLiteral("#FFFFFF")); }
    QColor bgSubtle() const     { return isDark ? QColor(QStringLiteral("#1C2433")) : QColor(QStringLiteral("#EEF1F6")); }
    QColor bgPinGradTop() const { return isDark ? QColor(QStringLiteral("#2A2112")) : QColor(QStringLiteral("#FFF8E6")); }

    // --- Borders ----------------------------------------------------------------
    QColor borderNormal() const { return isDark ? QColor(QStringLiteral("#222B3B")) : QColor(QStringLiteral("#E3E8F0")); }
    QColor borderStrong() const { return isDark ? QColor(QStringLiteral("#334155")) : QColor(QStringLiteral("#CBD5E1")); }
    QColor borderPin() const    { return isDark ? QColor(QStringLiteral("#92400E")) : QColor(QStringLiteral("#FCD34D")); }

    // --- Text -------------------------------------------------------------------
    QColor textPrimary() const  { return isDark ? QColor(QStringLiteral("#E9EEF6")) : QColor(QStringLiteral("#0F172A")); }
    QColor textMuted() const    { return isDark ? QColor(QStringLiteral("#94A3B8")) : QColor(QStringLiteral("#64748B")); }
    QColor textTime() const     { return isDark ? QColor(QStringLiteral("#64748B")) : QColor(QStringLiteral("#94A3B8")); }

    // --- Accent family ----------------------------------------------------------
    QColor accentSoftBg() const { return isDark ? accentDarkTint : accentLight; }
    QColor accentHover() const  { return isDark ? accent.lighter(112) : accent.darker(108); }
    QColor accentPressed() const { return isDark ? accent.darker(108) : accent.darker(120); }
    QColor accentGradTop() const { return accent.lighter(isDark ? 112 : 116); }
    QColor hoverBorder() const  { return accent.lighter(isDark ? 120 : 145); }
    QColor focusRing() const    { QColor c = accent; c.setAlpha(isDark ? 110 : 80); return c; }
    QColor onAccent() const;

    // --- Segmented control / chips ----------------------------------------------
    QColor segmentTrack() const { return isDark ? QColor(QStringLiteral("#161D2B")) : QColor(QStringLiteral("#E9EDF3")); }
    QColor segmentThumb() const { return isDark ? QColor(QStringLiteral("#263042")) : QColor(QStringLiteral("#FFFFFF")); }

    // --- Shadows / scrim ----------------------------------------------------------
    QColor shadowTint() const   { return isDark ? QColor(0, 0, 0) : QColor(15, 23, 42); }
    qreal shadowStrength() const { return isDark ? 1.15 : 0.42; }
    QColor scrim() const        { return isDark ? QColor(2, 6, 14) : QColor(15, 23, 42); }
    int scrimAlpha() const      { return isDark ? 160 : 110; }

    // --- Status -------------------------------------------------------------------
    QColor pinBadgeBg() const     { return isDark ? QColor(QStringLiteral("#3A2408")) : QColor(QStringLiteral("#FEF3C7")); }
    QColor pinBadgeBorder() const { return isDark ? QColor(QStringLiteral("#92400E")) : QColor(QStringLiteral("#FDE68A")); }
    QColor pinBadgeText() const   { return isDark ? QColor(QStringLiteral("#FBBF24")) : QColor(QStringLiteral("#D97706")); }

    QColor dangerColor() const    { return QColor(QStringLiteral("#EF4444")); }
    QColor dangerSoftBg() const   { return isDark ? QColor(QStringLiteral("#3B0F12")) : QColor(QStringLiteral("#FEE2E2")); }
    QColor successColor() const   { return QColor(QStringLiteral("#10B981")); }
    QColor warningColor() const   { return QColor(QStringLiteral("#F59E0B")); }
};

#endif // THEMETOKENS_H
