#include "core/secretstore.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QProcess>
#include <QStandardPaths>

namespace aium {

namespace {
const QString kAppId = QStringLiteral("ai-usage-monitor");
const QString kFolder = QStringLiteral("ai-usage-monitor");
const QString kPrefix = QStringLiteral("aium:");
} // namespace

SecretStore::SecretStore(QObject *parent) : QObject(parent)
{
    m_memoryAllowed = qEnvironmentVariableIntValue("AIUM_ALLOW_MEMORY_SECRETS") == 1;
}

bool SecretStore::toolExists(const QString &name) const
{
    return !QStandardPaths::findExecutable(name).isEmpty();
}

bool SecretStore::persistentBackendAvailable() const
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected() && (bus.interface()->isServiceRegistered("org.kde.kwalletd6")
                              || bus.interface()->isServiceRegistered("org.kde.kwalletd5")))
        return true;
    return toolExists("secret-tool");
}

QString SecretStore::backendName() const
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected() && bus.interface()->isServiceRegistered("org.kde.kwalletd6"))
        return "kwallet6";
    if (bus.isConnected() && bus.interface()->isServiceRegistered("org.kde.kwalletd5"))
        return "kwallet5";
    if (toolExists("secret-tool"))
        return "secret-service";
    return "unavailable";
}

QString SecretStore::kwalletGet(const QString &key, const QString &service, const QString &iface) const
{
    QVariant handle;
    {
        QDBusMessage call = QDBusMessage::createMethodCall(
            service, service.contains("walletd5") ? "/modules/kwalletd5" : "/modules/kwalletd6",
            iface, "openWallet");
        call << QStringLiteral("kdewallet") << qlonglong(0) << kAppId;
        QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 1500);
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
            return {};
        handle = reply.arguments().constFirst();
    }
    const QString path = service.contains("walletd5") ? "/modules/kwalletd5" : "/modules/kwalletd6";
    QDBusMessage read = QDBusMessage::createMethodCall(service, path, iface, "readPassword");
    read << handle.toInt() << kFolder << key << kAppId;
    const QDBusMessage reply = QDBusConnection::sessionBus().call(read, QDBus::Block, 1500);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return {};
    return reply.arguments().constFirst().toString();
}

bool SecretStore::kwalletSet(const QString &key, const QString &value, QString *error)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    const bool v6 = bus.interface()->isServiceRegistered("org.kde.kwalletd6");
    const QString service = v6 ? "org.kde.kwalletd6" : "org.kde.kwalletd5";
    if (!v6 && !bus.interface()->isServiceRegistered("org.kde.kwalletd5"))
        return false;
    const QString iface = v6 ? "org.kde.KWallet" : "org.kde.KWallet";
    const QString path = v6 ? "/modules/kwalletd6" : "/modules/kwalletd5";
    QDBusMessage open = QDBusMessage::createMethodCall(service, path, iface, "openWallet");
    open << QStringLiteral("kdewallet") << qlonglong(0) << kAppId;
    const QDBusMessage openReply = bus.call(open, QDBus::Block, 2500);
    if (openReply.type() != QDBusMessage::ReplyMessage || openReply.arguments().isEmpty()) {
        if (error)
            *error = QStringLiteral("KWallet refused to open the default wallet");
        return false;
    }
    const int handle = openReply.arguments().constFirst().toInt();
    QDBusMessage hasFolderCall = QDBusMessage::createMethodCall(service, path, iface, "hasFolder");
    hasFolderCall << handle << kFolder << kAppId;
    const QDBusMessage hf = bus.call(hasFolderCall, QDBus::Block, 1500);
    if (hf.type() == QDBusMessage::ReplyMessage && !hf.arguments().value(0).toBool()) {
        QDBusMessage create = QDBusMessage::createMethodCall(service, path, iface, "createFolder");
        create << handle << kFolder << kAppId;
        bus.call(create, QDBus::Block, 1500);
    }
    QDBusMessage write = QDBusMessage::createMethodCall(service, path, iface, "writePassword");
    write << handle << kFolder << key << value << kAppId;
    const QDBusMessage reply = bus.call(write, QDBus::Block, 2500);
    if (reply.type() != QDBusMessage::ReplyMessage || !reply.arguments().value(0).toBool()) {
        if (error)
            *error = QStringLiteral("KWallet writePassword failed");
        return false;
    }
    return true;
}

QString SecretStore::secretToolGet(const QString &key) const
{
    QProcess p;
    p.start("secret-tool", {"lookup", "application", kAppId, "key", key});
    if (!p.waitForFinished(1500))
        return {};
    if (p.exitCode() != 0)
        return {};
    return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
}

bool SecretStore::secretToolSet(const QString &key, const QString &value, QString *error)
{
    QProcess p;
    p.start("secret-tool", {"store", "--label", "AI Usage Monitor: " + key,
                            "application", kAppId, "key", key});
    if (!p.waitForStarted(1000)) {
        if (error)
            *error = QStringLiteral("secret-tool not available");
        return false;
    }
    p.write(value.toUtf8());
    p.closeWriteChannel();
    if (!p.waitForFinished(2500) || p.exitCode() != 0) {
        if (error)
            *error = QString::fromUtf8(p.readAllStandardError()).trimmed();
        return false;
    }
    return true;
}

QString SecretStore::get(const QString &key) const
{
    if (key.isEmpty())
        return {};
    if (m_memory.contains(key))
        return m_memory.value(key);
    const QString full = kPrefix + key;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        if (bus.interface()->isServiceRegistered("org.kde.kwalletd6")) {
            const QString v = kwalletGet(full, "org.kde.kwalletd6", "org.kde.KWallet");
            if (!v.isEmpty())
                return v;
        } else if (bus.interface()->isServiceRegistered("org.kde.kwalletd5")) {
            const QString v = kwalletGet(full, "org.kde.kwalletd5", "org.kde.KWallet");
            if (!v.isEmpty())
                return v;
        }
    }
    if (toolExists("secret-tool")) {
        const QString v = secretToolGet(full);
        if (!v.isEmpty())
            return v;
    }
    return {};
}

bool SecretStore::set(const QString &key, const QString &value, QString *error)
{
    if (key.isEmpty())
        return false;
    QDBusConnection bus = QDBusConnection::sessionBus();
    QString err;
    if (bus.isConnected()
        && (bus.interface()->isServiceRegistered("org.kde.kwalletd6")
            || bus.interface()->isServiceRegistered("org.kde.kwalletd5"))) {
        if (kwalletSet(kPrefix + key, value, &err)) {
            m_memory.insert(key, value);
            return true;
        }
    }
    if (toolExists("secret-tool")) {
        if (secretToolSet(kPrefix + key, value, &err)) {
            m_memory.insert(key, value);
            return true;
        }
    }
    if (m_memoryAllowed) {
        m_memory.insert(key, value);
        return true;
    }
    if (error)
        *error = err.isEmpty() ? QStringLiteral("No secure secret storage available (KWallet or Secret Service required)") : err;
    return false;
}

bool SecretStore::remove(const QString &key, QString *error)
{
    m_memory.remove(key);
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected() && bus.interface()->isServiceRegistered("org.kde.kwalletd6")) {
        QDBusMessage open = QDBusMessage::createMethodCall("org.kde.kwalletd6", "/modules/kwalletd6",
                                                           "org.kde.KWallet", "openWallet");
        open << QStringLiteral("kdewallet") << qlonglong(0) << kAppId;
        const QDBusMessage orp = bus.call(open, QDBus::Block, 1500);
        if (orp.type() == QDBusMessage::ReplyMessage && !orp.arguments().isEmpty()) {
            QDBusMessage rem = QDBusMessage::createMethodCall("org.kde.kwalletd6", "/modules/kwalletd6",
                                                              "org.kde.KWallet", "removeEntry");
            rem << orp.arguments().constFirst().toInt() << kFolder << (kPrefix + key) << kAppId;
            bus.call(rem, QDBus::Block, 1500);
        }
    }
    if (toolExists("secret-tool")) {
        QProcess p;
        p.start("secret-tool", {"clear", "application", kAppId, "key", kPrefix + key});
        p.waitForFinished(1500);
    }
    if (error)
        error->clear();
    return true;
}

QString SecretStore::maskSecret(const QString &value)
{
    if (value.isEmpty())
        return {};
    if (value.size() <= 8)
        return QStringLiteral("••••");
    return value.left(3) + QStringLiteral("…") + value.right(2);
}

} // namespace aium
