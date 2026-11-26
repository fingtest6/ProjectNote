#ifndef WEBSYNCMANAGER_H
#define WEBSYNCMANAGER_H

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <utility>

class QThread;
class QTimer;
class StorageManager;

class WebSyncManager : public QObject
{
    Q_OBJECT

public:
    enum SyncState {
        Disabled = 0,
        Ready = 1,
        Syncing = 2,
        Success = 3,
        Error = 4
    };
    Q_ENUM(SyncState)

    explicit WebSyncManager(StorageManager *storage, QObject *parent = nullptr);
    ~WebSyncManager() override;

    void applyConfig(bool enabled, const QString &baseUrl, const QString &password);
    void startIfEnabled();
    void stop();

    bool isEnabled() const { return m_enabled; }
    QString baseUrl() const { return m_baseUrl; }
    QString password() const { return m_password; }
    SyncState state() const { return m_state; }
    QString statusSummary() const;
    bool isSyncing() const { return m_syncing; }

    void syncNow();
    void notifyLocalNoteSaved(const QString &project, const QString &noteId);

    // Public helpers for security/URL/signing checks
    static QString normalizeAndValidateUrl(const QString &rawUrl, QString *outError = nullptr);
    static bool isSafeAssetName(const QString &rawName);
    static bool hasSafeImageMagic(const QByteArray &data);
    static QByteArray deriveSyncKey(const QString &password);
    static QByteArray computeRequestSignatureHex(const QByteArray &syncKey,
                                                 qint64 timestampSec,
                                                 const QString &nonce,
                                                 const QString &method,
                                                 const QString &apiPath,
                                                 const QByteArray &rawBody);

signals:
    void stateChanged(WebSyncManager::SyncState state, const QString &summary);
    void syncFinished(bool ok, int pulledCount, int pushedCount, const QString &summary);
    void remoteDataChanged(const QStringList &changedProjects);
    void syncNotice(const QString &message, bool isError);

private:
    void setState(SyncState st, const QString &summary);
    void scheduleQueuedPushIfNeeded();

    StorageManager *m_storage = nullptr;
    bool m_enabled = false;
    QString m_baseUrl;
    QString m_password;
    SyncState m_state = Disabled;
    QString m_summary;
    bool m_syncing = false;
    bool m_pendingResync = false;
    QSet<QString> m_knownRemoteKeys;
    QPointer<QThread> m_workerThread;
    QTimer *m_saveDebounceTimer = nullptr;
};

#endif // WEBSYNCMANAGER_H
