#include "LanSyncManager.h"

#include "StorageManager.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QPointer>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QtEndian>
#include <algorithm>

namespace {

constexpr int kDiscoveryIntervalMs = 5000;
constexpr int kPeerStaleTimeoutMs = 20000;
constexpr qint64 kTimestampToleranceSec = 120;
constexpr quint32 kMaxFrameBytes = 32u * 1024u * 1024u;
constexpr int kNonceSize = 16;
constexpr int kTagSize = 32;

QByteArray randomBytes(int count)
{
    QByteArray out(count, Qt::Uninitialized);
    QRandomGenerator *rng = QRandomGenerator::system();
    int offset = 0;
    while (offset < count) {
        const quint32 v = rng->generate();
        const int take = qMin(4, count - offset);
        for (int i = 0; i < take; ++i)
            out[offset + i] = static_cast<char>((v >> (i * 8)) & 0xFF);
        offset += take;
    }
    return out;
}

QByteArray deriveSubKey(const QByteArray &label, const QString &password, const QByteArray &nonce)
{
    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(label);
    h.addData(password.toUtf8());
    h.addData(QByteArrayView("|", 1));
    h.addData(nonce);
    return h.result();
}

void xorKeystreamInPlace(QByteArray &buf, const QByteArray &encKey)
{
    const int n = buf.size();
    char *data = buf.data();
    quint32 counter = 0;
    int pos = 0;
    QCryptographicHash h(QCryptographicHash::Sha256);
    while (pos < n) {
        uchar ctrBytes[4];
        qToBigEndian(counter, ctrBytes);
        h.reset();
        h.addData(encKey);
        h.addData(QByteArrayView(reinterpret_cast<const char *>(ctrBytes), 4));
        const QByteArrayView block = h.resultView();
        const int chunk = qMin(static_cast<int>(block.size()), n - pos);
        for (int i = 0; i < chunk; ++i)
            data[pos + i] ^= block.at(i);
        pos += chunk;
        ++counter;
    }
}

QByteArray canonicalDiscoveryMessage(const QString &deviceId,
                                     const QString &deviceName,
                                     quint16 tcpPort,
                                     qint64 tsSec,
                                     const QString &nonceHex)
{
    return (deviceId + QLatin1Char('|') + deviceName + QLatin1Char('|')
            + QString::number(tcpPort) + QLatin1Char('|') + QString::number(tsSec)
            + QLatin1Char('|') + nonceHex)
        .toUtf8();
}

} // namespace

LanSyncManager::LanSyncManager(StorageManager *storage,
                               quint16 discoveryPort,
                               quint16 preferredTcpPort,
                               QObject *parent)
    : QObject(parent)
    , m_storage(storage)
    , m_discoveryPort(discoveryPort)
    , m_preferredTcpPort(preferredTcpPort)
{
    if (m_storage) {
        m_enabled = m_storage->syncEnabled();
        m_password = m_storage->syncPassword();
        m_deviceId = m_storage->deviceId();
        m_deviceName = m_storage->deviceName();
    }

    m_broadcastTimer = new QTimer(this);
    m_broadcastTimer->setInterval(kDiscoveryIntervalMs);
    connect(m_broadcastTimer, &QTimer::timeout, this, &LanSyncManager::onBroadcastTick);

    m_pruneTimer = new QTimer(this);
    m_pruneTimer->setInterval(5000);
    connect(m_pruneTimer, &QTimer::timeout, this, &LanSyncManager::onPruneTick);

    m_syncPulseTimer = new QTimer(this);
    m_syncPulseTimer->setSingleShot(true);
    m_syncPulseTimer->setInterval(900);
    connect(m_syncPulseTimer, &QTimer::timeout, this, [this]() {
        m_syncPulseActive = false;
        updateComputedState();
    });
}

LanSyncManager::~LanSyncManager()
{
    stop();
}

bool LanSyncManager::constantTimeEquals(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size())
        return false;
    unsigned char diff = 0;
    for (int i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a.at(i) ^ b.at(i));
    return diff == 0;
}

QByteArray LanSyncManager::buildDiscoveryDatagram(const QString &deviceId,
                                                  const QString &deviceName,
                                                  quint16 tcpPort,
                                                  qint64 timestampSec,
                                                  const QString &nonceHex,
                                                  const QString &password)
{
    const QByteArray canonical = canonicalDiscoveryMessage(deviceId, deviceName, tcpPort, timestampSec, nonceHex);
    const QByteArray hmacHex = QMessageAuthenticationCode::hash(canonical, password.toUtf8(), QCryptographicHash::Sha256).toHex();

    QJsonObject obj;
    obj[QStringLiteral("proto")] = QStringLiteral("projectnote-sync-v1");
    obj[QStringLiteral("deviceId")] = deviceId;
    obj[QStringLiteral("deviceName")] = deviceName;
    obj[QStringLiteral("tcpPort")] = static_cast<int>(tcpPort);
    obj[QStringLiteral("ts")] = static_cast<double>(timestampSec);
    obj[QStringLiteral("nonce")] = nonceHex;
    obj[QStringLiteral("hmac")] = QString::fromLatin1(hmacHex);
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

bool LanSyncManager::verifyAndParseDiscoveryDatagram(const QByteArray &datagram,
                                                     const QString &password,
                                                     qint64 nowEpochSec,
                                                     QString &outDeviceId,
                                                     QString &outDeviceName,
                                                     quint16 &outTcpPort,
                                                     qint64 &outTimestampSec)
{
    if (password.isEmpty())
        return false;

    const QJsonDocument doc = QJsonDocument::fromJson(datagram);
    if (!doc.isObject())
        return false;
    const QJsonObject obj = doc.object();
    if (obj.value(QStringLiteral("proto")).toString() != QLatin1String("projectnote-sync-v1"))
        return false;

    const QString devId = obj.value(QStringLiteral("deviceId")).toString();
    const QString devName = obj.value(QStringLiteral("deviceName")).toString();
    const int port = obj.value(QStringLiteral("tcpPort")).toInt(0);
    const qint64 tsSec = static_cast<qint64>(obj.value(QStringLiteral("ts")).toDouble(0));
    const QString nonceHex = obj.value(QStringLiteral("nonce")).toString();
    const QByteArray providedHmac = obj.value(QStringLiteral("hmac")).toString().toLatin1();

    if (devId.isEmpty() || port <= 0 || port > 65535 || nonceHex.isEmpty() || providedHmac.isEmpty())
        return false;
    if (qAbs(nowEpochSec - tsSec) > kTimestampToleranceSec)
        return false;

    const QByteArray canonical = canonicalDiscoveryMessage(devId, devName, static_cast<quint16>(port), tsSec, nonceHex);
    const QByteArray expectedHmac = QMessageAuthenticationCode::hash(canonical, password.toUtf8(), QCryptographicHash::Sha256).toHex();
    if (!constantTimeEquals(providedHmac, expectedHmac))
        return false;

    outDeviceId = devId;
    outDeviceName = devName.isEmpty() ? devId : devName;
    outTcpPort = static_cast<quint16>(port);
    outTimestampSec = tsSec;
    return true;
}

QByteArray LanSyncManager::encryptFrame(const QByteArray &plainFrame, const QString &password)
{
    const QByteArray nonce = randomBytes(kNonceSize);
    const QByteArray encKey = deriveSubKey("PN-ENC-V1|", password, nonce);
    const QByteArray macKey = deriveSubKey("PN-MAC-V1|", password, nonce);

    QByteArray cipher = plainFrame;
    xorKeystreamInPlace(cipher, encKey);

    QByteArray signedPart;
    signedPart.reserve(nonce.size() + cipher.size());
    signedPart.append(nonce);
    signedPart.append(cipher);
    const QByteArray tag = QMessageAuthenticationCode::hash(signedPart, macKey, QCryptographicHash::Sha256);

    QByteArray wire;
    wire.reserve(signedPart.size() + tag.size());
    wire.append(signedPart);
    wire.append(tag);
    return wire;
}

bool LanSyncManager::decryptFrame(const QByteArray &wireFrame, const QString &password, QByteArray &outPlainFrame)
{
    if (password.isEmpty() || wireFrame.size() < kNonceSize + kTagSize)
        return false;

    const QByteArray nonce = wireFrame.left(kNonceSize);
    const QByteArray providedTag = wireFrame.right(kTagSize);
    const QByteArray cipher = wireFrame.mid(kNonceSize, wireFrame.size() - kNonceSize - kTagSize);

    const QByteArray macKey = deriveSubKey("PN-MAC-V1|", password, nonce);
    const QByteArray expectedTag = QMessageAuthenticationCode::hash(wireFrame.left(wireFrame.size() - kTagSize), macKey, QCryptographicHash::Sha256);
    if (!constantTimeEquals(providedTag, expectedTag))
        return false;

    const QByteArray encKey = deriveSubKey("PN-ENC-V1|", password, nonce);
    outPlainFrame = cipher;
    xorKeystreamInPlace(outPlainFrame, encKey);
    return true;
}

void LanSyncManager::applyConfig(bool enabled, const QString &password, const QString &deviceName)
{
    const QString trimmedName = deviceName.trimmed();
    if (!trimmedName.isEmpty())
        m_deviceName = trimmedName;
    m_password = password;
    m_enabled = enabled;

    if (m_storage) {
        m_storage->setSyncEnabled(m_enabled);
        m_storage->setSyncPassword(m_password);
        if (!trimmedName.isEmpty())
            m_storage->setDeviceName(trimmedName);
    }

    stop();
    if (m_enabled && !m_password.isEmpty())
        startIfEnabled();
    else
        updateComputedState();
}

void LanSyncManager::startIfEnabled()
{
    if (!m_enabled || m_password.isEmpty()) {
        updateComputedState();
        return;
    }

    if (m_tcpServer && m_udpSocket)
        return;

    m_rejectedPackets = 0;

    m_tcpServer = new QTcpServer(this);
    bool tcpOk = m_tcpServer->listen(QHostAddress::AnyIPv4, m_preferredTcpPort);
    if (!tcpOk && m_preferredTcpPort != 0)
        tcpOk = m_tcpServer->listen(QHostAddress::AnyIPv4, 0);

    if (!tcpOk) {
        stop();
        m_state = Error;
        emit stateChanged(m_state, QStringLiteral("TCP 监听启动失败"));
        return;
    }
    connect(m_tcpServer, &QTcpServer::newConnection, this, &LanSyncManager::onNewTcpConnection);

    m_udpSocket = new QUdpSocket(this);
    const bool udpOk = m_udpSocket->bind(
        QHostAddress::AnyIPv4,
        m_discoveryPort,
        QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
    if (!udpOk) {
        stop();
        m_state = Error;
        emit stateChanged(m_state, QStringLiteral("UDP 发现端口 %1 绑定失败").arg(m_discoveryPort));
        return;
    }
    connect(m_udpSocket, &QUdpSocket::readyRead, this, &LanSyncManager::onUdpReadyRead);

    m_broadcastTimer->start();
    m_pruneTimer->start();
    updateComputedState();
    onBroadcastTick();
}

void LanSyncManager::stop()
{
    if (m_broadcastTimer)
        m_broadcastTimer->stop();
    if (m_pruneTimer)
        m_pruneTimer->stop();
    if (m_syncPulseTimer)
        m_syncPulseTimer->stop();
    m_syncPulseActive = false;

    const auto socks = m_sockets.keys();
    for (QTcpSocket *s : socks) {
        if (s) {
            s->disconnect(this);
            s->abort();
            s->deleteLater();
        }
    }
    m_sockets.clear();

    if (m_tcpServer) {
        m_tcpServer->close();
        m_tcpServer->deleteLater();
        m_tcpServer = nullptr;
    }
    if (m_udpSocket) {
        m_udpSocket->close();
        m_udpSocket->deleteLater();
        m_udpSocket = nullptr;
    }

    if (!m_peers.isEmpty()) {
        m_peers.clear();
        emit peersChanged();
    }
    updateComputedState();
}

quint16 LanSyncManager::listeningTcpPort() const
{
    return m_tcpServer ? m_tcpServer->serverPort() : 0;
}

QList<LanSyncManager::PeerInfo> LanSyncManager::peers() const
{
    QList<PeerInfo> list = m_peers.values();
    std::sort(list.begin(), list.end(), [](const PeerInfo &a, const PeerInfo &b) {
        if (a.connected != b.connected)
            return a.connected > b.connected;
        return a.deviceName.toLower() < b.deviceName.toLower();
    });
    return list;
}

QString LanSyncManager::statusSummary() const
{
    if (!m_enabled || m_password.isEmpty())
        return QStringLiteral("局域网同步未开启（点击配置配对口令）");
    if (m_state == Error)
        return QStringLiteral("局域网同步端口异常");
    int connectedCount = 0;
    for (const PeerInfo &p : std::as_const(m_peers)) {
        if (p.connected)
            ++connectedCount;
    }
    if (connectedCount > 0)
        return QStringLiteral("已加密连接 %1 台同口令设备 · TCP %2").arg(connectedCount).arg(listeningTcpPort());
    if (!m_peers.isEmpty())
        return QStringLiteral("已发现 %1 台同口令设备 · TCP %2").arg(m_peers.size()).arg(listeningTcpPort());
    return QStringLiteral("正在局域网广播发现设备 · UDP %1 / TCP %2").arg(m_discoveryPort).arg(listeningTcpPort());
}

void LanSyncManager::updateComputedState()
{
    SyncState next = Disabled;
    if (!m_enabled || m_password.isEmpty()) {
        next = Disabled;
    } else if (!m_tcpServer || !m_udpSocket) {
        next = Error;
    } else if (m_syncPulseActive) {
        next = Syncing;
    } else {
        bool anyConn = false;
        for (const PeerInfo &p : std::as_const(m_peers)) {
            if (p.connected) {
                anyConn = true;
                break;
            }
        }
        next = anyConn ? Connected : Listening;
    }

    m_state = next;
    emit stateChanged(m_state, statusSummary());
}

void LanSyncManager::pulseSyncingState()
{
    if (!m_enabled)
        return;
    m_syncPulseActive = true;
    updateComputedState();
    m_syncPulseTimer->start();
}

void LanSyncManager::onBroadcastTick()
{
    if (!m_udpSocket || !m_tcpServer || !m_enabled || m_password.isEmpty())
        return;

    const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
    const QString nonceHex = QString::fromLatin1(randomBytes(8).toHex());
    const QByteArray payload = buildDiscoveryDatagram(
        m_deviceId, m_deviceName, m_tcpServer->serverPort(), nowSec, nonceHex, m_password);

    QList<QHostAddress> targets;
    targets << QHostAddress::Broadcast << QHostAddress::LocalHost;
    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp)
            || !(iface.flags() & QNetworkInterface::IsRunning)
            || (iface.flags() & QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
            const QHostAddress bc = entry.broadcast();
            if (!bc.isNull() && bc.protocol() == QAbstractSocket::IPv4Protocol && !targets.contains(bc))
                targets.append(bc);
        }
    }

    for (const QHostAddress &addr : std::as_const(targets))
        m_udpSocket->writeDatagram(payload, addr, m_discoveryPort);
}

void LanSyncManager::onUdpReadyRead()
{
    while (m_udpSocket && m_udpSocket->hasPendingDatagrams()) {
        const QNetworkDatagram dgram = m_udpSocket->receiveDatagram();
        if (!dgram.isValid())
            continue;

        QString peerId;
        QString peerName;
        quint16 peerPort = 0;
        qint64 peerTs = 0;
        const qint64 nowSec = QDateTime::currentSecsSinceEpoch();

        if (!verifyAndParseDiscoveryDatagram(
                dgram.data(), m_password, nowSec, peerId, peerName, peerPort, peerTs)) {
            ++m_rejectedPackets;
            continue;
        }
        if (peerId == m_deviceId)
            continue;

        QHostAddress senderIp = dgram.senderAddress();
        if (senderIp.protocol() == QAbstractSocket::IPv6Protocol && !senderIp.toIPv4Address()) {
            // keep senderIp
        } else if (senderIp.toIPv4Address() != 0) {
            senderIp = QHostAddress(senderIp.toIPv4Address());
        }

        const bool isNew = !m_peers.contains(peerId);
        PeerInfo info = m_peers.value(peerId);
        info.deviceId = peerId;
        info.deviceName = peerName;
        info.address = senderIp;
        info.tcpPort = peerPort;
        info.lastSeenMs = QDateTime::currentMSecsSinceEpoch();
        info.connected = hasActiveSocketForPeer(peerId);
        m_peers.insert(peerId, info);

        if (isNew) {
            emit peersChanged();
            updateComputedState();
        }

        // Deterministic initiator prevents dual simultaneous TCP dials; smaller deviceId initiates
        if (!info.connected && m_deviceId < peerId)
            connectToPeer(peerId);
    }
}

void LanSyncManager::onPruneTick()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bool changed = false;
    const QStringList keys = m_peers.keys();
    for (const QString &k : keys) {
        const PeerInfo p = m_peers.value(k);
        if (!p.connected && (now - p.lastSeenMs) > kPeerStaleTimeoutMs) {
            m_peers.remove(k);
            changed = true;
        }
    }
    if (changed) {
        emit peersChanged();
        updateComputedState();
    }
}

bool LanSyncManager::hasActiveSocketForPeer(const QString &peerDeviceId) const
{
    return socketForPeer(peerDeviceId) != nullptr;
}

QTcpSocket *LanSyncManager::socketForPeer(const QString &peerDeviceId) const
{
    for (auto it = m_sockets.begin(); it != m_sockets.end(); ++it) {
        if (it.value().authenticated && it.value().peerDeviceId == peerDeviceId
            && it.key()->state() == QAbstractSocket::ConnectedState) {
            return it.key();
        }
    }
    return nullptr;
}

void LanSyncManager::connectToPeer(const QString &deviceId)
{
    if (!m_enabled || m_password.isEmpty() || !m_peers.contains(deviceId))
        return;

    // Avoid duplicate outbound dials
    for (auto it = m_sockets.begin(); it != m_sockets.end(); ++it) {
        if (it.value().peerDeviceId == deviceId)
            return;
    }

    const PeerInfo p = m_peers.value(deviceId);
    auto *sock = new QTcpSocket(this);
    SocketCtx ctx;
    ctx.peerDeviceId = deviceId;
    ctx.peerDeviceName = p.deviceName;
    ctx.inbound = false;
    m_sockets.insert(sock, ctx);

    attachSocket(sock, false);
    sock->connectToHost(p.address, p.tcpPort);
}

void LanSyncManager::onNewTcpConnection()
{
    while (m_tcpServer && m_tcpServer->hasPendingConnections()) {
        QTcpSocket *sock = m_tcpServer->nextPendingConnection();
        if (!sock)
            continue;
        SocketCtx ctx;
        ctx.inbound = true;
        m_sockets.insert(sock, ctx);
        attachSocket(sock, true);
    }
}

void LanSyncManager::attachSocket(QTcpSocket *sock, bool inbound)
{
    connect(sock, &QTcpSocket::readyRead, this, [this, sock]() { onSocketReadyRead(sock); });
    connect(sock, &QTcpSocket::disconnected, this, [this, sock]() { onSocketDisconnected(sock); });
    connect(sock, &QAbstractSocket::errorOccurred, this, [this, sock](QAbstractSocket::SocketError) {
        if (sock->state() == QAbstractSocket::UnconnectedState)
            onSocketDisconnected(sock);
    });

    if (!inbound) {
        connect(sock, &QTcpSocket::connected, this, [this, sock]() {
            sendHello(sock);
        });
    }

    // Drop stalled connects or unauthenticated sockets so reconnects aren't blocked
    QPointer<QTcpSocket> safeSock(sock);
    QTimer::singleShot(10000, sock, [this, safeSock]() {
        if (!safeSock || !m_sockets.contains(safeSock))
            return;
        if (!m_sockets.value(safeSock).authenticated) {
            safeSock->abort();
            if (m_sockets.contains(safeSock))
                onSocketDisconnected(safeSock);
        }
    });
}

void LanSyncManager::onSocketDisconnected(QTcpSocket *sock)
{
    if (!m_sockets.contains(sock))
        return;
    const SocketCtx ctx = m_sockets.take(sock);
    sock->deleteLater();

    if (!ctx.peerDeviceId.isEmpty() && m_peers.contains(ctx.peerDeviceId)) {
        PeerInfo info = m_peers.value(ctx.peerDeviceId);
        info.connected = hasActiveSocketForPeer(ctx.peerDeviceId);
        m_peers.insert(ctx.peerDeviceId, info);
        emit peersChanged();
        updateComputedState();
    }
}

void LanSyncManager::sendPacket(QTcpSocket *sock, const QJsonObject &meta, const QByteArray &binaryTail)
{
    if (!sock || sock->state() != QAbstractSocket::ConnectedState || m_password.isEmpty())
        return;

    QByteArray plain = QJsonDocument(meta).toJson(QJsonDocument::Compact);
    if (!binaryTail.isEmpty()) {
        plain.append('\0');
        plain.append(binaryTail);
    }

    const QByteArray wire = encryptFrame(plain, m_password);
    uchar lenBuf[4];
    qToBigEndian(static_cast<quint32>(wire.size()), lenBuf);

    QByteArray packet;
    packet.reserve(4 + wire.size());
    packet.append(reinterpret_cast<const char *>(lenBuf), 4);
    packet.append(wire);
    sock->write(packet);
}

void LanSyncManager::broadcastPacket(const QJsonObject &meta, const QByteArray &binaryTail)
{
    for (auto it = m_sockets.begin(); it != m_sockets.end(); ++it) {
        if (it.value().authenticated && it.key()->state() == QAbstractSocket::ConnectedState)
            sendPacket(it.key(), meta, binaryTail);
    }
}

void LanSyncManager::onSocketReadyRead(QTcpSocket *sock)
{
    if (!m_sockets.contains(sock))
        return;

    SocketCtx &ctx = m_sockets[sock];
    ctx.rxBuffer.append(sock->readAll());

    while (ctx.rxBuffer.size() >= 4) {
        const quint32 frameLen = qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(ctx.rxBuffer.constData()));
        if (frameLen == 0 || frameLen > kMaxFrameBytes) {
            ++m_rejectedPackets;
            sock->abort();
            return;
        }
        if (static_cast<quint32>(ctx.rxBuffer.size() - 4) < frameLen)
            break;

        const QByteArray wireFrame = ctx.rxBuffer.mid(4, static_cast<int>(frameLen));
        ctx.rxBuffer.remove(0, 4 + static_cast<int>(frameLen));

        QByteArray plain;
        if (!decryptFrame(wireFrame, m_password, plain)) {
            ++m_rejectedPackets;
            sock->abort();
            return;
        }
        handleDecryptedFrame(sock, plain);
        if (!m_sockets.contains(sock))
            return;
    }
}

void LanSyncManager::sendHello(QTcpSocket *sock)
{
    QJsonObject obj;
    obj[QStringLiteral("type")] = QStringLiteral("HELLO");
    obj[QStringLiteral("deviceId")] = m_deviceId;
    obj[QStringLiteral("deviceName")] = m_deviceName;
    obj[QStringLiteral("tcpPort")] = static_cast<int>(listeningTcpPort());
    sendPacket(sock, obj);
}

QJsonObject LanSyncManager::buildManifestPayload() const
{
    QJsonObject msg;
    msg[QStringLiteral("type")] = QStringLiteral("MANIFEST");
    if (!m_storage)
        return msg;

    QJsonArray notesArr;
    for (const SyncNoteMeta &m : m_storage->allSyncMeta()) {
        QJsonObject o;
        o[QStringLiteral("project")] = m.project;
        o[QStringLiteral("noteId")] = m.noteId;
        o[QStringLiteral("sha1")] = QString::fromLatin1(m.contentSha1);
        o[QStringLiteral("updatedMs")] = static_cast<double>(m.updatedMs);
        o[QStringLiteral("pinned")] = m.pinned;
        o[QStringLiteral("assets")] = QJsonArray::fromStringList(m.assetNames);
        notesArr.append(o);
    }

    QJsonArray tombArr;
    for (const SyncTombstone &t : m_storage->loadTombstones()) {
        QJsonObject o;
        o[QStringLiteral("project")] = t.project;
        o[QStringLiteral("noteId")] = t.noteId;
        o[QStringLiteral("deletedMs")] = static_cast<double>(t.deletedMs);
        tombArr.append(o);
    }

    QJsonArray projTombArr;
    for (const SyncProjectTombstone &pt : m_storage->loadProjectTombstones()) {
        QJsonObject o;
        o[QStringLiteral("project")] = pt.project;
        o[QStringLiteral("deletedMs")] = static_cast<double>(pt.deletedMs);
        projTombArr.append(o);
    }

    msg[QStringLiteral("notes")] = notesArr;
    msg[QStringLiteral("tombstones")] = tombArr;
    msg[QStringLiteral("projectTombstones")] = projTombArr;
    return msg;
}

void LanSyncManager::sendManifest(QTcpSocket *sock)
{
    if (!m_storage)
        return;
    sendPacket(sock, buildManifestPayload());
}

void LanSyncManager::sendNoteData(QTcpSocket *sock, const QString &project, const QString &noteId)
{
    if (!m_storage)
        return;

    const QString content = m_storage->readNote(project, noteId);
    const QStringList assets = StorageManager::extractAssetNames(content);
    for (const QString &asset : assets)
        sendAssetData(sock, asset);

    QJsonObject msg;
    msg[QStringLiteral("type")] = QStringLiteral("NOTE_DATA");
    msg[QStringLiteral("project")] = project;
    msg[QStringLiteral("noteId")] = noteId;
    msg[QStringLiteral("content")] = content;
    msg[QStringLiteral("updatedMs")] = static_cast<double>(m_storage->noteUpdatedMs(project, noteId));
    msg[QStringLiteral("pinned")] = m_storage->isNotePinned(project, noteId);
    sendPacket(sock, msg);
}

void LanSyncManager::sendAssetData(QTcpSocket *sock, const QString &assetName)
{
    if (!m_storage)
        return;
    const QByteArray bytes = m_storage->readAssetBytes(assetName);
    if (bytes.isEmpty())
        return;

    QJsonObject msg;
    msg[QStringLiteral("type")] = QStringLiteral("ASSET_DATA");
    msg[QStringLiteral("assetName")] = assetName;
    sendPacket(sock, msg, bytes);
}

void LanSyncManager::handleDecryptedFrame(QTcpSocket *sock, const QByteArray &plainFrame)
{
    const int sep = plainFrame.indexOf('\0');
    const QByteArray jsonPart = (sep >= 0) ? plainFrame.left(sep) : plainFrame;
    const QByteArray binaryTail = (sep >= 0) ? plainFrame.mid(sep + 1) : QByteArray();

    const QJsonDocument doc = QJsonDocument::fromJson(jsonPart);
    if (!doc.isObject())
        return;
    const QJsonObject obj = doc.object();
    const QString type = obj.value(QStringLiteral("type")).toString();

    if (type == QLatin1String("HELLO")) {
        const QString remoteId = obj.value(QStringLiteral("deviceId")).toString();
        const QString remoteName = obj.value(QStringLiteral("deviceName")).toString();
        const quint16 remotePort = static_cast<quint16>(obj.value(QStringLiteral("tcpPort")).toInt(0));
        if (remoteId.isEmpty() || remoteId == m_deviceId) {
            sock->abort();
            return;
        }

        // Deduplicate if an active connection with this peer already exists
        if (QTcpSocket *existing = socketForPeer(remoteId)) {
            if (existing != sock) {
                sock->disconnectFromHost();
                return;
            }
        }

        SocketCtx &ctx = m_sockets[sock];
        ctx.peerDeviceId = remoteId;
        ctx.peerDeviceName = remoteName.isEmpty() ? remoteId : remoteName;
        ctx.authenticated = true;

        PeerInfo info = m_peers.value(remoteId);
        info.deviceId = remoteId;
        info.deviceName = ctx.peerDeviceName;
        if (info.address.isNull())
            info.address = sock->peerAddress();
        if (remotePort > 0)
            info.tcpPort = remotePort;
        info.lastSeenMs = QDateTime::currentMSecsSinceEpoch();
        info.connected = true;
        m_peers.insert(remoteId, info);

        if (ctx.inbound)
            sendHello(sock);
        sendManifest(sock);

        emit peersChanged();
        updateComputedState();
        emit syncNotice(QStringLiteral("已安全连接设备：%1").arg(ctx.peerDeviceName));
        return;
    }

    if (!m_sockets.value(sock).authenticated) {
        sock->abort();
        return;
    }

    const QString peerId = m_sockets.value(sock).peerDeviceId;
    const QString peerName = m_sockets.value(sock).peerDeviceName;
    processSyncMessage(obj, binaryTail, sock, peerId, peerName);
}

bool LanSyncManager::processSyncMessage(const QJsonObject &obj,
                                        const QByteArray &binaryTail,
                                        QTcpSocket *replySock,
                                        const QString &peerId,
                                        const QString &peerName)
{
    const QString type = obj.value(QStringLiteral("type")).toString();

    if (type == QLatin1String("MANIFEST")) {
        if (!m_storage)
            return false;

        bool changedAny = false;
        const QJsonArray projTombs = obj.value(QStringLiteral("projectTombstones")).toArray();
        for (const QJsonValue &v : projTombs) {
            const QJsonObject ptObj = v.toObject();
            const QString proj = ptObj.value(QStringLiteral("project")).toString();
            const qint64 deletedMs = static_cast<qint64>(ptObj.value(QStringLiteral("deletedMs")).toDouble(0));
            if (m_storage->applyRemoteDeleteProject(proj, deletedMs)) {
                changedAny = true;
                emit remoteDataChanged(proj, QString());
            }
        }

        const QJsonArray tombs = obj.value(QStringLiteral("tombstones")).toArray();
        for (const QJsonValue &v : tombs) {
            const QJsonObject tObj = v.toObject();
            const QString proj = tObj.value(QStringLiteral("project")).toString();
            const QString noteId = tObj.value(QStringLiteral("noteId")).toString();
            const qint64 deletedMs = static_cast<qint64>(tObj.value(QStringLiteral("deletedMs")).toDouble(0));
            if (m_storage->applyRemoteDelete(proj, noteId, deletedMs)) {
                changedAny = true;
                emit remoteDataChanged(proj, noteId);
            }
        }

        const QList<SyncNoteMeta> localList = m_storage->allSyncMeta();
        QHash<QString, SyncNoteMeta> localMap;
        for (const SyncNoteMeta &m : localList)
            localMap.insert(m.project + QLatin1Char('/') + m.noteId, m);

        QHash<QString, qint64> localTombMap;
        for (const SyncTombstone &t : m_storage->loadTombstones())
            localTombMap.insert(t.project + QLatin1Char('/') + t.noteId, t.deletedMs);

        QHash<QString, qint64> localProjTombMap;
        for (const SyncProjectTombstone &pt : m_storage->loadProjectTombstones())
            localProjTombMap.insert(pt.project, pt.deletedMs);

        const QJsonArray notes = obj.value(QStringLiteral("notes")).toArray();
        for (const QJsonValue &v : notes) {
            const QJsonObject nObj = v.toObject();
            const QString proj = nObj.value(QStringLiteral("project")).toString();
            const QString cleanProj = StorageManager::sanitizeName(proj);
            const QString noteId = nObj.value(QStringLiteral("noteId")).toString();
            const QByteArray remoteSha = nObj.value(QStringLiteral("sha1")).toString().toLatin1();
            const qint64 remoteUpdated = static_cast<qint64>(nObj.value(QStringLiteral("updatedMs")).toDouble(0));
            const bool remotePinned = nObj.value(QStringLiteral("pinned")).toBool(false);
            const QJsonArray assetsArr = nObj.value(QStringLiteral("assets")).toArray();

            const QString key = cleanProj + QLatin1Char('/') + noteId;
            if (localProjTombMap.value(cleanProj, 0) >= remoteUpdated
                || localTombMap.value(key, 0) >= remoteUpdated) {
                continue;
            }

            if (replySock) {
                for (const QJsonValue &av : assetsArr) {
                    const QString aName = av.toString();
                    const QString localAssetPath = m_storage->resolveAssetFileNamePath(aName);
                    if (!localAssetPath.isEmpty() && !QFileInfo::exists(localAssetPath)) {
                        QJsonObject reqA;
                        reqA[QStringLiteral("type")] = QStringLiteral("GET_ASSET");
                        reqA[QStringLiteral("assetName")] = aName;
                        sendPacket(replySock, reqA);
                    }
                }

                const bool hasLocal = localMap.contains(key);
                const SyncNoteMeta loc = localMap.value(key);
                if (!hasLocal || (remoteUpdated > loc.updatedMs && (remoteSha != loc.contentSha1 || remotePinned != loc.pinned))) {
                    QJsonObject reqN;
                    reqN[QStringLiteral("type")] = QStringLiteral("GET_NOTE");
                    reqN[QStringLiteral("project")] = proj;
                    reqN[QStringLiteral("noteId")] = noteId;
                    sendPacket(replySock, reqN);
                }
            }
        }
        if (changedAny)
            pulseSyncingState();
        return changedAny;
    }

    if (type == QLatin1String("GET_NOTE")) {
        if (replySock) {
            sendNoteData(replySock,
                         obj.value(QStringLiteral("project")).toString(),
                         obj.value(QStringLiteral("noteId")).toString());
        }
        return false;
    }

    if (type == QLatin1String("GET_ASSET")) {
        if (replySock)
            sendAssetData(replySock, obj.value(QStringLiteral("assetName")).toString());
        return false;
    }

    if (type == QLatin1String("ASSET_DATA")) {
        if (m_storage) {
            const QString name = obj.value(QStringLiteral("assetName")).toString();
            if (m_storage->saveAssetBytesIfMissing(name, binaryTail)) {
                pulseSyncingState();
                emit remoteDataChanged(QString(), QString());
                return true;
            }
        }
        return false;
    }

    if (type == QLatin1String("NOTE_DATA")) {
        if (!m_storage)
            return false;
        const QString proj = obj.value(QStringLiteral("project")).toString();
        const QString noteId = obj.value(QStringLiteral("noteId")).toString();
        const QString content = obj.value(QStringLiteral("content")).toString();
        const qint64 updatedMs = static_cast<qint64>(obj.value(QStringLiteral("updatedMs")).toDouble(0));
        const bool pinned = obj.value(QStringLiteral("pinned")).toBool(false);

        if (replySock) {
            for (const QString &asset : StorageManager::extractAssetNames(content)) {
                const QString abs = m_storage->resolveAssetFileNamePath(asset);
                if (!abs.isEmpty() && !QFileInfo::exists(abs)) {
                    QJsonObject reqA;
                    reqA[QStringLiteral("type")] = QStringLiteral("GET_ASSET");
                    reqA[QStringLiteral("assetName")] = asset;
                    sendPacket(replySock, reqA);
                }
            }
        }

        if (m_storage->applyRemoteNote(proj, noteId, content, updatedMs, pinned)) {
            if (!peerId.isEmpty() && m_peers.contains(peerId)) {
                PeerInfo p = m_peers.value(peerId);
                p.lastSyncedMs = QDateTime::currentMSecsSinceEpoch();
                m_peers.insert(peerId, p);
                emit peersChanged();
            }
            pulseSyncingState();
            emit remoteDataChanged(proj, noteId);
            return true;
        }
        return false;
    }

    if (type == QLatin1String("DELETE_NOTE")) {
        if (!m_storage)
            return false;
        const QString proj = obj.value(QStringLiteral("project")).toString();
        const QString noteId = obj.value(QStringLiteral("noteId")).toString();
        const qint64 deletedMs = static_cast<qint64>(obj.value(QStringLiteral("deletedMs")).toDouble(0));
        if (m_storage->applyRemoteDelete(proj, noteId, deletedMs)) {
            pulseSyncingState();
            emit remoteDataChanged(proj, noteId);
            return true;
        }
        return false;
    }

    if (type == QLatin1String("DELETE_PROJECT")) {
        if (!m_storage)
            return false;
        const QString proj = obj.value(QStringLiteral("project")).toString();
        const qint64 deletedMs = static_cast<qint64>(obj.value(QStringLiteral("deletedMs")).toDouble(0));
        if (m_storage->applyRemoteDeleteProject(proj, deletedMs)) {
            pulseSyncingState();
            emit remoteDataChanged(proj, QString());
            return true;
        }
        return false;
    }

    if (type == QLatin1String("FOCUS_LOCK")) {
        emit remoteFocusLockChanged(obj.value(QStringLiteral("project")).toString(),
                                    obj.value(QStringLiteral("noteId")).toString(),
                                    peerName,
                                    obj.value(QStringLiteral("locked")).toBool(false));
        return false;
    }

    if (type == QLatin1String("LIVE_TEXT")) {
        pulseSyncingState();
        emit remoteLiveTextReceived(obj.value(QStringLiteral("project")).toString(),
                                    obj.value(QStringLiteral("noteId")).toString(),
                                    obj.value(QStringLiteral("content")).toString());
        return false;
    }
    return false;
}

void LanSyncManager::syncNow()
{
    if (!m_enabled || m_password.isEmpty())
        return;
    onBroadcastTick();
    for (const PeerInfo &p : m_peers) {
        if (!p.connected)
            connectToPeer(p.deviceId);
    }
    for (auto it = m_sockets.begin(); it != m_sockets.end(); ++it) {
        if (it.value().authenticated && it.key()->state() == QAbstractSocket::ConnectedState)
            sendManifest(it.key());
    }
    pulseSyncingState();
}

void LanSyncManager::notifyLocalNoteSaved(const QString &project, const QString &noteId)
{
    if (!m_enabled)
        return;
    for (auto it = m_sockets.begin(); it != m_sockets.end(); ++it) {
        if (it.value().authenticated && it.key()->state() == QAbstractSocket::ConnectedState)
            sendNoteData(it.key(), project, noteId);
    }
}

void LanSyncManager::notifyLocalNoteDeleted(const QString &project, const QString &noteId, qint64 deletedMs)
{
    if (!m_enabled)
        return;
    QJsonObject msg;
    msg[QStringLiteral("type")] = QStringLiteral("DELETE_NOTE");
    msg[QStringLiteral("project")] = project;
    msg[QStringLiteral("noteId")] = noteId;
    msg[QStringLiteral("deletedMs")] = static_cast<double>(deletedMs);
    broadcastPacket(msg);
}

void LanSyncManager::notifyLocalProjectDeleted(const QString &project, qint64 deletedMs)
{
    if (!m_enabled)
        return;
    QJsonObject msg;
    msg[QStringLiteral("type")] = QStringLiteral("DELETE_PROJECT");
    msg[QStringLiteral("project")] = project;
    msg[QStringLiteral("deletedMs")] = static_cast<double>(deletedMs);
    broadcastPacket(msg);
}

void LanSyncManager::sendFocusLock(const QString &project, const QString &noteId, bool locked)
{
    if (!m_enabled)
        return;
    QJsonObject msg;
    msg[QStringLiteral("type")] = QStringLiteral("FOCUS_LOCK");
    msg[QStringLiteral("project")] = project;
    msg[QStringLiteral("noteId")] = noteId;
    msg[QStringLiteral("locked")] = locked;
    broadcastPacket(msg);
}

void LanSyncManager::sendLiveEditText(const QString &project, const QString &noteId, const QString &content)
{
    if (!m_enabled)
        return;
    QJsonObject msg;
    msg[QStringLiteral("type")] = QStringLiteral("LIVE_TEXT");
    msg[QStringLiteral("project")] = project;
    msg[QStringLiteral("noteId")] = noteId;
    msg[QStringLiteral("content")] = content;
    broadcastPacket(msg);
}
