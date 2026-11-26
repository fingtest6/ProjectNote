#ifndef NOTEEDITOR_H
#define NOTEEDITOR_H

#include <QPlainTextEdit>

class MarkdownHighlighter;
class StorageManager;

class NoteEditor : public QPlainTextEdit
{
    Q_OBJECT

public:
    explicit NoteEditor(StorageManager *storage, QWidget *parent = nullptr);

    void setPlainTextNoUndo(const QString &text);
    void refreshTheme();

signals:
    void editingFocusLost();
    void filesDropped(const QStringList &filePaths);
    void imagePreviewRequested(const QString &absImagePath);

protected:
    bool canInsertFromMimeData(const QMimeData *source) const override;
    void insertFromMimeData(const QMimeData *source) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QString imageRelPathAtPos(const QPoint &viewportPos) const;
    bool toggleTodoAtBlock(const QTextBlock &block);
    static bool isImageFile(const QString &path);
    static bool isTextDocFile(const QString &path);

    StorageManager *m_storage = nullptr;
    MarkdownHighlighter *m_highlighter = nullptr;
    QPointF m_pressGlobalPos;
    bool m_pressCancelled = false;
    int m_pendingTodoBlockNum = -1;
    QString m_pendingImagePath;
};

#endif // NOTEEDITOR_H
