#ifndef NOTETYPES_H
#define NOTETYPES_H

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

struct NoteLayout {
    int x = -1;
    int y = -1;
    int width = 320;
    int height = 340;
    QString theme = QStringLiteral("default");
    bool open = true;
    bool alwaysOnTop = false;
    bool pinned = false;
    qint64 updatedMs = 0;
};

struct NoteInfo {
    QString id;
    QString project;
    QString title;
    QString filePath;
};

struct CardPreviewRow {
    bool isTodo = false;
    bool checked = false;
    int sourceLineIdx = -1;
    QString text;
};

struct NoteLinkRef {
    QString noteId;
    QString title;
    bool isOutgoing = false;
    bool isIncoming = false;
};

struct NoteCardData {
    QString id;
    QString project;
    QString title;
    QString contentPreview;
    QList<CardPreviewRow> previewRows;
    QList<NoteLinkRef> linkedNotes;
    QStringList imagePaths;
    int imageCount = 0;
    bool isPinned = false;
    QString timeStr;
    QString fullTimeStr;
    qint64 modifiedMs = 0;
};

struct HistoryVersion {
    QString fileName;
    int version = 1;
    QString timeStr;
    QString message;
    int charCount = 0;
};

struct DiffLine {
    enum Kind { Context = 0, Added = 1, Removed = 2 };
    Kind kind = Context;
    int oldLineNum = 0;
    int newLineNum = 0;
    QString text;
};

struct SyncNoteMeta {
    QString project;
    QString noteId;
    QByteArray contentSha1;
    qint64 updatedMs = 0;
    bool pinned = false;
    QStringList assetNames;
};

struct SyncTombstone {
    QString project;
    QString noteId;
    qint64 deletedMs = 0;
};

struct SyncProjectTombstone {
    QString project;
    qint64 deletedMs = 0;
};

#endif // NOTETYPES_H
