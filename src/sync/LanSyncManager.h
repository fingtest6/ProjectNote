#ifndef LANSYNCMANAGER_H
#define LANSYNCMANAGER_H

#include "NoteTypes.h"

#include <QByteArray>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QString>

class QTcpServer;
class QTcpSocket;
class QTimer;
class QUdpSocket;
class StorageManager;

class LanSyncManager : public QObject
{
    Q_OBJECT

public:
    enum SyncState {
        Disabled = 0,
        Listening = 1,
        Connected = 2,
        Syncing = 3,
        Error = 4
    };
    Q_ENUM(SyncState)

    struct PeerInfo {
        QString deviceId;
        QString deviceName;
        QHostAddress address;
        quint16 tcpPort = 0;
        qint64 lastSeenMs = 0;
        bool connected = false;
        qint64 lastSyncedMs = 0;
    };

    explicit LanSyncManager(StorageManager *storage,
                            quint16 discoveryPort = 45454,
                            quint16 preferredTcpPort = 45455,
                            QObject *parent = nullptr);
    ~LanSyncManager() override;

    void applyConfig(bool enabled, const QString &password, const QString &deviceName);
    void startIfEnabled();
    void stop();

    bool isEnabled() const { return m_enabled; }
    SyncState state() const { return m_state; }
    QString statusSummary() const;
    QString deviceId() const { return m_deviceId; }
    QString deviceName() const { return m_deviceName; }
    QString password() const { return m_password; }
    quint16 listeningTcpPort() const;
    quint16 discoveryPort() const { return m_discoveryPort; }
    int rejectedPacketCount() const { return m_rejectedPackets; }
    QList<PeerInfo> peers() const;

    // Trigger outbound sync & local change push
    void syncNow();
    void connectToPeer(const QString &deviceId);
    void notifyLocalNoteSaved(const QString &project, const QString &noteId);
    void notifyLocalNoteDeleted(const QString &project, const QString &noteId, qint64 deletedMs);
    void notifyLocalProjectDeleted(const QString &project, qint64 deletedMs);
    void sendFocusLock(const QString &project, const QString &noteId, bool locked);
    void sendLiveEditText(const QString &project, const QString &noteId, const QString &content);

    // Pure protocol helpers (public for automated verification)
    static QByteArray buildDiscoveryDatagram(const QString &deviceId,
                                             const QString &deviceName,
                                             quint16 tcpPort,
                                             qint64 timestampSec,
                                             const QString &nonceHex,
                                             const QString &password);
    static bool verifyAndParseDiscoveryDatagram(const QByteArray &datagram,
                                                const QString &password,
                                                qint64 nowEpochSec,
                                                QString &outDeviceId,
                                                QString &outDeviceName,
                                                quint16 &outTcpPort,
                                                qint64 &outTimestampSec);
    static QByteArray encryptFrame(const QByteArray &plainFrame, const QString &password);
    static bool decryptFrame(const QByteArray &wireFrame, const QString &password, QByteArray &outPlainFrame);
    QJsonObject buildManifestPayload() const;
    bool processSyncMessage(const QJsonObject &obj,
                            const QByteArray &binaryTail = QByteArray(),
                            QTcpSocket *replySock = nullptr,
                            const QString &peerId = QString(),
                            const QString &peerName = QString());

signals:
    void stateChanged(LanSyncManager::SyncState state, const QString &summary);
    void peersChanged();
    void remoteDataChanged(const QString &project, const QString &noteId);
    void remoteLiveTextReceived(const QString &project, const QString &noteId, const QString &content);
    void remoteFocusLockChanged(const QString &project, const QString &noteId, const QString &lockerName, bool locked);
    void syncNotice(const QString &message);

private slots:
    void onBroadcastTick();
    void onUdpReadyRead();
    void onNewTcpConnection();
    void onPruneTick();

private:
    struct SocketCtx {
        QString peerDeviceId;
        QString peerDeviceName;
        QByteArray rxBuffer;
        bool inbound = false;
        bool authenticated = false;
    };

    void attachSocket(QTcpSocket *sock, bool inbound);
    void onSocketReadyRead(QTcpSocket *sock);
    void onSocketDisconnected(QTcpSocket *sock);
    void sendPacket(QTcpSocket *sock, const QJsonObject &meta, const QByteArray &binaryTail = QByteArray());
    void broadcastPacket(const QJsonObject &meta, const QByteArray &binaryTail = QByteArray());
    void handleDecryptedFrame(QTcpSocket *sock, const QByteArray &plainFrame);
    void sendHello(QTcpSocket *sock);
    void sendManifest(QTcpSocket *sock);
    void sendNoteData(QTcpSocket *sock, const QString &project, const QString &noteId);
    void sendAssetData(QTcpSocket *sock, const QString &assetName);
    void pulseSyncingState();
    void updateComputedState();
    bool hasActiveSocketForPeer(const QString &peerDeviceId) const;
    QTcpSocket *socketForPeer(const QString &peerDeviceId) const;
    static bool constantTimeEquals(const QByteArray &a, const QByteArray &b);

    StorageManager *m_storage = nullptr;
    quint16 m_discoveryPort = 45454;
    quint16 m_preferredTcpPort = 45455;
    bool m_enabled = false;
    QString m_password;
    QString m_deviceId;
    QString m_deviceName;

    QUdpSocket *m_udpSocket = nullptr;
    QTcpServer *m_tcpServer = nullptr;
    QTimer *m_broadcastTimer = nullptr;
    QTimer *m_pruneTimer = nullptr;
    QTimer *m_syncPulseTimer = nullptr;

    QHash<QString, PeerInfo> m_peers;
    QHash<QTcpSocket *, SocketCtx> m_sockets;
    SyncState m_state = Disabled;
    bool m_syncPulseActive = false;
    int m_rejectedPackets = 0;
};

#endif // LANSYNCMANAGER_H
