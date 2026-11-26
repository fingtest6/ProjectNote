#include "WebSyncManager.h"

#include "StorageManager.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <atomic>
#include <utility>

#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>
#include <jni.h>
#else
#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#endif

namespace {

constexpr int kPullBatchSize = 25;
constexpr int kPushBatchSize = 15;
constexpr qint64 kPushBatchMaxBytes = 3 * 1024 * 1024;
constexpr int kHttpTimeoutMs = 25000;

struct HttpReplyData {
    int statusCode = 0;
    QByteArray body;
    QString error;
};

QString randomNonceHex()
{
    QRandomGenerator *rng = QRandomGenerator::system();
    QByteArray bytes(12, Qt::Uninitialized);
    for (int i = 0; i < 12; i += 4) {
        const quint32 v = rng->generate();
        bytes[i] = static_cast<char>((v >> 24) & 0xFF);
        bytes[i + 1] = static_cast<char>((v >> 16) & 0xFF);
        bytes[i + 2] = static_cast<char>((v >> 8) & 0xFF);
        bytes[i + 3] = static_cast<char>(v & 0xFF);
    }
    return QString::fromLatin1(bytes.toHex());
}

bool isPrivateOrLoopbackHost(const QString &hostLower)
{
    if (hostLower == QLatin1String("localhost") || hostLower == QLatin1String("::1"))
        return true;
    QHostAddress addr;
    if (!addr.setAddress(hostLower))
        return hostLower.endsWith(QLatin1String(".local"));
    if (addr.isLoopback())
        return true;
    if (addr.protocol() == QAbstractSocket::IPv4Protocol) {
        const quint32 ip = addr.toIPv4Address();
        if ((ip & 0xFF000000u) == 0x0A000000u) // 10.0.0.0/8
            return true;
        if ((ip & 0xFFF00000u) == 0xAC100000u) // 172.16.0.0/12
            return true;
        if ((ip & 0xFFFF0000u) == 0xC0A80000u) // 192.168.0.0/16
            return true;
    }
    return false;
}

HttpReplyData executeSignedHttp(const QString &baseUrl,
                                const QString &apiPath,
                                const QString &method,
                                const QByteArray &syncKey,
                                const QByteArray &requestBody,
                                const QString &contentType,
                                const QList<QPair<QString, QString>> &extraHeaders = {})
{
    HttpReplyData out;
    const QString fullUrl = baseUrl + apiPath;
    const qint64 tsSec = QDateTime::currentSecsSinceEpoch();
    const QString nonce = randomNonceHex();
    const QByteArray sigHex = WebSyncManager::computeRequestSignatureHex(
        syncKey, tsSec, nonce, method, apiPath, requestBody);

    QList<QPair<QString, QString>> headers;
    headers.append({QStringLiteral("X-PN-Ts"), QString::number(tsSec)});
    headers.append({QStringLiteral("X-PN-Nonce"), nonce});
    headers.append({QStringLiteral("X-PN-Sig"), QString::fromLatin1(sigHex)});
    if (!contentType.isEmpty())
        headers.append({QStringLiteral("Content-Type"), contentType});
    for (const auto &kv : extraHeaders)
        headers.append(kv);

#ifdef Q_OS_ANDROID
    QJsonObject hdrObj;
    for (const auto &kv : headers)
        hdrObj.insert(kv.first, kv.second);
    const QString hdrJsonStr = QString::fromUtf8(QJsonDocument(hdrObj).toJson(QJsonDocument::Compact));

    QJniEnvironment env;
    jbyteArray jBody = env->NewByteArray(requestBody.size());
    if (jBody && !requestBody.isEmpty()) {
        env->SetByteArrayRegion(jBody, 0, requestBody.size(),
                                reinterpret_cast<const jbyte *>(requestBody.constData()));
    }

    QJniObject jUrl = QJniObject::fromString(fullUrl);
    QJniObject jMethod = QJniObject::fromString(method);
    QJniObject jHdrs = QJniObject::fromString(hdrJsonStr);

    QJniObject jRes = QJniObject::callStaticObjectMethod(
        "top/rdu/stzr/projectnote/WebHttpBridge",
        "request",
        "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;[BI)Ltop/rdu/stzr/projectnote/WebHttpBridge$HttpResult;",
        jUrl.object<jstring>(),
        jMethod.object<jstring>(),
        jHdrs.object<jstring>(),
        jBody,
        static_cast<jint>(kHttpTimeoutMs));

    if (jBody)
        env->DeleteLocalRef(jBody);

    if (!jRes.isValid()) {
        env.checkAndClearExceptions();
        out.error = QStringLiteral("Android WebHttpBridge 调用失败");
        return out;
    }

    out.statusCode = jRes.getField<jint>("statusCode");
    out.error = jRes.getObjectField("error", "Ljava/lang/String;").toString();
    QJniObject jResBytes = jRes.getObjectField("body", "[B");
    if (jResBytes.isValid()) {
        auto arr = jResBytes.object<jbyteArray>();
        const jsize len = env->GetArrayLength(arr);
        if (len > 0) {
            out.body.resize(len);
            env->GetByteArrayRegion(arr, 0, len, reinterpret_cast<jbyte *>(out.body.data()));
        }
    }
    env.checkAndClearExceptions();
    return out;
#else
    QNetworkAccessManager nam;
    QNetworkRequest req{QUrl(fullUrl)};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setTransferTimeout(kHttpTimeoutMs);
    for (const auto &kv : headers)
        req.setRawHeader(kv.first.toUtf8(), kv.second.toUtf8());

    QNetworkReply *reply = nullptr;
    if (method == QLatin1String("GET"))
        reply = nam.get(req);
    else
        reply = nam.post(req, requestBody);

    QEventLoop loop;
    QTimer timeoutTimer;
    timeoutTimer.setSingleShot(true);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timeoutTimer, &QTimer::timeout, &loop, [&]() {
        if (reply && reply->isRunning())
            reply->abort();
        loop.quit();
    });
    timeoutTimer.start(kHttpTimeoutMs);
    loop.exec();

    if (reply) {
        out.statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        out.body = reply->readAll();
        if (reply->error() != QNetworkReply::NoError && out.statusCode == 0)
            out.error = reply->errorString();
        reply->deleteLater();
    } else {
        out.error = QStringLiteral("无法创建网络请求");
    }
    return out;
#endif
}

QString extractApiErrorMessage(const HttpReplyData &reply)
{
    if (!reply.error.isEmpty())
        return reply.error;
    const QJsonDocument doc = QJsonDocument::fromJson(reply.body);
    if (doc.isObject()) {
        const QJsonObject o = doc.object();
        const QString code = o.value(QStringLiteral("error")).toString();
        const QString msg = o.value(QStringLiteral("message")).toString();
        if (code == QLatin1String("bad_signature"))
            return QStringLiteral("访问密码不匹配（鉴权失败）");
        if (code == QLatin1String("timestamp_skew"))
            return QStringLiteral("设备时间与服务器偏差超过 2 分钟，请校准系统时间");
        if (code == QLatin1String("sync_rate_limited"))
            return QStringLiteral("连续鉴权失败已触发安全冷却，请稍后再试");
        if (!msg.isEmpty())
            return msg;
        if (!code.isEmpty())
            return code;
    }
    if (reply.statusCode > 0)
        return QStringLiteral("HTTP %1").arg(reply.statusCode);
    return QStringLiteral("网络请求失败");
}

} // namespace

WebSyncManager::WebSyncManager(StorageManager *storage, QObject *parent)
    : QObject(parent)
    , m_storage(storage)
{
    if (m_storage) {
        m_enabled = m_storage->webSyncEnabled();
        m_baseUrl = normalizeAndValidateUrl(m_storage->webSyncUrl());
        m_password = m_storage->webSyncPassword();
    }

    m_saveDebounceTimer = new QTimer(this);
    m_saveDebounceTimer->setSingleShot(true);
    m_saveDebounceTimer->setInterval(1800);
    connect(m_saveDebounceTimer, &QTimer::timeout, this, &WebSyncManager::syncNow);

    if (m_enabled && !m_baseUrl.isEmpty() && !m_password.isEmpty())
        setState(Ready, QStringLiteral("网页端只增不删同步已就绪"));
    else
        setState(Disabled, QStringLiteral("网页端同步未开启（支持对接 Vercel 私人网页端）"));
}

WebSyncManager::~WebSyncManager()
{
    stop();
}

QString WebSyncManager::normalizeAndValidateUrl(const QString &rawUrl, QString *outError)
{
    QString trimmed = rawUrl.trimmed();
    if (trimmed.isEmpty()) {
        if (outError) *outError = QStringLiteral("网页端地址不能为空");
        return {};
    }
    for (const QChar &ch : trimmed) {
        if (ch.unicode() <= 0x20 || ch.unicode() == 0x7F) {
            if (outError) *outError = QStringLiteral("地址不能包含空白或控制字符");
            return {};
        }
    }
    if (!trimmed.contains(QStringLiteral("://")))
        trimmed.prepend(QStringLiteral("https://"));

    const QUrl url(trimmed, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty()
        || url.hasQuery() || url.hasFragment()) {
        if (outError) *outError = QStringLiteral("请输入合法的根域名，例如 https://your-notes.vercel.app");
        return {};
    }

    const QString scheme = url.scheme().toLower();
    if (scheme != QLatin1String("https") && scheme != QLatin1String("http")) {
        if (outError) *outError = QStringLiteral("仅支持 HTTPS（或本机调试 HTTP）协议");
        return {};
    }
    if (scheme == QLatin1String("http") && !isPrivateOrLoopbackHost(url.host().toLower())) {
        if (outError) *outError = QStringLiteral("公网 Vercel 地址必须使用 HTTPS 以保障密码与便签安全");
        return {};
    }

    QString path = url.path();
    while (path.endsWith(QLatin1Char('/')))
        path.chop(1);
    if (!path.isEmpty() && path != QLatin1String("/")) {
        if (outError) *outError = QStringLiteral("请填写站点根地址，不要附带子路径");
        return {};
    }

    QUrl clean;
    clean.setScheme(scheme);
    clean.setHost(url.host().toLower());
    if (url.port() != -1)
        clean.setPort(url.port());
    return clean.toString(QUrl::FullyEncoded);
}

bool WebSyncManager::isSafeAssetName(const QString &rawName)
{
    static const QRegularExpression assetRx(QStringLiteral("^[a-f0-9]{16,40}\\.(png|jpg|jpeg|webp|gif)$"),
                                            QRegularExpression::CaseInsensitiveOption);
    return assetRx.match(rawName).hasMatch();
}

bool WebSyncManager::hasSafeImageMagic(const QByteArray &data)
{
    if (data.size() < 12 || data.size() > 4 * 1024 * 1024)
        return false;
    const QByteArray head = data.left(qMin(256, data.size())).trimmed().toLower();
    if (head.startsWith("<svg") || head.startsWith("<?xml") || head.startsWith("<html") || head.startsWith("<!doctype"))
        return false;

    const auto u = reinterpret_cast<const uchar *>(data.constData());
    if (u[0] == 0x89 && u[1] == 0x50 && u[2] == 0x4E && u[3] == 0x47
        && u[4] == 0x0D && u[5] == 0x0A && u[6] == 0x1A && u[7] == 0x0A)
        return true;
    if (u[0] == 0xFF && u[1] == 0xD8 && u[2] == 0xFF)
        return true;
    if (u[0] == 0x47 && u[1] == 0x49 && u[2] == 0x46 && u[3] == 0x38
        && (u[4] == 0x37 || u[4] == 0x39) && u[5] == 0x61)
        return true;
    if (u[0] == 0x52 && u[1] == 0x49 && u[2] == 0x46 && u[3] == 0x46
        && u[8] == 0x57 && u[9] == 0x45 && u[10] == 0x42 && u[11] == 0x50)
        return true;
    return false;
}

QByteArray WebSyncManager::deriveSyncKey(const QString &password)
{
    return QCryptographicHash::hash(QByteArray("PN-SYNC-AUTH-V1|") + password.toUtf8(),
                                    QCryptographicHash::Sha256);
}

QByteArray WebSyncManager::computeRequestSignatureHex(const QByteArray &syncKey,
                                                      qint64 timestampSec,
                                                      const QString &nonce,
                                                      const QString &method,
                                                      const QString &apiPath,
                                                      const QByteArray &rawBody)
{
    const QByteArray bodyHashHex = QCryptographicHash::hash(rawBody, QCryptographicHash::Sha256).toHex();
    const QByteArray canonical = QStringLiteral("%1\n%2\n%3\n%4\n%5")
                                     .arg(timestampSec)
                                     .arg(nonce, method.toUpper(), apiPath, QString::fromLatin1(bodyHashHex))
                                     .toUtf8();
    return QMessageAuthenticationCode::hash(canonical, syncKey, QCryptographicHash::Sha256).toHex();
}

void WebSyncManager::setState(SyncState st, const QString &summary)
{
    m_state = st;
    m_summary = summary;
    emit stateChanged(m_state, m_summary);
}

QString WebSyncManager::statusSummary() const
{
    return m_summary;
}

void WebSyncManager::applyConfig(bool enabled, const QString &baseUrl, const QString &password)
{
    QString err;
    const QString cleanUrl = baseUrl.trimmed().isEmpty() ? QString() : normalizeAndValidateUrl(baseUrl, &err);
    if (enabled && cleanUrl.isEmpty()) {
        setState(Error, err.isEmpty() ? QStringLiteral("网页端地址无效") : err);
        return;
    }

    m_enabled = enabled;
    m_baseUrl = cleanUrl;
    m_password = password;
    m_knownRemoteKeys.clear();

    if (m_storage) {
        m_storage->setWebSyncEnabled(m_enabled);
        m_storage->setWebSyncUrl(m_baseUrl);
        m_storage->setWebSyncPassword(m_password);
    }

    if (!m_enabled || m_baseUrl.isEmpty() || m_password.isEmpty()) {
        setState(Disabled, QStringLiteral("网页端同步未开启（支持对接 Vercel 私人网页端）"));
        return;
    }

    setState(Ready, QStringLiteral("已配置网页端：%1").arg(m_baseUrl));
    syncNow();
}

void WebSyncManager::startIfEnabled()
{
    if (!m_enabled || m_baseUrl.isEmpty() || m_password.isEmpty())
        return;
    QTimer::singleShot(800, this, [this]() {
        if (m_enabled)
            syncNow();
    });
}

void WebSyncManager::stop()
{
    if (m_saveDebounceTimer)
        m_saveDebounceTimer->stop();
    m_pendingResync = false;
    if (m_workerThread) {
        m_workerThread->requestInterruption();
        m_workerThread->wait(3000);
        if (m_workerThread) {
            m_workerThread->deleteLater();
            m_workerThread = nullptr;
        }
    }
    m_syncing = false;
}

void WebSyncManager::notifyLocalNoteSaved(const QString &project, const QString &noteId)
{
    if (!m_enabled || m_baseUrl.isEmpty() || m_password.isEmpty())
        return;
    const QString key = project.trimmed() + QLatin1Char('\n') + noteId.trimmed();
    if (!m_knownRemoteKeys.contains(key))
        scheduleQueuedPushIfNeeded();
}

void WebSyncManager::scheduleQueuedPushIfNeeded()
{
    if (m_saveDebounceTimer)
        m_saveDebounceTimer->start();
}

void WebSyncManager::syncNow()
{
    if (!m_storage || !m_enabled || m_baseUrl.isEmpty() || m_password.isEmpty()) {
        setState(Disabled, QStringLiteral("请先开启并填写网页端地址与密码"));
        return;
    }

    if (m_syncing) {
        m_pendingResync = true;
        return;
    }

    m_syncing = true;
    m_pendingResync = false;
    setState(Syncing, QStringLiteral("正在与网页端校验并同步缺失便签..."));

    StorageManager *storagePtr = m_storage;
    const QString rootDir = m_storage->rootDir();
    const bool hasOverride = m_storage->hasOverrideRoot();
    const QString baseUrl = m_baseUrl;
    const QByteArray syncKey = deriveSyncKey(m_password);

    QThread *th = new QThread(this);
    m_workerThread = th;

    struct SyncReport {
        bool ok = false;
        int pulledCount = 0;
        int pushedCount = 0;
        QString summary;
        QStringList changedProjects;
        QSet<QString> remoteKeys;
    };
    auto report = std::make_shared<SyncReport>();

    QObject *workerCtx = new QObject();
    workerCtx->moveToThread(th);

    connect(th, &QThread::started, workerCtx, [workerCtx, th, report, rootDir, hasOverride, storagePtr, baseUrl, syncKey]() {
        // Use primary StorageManager when paths match cleanly; storagePtr methods are mutex-guarded
        const StorageManager *store = storagePtr;
        QScopedPointer<StorageManager> fallbackStore;
        if (!store || store->rootDir() != rootDir) {
            fallbackStore.reset(new StorageManager(hasOverride ? rootDir : QString()));
            store = fallbackStore.data();
        }

        // 1. Fetch remote manifest
        const HttpReplyData manifestReply = executeSignedHttp(
            baseUrl, QStringLiteral("/api/sync/manifest"), QStringLiteral("GET"), syncKey, QByteArray(), QString());
        if (manifestReply.statusCode != 200) {
            report->ok = false;
            report->summary = QStringLiteral("连接网页端失败：%1").arg(extractApiErrorMessage(manifestReply));
            workerCtx->deleteLater();
            th->quit();
            return;
        }

        const QJsonDocument mDoc = QJsonDocument::fromJson(manifestReply.body);
        if (!mDoc.isObject()) {
            report->ok = false;
            report->summary = QStringLiteral("网页端返回了无效的清单数据");
            workerCtx->deleteLater();
            th->quit();
            return;
        }

        const QJsonObject mObj = mDoc.object();
        const QJsonArray remoteNotesArr = mObj.value(QStringLiteral("notes")).toArray();
        const QJsonArray remoteAssetsArr = mObj.value(QStringLiteral("assets")).toArray();

        QSet<QString> remoteAssetSet;
        for (const QJsonValue &av : remoteAssetsArr) {
            const QString aName = av.toString().toLower();
            if (WebSyncManager::isSafeAssetName(aName))
                remoteAssetSet.insert(aName);
        }

        // 2. Compare against local notes (missing-only, zero overwrites, zero deletes)
        const QList<SyncNoteMeta> localList = store->allSyncMeta();
        QSet<QString> localKeys;
        QHash<QString, SyncNoteMeta> localMap;
        for (const SyncNoteMeta &m : localList) {
            if (!StorageManager::isSafeSyncProjectName(m.project) || !StorageManager::isSafeSyncNoteId(m.noteId))
                continue;
            const QString key = m.project.trimmed() + QLatin1Char('\n') + m.noteId;
            localKeys.insert(key);
            localMap.insert(key, m);
        }

        struct RemoteItem {
            QString project;
            QString noteId;
            QStringList assets;
        };
        QList<RemoteItem> toPull;
        QSet<QString> pullAssetsNeeded;

        for (const QJsonValue &v : remoteNotesArr) {
            const QJsonObject no = v.toObject();
            const QString proj = no.value(QStringLiteral("project")).toString().trimmed();
            const QString noteId = no.value(QStringLiteral("noteId")).toString();
            if (!StorageManager::isSafeSyncProjectName(proj) || !StorageManager::isSafeSyncNoteId(noteId))
                continue;
            const QString key = proj + QLatin1Char('\n') + noteId;
            report->remoteKeys.insert(key);
            if (!localKeys.contains(key)) {
                RemoteItem ri;
                ri.project = proj;
                ri.noteId = noteId;
                for (const QJsonValue &av : no.value(QStringLiteral("assets")).toArray()) {
                    const QString aName = av.toString().toLower();
                    if (WebSyncManager::isSafeAssetName(aName)) {
                        ri.assets.append(aName);
                        pullAssetsNeeded.insert(aName);
                    }
                }
                toPull.append(ri);
            }
        }

        QList<SyncNoteMeta> toPush;
        QSet<QString> pushAssetsNeeded;
        for (const SyncNoteMeta &m : localList) {
            if (!StorageManager::isSafeSyncProjectName(m.project) || !StorageManager::isSafeSyncNoteId(m.noteId))
                continue;
            const QString key = m.project.trimmed() + QLatin1Char('\n') + m.noteId;
            if (!report->remoteKeys.contains(key)) {
                toPush.append(m);
                for (const QString &aName : m.assetNames) {
                    const QString lower = aName.toLower();
                    if (WebSyncManager::isSafeAssetName(lower) && !remoteAssetSet.contains(lower))
                        pushAssetsNeeded.insert(lower);
                }
            }
        }

        auto ensureLocalAsset = [&](const QString &assetName) {
            const QString lower = assetName.toLower();
            if (!WebSyncManager::isSafeAssetName(lower))
                return;
            const QString absPath = store->resolveAssetFileNamePath(lower);
            if (!absPath.isEmpty() && QFileInfo::exists(absPath))
                return;
            QJsonObject reqObj;
            reqObj.insert(QStringLiteral("assetName"), lower);
            const QByteArray body = QJsonDocument(reqObj).toJson(QJsonDocument::Compact);
            const HttpReplyData r = executeSignedHttp(
                baseUrl, QStringLiteral("/api/sync/asset/get"), QStringLiteral("POST"), syncKey,
                body, QStringLiteral("application/json"));
            if (r.statusCode == 200 && WebSyncManager::hasSafeImageMagic(r.body)) {
                const QString actualSha = QString::fromLatin1(
                    QCryptographicHash::hash(r.body, QCryptographicHash::Sha1).toHex());
                const QString expectedStem = lower.section(QLatin1Char('.'), 0, 0);
                if (actualSha.startsWith(expectedStem, Qt::CaseInsensitive))
                    store->saveAssetBytesIfMissing(lower, r.body);
            }
        };

        // 3. Pull missing assets & missing notes from Web
        for (const QString &assetName : std::as_const(pullAssetsNeeded)) {
            if (QThread::currentThread()->isInterruptionRequested())
                break;
            ensureLocalAsset(assetName);
        }

        QSet<QString> changedProjSet;
        for (int i = 0; i < toPull.size(); i += kPullBatchSize) {
            if (QThread::currentThread()->isInterruptionRequested())
                break;
            QJsonArray itemsArr;
            const int end = qMin(i + kPullBatchSize, toPull.size());
            for (int j = i; j < end; ++j) {
                QJsonObject io;
                io.insert(QStringLiteral("project"), toPull.at(j).project);
                io.insert(QStringLiteral("noteId"), toPull.at(j).noteId);
                itemsArr.append(io);
            }
            QJsonObject reqBodyObj;
            reqBodyObj.insert(QStringLiteral("items"), itemsArr);
            const HttpReplyData pullRep = executeSignedHttp(
                baseUrl, QStringLiteral("/api/sync/pull"), QStringLiteral("POST"), syncKey,
                QJsonDocument(reqBodyObj).toJson(QJsonDocument::Compact),
                QStringLiteral("application/json"));
            if (pullRep.statusCode != 200) {
                report->ok = false;
                report->summary = QStringLiteral("拉取缺失便签失败：%1").arg(extractApiErrorMessage(pullRep));
                workerCtx->deleteLater();
                th->quit();
                return;
            }
            const QJsonDocument pDoc = QJsonDocument::fromJson(pullRep.body);
            const QJsonArray pulledNotes = pDoc.object().value(QStringLiteral("notes")).toArray();
            for (const QJsonValue &nv : pulledNotes) {
                const QJsonObject no = nv.toObject();
                const QString proj = no.value(QStringLiteral("project")).toString().trimmed();
                const QString noteId = no.value(QStringLiteral("noteId")).toString();
                const QString content = no.value(QStringLiteral("content")).toString();
                const qint64 updatedMs = static_cast<qint64>(no.value(QStringLiteral("updatedMs")).toDouble(0));
                const bool pinned = no.value(QStringLiteral("pinned")).toBool(false);

                for (const QString &a : StorageManager::extractAssetNames(content))
                    ensureLocalAsset(a);

                if (store->applyMissingNoteOnly(proj, noteId, content, updatedMs, pinned)) {
                    ++report->pulledCount;
                    changedProjSet.insert(proj);
                }
            }
        }

        // 4. Push missing assets & missing notes from App -> Web
        for (const QString &assetName : std::as_const(pushAssetsNeeded)) {
            if (QThread::currentThread()->isInterruptionRequested())
                break;
            const QByteArray imgBytes = store->readAssetBytes(assetName);
            if (!WebSyncManager::hasSafeImageMagic(imgBytes))
                continue;
            const HttpReplyData putAssetRep = executeSignedHttp(
                baseUrl,
                QStringLiteral("/api/sync/asset/put"),
                QStringLiteral("POST"),
                syncKey,
                imgBytes,
                QStringLiteral("application/octet-stream"),
                {{QStringLiteral("X-PN-Asset-Name"), assetName}});
            if (putAssetRep.statusCode != 200 && putAssetRep.statusCode != 201) {
                report->ok = false;
                report->summary = QStringLiteral("上传图片失败：%1").arg(extractApiErrorMessage(putAssetRep));
                workerCtx->deleteLater();
                th->quit();
                return;
            }
        }

        int pushIdx = 0;
        while (pushIdx < toPush.size() && !QThread::currentThread()->isInterruptionRequested()) {
            QJsonArray batchArr;
            qint64 estBytes = 0;
            while (pushIdx < toPush.size() && batchArr.size() < kPushBatchSize) {
                const SyncNoteMeta &meta = toPush.at(pushIdx);
                const QString content = store->readNote(meta.project, meta.noteId);
                const qint64 rowBytes = content.toUtf8().size() + 256;
                if (!batchArr.isEmpty() && estBytes + rowBytes > kPushBatchMaxBytes)
                    break;
                QJsonObject no;
                no.insert(QStringLiteral("project"), meta.project.trimmed());
                no.insert(QStringLiteral("noteId"), meta.noteId);
                no.insert(QStringLiteral("content"), content);
                no.insert(QStringLiteral("updatedMs"), static_cast<double>(meta.updatedMs));
                no.insert(QStringLiteral("pinned"), meta.pinned);
                batchArr.append(no);
                estBytes += rowBytes;
                ++pushIdx;
            }

            if (batchArr.isEmpty())
                break;
            QJsonObject reqBodyObj;
            reqBodyObj.insert(QStringLiteral("notes"), batchArr);
            const HttpReplyData pushRep = executeSignedHttp(
                baseUrl, QStringLiteral("/api/sync/push"), QStringLiteral("POST"), syncKey,
                QJsonDocument(reqBodyObj).toJson(QJsonDocument::Compact),
                QStringLiteral("application/json"));
            if (pushRep.statusCode != 200) {
                report->ok = false;
                report->summary = QStringLiteral("上传缺失便签失败：%1").arg(extractApiErrorMessage(pushRep));
                workerCtx->deleteLater();
                th->quit();
                return;
            }
            const QJsonObject resObj = QJsonDocument::fromJson(pushRep.body).object();
            const QJsonArray insArr = resObj.value(QStringLiteral("inserted")).toArray();
            report->pushedCount += insArr.size();
            for (const QJsonValue &iv : insArr) {
                const QJsonObject io = iv.toObject();
                report->remoteKeys.insert(io.value(QStringLiteral("project")).toString()
                                          + QLatin1Char('\n') + io.value(QStringLiteral("noteId")).toString());
            }
        }

        report->changedProjects = changedProjSet.values();
        report->ok = true;
        if (report->pulledCount == 0 && report->pushedCount == 0) {
            report->summary = QStringLiteral("网页端与本地缺失便签已对齐（不同步删除 · %1）")
                                  .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")));
        } else {
            report->summary = QStringLiteral("网页端同步完成：拉取 %1 篇新便签，上传 %2 篇新便签（%3）")
                                  .arg(report->pulledCount)
                                  .arg(report->pushedCount)
                                  .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")));
        }

        workerCtx->deleteLater();
        th->quit();
    });

    connect(th, &QThread::finished, this, [this, th, report]() {
        th->wait();
        if (m_workerThread == th)
            m_workerThread = nullptr;
        th->deleteLater();
        m_syncing = false;

        if (report->ok) {
            for (const QString &k : std::as_const(report->remoteKeys))
                m_knownRemoteKeys.insert(k);
            setState(Success, report->summary);
            if (!report->changedProjects.isEmpty())
                emit remoteDataChanged(report->changedProjects);
            if (report->pulledCount > 0 || report->pushedCount > 0)
                emit syncNotice(report->summary, false);
        } else {
            setState(Error, report->summary);
            emit syncNotice(report->summary, true);
        }

        emit syncFinished(report->ok, report->pulledCount, report->pushedCount, report->summary);

        if (m_pendingResync && m_enabled) {
            m_pendingResync = false;
            QTimer::singleShot(150, this, &WebSyncManager::syncNow);
        }
    });

    th->start();
}
