#include "StorageManager.h"

#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QHostInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLinearGradient>
#include <QMetaObject>
#include <QMutexLocker>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmapCache>
#include <QRecursiveMutex>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QSysInfo>
#include <QTextDocument>
#include <QUrl>
#include <QUuid>
#include <QtMath>
#include <algorithm>
#include <atomic>
#include <functional>
#include <mutex>
#include <vector>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#include <jni.h>
#endif

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

bool isContentUri(const QString &path)
{
    return path.startsWith(QLatin1String("content://"), Qt::CaseInsensitive);
}

QRecursiveMutex &metaMutex()
{
    static QRecursiveMutex m;
    return m;
}

QByteArray trimIncompleteUtf8Tail(const QByteArray &raw)
{
    if (raw.isEmpty())
        return raw;
    int check = 0;
    const int n = raw.size();
    while (check < 4 && check < n && (static_cast<unsigned char>(raw.at(n - 1 - check)) & 0xC0) == 0x80)
        ++check;
    if (check == 0 && (static_cast<unsigned char>(raw.at(n - 1)) & 0x80) == 0)
        return raw;
    const int leadIdx = n - 1 - check;
    if (leadIdx < 0)
        return raw;
    const unsigned char lead = static_cast<unsigned char>(raw.at(leadIdx));
    int expectedSeqLen = 1;
    if ((lead & 0xE0) == 0xC0)
        expectedSeqLen = 2;
    else if ((lead & 0xF0) == 0xE0)
        expectedSeqLen = 3;
    else if ((lead & 0xF8) == 0xF0)
        expectedSeqLen = 4;
    if (check + 1 < expectedSeqLen)
        return raw.left(leadIdx);
    return raw;
}

QByteArray readBoundedBytes(QFile &f, qint64 maxBytes, bool *tooLargeOut)
{
    if (tooLargeOut)
        *tooLargeOut = false;
    QByteArray out;
    const qint64 hintSize = f.size();
    if (hintSize > maxBytes) {
        if (tooLargeOut)
            *tooLargeOut = true;
        return {};
    }
    if (hintSize > 0)
        out.reserve(static_cast<qsizetype>(qMin(hintSize, maxBytes)));

    constexpr qint64 kChunk = 64 * 1024;
    QByteArray chunk;
    chunk.resize(kChunk);
    while (true) {
        const qint64 remaining = maxBytes - out.size();
        const qint64 toRead = qMin(kChunk, remaining + 1);
        const qint64 n = f.read(chunk.data(), toRead);
        if (n <= 0)
            break;
        if (out.size() + n > maxBytes) {
            if (tooLargeOut)
                *tooLargeOut = true;
            return {};
        }
        out.append(chunk.constData(), static_cast<qsizetype>(n));
    }
    return out;
}

constexpr int kMaxHistorySnapshots = 20;
constexpr int kMaxPastedImageWidth = 1920;
constexpr qint64 kCardFullScanBytes = 256 * 1024;
constexpr qint64 kCardHeadBytes = 64 * 1024;
constexpr int kMaxPreviewLineChars = 240;

const QLatin1StringView kSettingsCustomRootKey("storage/customRootDir");
const QLatin1StringView kSettingsSafTreeUriKey("storage/safTreeUri");
const QLatin1StringView kSettingsSafDisplayPathKey("storage/safDisplayPath");
const QLatin1StringView kSettingsPromptShownKey("storage/locationPromptShown");

Qt::CaseSensitivity pathCaseSensitivity()
{
#ifdef Q_OS_WIN
    return Qt::CaseInsensitive;
#else
    return Qt::CaseSensitive;
#endif
}

bool pathsEqual(const QString &a, const QString &b)
{
    return QDir::cleanPath(a).compare(QDir::cleanPath(b), pathCaseSensitivity()) == 0;
}

bool pathsOverlap(const QString &a, const QString &b)
{
    QString ca = QDir::cleanPath(a);
    QString cb = QDir::cleanPath(b);
    if (ca.isEmpty() || cb.isEmpty())
        return false;
    if (ca.compare(cb, pathCaseSensitivity()) == 0)
        return true;
    const QString aPrefix = ca.endsWith(QLatin1Char('/')) ? ca : (ca + QLatin1Char('/'));
    const QString bPrefix = cb.endsWith(QLatin1Char('/')) ? cb : (cb + QLatin1Char('/'));
    return cb.startsWith(aPrefix, pathCaseSensitivity())
           || ca.startsWith(bPrefix, pathCaseSensitivity());
}

void mergeLayoutJsonFiles(const QString &srcJsonPath, const QString &dstJsonPath)
{
    if (!QFile::exists(dstJsonPath)) {
        QFile::copy(srcJsonPath, dstJsonPath);
        return;
    }
    QJsonObject sNotes;
    QJsonObject dRoot;
    {
        QFile sf(srcJsonPath);
        QFile df(dstJsonPath);
        if (!sf.open(QIODevice::ReadOnly) || !df.open(QIODevice::ReadOnly))
            return;
        sNotes = QJsonDocument::fromJson(sf.readAll()).object().value(QStringLiteral("notes")).toObject();
        dRoot = QJsonDocument::fromJson(df.readAll()).object();
    }
    QJsonObject dNotes = dRoot.value(QStringLiteral("notes")).toObject();
    bool changed = false;
    for (auto it = sNotes.begin(); it != sNotes.end(); ++it) {
        if (!dNotes.contains(it.key())) {
            dNotes.insert(it.key(), it.value());
            changed = true;
        }
    }
    if (!changed)
        return;
    dRoot[QStringLiteral("notes")] = dNotes;
    QSaveFile out(dstJsonPath);
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(dRoot).toJson(QJsonDocument::Indented));
        out.commit();
    }
}

bool mergeDirectoryRecursive(const QString &srcDirPath, const QString &dstDirPath)
{
    QDir srcDir(srcDirPath);
    if (!srcDir.exists())
        return true;
    if (!QDir().mkpath(dstDirPath))
        return false;

    const QFileInfoList entries = srcDir.entryInfoList(
        QDir::Files | QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot);
    for (const QFileInfo &fi : entries) {
        const QString name = fi.fileName();
        if (name.endsWith(QLatin1String(".tmp")) || name.endsWith(QLatin1Char('~')))
            continue;
        const QString srcItem = fi.absoluteFilePath();
        const QString dstItem = dstDirPath + QLatin1Char('/') + name;
        if (fi.isDir()) {
            if (!mergeDirectoryRecursive(srcItem, dstItem))
                return false;
        } else {
            if (name == QLatin1String("_layout.json")) {
                mergeLayoutJsonFiles(srcItem, dstItem);
            } else if (!QFile::exists(dstItem)) {
                QFile::copy(srcItem, dstItem);
            }
        }
    }
    return true;
}

#ifdef Q_OS_ANDROID
QString &activeSafLocalRoot()
{
    static QString s_root;
    return s_root;
}

void JNICALL onNativeSafFolderPicked(JNIEnv *env, jclass, jboolean ok, jstring treeUriJ, jstring displayPathJ)
{
    QString treeUri;
    QString displayPath;
    if (treeUriJ) {
        const char *utf = env->GetStringUTFChars(treeUriJ, nullptr);
        if (utf) {
            treeUri = QString::fromUtf8(utf);
            env->ReleaseStringUTFChars(treeUriJ, utf);
        }
    }
    if (displayPathJ) {
        const char *utf = env->GetStringUTFChars(displayPathJ, nullptr);
        if (utf) {
            displayPath = QString::fromUtf8(utf);
            env->ReleaseStringUTFChars(displayPathJ, utf);
        }
    }
    const bool pickedOk = (ok != JNI_FALSE);
    QMetaObject::invokeMethod(StorageEvents::instance(), [pickedOk, treeUri, displayPath]() {
        if (pickedOk && !treeUri.isEmpty()) {
            const QString niceDisp = displayPath.isEmpty() ? treeUri : displayPath;
            QSettings settings;
            settings.setValue(kSettingsSafTreeUriKey, treeUri);
            settings.setValue(kSettingsSafDisplayPathKey, niceDisp);
            settings.setValue(kSettingsPromptShownKey, true);
            settings.sync();

            QString localRoot;
            {
                QMutexLocker locker(&metaMutex());
                localRoot = activeSafLocalRoot();
            }
            if (!localRoot.isEmpty()) {
                QJniObject ctx = QNativeInterface::QAndroidApplication::context();
                if (ctx.isValid()) {
                    QJniObject uriObj = QJniObject::fromString(treeUri);
                    QJniObject rootObj = QJniObject::fromString(localRoot);
                    QJniObject::callStaticMethod<void>(
                        "top/rdu/stzr/projectnote/ProjectNoteActivity",
                        "safQueueSync",
                        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Z)V",
                        ctx.object<jobject>(),
                        uriObj.object<jstring>(),
                        rootObj.object<jstring>(),
                        jboolean(JNI_TRUE));
                }
            }
            emit StorageEvents::instance()->safFolderPickFinished(true, treeUri, niceDisp, QString());
            return;
        }

        QString errMsg;
        if (displayPath == QLatin1String("__NO_PICKER__"))
            errMsg = QStringLiteral("当前设备未提供系统文件夹选择器");
        else if (displayPath == QLatin1String("__NO_ACTIVITY__"))
            errMsg = QStringLiteral("暂时无法调起系统文件夹选择器，请稍后重试");
        emit StorageEvents::instance()->safFolderPickFinished(false, QString(), QString(), errMsg);
    }, Qt::QueuedConnection);
}

void JNICALL onNativeSafSyncCompleted(JNIEnv *env, jclass, jboolean ok, jboolean dataChanged, jstring msgJ)
{
    QString msg;
    if (msgJ) {
        const char *utf = env->GetStringUTFChars(msgJ, nullptr);
        if (utf) {
            msg = QString::fromUtf8(utf);
            env->ReleaseStringUTFChars(msgJ, utf);
        }
    }
    const bool syncOk = (ok != JNI_FALSE);
    const bool changed = (dataChanged != JNI_FALSE);
    QMetaObject::invokeMethod(StorageEvents::instance(), [syncOk, changed, msg]() {
        emit StorageEvents::instance()->safSyncFinished(syncOk, changed, msg);
    }, Qt::QueuedConnection);
}

void ensureAndroidSafNativesRegistered()
{
    static std::once_flag once;
    std::call_once(once, []() {
        QJniEnvironment env;
        env.registerNativeMethods(
            "top/rdu/stzr/projectnote/ProjectNoteActivity",
            {
                {"nativeOnSafFolderPicked",
                 "(ZLjava/lang/String;Ljava/lang/String;)V",
                 reinterpret_cast<void *>(onNativeSafFolderPicked)},
                {"nativeOnSafSyncCompleted",
                 "(ZZLjava/lang/String;)V",
                 reinterpret_cast<void *>(onNativeSafSyncCompleted)}
            });
    });
}
#endif

} // namespace

StorageEvents *StorageEvents::instance()
{
    static StorageEvents s_instance;
    return &s_instance;
}

StorageEvents::StorageEvents(QObject *parent)
    : QObject(parent)
{
}

StorageManager::StorageManager(const QString &overrideRoot)
{
    const QString trimmed = overrideRoot.trimmed();
    if (!trimmed.isEmpty()) {
        m_hasOverrideRoot = true;
        m_allowSafMirror = false;
        m_rootDir = QDir::cleanPath(trimmed);
    } else {
        m_hasOverrideRoot = false;
        m_allowSafMirror = true;
#ifdef Q_OS_ANDROID
        m_rootDir = defaultRootDir();
        {
            QMutexLocker locker(&metaMutex());
            activeSafLocalRoot() = m_rootDir;
        }
#else
        const QString custom = configuredCustomRootDir();
        if (!custom.isEmpty() && QDir().mkpath(custom) && QFileInfo(custom).isDir())
            m_rootDir = custom;
        else
            m_rootDir = defaultRootDir();
#endif
    }
    ensureBaseStructure();
}

QString StorageManager::defaultRootDir()
{
#ifdef Q_OS_ANDROID
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir::cleanPath(base + QStringLiteral("/StickyNotes"));
#else
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QDir::cleanPath(docs + QStringLiteral("/ProjectNote/StickyNotes"));
#endif
}

QString StorageManager::configuredCustomRootDir()
{
#ifdef Q_OS_ANDROID
    return QString();
#else
    QSettings settings;
    return QDir::cleanPath(settings.value(kSettingsCustomRootKey).toString().trimmed());
#endif
}

bool StorageManager::isUsingCustomStorage() const
{
    if (m_hasOverrideRoot)
        return false;
#ifdef Q_OS_ANDROID
    return isAndroidSafLinked();
#else
    return !pathsEqual(m_rootDir, defaultRootDir());
#endif
}

bool StorageManager::hasAcknowledgedStoragePrompt()
{
    QSettings settings;
    return settings.value(kSettingsPromptShownKey, false).toBool();
}

void StorageManager::setAcknowledgedStoragePrompt(bool acknowledged)
{
    QSettings settings;
    settings.setValue(kSettingsPromptShownKey, acknowledged);
    settings.sync();
}

QString StorageManager::displayStorageLocation() const
{
#ifdef Q_OS_ANDROID
    if (!m_hasOverrideRoot && isAndroidSafLinked()) {
        const QString disp = androidSafDisplayPath();
        return disp.isEmpty() ? androidSafTreeUri() : disp;
    }
#endif
    return QDir::toNativeSeparators(m_rootDir);
}

bool StorageManager::switchRootDirectory(const QString &targetDir,
                                         bool resetToDefault,
                                         QString *outError)
{
    const QString dest = resetToDefault ? defaultRootDir() : QDir::cleanPath(targetDir.trimmed());
    if (dest.isEmpty()) {
        if (outError)
            *outError = QStringLiteral("请选择有效的存储文件夹");
        return false;
    }

    if (pathsEqual(dest, m_rootDir)) {
        if (!m_hasOverrideRoot && resetToDefault) {
            QSettings settings;
            settings.remove(kSettingsCustomRootKey);
            settings.sync();
        }
        return true;
    }

    if (pathsOverlap(dest, m_rootDir)) {
        if (outError)
            *outError = QStringLiteral("不能选择当前数据目录的父目录或子目录，避免文件嵌套复制");
        return false;
    }

    if (!QDir().mkpath(dest) || !QFileInfo(dest).isDir()) {
        if (outError)
            *outError = QStringLiteral("无法创建目标存储目录，请检查文件夹权限");
        return false;
    }

    const QString probePath = dest + QStringLiteral("/.projectnote_write_probe_")
                              + QUuid::createUuid().toString(QUuid::Id128).left(8);
    {
        QFile probe(probePath);
        if (!probe.open(QIODevice::WriteOnly)) {
            if (outError)
                *outError = QStringLiteral("目标文件夹不可写，请选择有写入权限的目录");
            return false;
        }
        probe.write("ok");
        probe.close();
        probe.remove();
    }

    {
        QMutexLocker locker(&metaMutex());
        if (!mergeDirectoryRecursive(m_rootDir, dest)) {
            if (outError)
                *outError = QStringLiteral("迁移现有便签数据到新目录时失败");
            return false;
        }
        m_rootDir = dest;
        if (!m_hasOverrideRoot) {
            QSettings settings;
            if (resetToDefault || pathsEqual(dest, defaultRootDir()))
                settings.remove(kSettingsCustomRootKey);
            else
                settings.setValue(kSettingsCustomRootKey, m_rootDir);
            settings.setValue(kSettingsPromptShownKey, true);
            settings.sync();
        }
    }

    ensureBaseStructure();
    return true;
}

QString StorageManager::androidSafTreeUri()
{
#ifdef Q_OS_ANDROID
    QSettings settings;
    return settings.value(kSettingsSafTreeUriKey).toString().trimmed();
#else
    return QString();
#endif
}

QString StorageManager::androidSafDisplayPath()
{
#ifdef Q_OS_ANDROID
    QSettings settings;
    return settings.value(kSettingsSafDisplayPathKey).toString().trimmed();
#else
    return QString();
#endif
}

bool StorageManager::isAndroidSafLinked() const
{
    if (m_hasOverrideRoot || !m_allowSafMirror)
        return false;
    return !androidSafTreeUri().isEmpty();
}

bool StorageManager::requestAndroidSafFolderPicker() const
{
    if (m_hasOverrideRoot || !m_allowSafMirror)
        return false;
#ifdef Q_OS_ANDROID
    ensureAndroidSafNativesRegistered();
    {
        QMutexLocker locker(&metaMutex());
        activeSafLocalRoot() = m_rootDir;
    }
    QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid())
        return false;
    QJniObject::callStaticMethod<void>(
        "top/rdu/stzr/projectnote/ProjectNoteActivity",
        "pickStorageFolder",
        "(Landroid/content/Context;)V",
        ctx.object<jobject>());
    return true;
#else
    return false;
#endif
}

void StorageManager::resetAndroidSafFolder() const
{
    if (m_hasOverrideRoot)
        return;
#ifdef Q_OS_ANDROID
    QSettings settings;
    settings.remove(kSettingsSafTreeUriKey);
    settings.remove(kSettingsSafDisplayPathKey);
    settings.sync();
    QJniObject::callStaticMethod<void>(
        "top/rdu/stzr/projectnote/ProjectNoteActivity",
        "safClearCache",
        "()V");
#endif
}

void StorageManager::startAndroidSafStartupSync() const
{
    if (m_hasOverrideRoot || !m_allowSafMirror)
        return;
#ifdef Q_OS_ANDROID
    ensureAndroidSafNativesRegistered();
    const QString uri = androidSafTreeUri();
    if (uri.isEmpty())
        return;
    QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid())
        return;
    QJniObject uriObj = QJniObject::fromString(uri);
    const jboolean hasPerm = QJniObject::callStaticMethod<jboolean>(
        "top/rdu/stzr/projectnote/ProjectNoteActivity",
        "safHasPermission",
        "(Landroid/content/Context;Ljava/lang/String;)Z",
        ctx.object<jobject>(),
        uriObj.object<jstring>());
    if (hasPerm == JNI_FALSE) {
        resetAndroidSafFolder();
        emit StorageEvents::instance()->safSyncFinished(
            false, false, QStringLiteral("外部文件夹授权已失效，已安全切回默认存储位置"));
        return;
    }
    startAndroidSafSync(false);
#endif
}

void StorageManager::startAndroidSafSync(bool isInitialLink) const
{
    if (m_hasOverrideRoot || !m_allowSafMirror)
        return;
#ifdef Q_OS_ANDROID
    ensureAndroidSafNativesRegistered();
    const QString uri = androidSafTreeUri();
    if (uri.isEmpty())
        return;
    QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid())
        return;
    {
        QMutexLocker locker(&metaMutex());
        activeSafLocalRoot() = m_rootDir;
    }
    QJniObject uriObj = QJniObject::fromString(uri);
    QJniObject rootObj = QJniObject::fromString(m_rootDir);
    QJniObject::callStaticMethod<void>(
        "top/rdu/stzr/projectnote/ProjectNoteActivity",
        "safQueueSync",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Z)V",
        ctx.object<jobject>(),
        uriObj.object<jstring>(),
        rootObj.object<jstring>(),
        jboolean(isInitialLink ? JNI_TRUE : JNI_FALSE));
#else
    Q_UNUSED(isInitialLink);
#endif
}

bool StorageManager::canUseAndroidSafMirror() const
{
#ifdef Q_OS_ANDROID
    return !m_hasOverrideRoot && m_allowSafMirror && !androidSafTreeUri().isEmpty();
#else
    return false;
#endif
}

void StorageManager::safNotifyPutRel(const QString &relPath) const
{
#ifdef Q_OS_ANDROID
    if (!canUseAndroidSafMirror() || relPath.isEmpty())
        return;
    const QString uri = androidSafTreeUri();
    QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid())
        return;
    QJniObject uriObj = QJniObject::fromString(uri);
    QJniObject rootObj = QJniObject::fromString(m_rootDir);
    QJniObject relObj = QJniObject::fromString(relPath);
    QJniObject::callStaticMethod<void>(
        "top/rdu/stzr/projectnote/ProjectNoteActivity",
        "safQueuePutFile",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V",
        ctx.object<jobject>(),
        uriObj.object<jstring>(),
        rootObj.object<jstring>(),
        relObj.object<jstring>());
#else
    Q_UNUSED(relPath);
#endif
}

void StorageManager::safNotifyEnsureDir(const QString &relDir) const
{
#ifdef Q_OS_ANDROID
    if (!canUseAndroidSafMirror() || relDir.isEmpty())
        return;
    const QString uri = androidSafTreeUri();
    QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid())
        return;
    QJniObject uriObj = QJniObject::fromString(uri);
    QJniObject relObj = QJniObject::fromString(relDir);
    QJniObject::callStaticMethod<void>(
        "top/rdu/stzr/projectnote/ProjectNoteActivity",
        "safQueueEnsureDir",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)V",
        ctx.object<jobject>(),
        uriObj.object<jstring>(),
        relObj.object<jstring>());
#else
    Q_UNUSED(relDir);
#endif
}

void StorageManager::safNotifyDeleteRel(const QString &relPath) const
{
#ifdef Q_OS_ANDROID
    if (!canUseAndroidSafMirror() || relPath.isEmpty())
        return;
    const QString uri = androidSafTreeUri();
    QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid())
        return;
    QJniObject uriObj = QJniObject::fromString(uri);
    QJniObject rootObj = QJniObject::fromString(m_rootDir);
    QJniObject relObj = QJniObject::fromString(relPath);
    QJniObject::callStaticMethod<void>(
        "top/rdu/stzr/projectnote/ProjectNoteActivity",
        "safQueueDeletePath",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V",
        ctx.object<jobject>(),
        uriObj.object<jstring>(),
        rootObj.object<jstring>(),
        relObj.object<jstring>());
#else
    Q_UNUSED(relPath);
#endif
}

void StorageManager::safNotifyRenameProject(const QString &oldProj, const QString &newProj) const
{
#ifdef Q_OS_ANDROID
    if (!canUseAndroidSafMirror() || oldProj.isEmpty() || newProj.isEmpty())
        return;
    const QString uri = androidSafTreeUri();
    QJniObject ctx = QNativeInterface::QAndroidApplication::context();
    if (!ctx.isValid())
        return;
    QJniObject uriObj = QJniObject::fromString(uri);
    QJniObject rootObj = QJniObject::fromString(m_rootDir);
    QJniObject oldObj = QJniObject::fromString(oldProj);
    QJniObject newObj = QJniObject::fromString(newProj);
    QJniObject::callStaticMethod<void>(
        "top/rdu/stzr/projectnote/ProjectNoteActivity",
        "safQueueRenameProject",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V",
        ctx.object<jobject>(),
        uriObj.object<jstring>(),
        rootObj.object<jstring>(),
        oldObj.object<jstring>(),
        newObj.object<jstring>());
#else
    Q_UNUSED(oldProj);
    Q_UNUSED(newProj);
#endif
}

QString StorageManager::assetsDir() const
{
    return m_rootDir + QStringLiteral("/assets");
}

QString StorageManager::projectsDir() const
{
    return m_rootDir + QStringLiteral("/projects");
}

QString StorageManager::historyDir() const
{
    return m_rootDir + QStringLiteral("/.history");
}

void StorageManager::ensureBaseStructure()
{
    QDir().mkpath(assetsDir());
    QDir().mkpath(projectsDir());
    QDir().mkpath(historyDir());

    // Ensure a persistent deviceId exists in _state.json
    QJsonObject state = readStateObject();
    bool stateDirty = false;
    if (state.value(QStringLiteral("deviceId")).toString().isEmpty()) {
        state[QStringLiteral("deviceId")] = QUuid::createUuid().toString(QUuid::Id128).left(16);
        stateDirty = true;
    }
    if (state.value(QStringLiteral("deviceName")).toString().isEmpty()) {
        QString host = QHostInfo::localHostName().trimmed();
#ifdef Q_OS_ANDROID
        if (host.isEmpty() || host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0) {
            host = QSysInfo::prettyProductName().trimmed();
            if (host.isEmpty())
                host = QStringLiteral("项目便签-Android");
        }
#endif
        state[QStringLiteral("deviceName")] = host.isEmpty() ? QStringLiteral("项目便签-PC") : host;
        stateDirty = true;
    }

    QDir pDir(projectsDir());
    const QStringList existing = pDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (existing.isEmpty()) {
        const QString defaultProj = QStringLiteral("项目便签");
        createProject(defaultProj);

        QString demoAssetRel;
        QFile resImg(QStringLiteral(":/demo/940edd29b9b6a00f.png"));
        if (resImg.open(QIODevice::ReadOnly)) {
            const QByteArray bytes = resImg.readAll();
            if (saveAssetBytesIfMissing(QStringLiteral("940edd29b9b6a00f.png"), bytes))
                demoAssetRel = QStringLiteral("assets/940edd29b9b6a00f.png");
        }

        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QString starter = QStringLiteral(
            "# 欢迎使用项目便签\n\n"
            "呀呼~ 欢迎来到你的专属灵感小窝！\n"
            "去左上角点一点当前分组，就能新建、切换或重命名你的项目分组啦~\n"
            "也可以在右上角打开加密同步系统，把电脑和手机的便签乖乖同步到一起哟！\n\n"
            "- [ ] 点一点左上角分组胶囊，建一个自己的小项目吧\n"
            "- [ ] 点击待办小方框，直接在卡片上就能轻松勾选完成呢\n"
            "- [ ] 支持 **Markdown 高亮**、图片贴图、`[[双链]]` 与历史版本回滚\n"
            "- [x] 已经为你放好可爱的欢迎封面图啦~\n");
        if (!demoAssetRel.isEmpty())
            starter += QStringLiteral("\n![欢迎封面](%1)\n").arg(demoAssetRel);

        writeNote(defaultProj, QStringLiteral("note_welcome"), starter, now);
        saveSnapshotIfChanged(QStringLiteral("note_welcome"), starter, QStringLiteral("初始化欢迎便签"));

        state[QStringLiteral("currentProject")] = defaultProj;
        stateDirty = true;
    }

    if (stateDirty)
        writeStateObject(state);
}

QJsonObject StorageManager::readStateObject() const
{
    QMutexLocker locker(&metaMutex());
    QFile f(m_rootDir + QStringLiteral("/_state.json"));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

bool StorageManager::writeStateObject(const QJsonObject &obj) const
{
    QMutexLocker locker(&metaMutex());
    QSaveFile f(m_rootDir + QStringLiteral("/_state.json"));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    if (!f.commit())
        return false;
    safNotifyPutRel(QStringLiteral("_state.json"));
    return true;
}

QString StorageManager::sanitizeName(const QString &raw)
{
    QString name = raw.trimmed();
    static const QRegularExpression invalidChars(QStringLiteral("[\\\\/:*?\"<>|]"));
    name.remove(invalidChars);
    name.remove(QStringLiteral(".."));
    return name.trimmed();
}

QStringList StorageManager::listProjects() const
{
    QDir pDir(projectsDir());
    QStringList dirs = pDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    if (dirs.isEmpty()) {
        QDir().mkpath(projectsDir() + QStringLiteral("/项目便签"));
        dirs << QStringLiteral("项目便签");
    }
    return dirs;
}

QString StorageManager::currentProject() const
{
    const QString chosen = readStateObject().value(QStringLiteral("currentProject")).toString();
    const QStringList projects = listProjects();
    if (!chosen.isEmpty() && projects.contains(chosen))
        return chosen;
    return projects.first();
}

void StorageManager::setCurrentProject(const QString &project) const
{
    QMutexLocker locker(&metaMutex());
    const QString clean = sanitizeName(project);
    if (clean.isEmpty())
        return;
    QJsonObject obj = readStateObject();
    obj[QStringLiteral("currentProject")] = clean;
    writeStateObject(obj);
}

bool StorageManager::darkBoardMode() const
{
    return readStateObject().value(QStringLiteral("darkBoard")).toBool(false);
}

void StorageManager::setDarkBoardMode(bool dark) const
{
    QMutexLocker locker(&metaMutex());
    QJsonObject obj = readStateObject();
    obj[QStringLiteral("darkBoard")] = dark;
    obj[QStringLiteral("themeMode")] = dark ? 1 : 0;
    writeStateObject(obj);
}

int StorageManager::themeMode() const
{
    const QJsonObject obj = readStateObject();
    if (obj.contains(QStringLiteral("themeMode")))
        return qBound(0, obj.value(QStringLiteral("themeMode")).toInt(0), 2);
    return obj.value(QStringLiteral("darkBoard")).toBool(false) ? 1 : 0;
}

void StorageManager::setThemeMode(int mode) const
{
    QMutexLocker locker(&metaMutex());
    const int clamped = qBound(0, mode, 2);
    QJsonObject obj = readStateObject();
    obj[QStringLiteral("themeMode")] = clamped;
    obj[QStringLiteral("darkBoard")] = (clamped == 1);
    writeStateObject(obj);
}

int StorageManager::paletteIndex() const
{
    return readStateObject().value(QStringLiteral("accentIndex")).toInt(1);
}

void StorageManager::setPaletteIndex(int idx) const
{
    QMutexLocker locker(&metaMutex());
    QJsonObject obj = readStateObject();
    obj[QStringLiteral("accentIndex")] = idx;
    writeStateObject(obj);
}

QString StorageManager::accentHex() const
{
    return readStateObject().value(QStringLiteral("accentHex")).toString();
}

void StorageManager::setAccentHex(const QString &hex) const
{
    QMutexLocker locker(&metaMutex());
    const QColor c(hex);
    if (!c.isValid())
        return;
    QJsonObject obj = readStateObject();
    obj[QStringLiteral("accentHex")] = c.name().toUpper();
    writeStateObject(obj);
}

bool StorageManager::syncEnabled() const
{
    return readStateObject().value(QStringLiteral("syncEnabled")).toBool(false);
}

void StorageManager::setSyncEnabled(bool enabled) const
{
    QMutexLocker locker(&metaMutex());
    QJsonObject obj = readStateObject();
    obj[QStringLiteral("syncEnabled")] = enabled;
    writeStateObject(obj);
}

QString StorageManager::syncPassword() const
{
    return readStateObject().value(QStringLiteral("syncPassword")).toString();
}

void StorageManager::setSyncPassword(const QString &password) const
{
    QMutexLocker locker(&metaMutex());
    QJsonObject obj = readStateObject();
    obj[QStringLiteral("syncPassword")] = password;
    writeStateObject(obj);
}

QString StorageManager::deviceId() const
{
    QMutexLocker locker(&metaMutex());
    QString id = readStateObject().value(QStringLiteral("deviceId")).toString();
    if (id.isEmpty()) {
        id = QUuid::createUuid().toString(QUuid::Id128).left(16);
        QJsonObject obj = readStateObject();
        obj[QStringLiteral("deviceId")] = id;
        writeStateObject(obj);
    }
    return id;
}

QString StorageManager::deviceName() const
{
    QString name = readStateObject().value(QStringLiteral("deviceName")).toString();
    if (name.isEmpty()) {
        const QString host = QHostInfo::localHostName().trimmed();
        name = host.isEmpty() ? QStringLiteral("项目便签-PC") : host;
    }
    return name;
}

void StorageManager::setDeviceName(const QString &name) const
{
    QMutexLocker locker(&metaMutex());
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return;
    QJsonObject obj = readStateObject();
    obj[QStringLiteral("deviceName")] = trimmed;
    writeStateObject(obj);
}

bool StorageManager::webSyncEnabled() const
{
    return readStateObject().value(QStringLiteral("webSyncEnabled")).toBool(false);
}

void StorageManager::setWebSyncEnabled(bool enabled) const
{
    QMutexLocker locker(&metaMutex());
    QJsonObject obj = readStateObject();
    obj[QStringLiteral("webSyncEnabled")] = enabled;
    writeStateObject(obj);
}

QString StorageManager::webSyncUrl() const
{
    return readStateObject().value(QStringLiteral("webSyncUrl")).toString().trimmed();
}

void StorageManager::setWebSyncUrl(const QString &url) const
{
    QMutexLocker locker(&metaMutex());
    QJsonObject obj = readStateObject();
    obj[QStringLiteral("webSyncUrl")] = url.trimmed();
    writeStateObject(obj);
}

QString StorageManager::webSyncPassword() const
{
    return readStateObject().value(QStringLiteral("webSyncPassword")).toString();
}

void StorageManager::setWebSyncPassword(const QString &password) const
{
    QMutexLocker locker(&metaMutex());
    QJsonObject obj = readStateObject();
    obj[QStringLiteral("webSyncPassword")] = password;
    writeStateObject(obj);
}

bool StorageManager::createProject(const QString &project) const
{
    QMutexLocker locker(&metaMutex());
    const QString clean = sanitizeName(project);
    if (clean.isEmpty())
        return false;
    if (!QDir().mkpath(projectsDir() + QLatin1Char('/') + clean))
        return false;
    safNotifyEnsureDir(QStringLiteral("projects/") + clean);
    const qint64 touchMs = qMax(projectTombstoneMs(clean) + 1, QDateTime::currentMSecsSinceEpoch());
    clearProjectTombstone(clean);
    recordProjectTouch(clean, touchMs);
    return true;
}

bool StorageManager::renameProject(const QString &oldProject,
                                   const QString &newProject,
                                   QStringList *movedNoteIdsOut,
                                   qint64 *renamedMsOut) const
{
    QMutexLocker locker(&metaMutex());
    const QString oldClean = sanitizeName(oldProject);
    const QString newClean = sanitizeName(newProject);
    if (oldClean.isEmpty() || newClean.isEmpty() || oldClean == newClean)
        return false;

    const QStringList projects = listProjects();
    if (!projects.contains(oldClean) || projects.contains(newClean))
        return false;

    const bool caseOnly = (oldClean.compare(newClean, Qt::CaseInsensitive) == 0);
    const QString oldPath = projectsDir() + QLatin1Char('/') + oldClean;
    const QString newPath = projectsDir() + QLatin1Char('/') + newClean;
    if (!caseOnly && QDir(newPath).exists())
        return false;

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 ts = qMax(now, qMax(latestProjectActivityMs(oldClean) + 1, projectTombstoneMs(newClean) + 1));
    const qint64 noteTs = ts + 1;
    const QList<NoteInfo> notes = listNotes(oldClean);

    QDir rootProjects(projectsDir());
    if (caseOnly) {
        const QString tmpPath = projectsDir() + QStringLiteral("/.__rename_")
                                + QUuid::createUuid().toString(QUuid::Id128).left(8);
        if (!rootProjects.rename(oldPath, tmpPath))
            return false;
        if (!rootProjects.rename(tmpPath, newPath)) {
            rootProjects.rename(tmpPath, oldPath);
            return false;
        }
    } else {
        if (!rootProjects.rename(oldPath, newPath))
            return false;
    }
    safNotifyRenameProject(oldClean, newClean);

    QHash<QString, NoteLayout> layouts = loadLayout(newClean);
    for (const NoteInfo &ni : notes) {
        NoteLayout nl = layouts.value(ni.id);
        nl.updatedMs = qMax(nl.updatedMs + 1, noteTs);
        layouts.insert(ni.id, nl);
        recordTombstone(oldClean, ni.id, ts);
        clearTombstone(newClean, ni.id);
        if (movedNoteIdsOut)
            movedNoteIdsOut->append(ni.id);
    }
    if (!layouts.isEmpty())
        saveLayout(newClean, layouts);

    clearProjectTouch(oldClean);
    recordProjectTombstone(oldClean, ts);
    clearProjectTombstone(newClean);
    recordProjectTouch(newClean, noteTs);

    const QString cur = readStateObject().value(QStringLiteral("currentProject")).toString();
    if (cur == oldClean)
        setCurrentProject(newClean);
    if (renamedMsOut)
        *renamedMsOut = ts;
    return true;
}

bool StorageManager::deleteProject(const QString &project,
                                   qint64 explicitDeletedMs,
                                   QStringList *deletedNoteIdsOut) const
{
    QMutexLocker locker(&metaMutex());
    const QString clean = sanitizeName(project);
    if (clean.isEmpty())
        return false;

    const QStringList projects = listProjects();
    if (!projects.contains(clean) || projects.size() <= 1)
        return false;

    const QString projPath = projectsDir() + QLatin1Char('/') + clean;
    const QList<NoteInfo> notes = listNotes(clean);
    const qint64 ts = explicitDeletedMs > 0 ? explicitDeletedMs : QDateTime::currentMSecsSinceEpoch();

    for (const NoteInfo &ni : notes) {
        QDir hDir(historyDirForNote(ni.id));
        if (hDir.exists() && hDir.removeRecursively())
            safNotifyDeleteRel(QStringLiteral(".history/") + ni.id);
        recordTombstone(clean, ni.id, ts);
        if (deletedNoteIdsOut)
            deletedNoteIdsOut->append(ni.id);
    }

    QDir dir(projPath);
    if (dir.exists() && !dir.removeRecursively())
        return false;
    safNotifyDeleteRel(QStringLiteral("projects/") + clean);

    clearProjectTouch(clean);
    recordProjectTombstone(clean, ts);

    const QStringList remaining = listProjects();
    const QString cur = readStateObject().value(QStringLiteral("currentProject")).toString();
    if (!remaining.isEmpty() && (cur == clean || !remaining.contains(cur)))
        setCurrentProject(remaining.first());

    return true;
}

int StorageManager::projectNoteCount(const QString &project) const
{
    const QDir dir(projectsDir() + QLatin1Char('/') + sanitizeName(project));
    if (!dir.exists())
        return 0;
    return dir.entryList(QStringList{QStringLiteral("*.md")}, QDir::Files).size();
}

QHash<QString, NoteLayout> StorageManager::loadLayout(const QString &project) const
{
    QMutexLocker locker(&metaMutex());
    QHash<QString, NoteLayout> result;
    const QString cleanProj = sanitizeName(project);
    const QString layoutPath = projectsDir() + QLatin1Char('/') + cleanProj + QStringLiteral("/_layout.json");
    QFile f(layoutPath);
    if (!f.open(QIODevice::ReadOnly))
        return result;

    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    const QJsonObject notesObj = root.value(QStringLiteral("notes")).toObject();
    for (auto it = notesObj.begin(); it != notesObj.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        NoteLayout nl;
        nl.x = o.value(QStringLiteral("x")).toInt(-1);
        nl.y = o.value(QStringLiteral("y")).toInt(-1);
        nl.width = qMax(240, o.value(QStringLiteral("w")).toInt(320));
        nl.height = qMax(200, o.value(QStringLiteral("h")).toInt(340));
        nl.theme = o.value(QStringLiteral("theme")).toString(QStringLiteral("default"));
        nl.open = o.value(QStringLiteral("open")).toBool(true);
        nl.alwaysOnTop = o.value(QStringLiteral("alwaysOnTop")).toBool(false);
        nl.pinned = o.value(QStringLiteral("pinned")).toBool(false);
        nl.updatedMs = static_cast<qint64>(o.value(QStringLiteral("updatedMs")).toDouble(0));
        result.insert(it.key(), nl);
    }
    return result;
}

bool StorageManager::saveLayout(const QString &project, const QHash<QString, NoteLayout> &layouts) const
{
    QMutexLocker locker(&metaMutex());
    const QString cleanProj = sanitizeName(project);
    if (cleanProj.isEmpty())
        return false;
    const QString dirPath = projectsDir() + QLatin1Char('/') + cleanProj;
    QDir().mkpath(dirPath);

    QJsonObject notesObj;
    for (auto it = layouts.begin(); it != layouts.end(); ++it) {
        const NoteLayout &nl = it.value();
        QJsonObject o;
        o[QStringLiteral("x")] = nl.x;
        o[QStringLiteral("y")] = nl.y;
        o[QStringLiteral("w")] = nl.width;
        o[QStringLiteral("h")] = nl.height;
        o[QStringLiteral("theme")] = nl.theme;
        o[QStringLiteral("open")] = nl.open;
        o[QStringLiteral("alwaysOnTop")] = nl.alwaysOnTop;
        o[QStringLiteral("pinned")] = nl.pinned;
        o[QStringLiteral("updatedMs")] = static_cast<double>(nl.updatedMs);
        notesObj.insert(it.key(), o);
    }

    QJsonObject root;
    root[QStringLiteral("notes")] = notesObj;

    QSaveFile f(dirPath + QStringLiteral("/_layout.json"));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!f.commit())
        return false;
    safNotifyPutRel(QStringLiteral("projects/") + cleanProj + QStringLiteral("/_layout.json"));
    return true;
}

bool StorageManager::setNotePinned(const QString &project, const QString &noteId, bool pinned) const
{
    QMutexLocker locker(&metaMutex());
    QHash<QString, NoteLayout> layouts = loadLayout(project);
    NoteLayout nl = layouts.value(noteId);
    nl.pinned = pinned;
    nl.updatedMs = QDateTime::currentMSecsSinceEpoch();
    layouts.insert(noteId, nl);
    return saveLayout(project, layouts);
}

bool StorageManager::isNotePinned(const QString &project, const QString &noteId) const
{
    return loadLayout(project).value(noteId).pinned;
}

qint64 StorageManager::noteUpdatedMs(const QString &project, const QString &noteId) const
{
    const NoteLayout nl = loadLayout(project).value(noteId);
    if (nl.updatedMs > 0)
        return nl.updatedMs;
    const QFileInfo fi(noteFilePath(project, noteId));
    return fi.exists() ? fi.lastModified().toMSecsSinceEpoch() : 0;
}

QList<NoteInfo> StorageManager::listNotes(const QString &project) const
{
    QList<NoteInfo> list;
    const QString cleanProj = sanitizeName(project);
    QDir dir(projectsDir() + QLatin1Char('/') + cleanProj);
    const QFileInfoList files = dir.entryInfoList(QStringList{QStringLiteral("*.md")}, QDir::Files, QDir::Name);
    list.reserve(files.size());
    for (const QFileInfo &fi : files) {
        NoteInfo info;
        info.id = fi.completeBaseName();
        info.project = cleanProj;
        info.filePath = fi.absoluteFilePath();
        const QString head = readNoteHead(cleanProj, info.id, 4096);
        info.title = extractTitle(head, info.id);
        list.append(info);
    }
    return list;
}

QString StorageManager::cleanPreviewText(const QString &line)
{
    QString out = line.left(kMaxPreviewLineChars).trimmed();
    out.remove(QStringLiteral("**"));
    out.remove(QLatin1Char('`'));
    if (out.startsWith(QLatin1Char('>')))
        out = out.mid(1).trimmed();
    return out;
}

QList<NoteCardData> StorageManager::listNoteCards(const QString &project) const
{
    const QString cleanProj = sanitizeName(project);
    const QHash<QString, NoteLayout> layouts = loadLayout(cleanProj);
    QDir dir(projectsDir() + QLatin1Char('/') + cleanProj);
    const QFileInfoList files = dir.entryInfoList(QStringList{QStringLiteral("*.md")}, QDir::Files, QDir::Name);

    static const QRegularExpression imgRx(QStringLiteral("!\\[[^\\]]*\\]\\(([^)\\s]+)(?:\\s+\"[^\"]*\")?\\)"));
    static const QRegularExpression todoRx(QStringLiteral("^\\s*[-*+]\\s+\\[([\\sxX])\\]\\s*(.*)$"));
    static const QRegularExpression wikiRx(QStringLiteral("\\[\\[([^\\]\\n]+)\\]\\]"));

    QList<NoteCardData> cards;
    cards.reserve(files.size());
    QList<QStringList> wikiTargetsPerCard;
    wikiTargetsPerCard.reserve(files.size());
    QStringList fullTitles;
    fullTitles.reserve(files.size());

    for (const QFileInfo &fi : files) {
        NoteCardData card;
        card.id = fi.completeBaseName();
        card.project = cleanProj;
        const bool isLargeFile = (fi.size() > kCardFullScanBytes);
        const QString content = isLargeFile
                                    ? readNoteHead(cleanProj, card.id, kCardHeadBytes)
                                    : readNote(cleanProj, card.id);
        const QString headSlice = content.left(4096);
        const QString fullHeading = splitTitleAndBody(headSlice).first;
        card.title = extractTitle(headSlice, card.id);
        fullTitles.append(fullHeading.isEmpty() ? card.title : fullHeading);

        const NoteLayout nl = layouts.value(card.id);
        card.isPinned = nl.pinned;
        const qint64 diskMs = fi.lastModified().toMSecsSinceEpoch();
        card.modifiedMs = nl.updatedMs > 0 ? nl.updatedMs : diskMs;
        const QDateTime dt = QDateTime::fromMSecsSinceEpoch(card.modifiedMs);
        card.timeStr = dt.toString(QStringLiteral("MM/dd HH:mm"));
        card.fullTimeStr = dt.toString(QStringLiteral("yyyy/MM/dd HH:mm"));

        if (content.contains(QLatin1String("!["))) {
            for (auto it = imgRx.globalMatch(content); it.hasNext();) {
                const QString rel = it.next().captured(1);
                const QString abs = resolveAssetPath(rel);
                if (!abs.isEmpty() && QFileInfo::exists(abs))
                    card.imagePaths.append(abs);
            }
        }
        card.imageCount = card.imagePaths.size();

        QStringList wikiTargets;
        if (content.contains(QLatin1String("[["))) {
            for (auto it = wikiRx.globalMatch(content); it.hasNext();) {
                const QString targetTitle = it.next().captured(1).trimmed();
                if (!targetTitle.isEmpty())
                    wikiTargets.append(targetTitle);
            }
        }
        wikiTargetsPerCard.append(wikiTargets);

        // Parse up to 8 preview rows without splitting entire multi-MB documents
        QStringList summaryLines;
        bool skippedHeadingTitle = false;
        const qsizetype len = content.size();
        qsizetype pos = 0;
        int lineIdx = 0;
        constexpr int kMaxPreviewScanLines = 200;

        while (pos <= len && lineIdx < kMaxPreviewScanLines) {
            qsizetype nlPos = content.indexOf(QLatin1Char('\n'), pos);
            if (nlPos < 0)
                nlPos = len;

            qsizetype lineLen = nlPos - pos;
            if (lineLen > 0 && content.at(pos + lineLen - 1) == QLatin1Char('\r'))
                --lineLen;

            const QString rawLineSlice = content.mid(pos, qMin<qsizetype>(lineLen, kMaxPreviewLineChars * 2));
            QString cleanLine = rawLineSlice;
            if (cleanLine.contains(QLatin1String("![")))
                cleanLine.replace(imgRx, QString());
            const QString trimmed = cleanLine.trimmed();

            if (!trimmed.isEmpty()) {
                if (!skippedHeadingTitle) {
                    if (trimmed.startsWith(QLatin1Char('#'))) {
                        skippedHeadingTitle = true;
                        pos = nlPos + 1;
                        ++lineIdx;
                        continue;
                    }
                    skippedHeadingTitle = true;
                }

                CardPreviewRow row;
                row.sourceLineIdx = lineIdx;
                if (rawLineSlice.contains(QLatin1Char('['))) {
                    if (const QRegularExpressionMatch tm = todoRx.match(rawLineSlice); tm.hasMatch()) {
                        row.isTodo = true;
                        const QString mark = tm.captured(1);
                        row.checked = (mark == QLatin1String("x") || mark == QLatin1String("X"));
                        row.text = cleanPreviewText(tm.captured(2));
                        if (row.text.isEmpty())
                            row.text = QStringLiteral("待办事项");
                        summaryLines << ((row.checked ? QStringLiteral("[x] ") : QStringLiteral("[ ] ")) + row.text);
                    }
                }
                if (!row.isTodo) {
                    row.text = cleanPreviewText(trimmed);
                    if (!row.text.isEmpty())
                        summaryLines << row.text;
                }

                if (!row.text.isEmpty()) {
                    card.previewRows.append(row);
                    if (card.previewRows.size() >= 8)
                        break;
                }
            }

            if (nlPos >= len)
                break;
            pos = nlPos + 1;
            ++lineIdx;
        }

        card.contentPreview = summaryLines.join(QLatin1Char('\n'));
        if (card.previewRows.isEmpty()) {
            CardPreviewRow emptyRow;
            emptyRow.text = card.imageCount > 0 ? QString() : QStringLiteral("（暂无正文内容）");
            if (!emptyRow.text.isEmpty())
                card.previewRows.append(emptyRow);
            card.contentPreview = emptyRow.text;
        }

        cards.append(card);
    }

    // Resolve bidirectional [[Title]] forward references & backlinks within project
    auto addUniqueRef = [](QList<NoteLinkRef> &list, const QString &id, const QString &title, bool outgoing, bool incoming) {
        for (NoteLinkRef &ref : list) {
            if (ref.noteId == id) {
                ref.isOutgoing = ref.isOutgoing || outgoing;
                ref.isIncoming = ref.isIncoming || incoming;
                return;
            }
        }
        list.append(NoteLinkRef{id, title, outgoing, incoming});
    };
    for (int i = 0; i < cards.size(); ++i) {
        const QStringList &targets = wikiTargetsPerCard.at(i);
        for (const QString &targetTitle : targets) {
            int matchedIdx = -1;
            for (int j = 0; j < cards.size(); ++j) {
                if (i == j)
                    continue;
                if (cards.at(j).title.compare(targetTitle, Qt::CaseInsensitive) == 0
                    || fullTitles.at(j).compare(targetTitle, Qt::CaseInsensitive) == 0) {
                    matchedIdx = j;
                    break;
                }
            }
            if (matchedIdx < 0) {
                for (int j = 0; j < cards.size(); ++j) {
                    if (i == j)
                        continue;
                    if (cards.at(j).title.contains(targetTitle, Qt::CaseInsensitive)
                        || fullTitles.at(j).contains(targetTitle, Qt::CaseInsensitive)) {
                        matchedIdx = j;
                        break;
                    }
                }
            }
            if (matchedIdx >= 0) {
                addUniqueRef(cards[i].linkedNotes, cards.at(matchedIdx).id, cards.at(matchedIdx).title, true, false);
                addUniqueRef(cards[matchedIdx].linkedNotes, cards.at(i).id, cards.at(i).title, false, true);
            }
        }
    }

    std::sort(cards.begin(), cards.end(), [](const NoteCardData &a, const NoteCardData &b) {
        if (a.isPinned != b.isPinned)
            return a.isPinned > b.isPinned;
        if (a.modifiedMs != b.modifiedMs)
            return a.modifiedMs > b.modifiedMs;
        return a.id < b.id;
    });
    return cards;
}

QList<NoteLinkRef> StorageManager::relatedLinksForNote(const QString &project, const QString &noteId) const
{
    const QList<NoteCardData> cards = listNoteCards(project);
    for (const NoteCardData &c : cards) {
        if (c.id == noteId)
            return c.linkedNotes;
    }
    return {};
}

QString StorageManager::generateNoteId() const
{
    static std::atomic<int> seq{0};
    const int n = ++seq;
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString suffix = QUuid::createUuid().toString(QUuid::Id128).left(4);
    return QStringLiteral("note_%1_%2_%3").arg(stamp).arg(n, 2, 10, QLatin1Char('0')).arg(suffix);
}

QString StorageManager::noteFilePath(const QString &project, const QString &noteId) const
{
    return projectsDir() + QLatin1Char('/') + sanitizeName(project) + QLatin1Char('/') + sanitizeName(noteId)
           + QStringLiteral(".md");
}

QString StorageManager::readNote(const QString &project, const QString &noteId) const
{
    QFile f(noteFilePath(project, noteId));
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(f.readAll());
}

QString StorageManager::readNoteHead(const QString &project, const QString &noteId, qint64 maxBytes) const
{
    if (maxBytes <= 0)
        return QString();
    QFile f(noteFilePath(project, noteId));
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    const QByteArray raw = f.read(maxBytes);
    return QString::fromUtf8(trimIncompleteUtf8Tail(raw));
}

bool StorageManager::writeNote(const QString &project,
                               const QString &noteId,
                               const QString &content,
                               qint64 explicitUpdatedMs) const
{
    QMutexLocker locker(&metaMutex());
    const QString cleanProj = sanitizeName(project);
    const QString cleanId = sanitizeName(noteId);
    if (cleanProj.isEmpty() || cleanId.isEmpty())
        return false;

    const QString path = noteFilePath(cleanProj, cleanId);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(content.toUtf8());
    if (!f.commit())
        return false;
    safNotifyPutRel(QStringLiteral("projects/") + cleanProj + QLatin1Char('/') + cleanId + QStringLiteral(".md"));

    QHash<QString, NoteLayout> layouts = loadLayout(cleanProj);
    NoteLayout nl = layouts.value(cleanId);
    nl.updatedMs = explicitUpdatedMs > 0 ? explicitUpdatedMs : QDateTime::currentMSecsSinceEpoch();
    layouts.insert(cleanId, nl);
    saveLayout(cleanProj, layouts);

    clearTombstone(cleanProj, cleanId);
    if (explicitUpdatedMs <= 0) {
        const qint64 touchMs = qMax(projectTombstoneMs(cleanProj) + 1, nl.updatedMs);
        clearProjectTombstone(cleanProj);
        recordProjectTouch(cleanProj, touchMs);
    }
    return true;
}

QString StorageManager::cloneNote(const QString &project, const QString &sourceNoteId) const
{
    QString content = readNote(project, sourceNoteId);
    const QPair<QString, QString> split = splitTitleAndBody(content);
    if (!split.first.isEmpty()) {
        content = joinTitleAndBody(split.first + QStringLiteral(" (副本)"), split.second);
    } else if (!content.isEmpty()) {
        content = QStringLiteral("# %1 (副本)\n\n%2")
                      .arg(extractTitle(content, sourceNoteId), content);
    }

    const QString newId = generateNoteId();
    if (!writeNote(project, newId, content))
        return QString();
    saveSnapshotIfChanged(newId, content, QStringLiteral("克隆自「%1」").arg(extractTitle(content, sourceNoteId)));
    return newId;
}

bool StorageManager::moveNoteProject(const QString &fromProject, const QString &toProject, const QString &noteId) const
{
    QMutexLocker locker(&metaMutex());
    const QString srcProj = sanitizeName(fromProject);
    const QString dstProj = sanitizeName(toProject);
    const QString cleanId = sanitizeName(noteId);
    if (srcProj.isEmpty() || dstProj.isEmpty() || cleanId.isEmpty() || srcProj == dstProj)
        return false;

    const QString srcFile = noteFilePath(srcProj, cleanId);
    if (!QFile::exists(srcFile))
        return false;

    const QString content = readNote(srcProj, cleanId);
    const QHash<QString, NoteLayout> srcLayouts = loadLayout(srcProj);
    NoteLayout nl = srcLayouts.value(cleanId);
    const qint64 now = qMax(nl.updatedMs + 1, QDateTime::currentMSecsSinceEpoch());
    nl.updatedMs = now;

    createProject(dstProj);
    if (!writeNote(dstProj, cleanId, content, nl.updatedMs))
        return false;

    QHash<QString, NoteLayout> dstLayouts = loadLayout(dstProj);
    dstLayouts.insert(cleanId, nl);
    saveLayout(dstProj, dstLayouts);

    if (QFile::remove(srcFile))
        safNotifyDeleteRel(QStringLiteral("projects/") + srcProj + QLatin1Char('/') + cleanId + QStringLiteral(".md"));
    QHash<QString, NoteLayout> mutSrcLayouts = srcLayouts;
    if (mutSrcLayouts.remove(cleanId) > 0)
        saveLayout(srcProj, mutSrcLayouts);

    recordTombstone(srcProj, cleanId, now);
    clearProjectTombstone(dstProj);
    recordProjectTouch(dstProj, now);
    return true;
}

bool StorageManager::deleteNote(const QString &project,
                                const QString &noteId,
                                qint64 explicitDeletedMs) const
{
    QMutexLocker locker(&metaMutex());
    const QString cleanProj = sanitizeName(project);
    const QString cleanId = sanitizeName(noteId);
    const bool removed = QFile::remove(noteFilePath(cleanProj, cleanId));
    if (removed)
        safNotifyDeleteRel(QStringLiteral("projects/") + cleanProj + QLatin1Char('/') + cleanId + QStringLiteral(".md"));

    QDir hDir(historyDirForNote(cleanId));
    if (hDir.exists() && hDir.removeRecursively())
        safNotifyDeleteRel(QStringLiteral(".history/") + cleanId);

    QHash<QString, NoteLayout> layouts = loadLayout(cleanProj);
    if (layouts.remove(cleanId) > 0)
        saveLayout(cleanProj, layouts);

    const qint64 ts = explicitDeletedMs > 0 ? explicitDeletedMs : QDateTime::currentMSecsSinceEpoch();
    recordTombstone(cleanProj, cleanId, ts);
    return removed;
}

bool StorageManager::toggleTodoAtLine(const QString &project, const QString &noteId, int lineIndex) const
{
    QString content = readNote(project, noteId);
    if (content.isEmpty() || lineIndex < 0)
        return false;

    QStringList lines = content.split(QLatin1Char('\n'));
    if (lineIndex >= lines.size())
        return false;

    static const QRegularExpression todoRx(QStringLiteral("^(\\s*[-*+]\\s+\\[)([\\sxX])(\\].*)$"));
    const QRegularExpressionMatch m = todoRx.match(lines.at(lineIndex));
    if (!m.hasMatch())
        return false;

    const QString cur = m.captured(2);
    const QString nextMark = (cur == QLatin1String("x") || cur == QLatin1String("X"))
                                 ? QStringLiteral(" ")
                                 : QStringLiteral("x");
    lines[lineIndex] = m.captured(1) + nextMark + m.captured(3);
    const QString updated = lines.join(QLatin1Char('\n'));

    if (!writeNote(project, noteId, updated))
        return false;
    saveSnapshotIfChanged(noteId, updated);
    return true;
}

QString StorageManager::extractTitle(const QString &content, const QString &fallbackId)
{
    const qsizetype len = content.size();
    qsizetype pos = 0;
    while (pos < len) {
        const qsizetype nl = content.indexOf(QLatin1Char('\n'), pos);
        const qsizetype end = (nl < 0) ? len : nl;
        QStringView line = QStringView(content).sliced(pos, end - pos);
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        line = line.trimmed();
        while (line.startsWith(QLatin1Char('#')))
            line = line.sliced(1);
        line = line.trimmed();
        if (!line.isEmpty()) {
            return (line.size() > 30)
                       ? (line.left(29).toString() + QStringLiteral("…"))
                       : line.toString();
        }
        if (nl < 0)
            break;
        pos = nl + 1;
    }
    return fallbackId;
}

QPair<QString, QString> StorageManager::splitTitleAndBody(const QString &rawMarkdown)
{
    const bool hasCr = rawMarkdown.contains(QLatin1Char('\r'));
    QString normalizedBuf;
    const QString &src = [&]() -> const QString & {
        if (!hasCr)
            return rawMarkdown;
        normalizedBuf = rawMarkdown;
        normalizedBuf.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        normalizedBuf.replace(QLatin1Char('\r'), QLatin1Char('\n'));
        return normalizedBuf;
    }();

    const qsizetype len = src.size();
    qsizetype pos = 0;
    qsizetype firstStart = -1;
    qsizetype firstEnd = -1;
    while (pos <= len) {
        const qsizetype nl = src.indexOf(QLatin1Char('\n'), pos);
        const qsizetype end = (nl < 0) ? len : nl;
        if (!QStringView(src).sliced(pos, end - pos).trimmed().isEmpty()) {
            firstStart = pos;
            firstEnd = end;
            break;
        }
        if (nl < 0)
            break;
        pos = nl + 1;
    }
    if (firstStart < 0)
        return {QString(), QString()};

    const QStringView firstView = QStringView(src).sliced(firstStart, firstEnd - firstStart).trimmed();
    int hashes = 0;
    while (hashes < 7 && hashes < firstView.size() && firstView.at(hashes) == QLatin1Char('#'))
        ++hashes;
    QString title;
    if (hashes >= 1 && hashes <= 6 && hashes < firstView.size() && firstView.at(hashes).isSpace())
        title = firstView.sliced(hashes).trimmed().toString();
    if (title.isEmpty())
        return {QString(), src};

    if (firstEnd >= len)
        return {title, QString()};

    qsizetype bodyOffset = firstEnd + 1;
    if (bodyOffset <= len) {
        const qsizetype nextNl = src.indexOf(QLatin1Char('\n'), bodyOffset);
        const qsizetype nextEnd = (nextNl < 0) ? len : nextNl;
        if (QStringView(src).sliced(bodyOffset, nextEnd - bodyOffset).trimmed().isEmpty())
            bodyOffset = (nextNl < 0) ? len : (nextNl + 1);
    }
    return {title, src.mid(bodyOffset)};
}

QString StorageManager::joinTitleAndBody(const QString &title, const QString &body)
{
    const QString trimmedTitle = title.trimmed();
    if (trimmedTitle.isEmpty())
        return body;
    if (body.trimmed().isEmpty())
        return QStringLiteral("# %1\n").arg(trimmedTitle);
    return QStringLiteral("# %1\n\n%2").arg(trimmedTitle, body);
}

QByteArray StorageManager::sha1Hex(const QByteArray &data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex();
}

QString StorageManager::saveImageToPool(const QImage &image) const
{
    if (image.isNull())
        return QString();

    QImage processed = image;
    if (processed.width() > kMaxPastedImageWidth)
        processed = processed.scaledToWidth(kMaxPastedImageWidth, Qt::SmoothTransformation);

    QByteArray pngBytes;
    QBuffer buffer(&pngBytes);
    buffer.open(QIODevice::WriteOnly);
    if (!processed.save(&buffer, "PNG", 82))
        return QString();

    const QString fileName = QString::fromLatin1(sha1Hex(pngBytes).left(16)) + QStringLiteral(".png");
    const QString targetPath = assetsDir() + QLatin1Char('/') + fileName;
    if (!QFile::exists(targetPath)) {
        QSaveFile f(targetPath);
        if (!f.open(QIODevice::WriteOnly))
            return QString();
        f.write(pngBytes);
        if (!f.commit())
            return QString();
        safNotifyPutRel(QStringLiteral("assets/") + fileName);
    }
    return QStringLiteral("assets/") + fileName;
}

QString StorageManager::importImageFileToPool(const QString &localFilePath) const
{
    QImage img;
    QFile f(localFilePath);
    if (f.open(QIODevice::ReadOnly)) {
        QImageReader reader(&f);
        reader.setAutoTransform(true);
        reader.setDecideFormatFromContent(true);
        img = reader.read();
    }
    if (img.isNull()) {
        QImageReader fallback(localFilePath);
        fallback.setAutoTransform(true);
        fallback.setDecideFormatFromContent(true);
        img = fallback.read();
    }
    if (img.isNull())
        img = QImage(localFilePath);
    if (img.isNull())
        return QString();
    return saveImageToPool(img);
}

QString StorageManager::resolveAssetPath(const QString &relPath) const
{
    QString normalized = relPath;
    normalized.replace(QLatin1Char('\\'), QLatin1Char('/'));
    QString clean = QDir::cleanPath(normalized);
    if (clean.startsWith(QStringLiteral("./")))
        clean = clean.mid(2);
    if (!clean.startsWith(QStringLiteral("assets/")))
        return QString();
    const QString filePart = clean.mid(7);
    if (filePart.isEmpty() || filePart.contains(QLatin1Char('/'))
        || filePart == QLatin1String(".") || filePart == QLatin1String("..")) {
        return QString();
    }
    const QString abs = QDir::cleanPath(m_rootDir + QLatin1Char('/') + clean);
    if (!abs.startsWith(QDir::cleanPath(assetsDir()) + QLatin1Char('/')))
        return QString();
    return abs;
}

QString StorageManager::resolveAssetFileNamePath(const QString &fileName) const
{
    const QString clean = sanitizeName(fileName);
    if (clean.isEmpty() || clean != fileName)
        return QString();
    return resolveAssetPath(QStringLiteral("assets/") + clean);
}

QStringList StorageManager::extractAssetNames(const QString &content)
{
    if (!content.contains(QLatin1String("assets/")))
        return {};
    static const QRegularExpression assetRx(QStringLiteral("assets/([A-Za-z0-9_.-]+)"));
    QStringList names;
    for (auto it = assetRx.globalMatch(content); it.hasNext();) {
        const QString n = it.next().captured(1);
        if (!names.contains(n))
            names.append(n);
    }
    return names;
}

QByteArray StorageManager::readAssetBytes(const QString &fileName) const
{
    const QString abs = resolveAssetFileNamePath(fileName);
    if (abs.isEmpty())
        return {};
    QFile f(abs);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

bool StorageManager::saveAssetBytesIfMissing(const QString &fileName, const QByteArray &data) const
{
    if (data.isEmpty())
        return false;
    const QString abs = resolveAssetFileNamePath(fileName);
    if (abs.isEmpty())
        return false;
    if (QFile::exists(abs))
        return true;
    QDir().mkpath(assetsDir());
    QSaveFile f(abs);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(data);
    if (!f.commit())
        return false;
    safNotifyPutRel(QStringLiteral("assets/") + QFileInfo(abs).fileName());
    return true;
}

QString StorageManager::historyDirForNote(const QString &noteId) const
{
    return historyDir() + QLatin1Char('/') + sanitizeName(noteId);
}

static QString formatHistoryTimestamp(const QString &fileName)
{
    QString stem = fileName;
    if (stem.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive))
        stem.chop(3);
    if (stem.size() >= 15 && stem.at(8) == QLatin1Char('_')) {
        return QStringLiteral("%1/%2 %3:%4")
            .arg(stem.mid(4, 2), stem.mid(6, 2), stem.mid(9, 2), stem.mid(11, 2));
    }
    return stem;
}

bool StorageManager::saveSnapshotIfChanged(const QString &noteId,
                                         const QString &content,
                                         const QString &commitMessage) const
{
    QMutexLocker locker(&metaMutex());
    const QString cleanId = sanitizeName(noteId);
    if (cleanId.isEmpty())
        return false;
    const QString dirPath = historyDirForNote(cleanId);
    QDir().mkpath(dirPath);
    QDir dir(dirPath);

    const QByteArray newBytes = content.toUtf8();
    const QByteArray newHash = sha1Hex(newBytes);

    QStringList existing = dir.entryList(QStringList{QStringLiteral("*.md")}, QDir::Files);
    existing.sort();
    if (!existing.isEmpty()) {
        QFile latest(dirPath + QLatin1Char('/') + existing.last());
        if (latest.open(QIODevice::ReadOnly)) {
            if (sha1Hex(latest.readAll()) == newHash)
                return false;
        }
    }

    const QString baseStamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    QString snapName = baseStamp + QStringLiteral(".md");
    if (!existing.isEmpty() && snapName <= existing.last()) {
        const QString msStamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
        snapName = msStamp + QStringLiteral(".md");
        int seq = 1;
        while (snapName <= existing.last() || QFile::exists(dirPath + QLatin1Char('/') + snapName))
            snapName = QStringLiteral("%1_%2.md").arg(msStamp).arg(seq++, 2, 10, QLatin1Char('0'));
    }

    QSaveFile f(dirPath + QLatin1Char('/') + snapName);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(newBytes);
    if (!f.commit())
        return false;
    safNotifyPutRel(QStringLiteral(".history/") + cleanId + QLatin1Char('/') + snapName);

    // Persist optional version & commit message in .history/<noteId>/_meta.json
    const QString metaPath = dirPath + QStringLiteral("/_meta.json");
    QJsonObject metaRoot;
    {
        QFile mf(metaPath);
        if (mf.open(QIODevice::ReadOnly))
            metaRoot = QJsonDocument::fromJson(mf.readAll()).object();
    }
    int nextVer = metaRoot.value(QStringLiteral("nextVer")).toInt(existing.size());
    nextVer = qMax(nextVer + 1, existing.size() + 1);
    QJsonObject commitsObj = metaRoot.value(QStringLiteral("commits")).toObject();

    const QString noteTitle = extractTitle(content, cleanId);
    const QString defaultMsg = existing.isEmpty()
                                   ? QStringLiteral("创建便签「%1」").arg(noteTitle)
                                   : QStringLiteral("更新便签「%1」").arg(noteTitle);
    const QString msg = commitMessage.trimmed().isEmpty() ? defaultMsg : commitMessage.trimmed();

    QJsonObject entry;
    entry[QStringLiteral("ver")] = nextVer;
    entry[QStringLiteral("msg")] = msg;
    commitsObj[snapName] = entry;

    existing = dir.entryList(QStringList{QStringLiteral("*.md")}, QDir::Files);
    existing.sort();
    while (existing.size() > kMaxHistorySnapshots) {
        const QString removed = existing.takeFirst();
        if (QFile::remove(dirPath + QLatin1Char('/') + removed))
            safNotifyDeleteRel(QStringLiteral(".history/") + cleanId + QLatin1Char('/') + removed);
        commitsObj.remove(removed);
    }

    metaRoot[QStringLiteral("nextVer")] = nextVer;
    metaRoot[QStringLiteral("commits")] = commitsObj;
    QSaveFile mfOut(metaPath);
    if (mfOut.open(QIODevice::WriteOnly)) {
        mfOut.write(QJsonDocument(metaRoot).toJson(QJsonDocument::Compact));
        if (mfOut.commit())
            safNotifyPutRel(QStringLiteral(".history/") + cleanId + QStringLiteral("/_meta.json"));
    }
    return true;
}

QStringList StorageManager::listSnapshots(const QString &noteId) const
{
    QDir dir(historyDirForNote(noteId));
    if (!dir.exists())
        return {};
    QStringList files = dir.entryList(QStringList{QStringLiteral("*.md")}, QDir::Files);
    std::sort(files.begin(), files.end(), std::greater<QString>());
    return files;
}

QList<HistoryVersion> StorageManager::listHistoryVersions(const QString &noteId) const
{
    const QStringList files = listSnapshots(noteId); // newest first
    QList<HistoryVersion> result;
    if (files.isEmpty())
        return result;

    const QString dirPath = historyDirForNote(noteId);
    QJsonObject commitsObj;
    {
        QFile mf(dirPath + QStringLiteral("/_meta.json"));
        if (mf.open(QIODevice::ReadOnly))
            commitsObj = QJsonDocument::fromJson(mf.readAll()).object().value(QStringLiteral("commits")).toObject();
    }

    result.reserve(files.size());
    const int total = files.size();
    for (int i = 0; i < total; ++i) {
        const QString &fname = files.at(i);
        const QString content = readSnapshot(noteId, fname);
        const QJsonObject meta = commitsObj.value(fname).toObject();

        HistoryVersion hv;
        hv.fileName = fname;
        hv.version = meta.value(QStringLiteral("ver")).toInt(total - i);
        hv.timeStr = formatHistoryTimestamp(fname);
        hv.message = meta.value(QStringLiteral("msg")).toString();
        if (hv.message.isEmpty()) {
            hv.message = (i == total - 1)
                             ? QStringLiteral("初始快照「%1」").arg(extractTitle(content, noteId))
                             : QStringLiteral("保存快照「%1」").arg(extractTitle(content, noteId));
        }
        hv.charCount = content.length();
        result.append(hv);
    }
    return result;
}

QString StorageManager::readSnapshot(const QString &noteId, const QString &fileName) const
{
    const QString clean = sanitizeName(fileName);
    QFile f(historyDirForNote(noteId) + QLatin1Char('/') + clean);
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(f.readAll());
}

bool StorageManager::restoreSnapshot(const QString &project, const QString &noteId, const QString &fileName) const
{
    QMutexLocker locker(&metaMutex());
    const QString snap = readSnapshot(noteId, fileName);
    if (snap.isNull())
        return false;
    // Save current content before overwriting so recovery itself is reversible
    const QString before = readNote(project, noteId);
    if (!before.isEmpty())
        saveSnapshotIfChanged(noteId, before, QStringLiteral("回滚前自动备份"));
    return writeNote(project, noteId, snap);
}

QList<DiffLine> StorageManager::buildSnapshotDiff(const QString &fromContent, const QString &toContent)
{
    const QStringList oldLines = fromContent.split(QLatin1Char('\n'));
    const QStringList newLines = toContent.split(QLatin1Char('\n'));
    const int n = oldLines.size();
    const int m = newLines.size();

    QList<DiffLine> out;
    constexpr int kMaxFallbackDiffLines = 2000;
    if (n > 4000 || m > 4000 || static_cast<qint64>(n) * m > 250000) {
        const int rLim = qMin(n, kMaxFallbackDiffLines);
        const int aLim = qMin(m, kMaxFallbackDiffLines);
        out.reserve(rLim + aLim + 2);
        for (int i = 0; i < rLim; ++i)
            out.append(DiffLine{DiffLine::Removed, i + 1, 0, oldLines.at(i)});
        if (n > rLim)
            out.append(DiffLine{DiffLine::Context, 0, 0, QStringLiteral("… 其余 %1 行删除内容已省略 …").arg(n - rLim)});
        for (int j = 0; j < aLim; ++j)
            out.append(DiffLine{DiffLine::Added, 0, j + 1, newLines.at(j)});
        if (m > aLim)
            out.append(DiffLine{DiffLine::Context, 0, 0, QStringLiteral("… 其余 %1 行新增内容已省略 …").arg(m - aLim)});
        return out;
    }

    const size_t cols = static_cast<size_t>(m) + 1;
    std::vector<int> dp(static_cast<size_t>(n + 1) * cols, 0);
    auto at = [&](int i, int j) -> int & { return dp[static_cast<size_t>(i) * cols + static_cast<size_t>(j)]; };

    for (int i = n - 1; i >= 0; --i) {
        for (int j = m - 1; j >= 0; --j) {
            if (oldLines.at(i) == newLines.at(j))
                at(i, j) = 1 + at(i + 1, j + 1);
            else
                at(i, j) = std::max(at(i + 1, j), at(i, j + 1));
        }
    }

    int i = 0;
    int j = 0;
    while (i < n && j < m) {
        if (oldLines.at(i) == newLines.at(j)) {
            out.append(DiffLine{DiffLine::Context, i + 1, j + 1, newLines.at(j)});
            ++i;
            ++j;
        } else if (at(i + 1, j) >= at(i, j + 1)) {
            out.append(DiffLine{DiffLine::Removed, i + 1, 0, oldLines.at(i)});
            ++i;
        } else {
            out.append(DiffLine{DiffLine::Added, 0, j + 1, newLines.at(j)});
            ++j;
        }
    }
    while (i < n) {
        out.append(DiffLine{DiffLine::Removed, i + 1, 0, oldLines.at(i)});
        ++i;
    }
    while (j < m) {
        out.append(DiffLine{DiffLine::Added, 0, j + 1, newLines.at(j)});
        ++j;
    }
    return out;
}

bool StorageManager::isValidUtf8(const QByteArray &data)
{
    const unsigned char *bytes = reinterpret_cast<const unsigned char *>(data.constData());
    const int len = data.size();
    int i = 0;
    while (i < len) {
        const unsigned char b = bytes[i];
        if (b <= 0x7F) {
            ++i;
            continue;
        }
        int extra = 0;
        uint32_t cp = 0;
        if ((b & 0xE0) == 0xC0) {
            extra = 1;
            cp = b & 0x1F;
            if (cp < 0x02)
                return false;
        } else if ((b & 0xF0) == 0xE0) {
            extra = 2;
            cp = b & 0x0F;
        } else if ((b & 0xF8) == 0xF0) {
            extra = 3;
            cp = b & 0x07;
            if (b > 0xF4)
                return false;
        } else {
            return false;
        }
        if (i + extra >= len)
            return false;
        for (int j = 1; j <= extra; ++j) {
            const unsigned char c = bytes[i + j];
            if ((c & 0xC0) != 0x80)
                return false;
            cp = (cp << 6) | (c & 0x3F);
        }
        if (extra == 2 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)))
            return false;
        if (extra == 3 && (cp < 0x10000 || cp > 0x10FFFF))
            return false;
        i += 1 + extra;
    }
    return true;
}

QString StorageManager::decodeTextAuto(const QByteArray &rawBytes)
{
    if (rawBytes.startsWith("\xEF\xBB\xBF"))
        return QString::fromUtf8(QByteArrayView(rawBytes).sliced(3));

    if (rawBytes.size() >= 2) {
        const unsigned char b0 = static_cast<unsigned char>(rawBytes.at(0));
        const unsigned char b1 = static_cast<unsigned char>(rawBytes.at(1));
        if (b0 == 0xFF && b1 == 0xFE) {
            QStringDecoder utf16le(QStringDecoder::Utf16LE);
            return utf16le.decode(QByteArrayView(rawBytes).sliced(2));
        }
        if (b0 == 0xFE && b1 == 0xFF) {
            QStringDecoder utf16be(QStringDecoder::Utf16BE);
            return utf16be.decode(QByteArrayView(rawBytes).sliced(2));
        }
    }

    if (isValidUtf8(rawBytes))
        return QString::fromUtf8(rawBytes);

#ifdef Q_OS_WIN
    auto decodeCodePage = [&](UINT cp, DWORD flags) -> QString {
        const int needed = MultiByteToWideChar(cp, flags, rawBytes.constData(), rawBytes.size(), nullptr, 0);
        if (needed <= 0)
            return QString();
        QString out(needed, Qt::Uninitialized);
        MultiByteToWideChar(cp, flags, rawBytes.constData(), rawBytes.size(),
                            reinterpret_cast<wchar_t *>(out.data()), needed);
        return out;
    };

    QString gbk = decodeCodePage(936, MB_ERR_INVALID_CHARS);
    if (!gbk.isEmpty())
        return gbk;
    QString acp = decodeCodePage(CP_ACP, 0);
    if (!acp.isEmpty())
        return acp;
#else
    QStringDecoder gbkDec("GB18030");
    if (gbkDec.isValid()) {
        QString gbk = gbkDec.decode(rawBytes);
        if (!gbkDec.hasError())
            return gbk;
    }
#endif
    return QString::fromLatin1(rawBytes);
}

QString StorageManager::readExternalTextFile(const QString &filePath, QString *outErrorReason)
{
    if (outErrorReason)
        outErrorReason->clear();

    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (outErrorReason)
            *outErrorReason = QStringLiteral("无法打开所选文件，请检查文件权限或路径");
        return QString();
    }

    bool tooLarge = false;
    const QByteArray rawBytes = readBoundedBytes(f, kMaxImportBytes, &tooLarge);
    if (tooLarge) {
        if (outErrorReason) {
            const double limitMb = static_cast<double>(kMaxImportBytes) / (1024.0 * 1024.0);
            *outErrorReason = QStringLiteral("文件超过 %1 MB 上限，为避免卡顿已取消导入（建议拆分后再试）")
                                  .arg(QString::number(limitMb, 'f', limitMb >= 1.0 ? 0 : 1));
        }
        return QString();
    }

    QString text = decodeTextAuto(rawBytes);
    if (text.contains(QLatin1Char('\r'))) {
        text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    }
    if (text.isNull())
        text = QStringLiteral("");
    return text;
}

QString StorageManager::importMarkdownOrTextDetailed(const QString &filePath,
                                                     const QString &project,
                                                     QString *outErrorReason) const
{
    QString text = readExternalTextFile(filePath, outErrorReason);
    if (text.isNull())
        return QString();

    const bool contentUri = isContentUri(filePath);
    const QFileInfo srcInfo(filePath);
    QString ext = srcInfo.suffix().toLower();
    if (ext.isEmpty() && contentUri)
        ext = QFileInfo(QUrl::fromPercentEncoding(filePath.toUtf8())).suffix().toLower();

    if ((ext == QLatin1String("md") || ext == QLatin1String("markdown")) && text.contains(QStringLiteral("!["))) {
        static const QRegularExpression imgRx(
            QStringLiteral("!\\[([^\\]]*)\\]\\(([^)\\s]+)(\\s+\"[^\"]*\")?\\)"));
        const QDir baseDir = srcInfo.dir();
        QString rewritten;
        rewritten.reserve(text.size() + 64);
        qsizetype lastPos = 0;
        for (auto it = imgRx.globalMatch(text); it.hasNext();) {
            const QRegularExpressionMatch m = it.next();
            rewritten.append(QStringView(text).sliced(lastPos, m.capturedStart() - lastPos));
            const QString alt = m.captured(1);
            QString imgPath = m.captured(2);
            if (imgPath.startsWith(QLatin1Char('<')) && imgPath.endsWith(QLatin1Char('>')))
                imgPath = imgPath.mid(1, imgPath.size() - 2);
            const QString titlePart = m.captured(3);

            const bool isRemote = imgPath.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
                                  || imgPath.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)
                                  || imgPath.startsWith(QStringLiteral("data:"), Qt::CaseInsensitive);
            if (!isRemote) {
                const QString decodedRel = QUrl::fromPercentEncoding(imgPath.toUtf8());
                QString candidate;
                if (QFileInfo(decodedRel).isAbsolute())
                    candidate = decodedRel;
                else if (!contentUri)
                    candidate = baseDir.filePath(decodedRel);

                if (!contentUri && !candidate.isEmpty() && !QFile::exists(candidate))
                    candidate = baseDir.filePath(imgPath);
                if (!candidate.isEmpty() && QFile::exists(candidate)) {
                    const QString poolPath = importImageFileToPool(candidate);
                    if (!poolPath.isEmpty())
                        imgPath = poolPath;
                }
            }
            rewritten += QStringLiteral("![%1](%2%3)").arg(alt, imgPath, titlePart);
            lastPos = m.capturedEnd();
        }
        rewritten.append(QStringView(text).sliced(lastPos));
        text = std::move(rewritten);
    }

    const QString noteId = generateNoteId();
    if (!writeNote(project, noteId, text)) {
        if (outErrorReason && outErrorReason->isEmpty())
            *outErrorReason = QStringLiteral("写入便签失败，请检查存储空间或权限");
        return QString();
    }
    saveSnapshotIfChanged(noteId, text);
    return noteId;
}

QString StorageManager::importMarkdownOrText(const QString &filePath, const QString &project) const
{
    return importMarkdownOrTextDetailed(filePath, project, nullptr);
}

bool StorageManager::exportMarkdown(const QString &content, const QString &destMdFilePath) const
{
    if (isContentUri(destMdFilePath)) {
        QFile f(destMdFilePath);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        const QByteArray bytes = content.toUtf8();
        return f.write(bytes) == bytes.size() && f.flush();
    }

    QFileInfo destInfo(destMdFilePath);
    QDir().mkpath(destInfo.absolutePath());

    QSaveFile f(destMdFilePath);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(content.toUtf8());
    if (!f.commit())
        return false;

    const QStringList assetNames = extractAssetNames(content);
    bool createdAssetsDir = false;
    for (const QString &name : assetNames) {
        const QString srcPath = resolveAssetFileNamePath(name);
        if (srcPath.isEmpty() || !QFile::exists(srcPath))
            continue;
        if (!createdAssetsDir) {
            QDir().mkpath(destInfo.absolutePath() + QStringLiteral("/assets"));
            createdAssetsDir = true;
        }
        const QString dstAsset = destInfo.absolutePath() + QStringLiteral("/assets/") + name;
        QFile::remove(dstAsset);
        QFile::copy(srcPath, dstAsset);
    }
    return true;
}

namespace {

QString cleanImageTarget(const QString &rawTarget)
{
    QString s = rawTarget.trimmed();
    if (s.startsWith(QLatin1Char('<')) && s.endsWith(QLatin1Char('>')) && s.size() >= 2)
        s = s.mid(1, s.size() - 2).trimmed();
    if (s.startsWith(QStringLiteral("./")))
        s = s.mid(2);
    return s;
}

QString formatInlineMarkdownHtml(const QString &raw, const MarkdownRenderOptions &opt)
{
    if (raw.size() > 8192)
        return raw.toHtmlEscaped();

    // Split out `code` spans before HTML escaping / formatting so markers inside code stay literal
    QStringList codeHtmlTokens;
    QString tokenized;
    if (raw.contains(QLatin1Char('`'))) {
        static const QRegularExpression codeRx(QStringLiteral("`([^`]+)`"));
        tokenized.reserve(raw.size() + 32);
        int lastPos = 0;
        for (auto it = codeRx.globalMatch(raw); it.hasNext();) {
            const QRegularExpressionMatch m = it.next();
            tokenized.append(QStringView(raw).sliced(lastPos, m.capturedStart() - lastPos));
            const QString codeEscaped = m.captured(1).toHtmlEscaped();
            const int idx = codeHtmlTokens.size();
            codeHtmlTokens.append(
                QStringLiteral("<code style=\"font-family:Consolas,'Roboto Mono','Noto Sans Mono','Droid Sans Mono',monospace; background:%1; color:%2; padding:1px 5px; border-radius:4px;\">%3</code>")
                    .arg(opt.subtleBg.name(), opt.textPrimary.name(), codeEscaped));
            tokenized += QStringLiteral("\x1EC%1\x1E").arg(idx);
            lastPos = m.capturedEnd();
        }
        tokenized.append(QStringView(raw).sliced(lastPos));
    } else {
        tokenized = raw;
    }

    QString s = tokenized.toHtmlEscaped();

    // Bold **...** and __...__
    if (s.contains(QStringLiteral("**"))) {
        static const QRegularExpression boldRx(QStringLiteral("\\*\\*([^*]+)\\*\\*"));
        s.replace(boldRx, QStringLiteral("<b>\\1</b>"));
    }
    if (s.contains(QStringLiteral("__"))) {
        static const QRegularExpression boldUnderRx(QStringLiteral("__([^_]+)__"));
        s.replace(boldUnderRx, QStringLiteral("<b>\\1</b>"));
    }
    // Strikethrough ~~...~~
    if (s.contains(QStringLiteral("~~"))) {
        static const QRegularExpression strikeRx(QStringLiteral("~~([^~]+)~~"));
        s.replace(strikeRx, QStringLiteral("<s>\\1</s>"));
    }
    // Italic *...*
    if (s.contains(QLatin1Char('*'))) {
        static const QRegularExpression italicRx(QStringLiteral("\\*([^*\\n]+)\\*"));
        s.replace(italicRx, QStringLiteral("<i>\\1</i>"));
    }

    // Markdown links [label](https://...)
    if (s.contains(QStringLiteral("]("))) {
        static const QRegularExpression webLinkRx(QStringLiteral("\\[([^\\]]+)\\]\\((https?://[^)\\s]+)\\)"));
        if (opt.interactiveLinks) {
            s.replace(webLinkRx, QStringLiteral("<a href=\"\\2\" style=\"color:%1; text-decoration:underline;\">\\1</a>")
                                     .arg(opt.accent.name()));
        } else {
            s.replace(webLinkRx, QStringLiteral("<span style=\"color:%1; text-decoration:underline;\">\\1</span>")
                                     .arg(opt.accent.name()));
        }
    }

    // Note Wiki-Links [[Title]]
    if (s.contains(QStringLiteral("[["))) {
        static const QRegularExpression refRx(QStringLiteral("\\[\\[([^\\]]+)\\]\\]"));
        if (opt.interactiveLinks) {
            s.replace(refRx, QStringLiteral("<a href=\"note://\\1\" style=\"color:%1; text-decoration:none; font-weight:bold;\">"
                                            "<img src=\"ui://ref_link\" width=\"13\" height=\"13\"/>&nbsp;\\1</a>")
                                 .arg(opt.accent.name()));
        } else {
            s.replace(refRx, QStringLiteral("<span style=\"color:%1; font-weight:bold;\">"
                                            "<img src=\"ui://ref_link\" width=\"13\" height=\"13\"/>&nbsp;\\1</span>")
                                 .arg(opt.accent.name()));
        }
    }

    // Restore code tokens
    for (int i = 0; i < codeHtmlTokens.size(); ++i)
        s.replace(QStringLiteral("\x1EC%1\x1E").arg(i), codeHtmlTokens.at(i));

    return s;
}

} // namespace

QString StorageManager::buildMarkdownHtml(const QString &markdown, const MarkdownRenderOptions &opt) const
{
    const bool hasCr = markdown.contains(QLatin1Char('\r'));
    QString normalizedBuf;
    const QString &src = [&]() -> const QString & {
        if (!hasCr)
            return markdown;
        normalizedBuf = markdown;
        normalizedBuf.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        normalizedBuf.replace(QLatin1Char('\r'), QLatin1Char('\n'));
        return normalizedBuf;
    }();
    const QStringList lines = src.split(QLatin1Char('\n'));

    static const QRegularExpression imgRx(QStringLiteral("^!\\[([^\\]]*)\\]\\(([^)\\s]+)(?:\\s+\"[^\"]*\")?\\)$"));
    static const QRegularExpression todoRx(QStringLiteral("^\\s*[-*+]\\s+\\[([\\sxX])\\]\\s*(.*)$"));
    static const QRegularExpression bulletRx(QStringLiteral("^\\s*[-*+]\\s+(.*)$"));
    static const QRegularExpression orderedRx(QStringLiteral("^\\s*(\\d+)\\.\\s+(.*)$"));
    static const QRegularExpression hrRx(QStringLiteral("^(?:---|\\*\\*\\*|___)\\s*$"));
    static const QRegularExpression headingRx(QStringLiteral("^(#{1,6})\\s+(.+)$"));

    QString html;
    html.reserve(src.size() + 1024);
    html += QStringLiteral("<div style=\"font-family:'Microsoft YaHei UI','MiSans','Noto Sans CJK SC','Noto Sans SC','Source Han Sans SC','PingFang SC',sans-serif,'Droid Sans Fallback','Roboto'; font-size:13.5px; color:%1; line-height:1.65;\">")
                .arg(opt.textPrimary.name());

    bool hasVisibleBlock = false;
    bool inCodeFence = false;
    QStringList codeLines;

    auto flushCodeBlock = [&]() {
        hasVisibleBlock = true;
        const QString codeText = codeLines.join(QLatin1Char('\n')).toHtmlEscaped();
        html += QStringLiteral(
                    "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"8\" style=\"margin:6px 0; background:%1; border:1px solid %2;\">"
                    "<tr><td><pre style=\"font-family:Consolas,'Roboto Mono','Noto Sans Mono','Droid Sans Mono',monospace; font-size:11.5px; color:%3; margin:0; white-space:pre-wrap;\">%4</pre></td></tr>"
                    "</table>")
                    .arg(opt.subtleBg.name(), opt.borderNormal.name(), opt.textPrimary.name(), codeText);
        codeLines.clear();
    };

    for (int i = 0; i < lines.size(); ++i) {
        const QString &rawLine = lines.at(i);
        const QString trimmed = rawLine.trimmed();

        if (trimmed.startsWith(QStringLiteral("```"))) {
            if (inCodeFence) {
                flushCodeBlock();
                inCodeFence = false;
            } else {
                inCodeFence = true;
                codeLines.clear();
            }
            continue;
        }
        if (inCodeFence) {
            codeLines.append(rawLine);
            continue;
        }

        if (trimmed.isEmpty())
            continue;

        const QChar firstCh = trimmed.at(0);
        const bool isListStart = (firstCh == QLatin1Char('-') || firstCh == QLatin1Char('*') || firstCh == QLatin1Char('+'));
        const bool isRuleStart = (firstCh == QLatin1Char('-') || firstCh == QLatin1Char('*') || firstCh == QLatin1Char('_'));

        if (const auto im = (firstCh == QLatin1Char('!') && trimmed.startsWith(QStringLiteral("![")))
                                ? imgRx.match(trimmed)
                                : QRegularExpressionMatch{};
            im.hasMatch()) {
            if (opt.skipImages)
                continue;
            const QString alt = im.captured(1).trimmed();
            const QString cleanTarget = cleanImageTarget(im.captured(2));
            QString absPath = resolveAssetPath(cleanTarget);
            if (absPath.isEmpty())
                absPath = resolveAssetFileNamePath(QFileInfo(cleanTarget).fileName());

            QSize logicalSize;
            if (!absPath.isEmpty() && QFileInfo::exists(absPath)) {
                QImageReader reader(absPath);
                reader.setAutoTransform(true);
                QSize orig = reader.size();
                if (!orig.isValid()) {
                    const QImage probe(absPath);
                    if (!probe.isNull())
                        orig = probe.size();
                }
                if (orig.isValid() && orig.width() > 0 && orig.height() > 0) {
                    const int maxW = qMax(80, opt.maxImageLogicalWidth);
                    const int w = qMin(maxW, orig.width());
                    const int h = qMax(1, qRound(orig.height() * (qreal(w) / orig.width())));
                    logicalSize = QSize(w, h);
                }
            }

            hasVisibleBlock = true;
            if (logicalSize.isValid()) {
                const QString resourceKey = QStringLiteral("assets/") + QFileInfo(absPath).fileName();
                html += QStringLiteral("<div style=\"margin:8px 0;\"><img src=\"%1\" width=\"%2\" height=\"%3\"/></div>")
                            .arg(resourceKey.toHtmlEscaped())
                            .arg(logicalSize.width())
                            .arg(logicalSize.height());
            } else {
                const QString label = alt.isEmpty() ? cleanTarget : alt;
                html += QStringLiteral("<div style=\"margin:6px 0; padding:6px 10px; background:%1; color:%2; font-size:12px;\">[图片未找到: %3]</div>")
                            .arg(opt.subtleBg.name(), opt.textMuted.name(), label.toHtmlEscaped());
            }
            continue;
        }

        hasVisibleBlock = true;
        if (isRuleStart && trimmed.size() <= 16 && hrRx.match(trimmed).hasMatch()) {
            html += QStringLiteral("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"0\" style=\"margin:8px 0;\"><tr><td height=\"1\" style=\"background:%1;\"></td></tr></table>")
                        .arg(opt.borderNormal.name());
        } else if (const auto hm = (firstCh == QLatin1Char('#')) ? headingRx.match(trimmed) : QRegularExpressionMatch{};
                   hm.hasMatch()) {
            const int level = hm.captured(1).size();
            const QString headingBody = formatInlineMarkdownHtml(hm.captured(2).trimmed(), opt);
            if (level == 1) {
                html += QStringLiteral("<div style=\"font-size:19px; font-weight:bold; color:%1; padding-bottom:4px; border-bottom:1px solid %2; margin:12px 0 6px 0;\">%3</div>")
                            .arg(opt.accent.name(), opt.borderNormal.name(), headingBody);
            } else if (level == 2) {
                html += QStringLiteral("<div style=\"font-size:17px; font-weight:bold; color:%1; margin:11px 0 4px 0;\">%2</div>")
                            .arg(opt.textPrimary.name(), headingBody);
            } else {
                html += QStringLiteral("<div style=\"font-size:15px; font-weight:bold; color:%1; margin:9px 0 4px 0;\">%2</div>")
                            .arg(opt.textPrimary.name(), headingBody);
            }
        } else if (const auto tm = (isListStart && rawLine.contains(QLatin1Char('['))) ? todoRx.match(rawLine) : QRegularExpressionMatch{};
                   tm.hasMatch()) {
            const bool done = (tm.captured(1) == QLatin1String("x") || tm.captured(1) == QLatin1String("X"));
            const QString iconHtml = done
                                         ? QStringLiteral("<img src=\"ui://cb_on\" width=\"14\" height=\"14\"/>")
                                         : QStringLiteral("<img src=\"ui://cb_off\" width=\"14\" height=\"14\"/>");
            const QString textStyle = done
                                          ? QStringLiteral("color:%1; text-decoration:line-through;").arg(opt.textMuted.name())
                                          : QStringLiteral("color:%1;").arg(opt.textPrimary.name());
            const QString itemHtml = formatInlineMarkdownHtml(tm.captured(2), opt);
            if (opt.interactiveLinks) {
                html += QStringLiteral(
                            "<div style=\"margin:5px 0;\">"
                            "<a href=\"todo://%1\" style=\"text-decoration:none;\">%2</a>&nbsp;&nbsp;"
                            "<a href=\"todo://%1\" style=\"text-decoration:none; %3\">%4</a>"
                            "</div>")
                            .arg(i)
                            .arg(iconHtml, textStyle, itemHtml);
            } else {
                html += QStringLiteral(
                            "<div style=\"margin:5px 0;\">%1&nbsp;&nbsp;<span style=\"%2\">%3</span></div>")
                            .arg(iconHtml, textStyle, itemHtml);
            }
        } else if (firstCh == QLatin1Char('>')) {
            html += QStringLiteral(
                        "<table width=\"100%\" cellspacing=\"0\" cellpadding=\"6\" style=\"margin:6px 0; background:%1;\">"
                        "<tr><td width=\"3\" style=\"background:%2;\"></td><td style=\"color:%3;\">%4</td></tr>"
                        "</table>")
                        .arg(opt.subtleBg.name(), opt.accent.name(), opt.textMuted.name(),
                             formatInlineMarkdownHtml(trimmed.mid(1).trimmed(), opt));
        } else if (const auto bm = isListStart ? bulletRx.match(rawLine) : QRegularExpressionMatch{}; bm.hasMatch()) {
            html += QStringLiteral("<div style=\"margin:3px 0 3px 8px; color:%1;\">•&nbsp;&nbsp;%2</div>")
                        .arg(opt.textPrimary.name(), formatInlineMarkdownHtml(bm.captured(1), opt));
        } else if (const auto om = (firstCh.isDigit() && trimmed.contains(QLatin1Char('.'))) ? orderedRx.match(rawLine) : QRegularExpressionMatch{};
                   om.hasMatch()) {
            html += QStringLiteral("<div style=\"margin:3px 0 3px 8px; color:%1;\">%2.&nbsp;&nbsp;%3</div>")
                        .arg(opt.textPrimary.name(), om.captured(1), formatInlineMarkdownHtml(om.captured(2), opt));
        } else {
            html += QStringLiteral("<div style=\"margin:4px 0; color:%1;\">%2</div>")
                        .arg(opt.textPrimary.name(), formatInlineMarkdownHtml(trimmed, opt));
        }
    }

    if (inCodeFence && !codeLines.isEmpty())
        flushCodeBlock();

    if (!hasVisibleBlock) {
        html += QStringLiteral("<div style=\"color:%1; padding:12px 0;\">%2</div>")
                    .arg(opt.textMuted.name(), opt.emptyFallback.toHtmlEscaped());
    }
    html += QStringLiteral("</div>");
    return html;
}

void StorageManager::registerMarkdownResources(QTextDocument *doc,
                                               const QString &markdown,
                                               const MarkdownRenderOptions &opt) const
{
    if (!doc)
        return;

    const qreal dpr = qMax<qreal>(1.0, opt.imageDpr);
    const int cbPx = qRound(14.0 * dpr);
    auto makeCheckbox = [&](bool checked) {
        QImage img(cbPx, cbPx, QImage::Format_ARGB32_Premultiplied);
        img.setDevicePixelRatio(dpr);
        img.fill(Qt::transparent);
        QPainter cp(&img);
        cp.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r(0.75, 0.75, 12.5, 12.5);
        if (checked) {
            cp.setPen(Qt::NoPen);
            cp.setBrush(opt.successColor);
            cp.drawRoundedRect(r, 3.5, 3.5);
            QPen pen(Qt::white, 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            cp.setPen(pen);
            cp.setBrush(Qt::NoBrush);
            QPainterPath chk;
            chk.moveTo(3.2, 7.2);
            chk.lineTo(5.9, 9.9);
            chk.lineTo(10.8, 4.1);
            cp.drawPath(chk);
        } else {
            cp.setBrush(opt.cardBg);
            cp.setPen(QPen(opt.textMuted, 1.3));
            cp.drawRoundedRect(r, 3.5, 3.5);
        }
        cp.end();
        return img;
    };

    const int linkPx = qRound(13.0 * dpr);
    QImage linkImg(linkPx, linkPx, QImage::Format_ARGB32_Premultiplied);
    linkImg.setDevicePixelRatio(dpr);
    linkImg.fill(Qt::transparent);
    {
        QPainter lp(&linkImg);
        lp.setRenderHint(QPainter::Antialiasing, true);
        lp.scale(13.0 / 24.0, 13.0 / 24.0);
        QPen pen(opt.accent, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        lp.setPen(pen);
        lp.setBrush(Qt::NoBrush);
        QPainterPath p1;
        p1.moveTo(10, 13);
        p1.cubicTo(11.1, 14.5, 13.5, 14.7, 15, 13.2);
        p1.lineTo(18, 10.2);
        p1.cubicTo(19.9, 8.3, 19.9, 5.1, 18, 3.2);
        p1.cubicTo(16.1, 1.3, 12.9, 1.3, 11, 3.2);
        p1.lineTo(9.3, 4.9);
        QPainterPath p2;
        p2.moveTo(14, 11);
        p2.cubicTo(12.9, 9.5, 10.5, 9.3, 9, 10.8);
        p2.lineTo(6, 13.8);
        p2.cubicTo(4.1, 15.7, 4.1, 18.9, 6, 20.8);
        p2.cubicTo(7.9, 22.7, 11.1, 22.7, 13, 20.8);
        p2.lineTo(14.7, 19.1);
        lp.drawPath(p1);
        lp.drawPath(p2);
    }

    doc->addResource(QTextDocument::ImageResource, QUrl(QStringLiteral("ui://cb_on")), makeCheckbox(true));
    doc->addResource(QTextDocument::ImageResource, QUrl(QStringLiteral("ui://cb_off")), makeCheckbox(false));
    doc->addResource(QTextDocument::ImageResource, QUrl(QStringLiteral("ui://ref_link")), linkImg);

    if (opt.skipImages)
        return;

    const int maxW = qMax(80, opt.maxImageLogicalWidth);
    const QStringList names = extractAssetNames(markdown);
    for (const QString &name : names) {
        const QString rel = QStringLiteral("assets/") + name;
        const QString abs = resolveAssetFileNamePath(name);
        if (abs.isEmpty() || !QFileInfo::exists(abs))
            continue;
        QImageReader reader(abs);
        reader.setAutoTransform(true);
        QImage img = reader.read();
        if (img.isNull())
            continue;
        const int targetLogW = qMin(maxW, qMax(1, img.width()));
        const int targetPhysW = qMax(1, qRound(targetLogW * dpr));
        if (img.width() > targetPhysW)
            img = img.scaledToWidth(targetPhysW, Qt::SmoothTransformation);
        else if (qAbs(img.width() - targetPhysW) > 0 && dpr > 1.0 && img.width() == targetLogW)
            img = img.scaledToWidth(targetPhysW, Qt::SmoothTransformation);
        img.setDevicePixelRatio(qreal(img.width()) / qreal(targetLogW));
        doc->addResource(QTextDocument::ImageResource, QUrl(rel), img);
    }
}

QImage StorageManager::renderLongPngImage(const QString &content, bool darkMode, const QColor &accent) const
{
    constexpr int kCardWidth = 560;
    constexpr int kOuterPad = 14;
    constexpr int kInnerPad = 24;
    constexpr int kContentWidth = kCardWidth - (kOuterPad + kInnerPad) * 2;
    constexpr qreal kScale = 2.0;

    const QColor canvasBg = darkMode ? QColor(QStringLiteral("#0B0F19")) : QColor(QStringLiteral("#F8FAFC"));
    const QColor cardBg = darkMode ? QColor(QStringLiteral("#121826")) : QColor(QStringLiteral("#FFFFFF"));
    const QColor cardBorder = darkMode ? QColor(QStringLiteral("#222B3B")) : QColor(QStringLiteral("#E3E8F0"));
    const QColor textCol = darkMode ? QColor(QStringLiteral("#E9EEF6")) : QColor(QStringLiteral("#0F172A"));
    const QColor mutedCol = darkMode ? QColor(QStringLiteral("#94A3B8")) : QColor(QStringLiteral("#64748B"));
    const QColor subtleCol = darkMode ? QColor(QStringLiteral("#1C2433")) : QColor(QStringLiteral("#EEF1F6"));

    MarkdownRenderOptions opt;
    opt.textPrimary = textCol;
    opt.textMuted = mutedCol;
    opt.accent = accent;
    opt.subtleBg = subtleCol;
    opt.borderNormal = cardBorder;
    opt.successColor = QColor(QStringLiteral("#10B981"));
    opt.cardBg = cardBg;
    opt.skipImages = false;
    opt.interactiveLinks = false;
    opt.maxImageLogicalWidth = kContentWidth;
    opt.imageDpr = kScale;

    QTextDocument doc;
#ifdef Q_OS_WIN
    QFont baseFont;
    baseFont.setFamilies({
        QStringLiteral("Microsoft YaHei UI"),
        QStringLiteral("Segoe UI"),
        QStringLiteral("sans-serif")
    });
    baseFont.setStyleHint(QFont::SansSerif);
    baseFont.setPointSize(10);
#else
    QFont baseFont;
    baseFont.setFamilies({
        QStringLiteral("MiSans"),
        QStringLiteral("Noto Sans CJK SC"),
        QStringLiteral("Noto Sans SC"),
        QStringLiteral("Source Han Sans SC"),
        QStringLiteral("PingFang SC"),
        QStringLiteral("sans-serif"),
        QStringLiteral("Droid Sans Fallback"),
        QStringLiteral("Roboto")
    });
    baseFont.setStyleHint(QFont::SansSerif);
#ifdef Q_OS_ANDROID
    baseFont.setPixelSize(13);
#else
    baseFont.setPointSize(10);
#endif
#endif
    baseFont.setHintingPreference(QFont::PreferNoHinting);
    baseFont.setStyleStrategy(QFont::PreferAntialias);
    doc.setDefaultFont(baseFont);

    constexpr qsizetype kMaxPngTextChars = 40 * 1024;
    QString renderContent = content;
    if (renderContent.size() > kMaxPngTextChars) {
        qsizetype cut = renderContent.lastIndexOf(QLatin1Char('\n'), kMaxPngTextChars);
        if (cut < kMaxPngTextChars / 2)
            cut = kMaxPngTextChars;
        renderContent = renderContent.left(cut) + QStringLiteral("\n\n---\n\n> 正文较长，长图模式仅渲染前 40 KB 内容");
    }

    registerMarkdownResources(&doc, renderContent, opt);
    doc.setHtml(buildMarkdownHtml(renderContent, opt));
    doc.setTextWidth(kContentWidth);

    constexpr int kMaxPngLogicalHeight = 15500;
    const int docHeight = qMin(kMaxPngLogicalHeight, qCeil(doc.size().height()));
    const int totalHeight = qMax(180, docHeight + (kOuterPad + kInnerPad) * 2 + 12);

    QImage outImg(static_cast<int>(kCardWidth * kScale),
                  static_cast<int>(totalHeight * kScale),
                  QImage::Format_RGB32);
    outImg.setDevicePixelRatio(kScale);
    outImg.fill(canvasBg);

    {
        QPainter painter(&outImg);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);

        const QRectF cardRect(kOuterPad, kOuterPad, kCardWidth - kOuterPad * 2, totalHeight - kOuterPad * 2);
        painter.setBrush(cardBg);
        painter.setPen(QPen(cardBorder, 1.2));
        painter.drawRoundedRect(cardRect, 14, 14);

        painter.setPen(Qt::NoPen);
        painter.setBrush(accent);
        painter.drawRoundedRect(QRectF(cardRect.left() + 20, cardRect.top(), 64, 4), 2, 2);

        painter.translate(kOuterPad + kInnerPad, kOuterPad + kInnerPad + 4);
        QAbstractTextDocumentLayout::PaintContext ctx;
        ctx.palette.setColor(QPalette::Text, textCol);
        ctx.clip = QRectF(0, 0, kContentWidth, docHeight + 8);
        doc.documentLayout()->draw(&painter, ctx);
    }

    return outImg;
}

bool StorageManager::exportLongPng(const QString &content,
                                   bool darkMode,
                                   const QColor &accent,
                                   const QString &destPngFilePath) const
{
    bool ok = false;
    {
        const QImage outImg = renderLongPngImage(content, darkMode, accent);
        if (isContentUri(destPngFilePath)) {
            QFile f(destPngFilePath);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                ok = outImg.save(&f, "PNG");
        } else {
            QDir().mkpath(QFileInfo(destPngFilePath).absolutePath());
            ok = outImg.save(destPngFilePath, "PNG");
        }
    }
    QPixmapCache::clear();
    return ok;
}

bool StorageManager::exportLongPngToClipboard(const QString &content, bool darkMode, const QColor &accent) const
{
    bool ok = false;
    {
        const QImage outImg = renderLongPngImage(content, darkMode, accent);
        if (!outImg.isNull() && QGuiApplication::clipboard()) {
            QGuiApplication::clipboard()->setImage(outImg);
            ok = true;
        }
    }
    QPixmapCache::clear();
    return ok;
}

QList<SyncTombstone> StorageManager::loadTombstones() const
{
    QMutexLocker locker(&metaMutex());
    QList<SyncTombstone> out;
    QFile f(m_rootDir + QStringLiteral("/_tombstones.json"));
    if (!f.open(QIODevice::ReadOnly))
        return out;
    const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
    out.reserve(arr.size());
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        SyncTombstone t;
        t.project = o.value(QStringLiteral("project")).toString();
        t.noteId = o.value(QStringLiteral("noteId")).toString();
        t.deletedMs = static_cast<qint64>(o.value(QStringLiteral("deletedMs")).toDouble(0));
        if (!t.project.isEmpty() && !t.noteId.isEmpty())
            out.append(t);
    }
    return out;
}

bool StorageManager::recordTombstone(const QString &project, const QString &noteId, qint64 deletedMs) const
{
    QMutexLocker locker(&metaMutex());
    QList<SyncTombstone> list = loadTombstones();
    bool updated = false;
    for (SyncTombstone &t : list) {
        if (t.project == project && t.noteId == noteId) {
            t.deletedMs = qMax(t.deletedMs, deletedMs);
            updated = true;
            break;
        }
    }
    if (!updated)
        list.append({project, noteId, deletedMs});

    // Cap tombstones to recent 200 to prevent unbounded growth
    std::sort(list.begin(), list.end(), [](const SyncTombstone &a, const SyncTombstone &b) {
        return a.deletedMs > b.deletedMs;
    });
    if (list.size() > 200)
        list.resize(200);

    QJsonArray arr;
    for (const SyncTombstone &t : list) {
        QJsonObject o;
        o[QStringLiteral("project")] = t.project;
        o[QStringLiteral("noteId")] = t.noteId;
        o[QStringLiteral("deletedMs")] = static_cast<double>(t.deletedMs);
        arr.append(o);
    }

    QSaveFile f(m_rootDir + QStringLiteral("/_tombstones.json"));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    if (!f.commit())
        return false;
    safNotifyPutRel(QStringLiteral("_tombstones.json"));
    return true;
}

bool StorageManager::clearTombstone(const QString &project, const QString &noteId) const
{
    QMutexLocker locker(&metaMutex());
    QList<SyncTombstone> list = loadTombstones();
    bool removed = false;
    for (int i = list.size() - 1; i >= 0; --i) {
        if (list.at(i).project == project && list.at(i).noteId == noteId) {
            list.removeAt(i);
            removed = true;
        }
    }
    if (!removed)
        return false;

    QJsonArray arr;
    for (const SyncTombstone &t : list) {
        QJsonObject o;
        o[QStringLiteral("project")] = t.project;
        o[QStringLiteral("noteId")] = t.noteId;
        o[QStringLiteral("deletedMs")] = static_cast<double>(t.deletedMs);
        arr.append(o);
    }

    QSaveFile f(m_rootDir + QStringLiteral("/_tombstones.json"));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    if (!f.commit())
        return false;
    safNotifyPutRel(QStringLiteral("_tombstones.json"));
    return true;
}

QList<SyncProjectTombstone> StorageManager::loadProjectTombstones() const
{
    QMutexLocker locker(&metaMutex());
    QList<SyncProjectTombstone> out;
    QFile f(m_rootDir + QStringLiteral("/_project_tombstones.json"));
    if (!f.open(QIODevice::ReadOnly))
        return out;
    const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
    out.reserve(arr.size());
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        SyncProjectTombstone t;
        t.project = sanitizeName(o.value(QStringLiteral("project")).toString());
        t.deletedMs = static_cast<qint64>(o.value(QStringLiteral("deletedMs")).toDouble(0));
        if (!t.project.isEmpty() && t.deletedMs > 0)
            out.append(t);
    }
    return out;
}

bool StorageManager::recordProjectTombstone(const QString &project, qint64 deletedMs) const
{
    QMutexLocker locker(&metaMutex());
    const QString clean = sanitizeName(project);
    if (clean.isEmpty() || deletedMs <= 0)
        return false;
    QList<SyncProjectTombstone> list = loadProjectTombstones();
    bool updated = false;
    for (SyncProjectTombstone &t : list) {
        if (t.project == clean) {
            t.deletedMs = qMax(t.deletedMs, deletedMs);
            updated = true;
            break;
        }
    }
    if (!updated)
        list.append({clean, deletedMs});

    std::sort(list.begin(), list.end(), [](const SyncProjectTombstone &a, const SyncProjectTombstone &b) {
        return a.deletedMs > b.deletedMs;
    });
    if (list.size() > 100)
        list.resize(100);

    QJsonArray arr;
    for (const SyncProjectTombstone &t : list) {
        QJsonObject o;
        o[QStringLiteral("project")] = t.project;
        o[QStringLiteral("deletedMs")] = static_cast<double>(t.deletedMs);
        arr.append(o);
    }

    QSaveFile f(m_rootDir + QStringLiteral("/_project_tombstones.json"));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    if (!f.commit())
        return false;
    safNotifyPutRel(QStringLiteral("_project_tombstones.json"));
    return true;
}

bool StorageManager::clearProjectTombstone(const QString &project) const
{
    QMutexLocker locker(&metaMutex());
    const QString clean = sanitizeName(project);
    QList<SyncProjectTombstone> list = loadProjectTombstones();
    bool removed = false;
    for (int i = list.size() - 1; i >= 0; --i) {
        if (list.at(i).project == clean) {
            list.removeAt(i);
            removed = true;
        }
    }
    if (!removed)
        return false;

    QJsonArray arr;
    for (const SyncProjectTombstone &t : list) {
        QJsonObject o;
        o[QStringLiteral("project")] = t.project;
        o[QStringLiteral("deletedMs")] = static_cast<double>(t.deletedMs);
        arr.append(o);
    }

    QSaveFile f(m_rootDir + QStringLiteral("/_project_tombstones.json"));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    if (!f.commit())
        return false;
    safNotifyPutRel(QStringLiteral("_project_tombstones.json"));
    return true;
}

qint64 StorageManager::projectTombstoneMs(const QString &project) const
{
    const QString clean = sanitizeName(project);
    for (const SyncProjectTombstone &t : loadProjectTombstones()) {
        if (t.project == clean)
            return t.deletedMs;
    }
    return 0;
}

qint64 StorageManager::projectTouchMs(const QString &project) const
{
    QMutexLocker locker(&metaMutex());
    const QString clean = sanitizeName(project);
    const QJsonObject touches = readStateObject().value(QStringLiteral("projectTouchMs")).toObject();
    return static_cast<qint64>(touches.value(clean).toDouble(0));
}

void StorageManager::recordProjectTouch(const QString &project, qint64 touchMs) const
{
    QMutexLocker locker(&metaMutex());
    const QString clean = sanitizeName(project);
    if (clean.isEmpty() || touchMs <= 0)
        return;
    QJsonObject state = readStateObject();
    QJsonObject touches = state.value(QStringLiteral("projectTouchMs")).toObject();
    const qint64 prev = static_cast<qint64>(touches.value(clean).toDouble(0));
    if (touchMs > prev) {
        touches[clean] = static_cast<double>(touchMs);
        state[QStringLiteral("projectTouchMs")] = touches;
        writeStateObject(state);
    }
}

void StorageManager::clearProjectTouch(const QString &project) const
{
    QMutexLocker locker(&metaMutex());
    const QString clean = sanitizeName(project);
    QJsonObject state = readStateObject();
    QJsonObject touches = state.value(QStringLiteral("projectTouchMs")).toObject();
    if (touches.contains(clean)) {
        touches.remove(clean);
        state[QStringLiteral("projectTouchMs")] = touches;
        writeStateObject(state);
    }
}

qint64 StorageManager::latestProjectActivityMs(const QString &project) const
{
    QMutexLocker locker(&metaMutex());
    const QString clean = sanitizeName(project);
    qint64 latest = projectTouchMs(clean);
    const QDir dir(projectsDir() + QLatin1Char('/') + clean);
    if (!dir.exists())
        return latest;
    const QHash<QString, NoteLayout> layouts = loadLayout(clean);
    for (auto it = layouts.begin(); it != layouts.end(); ++it)
        latest = qMax(latest, it.value().updatedMs);
    const QFileInfoList files = dir.entryInfoList(QStringList{QStringLiteral("*.md")}, QDir::Files);
    for (const QFileInfo &fi : files) {
        latest = qMax(latest, noteUpdatedMs(clean, fi.completeBaseName()));
    }
    return latest;
}

QList<SyncNoteMeta> StorageManager::allSyncMeta() const
{
    QList<SyncNoteMeta> result;
    const QStringList projects = listProjects();
    for (const QString &proj : projects) {
        const QHash<QString, NoteLayout> layouts = loadLayout(proj);
        QDir dir(projectsDir() + QLatin1Char('/') + proj);
        const QFileInfoList files = dir.entryInfoList(QStringList{QStringLiteral("*.md")}, QDir::Files);
        for (const QFileInfo &fi : files) {
            SyncNoteMeta meta;
            meta.project = proj;
            meta.noteId = fi.completeBaseName();
            QByteArray raw;
            QFile mf(fi.filePath());
            if (mf.open(QIODevice::ReadOnly))
                raw = mf.readAll();
            meta.contentSha1 = sha1Hex(raw);
            const NoteLayout nl = layouts.value(meta.noteId);
            meta.pinned = nl.pinned;
            meta.updatedMs = nl.updatedMs > 0 ? nl.updatedMs : fi.lastModified().toMSecsSinceEpoch();
            if (raw.contains("assets/"))
                meta.assetNames = extractAssetNames(QString::fromUtf8(raw));
            result.append(meta);
        }
    }
    return result;
}

bool StorageManager::isSafeSyncProjectName(const QString &raw)
{
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty() || trimmed.size() > 64)
        return false;
    if (trimmed == QLatin1String(".") || trimmed == QLatin1String("..")
        || trimmed.contains(QStringLiteral("..")) || trimmed.startsWith(QLatin1Char('.'))
        || trimmed.endsWith(QLatin1Char('.'))) {
        return false;
    }
    for (const QChar &ch : trimmed) {
        if (ch.unicode() < 0x20 || ch.unicode() == 0x7F)
            return false;
    }
    static const QRegularExpression forbiddenRx(QStringLiteral("[\\\\/:*?\"<>|]"));
    return !forbiddenRx.match(trimmed).hasMatch();
}

bool StorageManager::isSafeSyncNoteId(const QString &raw)
{
    static const QRegularExpression idRx(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9_-]{0,79}$"));
    return idRx.match(raw).hasMatch();
}

bool StorageManager::applyMissingNoteOnly(const QString &project,
                                          const QString &noteId,
                                          const QString &content,
                                          qint64 updatedMs,
                                          bool pinned) const
{
    QMutexLocker locker(&metaMutex());
    if (!isSafeSyncProjectName(project) || !isSafeSyncNoteId(noteId))
        return false;
    const QString cleanProj = project.trimmed();
    const QString cleanId = noteId;
    if (content.contains(QChar::Null))
        return false;

    // Missing-note sync only: never overwrite an existing local note
    if (QFile::exists(noteFilePath(cleanProj, cleanId)))
        return false;

    const qint64 ts = updatedMs > 0 ? updatedMs : QDateTime::currentMSecsSinceEpoch();
    QDir().mkpath(projectsDir() + QLatin1Char('/') + cleanProj);
    safNotifyEnsureDir(QStringLiteral("projects/") + cleanProj);
    clearProjectTombstone(cleanProj);
    clearTombstone(cleanProj, cleanId);
    recordProjectTouch(cleanProj, ts);

    if (!writeNote(cleanProj, cleanId, content, ts))
        return false;
    saveSnapshotIfChanged(cleanId, content);

    QHash<QString, NoteLayout> layouts = loadLayout(cleanProj);
    NoteLayout nl = layouts.value(cleanId);
    nl.pinned = pinned;
    nl.updatedMs = ts;
    layouts.insert(cleanId, nl);
    saveLayout(cleanProj, layouts);
    return true;
}

bool StorageManager::applyRemoteNote(const QString &project,
                                     const QString &noteId,
                                     const QString &content,
                                     qint64 updatedMs,
                                     bool pinned) const
{
    const QString cleanProj = sanitizeName(project);
    const QString cleanId = sanitizeName(noteId);
    if (cleanProj.isEmpty() || cleanId.isEmpty())
        return false;

    // Respect newer local note or project tombstone
    if (projectTombstoneMs(cleanProj) >= updatedMs)
        return false;
    const QList<SyncTombstone> tombs = loadTombstones();
    for (const SyncTombstone &t : tombs) {
        if (t.project == cleanProj && t.noteId == cleanId && t.deletedMs >= updatedMs)
            return false;
    }

    const qint64 localMs = noteUpdatedMs(cleanProj, cleanId);
    if (QFile::exists(noteFilePath(cleanProj, cleanId)) && localMs > updatedMs)
        return false;

    const QString existing = readNote(cleanProj, cleanId);
    const bool existingPin = isNotePinned(cleanProj, cleanId);
    if (QFile::exists(noteFilePath(cleanProj, cleanId))
        && existing == content && existingPin == pinned && localMs >= updatedMs) {
        return false;
    }

    QDir().mkpath(projectsDir() + QLatin1Char('/') + cleanProj);
    clearProjectTombstone(cleanProj);
    recordProjectTouch(cleanProj, updatedMs);

    if (!writeNote(cleanProj, cleanId, content, updatedMs))
        return false;
    saveSnapshotIfChanged(cleanId, content);

    QHash<QString, NoteLayout> layouts = loadLayout(cleanProj);
    NoteLayout nl = layouts.value(cleanId);
    nl.pinned = pinned;
    nl.updatedMs = updatedMs;
    layouts.insert(cleanId, nl);
    saveLayout(cleanProj, layouts);
    return true;
}

bool StorageManager::applyRemoteDelete(const QString &project, const QString &noteId, qint64 deletedMs) const
{
    const QString cleanProj = sanitizeName(project);
    const QString cleanId = sanitizeName(noteId);
    if (cleanProj.isEmpty() || cleanId.isEmpty())
        return false;

    const qint64 localMs = noteUpdatedMs(cleanProj, cleanId);
    if (localMs > deletedMs)
        return false;

    const bool hadFile = QFile::exists(noteFilePath(cleanProj, cleanId));
    if (!hadFile) {
        for (const SyncTombstone &t : loadTombstones()) {
            if (t.project == cleanProj && t.noteId == cleanId && t.deletedMs >= deletedMs)
                return false;
        }
    }
    deleteNote(cleanProj, cleanId, deletedMs);
    return hadFile;
}

bool StorageManager::applyRemoteDeleteProject(const QString &project, qint64 deletedMs) const
{
    const QString cleanProj = sanitizeName(project);
    if (cleanProj.isEmpty() || deletedMs <= 0)
        return false;

    if (latestProjectActivityMs(cleanProj) > deletedMs)
        return false;

    const QString projPath = projectsDir() + QLatin1Char('/') + cleanProj;
    const QStringList exactDirs = QDir(projectsDir()).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    const bool hadDir = exactDirs.contains(cleanProj);
    recordProjectTombstone(cleanProj, deletedMs);
    if (!hadDir)
        return false;

    const QList<NoteInfo> notes = listNotes(cleanProj);
    for (const NoteInfo &ni : notes) {
        QDir hDir(historyDirForNote(ni.id));
        if (hDir.exists() && hDir.removeRecursively())
            safNotifyDeleteRel(QStringLiteral(".history/") + ni.id);
        recordTombstone(cleanProj, ni.id, deletedMs);
    }

    QDir dir(projPath);
    if (dir.exists() && !dir.removeRecursively())
        return false;
    safNotifyDeleteRel(QStringLiteral("projects/") + cleanProj);

    clearProjectTouch(cleanProj);

    const QStringList remaining = listProjects();
    const QString cur = readStateObject().value(QStringLiteral("currentProject")).toString();
    if (!remaining.isEmpty() && (cur == cleanProj || !remaining.contains(cur)))
        setCurrentProject(remaining.first());
    return true;
}
