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

    void subscriptionDatesValidateAndKeepCalendarDay()
    {
        auto loadJs = [](QJSEngine &engine, const QString &path) {
            QFile f(path);
            QVERIFY2(f.open(QIODevice::ReadOnly), qPrintable(path));
            QString src = QString::fromUtf8(f.readAll());
            if (src.startsWith(QStringLiteral(".pragma library")))
                src = src.mid(src.indexOf(QLatin1Char('\n')) + 1);
            const QJSValue evaluated = engine.evaluate(src, path);
            QVERIFY2(!evaluated.isError(), qPrintable(evaluated.toString()));
        };
        QJSEngine engine;
        loadJs(engine, QStringLiteral(AIUM_SOURCE_DIR "/src/app/qml/subscriptions.js"));
        loadJs(engine, QStringLiteral(AIUM_SOURCE_DIR "/src/app/qml/helpers.js"));
        const QJSValue global = engine.globalObject();
        auto fn = [&](const char *name) { return global.property(QString::fromLatin1(name)); };
        auto form = [&](const QVariantMap &m) { return engine.toScriptValue(m); };

        // Invalid calendar dates are rejected with field errors, never silently stored.
        for (const QString &bad : {QStringLiteral("2027-02-30"), QStringLiteral("2026-13-40"),
                                   QStringLiteral("2027-1-5"), QStringLiteral("2027-01-15T00:00:00Z"),
                                   QStringLiteral("not-a-date"), QStringLiteral("2027-04-31")}) {
            const QJSValue res = fn("validateManual").call(QJSValueList{form({
                {QStringLiteral("name"), QStringLiteral("Pro")},
                {QStringLiteral("price"), QStringLiteral("10")},
                {QStringLiteral("currency"), QStringLiteral("USD")},
                {QStringLiteral("renewsAt"), bad}}) });
            QVERIFY2(!res.property(QStringLiteral("ok")).toBool(), qPrintable(bad));
            QCOMPARE(res.property(QStringLiteral("errors")).property(QStringLiteral("renewsAt")).toString(),
                     QStringLiteral("errDate"));
        }
        // Invalid prices are rejected; comma decimals and zero are accepted.
        for (const QString &bad : {QStringLiteral("-1"), QStringLiteral("abc"), QStringLiteral("1.2.3"),
                                   QStringLiteral("-0.01"), QStringLiteral("1e3")}) {
            const QJSValue res = fn("validateManual").call(QJSValueList{form({
                {QStringLiteral("name"), QStringLiteral("Pro")}, {QStringLiteral("price"), bad},
                {QStringLiteral("currency"), QStringLiteral("USD")}}) });
            QVERIFY2(!res.property(QStringLiteral("ok")).toBool(), qPrintable(bad));
            QCOMPARE(res.property(QStringLiteral("errors")).property(QStringLiteral("price")).toString(),
                     QStringLiteral("errManualPrice"));
        }
        // Missing name with any manual data, and reversed date order, are rejected.
        QJSValue nameRes = fn("validateManual").call(QJSValueList{form({
            {QStringLiteral("name"), QStringLiteral("")}, {QStringLiteral("price"), QStringLiteral("10")},
            {QStringLiteral("currency"), QStringLiteral("USD")}}) });
        QVERIFY(!nameRes.property(QStringLiteral("ok")).toBool());
        QCOMPARE(nameRes.property(QStringLiteral("errors")).property(QStringLiteral("name")).toString(),
                 QStringLiteral("errSubscriptionName"));
        QJSValue orderRes = fn("validateManual").call(QJSValueList{form({
            {QStringLiteral("name"), QStringLiteral("Pro")}, {QStringLiteral("renewsAt"), QStringLiteral("2027-02-01")},
            {QStringLiteral("expiresAt"), QStringLiteral("2027-01-15")}, {QStringLiteral("currency"), QStringLiteral("USD")}}) });
        QVERIFY(!orderRes.property(QStringLiteral("ok")).toBool());
        QCOMPARE(orderRes.property(QStringLiteral("errors")).property(QStringLiteral("expiresAt")).toString(),
                 QStringLiteral("errDateOrder"));
        QJSValue badCurrency = fn("validateManual").call(QJSValueList{form({
            {QStringLiteral("name"), QStringLiteral("Pro")}, {QStringLiteral("currency"), QStringLiteral("US")}}) });
        QVERIFY(!badCurrency.property(QStringLiteral("ok")).toBool());
        QCOMPARE(badCurrency.property(QStringLiteral("errors")).property(QStringLiteral("currency")).toString(),
                 QStringLiteral("errCurrency"));

        // A valid entry is stored as noon UTC so the calendar day never shifts.
        const QJSValue built = fn("buildManualSubscription").call(QJSValueList{form({
            {QStringLiteral("name"), QStringLiteral("  Pro  ")},
            {QStringLiteral("price"), QStringLiteral("19,99")},
            {QStringLiteral("currency"), QStringLiteral("eur")},
            {QStringLiteral("billingPeriod"), QStringLiteral("yearly")},
            {QStringLiteral("renewsAt"), QStringLiteral("2027-01-15")},
            {QStringLiteral("expiresAt"), QStringLiteral("2027-02-01")},
            {QStringLiteral("enabled"), true}}) });
        QVERIFY(built.property(QStringLiteral("ok")).toBool());
        const QJSValue value = built.property(QStringLiteral("value"));
        QCOMPARE(value.property(QStringLiteral("name")).toString(), QStringLiteral("Pro"));
        QCOMPARE(value.property(QStringLiteral("currency")).toString(), QStringLiteral("EUR"));
        QCOMPARE(value.property(QStringLiteral("billingPeriod")).toString(), QStringLiteral("yearly"));
        QCOMPARE(value.property(QStringLiteral("price")).toNumber(), 19.99);
        QCOMPARE(value.property(QStringLiteral("renewsAt")).toString(), QStringLiteral("2027-01-15T12:00:00Z"));
        QCOMPARE(value.property(QStringLiteral("expiresAt")).toString(), QStringLiteral("2027-02-01T12:00:00Z"));
        QVERIFY(value.property(QStringLiteral("enabled")).toBool());

        // Save -> reload keeps the typed dates (independent of the current timezone).
        const QJSValue reloaded = fn("formFromManual").call(QJSValueList{value});
        QCOMPARE(reloaded.property(QStringLiteral("name")).toString(), QStringLiteral("Pro"));
        QCOMPARE(reloaded.property(QStringLiteral("price")).toString(), QStringLiteral("19.99"));
        QCOMPARE(reloaded.property(QStringLiteral("renewsAt")).toString(), QStringLiteral("2027-01-15"));
        QCOMPARE(reloaded.property(QStringLiteral("expiresAt")).toString(), QStringLiteral("2027-02-01"));
        QCOMPARE(reloaded.property(QStringLiteral("billingPeriod")).toString(), QStringLiteral("yearly"));

        // Displaying the stored value yields the same day in every timezone.
        auto formatDate = [&](const QString &iso) {
            return fn("formatDate").call(QJSValueList{QJSValue(iso)}).toString();
        };
        QCOMPARE(formatDate(QStringLiteral("2027-01-15T12:00:00Z")), QStringLiteral("2027-01-15"));
        QCOMPARE(formatDate(QStringLiteral("2027-01-15")), QStringLiteral("2027-01-15"));
        QCOMPARE(formatDate(QStringLiteral("2027-02-01T12:00:00Z")), QStringLiteral("2027-02-01"));
        QCOMPARE(formatDate(QString()), QStringLiteral("—"));

        // An empty manual form is accepted and clears the manual data.
        const QJSValue empty = fn("buildManualSubscription").call(QJSValueList{form({
            {QStringLiteral("name"), QStringLiteral("")}, {QStringLiteral("price"), QStringLiteral("")},
            {QStringLiteral("currency"), QStringLiteral("USD")}, {QStringLiteral("renewsAt"), QStringLiteral("")},
            {QStringLiteral("expiresAt"), QStringLiteral("")}, {QStringLiteral("enabled"), true}}) });
        QVERIFY(empty.property(QStringLiteral("ok")).toBool());
        QVERIFY(!empty.property(QStringLiteral("value")).property(QStringLiteral("enabled")).toBool());
        QCOMPARE(empty.property(QStringLiteral("value")).property(QStringLiteral("renewsAt")).toString(), QString());
    }
};

QTEST_GUILESS_MAIN(TestLocalTime)
#include "test_localtime.moc"
