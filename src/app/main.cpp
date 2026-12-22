#include "appcontroller.h"
#include "core/settings.h"

#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QStandardPaths>
#include <QTimer>
#include <unistd.h>

namespace {

QString instanceSocketName()
{
    const QString override = qEnvironmentVariable("AIUM_INSTANCE_SOCKET").trimmed();
    if (!override.isEmpty())
        return override;
    return QStringLiteral("aium-app-%1").arg(static_cast<qulonglong>(::getuid()));
}

bool forwardToRunningInstance(const QString &socketName, const QStringList &args)
{
    QLocalSocket sock;
    sock.connectToServer(socketName);
    if (!sock.waitForConnected(700))
        return false;
    QJsonArray array;
    for (const QString &arg : args)
        array.append(arg);
    sock.write(QJsonDocument(array).toJson(QJsonDocument::Compact) + '\n');
    sock.flush();
    sock.waitForBytesWritten(700);
    sock.disconnectFromServer();
    return true;
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("Atom-66");
    QCoreApplication::setApplicationName("ai-usage-monitor");
    QCoreApplication::setApplicationVersion(QStringLiteral(AIUM_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("ai-usage-monitor"));
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    app.setWindowIcon(QIcon(":/assets/icons/ai-usage-monitor.svg"));

    // Single instance: a second launch (for example from the Plasma applet's
    // settings buttons) forwards its arguments to the running window, which
    // raises itself and switches to the requested view instead of opening a
    // duplicate settings window.
    const QString socketName = instanceSocketName();
    const QStringList forwardedArgs = QCoreApplication::arguments().mid(1);
    if (forwardToRunningInstance(socketName, forwardedArgs))
        return 0;

    QLocalServer instanceServer;
    QLocalServer::removeServer(socketName);
    if (!instanceServer.listen(socketName))
        qWarning("aium-app: could not start single-instance socket: %s", qPrintable(instanceServer.errorString()));

    aium::AppController controller;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("controller", &controller);
    engine.load(QUrl(QStringLiteral("qrc:/src/app/qml/Main.qml")));
    if (engine.rootObjects().isEmpty()) {
        qCritical("aium-app: failed to load QML interface");
        return 1;
    }

    QObject::connect(&instanceServer, &QLocalServer::newConnection, &controller, [&instanceServer, &controller]() {
        while (QLocalSocket *sock = instanceServer.nextPendingConnection()) {
            QObject::connect(sock, &QLocalSocket::readyRead, sock, [sock, &controller]() {
                QByteArray data = sock->property("aiumBuffer").toByteArray();
                data.append(sock->readAll());
                sock->setProperty("aiumBuffer", data);
                const int newline = data.indexOf('\n');
                if (newline < 0)
                    return;
                const QJsonDocument doc = QJsonDocument::fromJson(data.left(newline));
                if (doc.isArray()) {
                    QStringList args;
                    const QJsonArray array = doc.array();
                    for (const QJsonValue &value : array)
                        args.append(value.toString());
                    controller.activateFromCommandLine(args);
                }
                sock->disconnectFromServer();
            });
            QObject::connect(sock, &QLocalSocket::disconnected, sock, &QObject::deleteLater);
        }
    });

    const QByteArray screenshotPath = qgetenv("AIUM_SCREENSHOT_PATH");
    auto *rootWindow = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    if (rootWindow) {
        const int forcedWidth = qEnvironmentVariableIntValue("AIUM_WINDOW_WIDTH");
        const int forcedHeight = qEnvironmentVariableIntValue("AIUM_WINDOW_HEIGHT");
        if (forcedWidth > 0 || forcedHeight > 0)
            rootWindow->resize(forcedWidth > 0 ? forcedWidth : rootWindow->width(),
                               forcedHeight > 0 ? forcedHeight : rootWindow->height());
    }
    if (!screenshotPath.isEmpty()) {
        const int delayMs = qEnvironmentVariableIntValue("AIUM_SCREENSHOT_DELAY_MS") > 0
                                ? qEnvironmentVariableIntValue("AIUM_SCREENSHOT_DELAY_MS")
                                : 6000;
        QQuickWindow *window = rootWindow;
        if (window) {
            QTimer::singleShot(delayMs, window, [window, screenshotPath]() {
                const QImage image = window->grabWindow();
                if (image.save(QString::fromLocal8Bit(screenshotPath)))
                    qInfo("aium-app: screenshot saved to %s", screenshotPath.constData());
                else
                    qWarning("aium-app: screenshot save failed");
                QCoreApplication::quit();
            });
        }
    }
    return app.exec();
}
