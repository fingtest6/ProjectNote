#include "NoteEditor.h"

#include "MarkdownHighlighter.h"
#include "StorageManager.h"
#include "UiFx.h"

#include <QApplication>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFocusEvent>
#include <QImage>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QScroller>
#include <QTextBlock>
#include <QTextCursor>
#include <QUrl>

NoteEditor::NoteEditor(StorageManager *storage, QWidget *parent)
    : QPlainTextEdit(parent)
    , m_storage(storage)
    , m_highlighter(new MarkdownHighlighter(document()))
{
    setFrameShape(QFrame::NoFrame);
    setTabStopDistance(fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 4);
    setMouseTracking(true);
    viewport()->setMouseTracking(true);
    setAcceptDrops(true);

    setFont(UiFx::uiFont(10));

#ifdef Q_OS_ANDROID
    UiFx::enableKineticScroll(this, false, true);
#else
    UiFx::enableKineticScroll(this, false, true, true);
#endif
    if (QScroller *sc = QScroller::hasScroller(viewport()) ? QScroller::scroller(viewport()) : nullptr) {
        connect(sc, &QScroller::stateChanged, this, [this](QScroller::State st) {
            if (st == QScroller::Dragging) {
                m_pressCancelled = true;
                m_pendingTodoBlockNum = -1;
                m_pendingImagePath.clear();
                QTextCursor tc = textCursor();
                if (tc.hasSelection()) {
                    tc.clearSelection();
                    setTextCursor(tc);
                }
            }
        });
    }
}

void NoteEditor::setPlainTextNoUndo(const QString &text)
{
    const bool prevBlocked = blockSignals(true);
    setUndoRedoEnabled(false);
    setPlainText(text);
    setUndoRedoEnabled(true);
    blockSignals(prevBlocked);
}

void NoteEditor::refreshTheme()
{
    m_highlighter->refreshTheme();
}

bool NoteEditor::isImageFile(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == QLatin1String("png") || ext == QLatin1String("jpg")
           || ext == QLatin1String("jpeg") || ext == QLatin1String("bmp")
           || ext == QLatin1String("webp") || ext == QLatin1String("gif");
}

bool NoteEditor::isTextDocFile(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == QLatin1String("md") || ext == QLatin1String("markdown") || ext == QLatin1String("txt");
}

bool NoteEditor::canInsertFromMimeData(const QMimeData *source) const
{
    if (!source)
        return false;
    if (source->hasImage() || source->hasUrls())
        return true;
    return QPlainTextEdit::canInsertFromMimeData(source);
}

void NoteEditor::insertFromMimeData(const QMimeData *source)
{
    if (!source)
        return;

    if (source->hasImage() && m_storage) {
        const QImage img = qvariant_cast<QImage>(source->imageData());
        const QString rel = m_storage->saveImageToPool(img);
        if (!rel.isEmpty()) {
            insertPlainText(QStringLiteral("![](%1)\n").arg(rel));
            return;
        }
    }

    if (source->hasUrls() && m_storage) {
        QStringList mdDocs;
        QString insertedImages;
        for (const QUrl &url : source->urls()) {
            if (!url.isLocalFile())
                continue;
            const QString localPath = url.toLocalFile();
            if (isImageFile(localPath)) {
                const QString rel = m_storage->importImageFileToPool(localPath);
                if (!rel.isEmpty())
                    insertedImages += QStringLiteral("![](%1)\n").arg(rel);
            } else if (isTextDocFile(localPath)) {
                mdDocs << localPath;
            }
        }
        if (!insertedImages.isEmpty())
            insertPlainText(insertedImages);
        if (!mdDocs.isEmpty())
            emit filesDropped(mdDocs);
        if (!insertedImages.isEmpty() || !mdDocs.isEmpty())
            return;
    }

    if (source->hasText()) {
        insertPlainText(source->text());
        return;
    }

    QPlainTextEdit::insertFromMimeData(source);
}

void NoteEditor::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        for (const QUrl &url : event->mimeData()->urls()) {
            if (url.isLocalFile() && (isTextDocFile(url.toLocalFile()) || isImageFile(url.toLocalFile()))) {
                event->acceptProposedAction();
                return;
            }
        }
    }
    QPlainTextEdit::dragEnterEvent(event);
}

void NoteEditor::dragMoveEvent(QDragMoveEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        for (const QUrl &url : event->mimeData()->urls()) {
            if (url.isLocalFile() && (isTextDocFile(url.toLocalFile()) || isImageFile(url.toLocalFile()))) {
                event->acceptProposedAction();
                return;
            }
        }
    }
    QPlainTextEdit::dragMoveEvent(event);
}

void NoteEditor::dropEvent(QDropEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        QStringList docFiles;
        bool handledAny = false;
        for (const QUrl &url : event->mimeData()->urls()) {
            if (!url.isLocalFile())
                continue;
            const QString localPath = url.toLocalFile();
            if (isTextDocFile(localPath)) {
                docFiles << localPath;
                handledAny = true;
            } else if (isImageFile(localPath) && m_storage) {
                const QString rel = m_storage->importImageFileToPool(localPath);
                if (!rel.isEmpty()) {
                    const QTextCursor cursor = cursorForPosition(event->position().toPoint());
                    setTextCursor(cursor);
                    insertPlainText(QStringLiteral("![](%1)\n").arg(rel));
                    handledAny = true;
                }
            }
        }
        if (!docFiles.isEmpty())
            emit filesDropped(docFiles);
        if (handledAny) {
            event->acceptProposedAction();
            return;
        }
    }
    QPlainTextEdit::dropEvent(event);
}

void NoteEditor::focusOutEvent(QFocusEvent *event)
{
    emit editingFocusLost();
    QPlainTextEdit::focusOutEvent(event);
}

QString NoteEditor::imageRelPathAtPos(const QPoint &viewportPos) const
{
    const QTextCursor tc = cursorForPosition(viewportPos);
    const QString line = tc.block().text();
    const int col = tc.positionInBlock();

    static const QRegularExpression imgRx(QStringLiteral("!\\[[^\\]]*\\]\\(([^)\\s]+)(?:\\s+\"[^\"]*\")?\\)"));
    for (auto it = imgRx.globalMatch(line); it.hasNext();) {
        const auto m = it.next();
        if (col >= m.capturedStart() && col <= m.capturedEnd())
            return m.captured(1);
    }
    return QString();
}

bool NoteEditor::toggleTodoAtBlock(const QTextBlock &block)
{
    if (isReadOnly() || !block.isValid())
        return false;
    const QString text = block.text();
    static const QRegularExpression todoRx(QStringLiteral("^(\\s*[-*+]\\s+\\[)([\\sxX])(\\])"));
    const auto m = todoRx.match(text);
    if (!m.hasMatch())
        return false;

    const int stateOffset = block.position() + m.capturedStart(2);
    QTextCursor tc(document());
    tc.setPosition(stateOffset);
    tc.setPosition(stateOffset + 1, QTextCursor::KeepAnchor);
    const QString cur = m.captured(2);
    tc.insertText((cur == QLatin1String("x") || cur == QLatin1String("X")) ? QStringLiteral(" ") : QStringLiteral("x"));
    return true;
}

void NoteEditor::mouseMoveEvent(QMouseEvent *event)
{
    if ((m_pendingTodoBlockNum >= 0 || !m_pendingImagePath.isEmpty()) && !m_pressCancelled) {
        if ((event->globalPosition() - m_pressGlobalPos).manhattanLength() > QApplication::startDragDistance()) {
            m_pressCancelled = true;
            m_pendingTodoBlockNum = -1;
            m_pendingImagePath.clear();
        }
    }
    const QString rel = imageRelPathAtPos(event->pos());
    if (!rel.isEmpty() && (event->modifiers() & Qt::ControlModifier))
        viewport()->setCursor(Qt::PointingHandCursor);
    else
        viewport()->setCursor(Qt::IBeamCursor);
    QPlainTextEdit::mouseMoveEvent(event);
}

void NoteEditor::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        m_pressGlobalPos = event->globalPosition();
        m_pendingTodoBlockNum = -1;
        m_pendingImagePath.clear();
        if (UiFx::consumeBrakingPress(this)) {
            m_pressCancelled = true;
            event->accept();
            return;
        }
        m_pressCancelled = false;

        if (event->modifiers() & Qt::ControlModifier) {
            const QString rel = imageRelPathAtPos(event->pos());
            if (!rel.isEmpty() && m_storage) {
                const QString absPath = m_storage->resolveAssetPath(rel);
                if (!absPath.isEmpty()) {
                    m_pendingImagePath = absPath;
                    event->accept();
                    return;
                }
            }
        }

        const QTextCursor tc = cursorForPosition(event->pos());
        const QTextBlock block = tc.block();
        const QString line = block.text();
        static const QRegularExpression todoRx(QStringLiteral("^(\\s*[-*+]\\s+\\[)([\\sxX])(\\])"));
        if (const auto m = todoRx.match(line); m.hasMatch()) {
            const int col = tc.positionInBlock();
            if (col >= m.capturedStart(1) - 1 && col <= m.capturedEnd(3))
                m_pendingTodoBlockNum = block.blockNumber();
        }
    }

    QPlainTextEdit::mousePressEvent(event);
}

void NoteEditor::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const bool cancelled = m_pressCancelled
                               || (event->globalPosition() - m_pressGlobalPos).manhattanLength() > QApplication::startDragDistance();
        const QString imgPath = m_pendingImagePath;
        const int todoBlockNum = m_pendingTodoBlockNum;
        m_pressCancelled = false;
        m_pendingImagePath.clear();
        m_pendingTodoBlockNum = -1;

        if (!cancelled) {
            if (!imgPath.isEmpty()) {
                emit imagePreviewRequested(imgPath);
                event->accept();
                return;
            }
            if (todoBlockNum >= 0) {
                QPlainTextEdit::mouseReleaseEvent(event);
                if (!textCursor().hasSelection())
                    toggleTodoAtBlock(document()->findBlockByNumber(todoBlockNum));
                return;
            }
        }
    }

    QPlainTextEdit::mouseReleaseEvent(event);
}

void NoteEditor::keyPressEvent(QKeyEvent *event)
{
    if ((event->modifiers() & Qt::ControlModifier)
        && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        if (toggleTodoAtBlock(textCursor().block()))
            return;
    }

    if (!isReadOnly() && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
        && event->modifiers() == Qt::NoModifier) {
        const QString line = textCursor().block().text();
        static const QRegularExpression listRx(QStringLiteral("^(\\s*[-*+]\\s+(?:\\[[\\sxX]\\]\\s+)?)(\\S.*)$"));
        if (const auto m = listRx.match(line); m.hasMatch()) {
            QString prefix = m.captured(1);
            prefix.replace(QRegularExpression(QStringLiteral("\\[[xX]\\]")), QStringLiteral("[ ]"));
            QPlainTextEdit::keyPressEvent(event);
            insertPlainText(prefix);
            return;
        }
    }

    QPlainTextEdit::keyPressEvent(event);
}
