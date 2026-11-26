#include "ThemeTokens.h"

#include <QGuiApplication>
#include <QSettings>
#include <QStyleHints>

ThemeTokens &ThemeTokens::instance()
{
    static ThemeTokens t;
    return t;
}

const QList<AccentPreset> &ThemeTokens::presets()
{
    static const QList<AccentPreset> list = {
        {QStringLiteral("极光绿"), QStringLiteral("#10B981")},
        {QStringLiteral("克莱因蓝"), QStringLiteral("#3B82F6")},
        {QStringLiteral("晚霞紫"), QStringLiteral("#8B5CF6")},
        {QStringLiteral("落日橙"), QStringLiteral("#F97316")},
        {QStringLiteral("胭脂粉"), QStringLiteral("#F43F5E")},
        {QStringLiteral("琥珀金"), QStringLiteral("#D97706")},
        {QStringLiteral("薄荷青"), QStringLiteral("#06B6D4")},
        {QStringLiteral("极简灰"), QStringLiteral("#64748B")}
    };
    return list;
}

bool ThemeTokens::detectSystemDark()
{
    if (QGuiApplication::styleHints()) {
        const Qt::ColorScheme cs = QGuiApplication::styleHints()->colorScheme();
        if (cs == Qt::ColorScheme::Dark)
            return true;
        if (cs == Qt::ColorScheme::Light)
            return false;
    }
#ifdef Q_OS_WIN
    QSettings reg(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"),
                  QSettings::NativeFormat);
    return reg.value(QStringLiteral("AppsUseLightTheme"), 1).toInt() == 0;
#else
    return false;
#endif
}

void ThemeTokens::applyThemeMode(int mode)
{
    themeMode = qBound(static_cast<int>(LightMode), mode, static_cast<int>(SystemMode));
    if (themeMode == LightMode)
        isDark = false;
    else if (themeMode == DarkMode)
        isDark = true;
    else
        isDark = detectSystemDark();
}

int ThemeTokens::paletteCount() const
{
    return presets().size();
}

void ThemeTokens::applyPaletteIndex(int idx)
{
    const auto &list = presets();
    const int wrapped = ((idx % list.size()) + list.size()) % list.size();
    paletteIndex = wrapped;
    applyCustomColor(QColor(list.at(wrapped).hex));
    paletteIndex = wrapped;
}

void ThemeTokens::applyCustomColor(const QColor &color)
{
    if (!color.isValid())
        return;

    accent = color;
    // Mix cleanly with white for light soft tint, and dark slate for dark tint
    accentLight = QColor(
        qRound(color.red() * 0.11 + 255 * 0.89),
        qRound(color.green() * 0.11 + 255 * 0.89),
        qRound(color.blue() * 0.11 + 255 * 0.89));
    accentDarkTint = QColor(
        qRound(color.red() * 0.26 + 18 * 0.74),
        qRound(color.green() * 0.26 + 24 * 0.74),
        qRound(color.blue() * 0.26 + 38 * 0.74));

    paletteIndex = -1;
    const auto &list = presets();
    for (int i = 0; i < list.size(); ++i) {
        if (color.name().compare(list.at(i).hex, Qt::CaseInsensitive) == 0) {
            paletteIndex = i;
            break;
        }
    }
}

void ThemeTokens::cycleAccent()
{
    const int nextIdx = (paletteIndex < 0) ? 0 : (paletteIndex + 1);
    applyPaletteIndex(nextIdx);
}

QColor ThemeTokens::onAccent() const
{
    // Relative luminance check: very light custom accents get dark foreground text
    const qreal lum = 0.2126 * accent.redF() + 0.7152 * accent.greenF() + 0.0722 * accent.blueF();
    return lum > 0.72 ? QColor(QStringLiteral("#0F172A")) : QColor(Qt::white);
}

QString ThemeTokens::currentPaletteName() const
{
    const auto &list = presets();
    if (paletteIndex >= 0 && paletteIndex < list.size())
        return list.at(paletteIndex).name;
    return accentHex();
}
