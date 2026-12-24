#include <QDateTime>
#include <QFile>
#include <QJSEngine>
#include <QJSValue>
#include <QTest>

class TestLocalTime : public QObject {
    Q_OBJECT
private slots:
    void appletUsesLocalTime()
    {
        QFile f(QStringLiteral(AIUM_SOURCE_DIR "/plasma-applet/package/contents/ui/timeformat.js"));
        QVERIFY2(f.open(QIODevice::ReadOnly), qPrintable(f.fileName()));
        QJSEngine engine;
        const QJSValue evaluated = engine.evaluate(QString::fromUtf8(f.readAll()));
        QVERIFY2(!evaluated.isError(), qPrintable(evaluated.toString()));

        auto formatLocalTime = [&engine](const QString &iso) {
            QJSValue fn = engine.globalObject().property(QStringLiteral("formatLocalTime"));
            return fn.call(QJSValueList{QJSValue(iso)}).toString();
        };

        // Run with TZ=Europe/Warsaw (CET/CEST) from CTest.
        QCOMPARE(formatLocalTime(QStringLiteral("2026-01-15T11:30:00Z")), QStringLiteral("12:30"));
        QCOMPARE(formatLocalTime(QStringLiteral("2026-07-15T11:30:00Z")), QStringLiteral("13:30"));

        const QDateTime now = QDateTime::currentDateTimeUtc();
        QCOMPARE(formatLocalTime(now.toString(Qt::ISODate)), now.toLocalTime().toString(QStringLiteral("HH:mm")));
        QCOMPARE(formatLocalTime(QString()), QStringLiteral("—"));
    }
};

QTEST_GUILESS_MAIN(TestLocalTime)
#include "test_localtime.moc"
