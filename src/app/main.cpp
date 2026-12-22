#include "appcontroller.h"
#include "core/settings.h"

#include <QApplication>
#include <QIcon>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QTimer>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("Atom-66");
    QCoreApplication::setApplicationName("ai-usage-monitor");
    QCoreApplication::setApplicationVersion(QStringLiteral(AIUM_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("ai-usage-monitor"));
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    app.setWindowIcon(QIcon(":/assets/icons/ai-usage-monitor.svg"));

    aium::AppController controller;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("controller", &controller);
    engine.load(QUrl(QStringLiteral("qrc:/src/app/qml/Main.qml")));
    if (engine.rootObjects().isEmpty()) {
        qCritical("aium-app: failed to load QML interface");
        return 1;
    }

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
