#include "MarkdownHighlighter.h"

#include "ThemeTokens.h"
#include "UiFx.h"

#include <QFont>
#include <QRegularExpression>
#include <QTextFormat>

MarkdownHighlighter::MarkdownHighlighter(QTextDocument *parent)
    : QSyntaxHighlighter(parent)
{
    rebuildFormats();
}

void MarkdownHighlighter::refreshTheme()
{
    rebuildFormats();
    rehighlight();
}

void MarkdownHighlighter::rebuildFormats()
{
    const ThemeTokens &t = ThemeTokens::instance();
    const QColor mutedColor = t.textMuted();
    const QColor headingColor = t.accent;
    const QColor boldColor = t.isDark ? QColor(QStringLiteral("#FBBF24")) : QColor(QStringLiteral("#B45309"));
    const QColor codeFg = t.isDark ? QColor(QStringLiteral("#A5F3FC")) : QColor(QStringLiteral("#7C2D12"));
    const QColor codeBg = t.isDark ? QColor(QStringLiteral("#1E293B")) : QColor(QStringLiteral("#F1F5F9"));
    const QColor todoColor = QColor(QStringLiteral("#10B981"));
    const QColor doneColor = t.textMuted();
    const QColor linkColor = t.isDark ? QColor(QStringLiteral("#A78BFA")) : QColor(QStringLiteral("#7C3AED"));

    m_mutedFmt = QTextCharFormat();
    m_mutedFmt.setForeground(mutedColor);

    m_h1Fmt = QTextCharFormat();
    m_h1Fmt.setForeground(headingColor);
    m_h1Fmt.setFontWeight(QFont::Bold);

    m_h2Fmt = QTextCharFormat();
    m_h2Fmt.setForeground(headingColor);
    m_h2Fmt.setFontWeight(QFont::Bold);

    m_h3Fmt = QTextCharFormat();
    m_h3Fmt.setForeground(headingColor);
    m_h3Fmt.setFontWeight(QFont::Bold);

#ifdef Q_OS_ANDROID
    m_h1Fmt.setProperty(QTextFormat::FontPixelSize, UiFx::ptToPx(14.5));
    m_h2Fmt.setProperty(QTextFormat::FontPixelSize, UiFx::ptToPx(12.5));
    m_h3Fmt.setProperty(QTextFormat::FontPixelSize, UiFx::ptToPx(11.0));
#else
    m_h1Fmt.setFontPointSize(14.5);
    m_h2Fmt.setFontPointSize(12.5);
    m_h3Fmt.setFontPointSize(11.0);
#endif

    m_boldFmt = QTextCharFormat();
    m_boldFmt.setForeground(boldColor);
    m_boldFmt.setFontWeight(QFont::Bold);

    m_italicFmt = QTextCharFormat();
    m_italicFmt.setFontItalic(true);

    m_codeFmt = QTextCharFormat();
    m_codeFmt.setFontFamilies({QStringLiteral("Consolas"), QStringLiteral("Roboto Mono"),
                               QStringLiteral("Noto Sans Mono"), QStringLiteral("Droid Sans Mono"),
                               QStringLiteral("Courier New"), QStringLiteral("monospace")});
    m_codeFmt.setForeground(codeFg);
    m_codeFmt.setBackground(codeBg);

    m_todoOpenFmt = QTextCharFormat();
    m_todoOpenFmt.setForeground(todoColor);
    m_todoOpenFmt.setFontWeight(QFont::Bold);

    m_todoDoneFmt = QTextCharFormat();
    m_todoDoneFmt.setForeground(doneColor);
    m_todoDoneFmt.setFontStrikeOut(true);

    m_quoteFmt = QTextCharFormat();
    m_quoteFmt.setForeground(mutedColor);
    m_quoteFmt.setFontItalic(true);

    m_imageLinkFmt = QTextCharFormat();
    m_imageLinkFmt.setForeground(linkColor);
    m_imageLinkFmt.setFontUnderline(true);
}

void MarkdownHighlighter::highlightBlock(const QString &text)
{
    if (text.isEmpty() || text.size() > 2048)
        return;
    if (const QTextDocument *doc = document(); doc && doc->characterCount() > 160000)
        return;

    if (text.startsWith(QLatin1Char('#'))) {
        static const QRegularExpression headingRx(QStringLiteral("^(#{1,6})(\\s+.*)$"));
        if (const QRegularExpressionMatch hm = headingRx.match(text); hm.hasMatch()) {
            const int level = hm.capturedLength(1);
            const QTextCharFormat &fmt = (level == 1) ? m_h1Fmt : (level == 2 ? m_h2Fmt : m_h3Fmt);
            QTextCharFormat hashFmt = m_mutedFmt;
            if (fmt.hasProperty(QTextFormat::FontPixelSize))
                hashFmt.setProperty(QTextFormat::FontPixelSize, fmt.property(QTextFormat::FontPixelSize));
            else
                hashFmt.setFontPointSize(fmt.fontPointSize());
            setFormat(hm.capturedStart(1), hm.capturedLength(1), hashFmt);
            setFormat(hm.capturedStart(2), hm.capturedLength(2), fmt);
            return;
        }
    }

    if (text.contains(QLatin1String("```")) && text.trimmed().startsWith(QStringLiteral("```"))) {
        setFormat(0, text.length(), m_codeFmt);
        return;
    }

    if (text.contains(QLatin1Char('>'))) {
        static const QRegularExpression quoteRx(QStringLiteral("^\\s*>.*$"));
        if (quoteRx.match(text).hasMatch())
            setFormat(0, text.length(), m_quoteFmt);
    }

    if (text.contains(QLatin1Char('['))) {
        static const QRegularExpression todoOpenRx(QStringLiteral("^(\\s*[-*+]\\s+\\[\\s\\])"));
        if (const QRegularExpressionMatch m = todoOpenRx.match(text); m.hasMatch())
            setFormat(m.capturedStart(1), m.capturedLength(1), m_todoOpenFmt);

        static const QRegularExpression todoDoneRx(QStringLiteral("^(\\s*[-*+]\\s+\\[[xX]\\])(.*)$"));
        if (const QRegularExpressionMatch m = todoDoneRx.match(text); m.hasMatch()) {
            setFormat(m.capturedStart(1), m.capturedLength(1), m_todoOpenFmt);
            setFormat(m.capturedStart(2), m.capturedLength(2), m_todoDoneFmt);
            return;
        }
    }

    if (text.contains(QLatin1Char('*'))) {
        if (text.contains(QLatin1String("**"))) {
            static const QRegularExpression boldRx(QStringLiteral("\\*\\*[^*\\n]+\\*\\*"));
            for (auto it = boldRx.globalMatch(text); it.hasNext();) {
                const auto m = it.next();
                setFormat(m.capturedStart(), m.capturedLength(), m_boldFmt);
            }
        }

        static const QRegularExpression italicRx(QStringLiteral("(?<!\\*)\\*[^*\\n]+\\*(?!\\*)"));
        for (auto it = italicRx.globalMatch(text); it.hasNext();) {
            const auto m = it.next();
            setFormat(m.capturedStart(), m.capturedLength(), m_italicFmt);
        }
    }

    if (text.contains(QLatin1Char('`'))) {
        static const QRegularExpression codeRx(QStringLiteral("`[^`\\n]+`"));
        for (auto it = codeRx.globalMatch(text); it.hasNext();) {
            const auto m = it.next();
            setFormat(m.capturedStart(), m.capturedLength(), m_codeFmt);
        }
    }

    if (text.contains(QLatin1String("!["))) {
        static const QRegularExpression imgRx(QStringLiteral("!\\[[^\\]]*\\]\\([^)\\n]+\\)"));
        for (auto it = imgRx.globalMatch(text); it.hasNext();) {
            const auto m = it.next();
            setFormat(m.capturedStart(), m.capturedLength(), m_imageLinkFmt);
        }
    }
}
