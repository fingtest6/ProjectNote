#ifndef MARKDOWNHIGHLIGHTER_H
#define MARKDOWNHIGHLIGHTER_H

#include <QSyntaxHighlighter>
#include <QTextCharFormat>

class MarkdownHighlighter : public QSyntaxHighlighter
{
    Q_OBJECT

public:
    explicit MarkdownHighlighter(QTextDocument *parent = nullptr);

    void refreshTheme();

protected:
    void highlightBlock(const QString &text) override;

private:
    void rebuildFormats();

    QTextCharFormat m_h1Fmt;
    QTextCharFormat m_h2Fmt;
    QTextCharFormat m_h3Fmt;
    QTextCharFormat m_mutedFmt;
    QTextCharFormat m_boldFmt;
    QTextCharFormat m_italicFmt;
    QTextCharFormat m_codeFmt;
    QTextCharFormat m_todoOpenFmt;
    QTextCharFormat m_todoDoneFmt;
    QTextCharFormat m_quoteFmt;
    QTextCharFormat m_imageLinkFmt;
};

#endif // MARKDOWNHIGHLIGHTER_H
