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

bool SecretStore::kwalletRemove(const QString &key, const QString &service, const QString &iface,
                                QString *error) const
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        if (error)
            *error = QStringLiteral("D-Bus session bus is not connected");
        return false;
    }
    const QString path = service.contains(QLatin1String("walletd5")) ? QStringLiteral("/modules/kwalletd5")
                                                                     : QStringLiteral("/modules/kwalletd6");
    QDBusMessage open = QDBusMessage::createMethodCall(service, path, iface, "openWallet");
    open << QStringLiteral("kdewallet") << qlonglong(0) << kAppId;
    const QDBusMessage openReply = bus.call(open, QDBus::Block, 2500);
    if (openReply.type() != QDBusMessage::ReplyMessage || openReply.arguments().isEmpty()) {
        if (error) {
            *error = QStringLiteral("KWallet (%1) refused to open the default wallet").arg(service);
            if (!openReply.errorMessage().isEmpty())
                *error += QStringLiteral(": ") + openReply.errorMessage();
        }
        return false;
    }
    const int handle = openReply.arguments().constFirst().toInt();
    if (handle < 0) {
        if (error)
            *error = QStringLiteral("KWallet (%1) refused to open the default wallet").arg(service);
        return false;
    }

    auto entryPresent = [&](bool *known) -> bool {
        *known = false;
        QDBusMessage has = QDBusMessage::createMethodCall(service, path, iface, "hasEntry");
        has << handle << kFolder << key << kAppId;
        const QDBusMessage reply = bus.call(has, QDBus::Block, 1500);
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
            return false;
        *known = true;
        return reply.arguments().constFirst().toBool();
    };

    bool known = false;
    if (!entryPresent(&known) && known) {
        // Already absent — nothing left to remove.
        return true;
    }

    QDBusMessage rem = QDBusMessage::createMethodCall(service, path, iface, "removeEntry");
    rem << handle << kFolder << key << kAppId;
    const QDBusMessage reply = bus.call(rem, QDBus::Block, 2500);
    const bool removed = reply.type() == QDBusMessage::ReplyMessage && reply.arguments().value(0).toBool();
    if (!removed) {
        // KWallet returns false both for failures and for entries that no longer exist.
        bool stillKnown = false;
        const bool present = entryPresent(&stillKnown);
        if (stillKnown && !present)
            return true;
        if (error) {
            *error = QStringLiteral("KWallet (%1) removeEntry failed").arg(service);
            if (reply.type() == QDBusMessage::ErrorMessage && !reply.errorMessage().isEmpty())
                *error += QStringLiteral(": ") + reply.errorMessage();
        }
        return false;
    }
    // Confirm the entry is really gone before reporting success.
    bool confirmKnown = false;
    const bool stillPresent = entryPresent(&confirmKnown);
    if (confirmKnown && stillPresent) {
        if (error)
            *error = QStringLiteral("KWallet (%1) entry is still present after removeEntry").arg(service);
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

bool SecretStore::secretToolRemove(const QString &key, QString *error)
{
    QProcess p;
    p.start("secret-tool", {"clear", "application", kAppId, "key", key});
    if (!p.waitForStarted(1000)) {
        if (error)
            *error = QStringLiteral("secret-tool not available");
        return false;
    }
    if (!p.waitForFinished(2500)) {
        p.kill();
        p.waitForFinished(500);
        if (error)
            *error = QStringLiteral("secret-tool clear timed out");
        return false;
    }
    if (p.exitCode() != 0) {
        if (error) {
            const QString stderrText = QString::fromUtf8(p.readAllStandardError()).trimmed();
            *error = stderrText.isEmpty()
                         ? QStringLiteral("secret-tool clear failed (exit %1)").arg(p.exitCode())
                         : stderrText;
        }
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
    if (error)
        error->clear();
    if (key.isEmpty()) {
        if (error)
            *error = QStringLiteral("secret key is empty");
        return false;
    }
    m_memory.remove(key);
    const QString full = kPrefix + key;
    QStringList failures;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected() && bus.interface()) {
        for (const QString &service : {QStringLiteral("org.kde.kwalletd6"), QStringLiteral("org.kde.kwalletd5")}) {
            if (!bus.interface()->isServiceRegistered(service))
                continue;
            QString err;
            if (!kwalletRemove(full, service, QStringLiteral("org.kde.KWallet"), &err))
                failures.append(err.isEmpty() ? QStringLiteral("KWallet (%1) removal failed").arg(service) : err);
        }
    }
    if (toolExists("secret-tool")) {
        QString err;
        if (!secretToolRemove(full, &err))
            failures.append(err.isEmpty() ? QStringLiteral("secret-tool clear failed") : err);
    }
    if (!failures.isEmpty()) {
        if (error)
            *error = failures.join(QStringLiteral("; "));
        return false;
    }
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
