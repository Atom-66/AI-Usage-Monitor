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

    void appletPanelPercentFollowsRemainingModeAndLanguage()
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
        loadJs(engine, QStringLiteral(AIUM_SOURCE_DIR "/plasma-applet/package/contents/ui/appletutil.js"));
        loadJs(engine, QStringLiteral(AIUM_SOURCE_DIR "/plasma-applet/package/contents/ui/limitnames.js"));
        const QJSValue global = engine.globalObject();
        auto limit = [&](double percent) {
            QVariantMap m;
            m.insert(QStringLiteral("hasPercent"), true);
            m.insert(QStringLiteral("percent"), percent);
            return engine.toScriptValue(m);
        };
        auto panelPercent = [&](const QJSValue &l, bool showRemaining) {
            return global.property(QStringLiteral("panelPercent"))
                .call(QJSValueList{l, QJSValue(showRemaining)});
        };
        auto panelLabel = [&](const QJSValue &l, bool showRemaining, const QString &lang) {
            return global.property(QStringLiteral("panelLabel"))
                .call(QJSValueList{l, QJSValue(showRemaining), QJSValue(lang)}).toString();
        };
        auto effectiveLanguage = [&](const QString &appLang, const QString &locale) {
            return global.property(QStringLiteral("effectiveLanguage"))
                .call(QJSValueList{QJSValue(appLang), QJSValue(locale)}).toString();
        };
        auto limitTranslate = [&](const QString &name, const QString &lang) {
            return global.property(QStringLiteral("translate"))
                .call(QJSValueList{QJSValue(name), QJSValue(lang)}).toString();
        };

        // Used mode: 72% used. Remaining mode: 28% remaining, matching the popup.
        QVERIFY(!panelPercent(limit(72.4), false).isNull());
        QCOMPARE(panelPercent(limit(72.4), false).property(QStringLiteral("percent")).toNumber(), 72.4);
        QCOMPARE(panelPercent(limit(72.4), false).property(QStringLiteral("text")).toString(), QStringLiteral("72%"));
        QCOMPARE(panelPercent(limit(72.4), true).property(QStringLiteral("percent")).toNumber(), 27.6);
        QCOMPARE(panelPercent(limit(72.4), true).property(QStringLiteral("text")).toString(), QStringLiteral("28%"));
        QCOMPARE(panelPercent(limit(72.4), true).property(QStringLiteral("mode")).toString(), QStringLiteral("remaining"));
        // Non-percent limits never render a percent in the panel.
        QVariantMap amount;
        amount.insert(QStringLiteral("hasPercent"), false);
        QVERIFY(panelPercent(engine.toScriptValue(amount), true).isNull());

        // Labels carry a readable used/remaining suffix in the applet language.
        QCOMPARE(panelLabel(limit(72.4), false, QStringLiteral("en")), QStringLiteral("72% used"));
        QCOMPARE(panelLabel(limit(72.4), true, QStringLiteral("en")), QStringLiteral("28% remaining"));
        QCOMPARE(panelLabel(limit(72.4), false, QStringLiteral("pl")), QStringLiteral("72% wykorzystano"));
        QCOMPARE(panelLabel(limit(72.4), true, QStringLiteral("pl")), QStringLiteral("28% pozostało"));
        QCOMPARE(panelLabel(limit(0), true, QStringLiteral("pl")), QStringLiteral("100% pozostało"));
        QCOMPARE(panelLabel(limit(100), true, QStringLiteral("en")), QStringLiteral("0% remaining"));

        // The app language from the payload wins over Qt.locale(); locale is fallback.
        QCOMPARE(effectiveLanguage(QStringLiteral("pl"), QStringLiteral("en_US")), QStringLiteral("pl"));
        QCOMPARE(effectiveLanguage(QStringLiteral("en"), QStringLiteral("pl_PL")), QStringLiteral("en"));
        QCOMPARE(effectiveLanguage(QString(), QStringLiteral("pl_PL")), QStringLiteral("pl"));
        QCOMPARE(effectiveLanguage(QString(), QStringLiteral("en_US")), QStringLiteral("en"));

        // Limit name map generated from i18n matches the application strings.
        QCOMPARE(limitTranslate(QStringLiteral("Weekly limit"), QStringLiteral("pl")), QStringLiteral("Limit tygodniowy"));
        QCOMPARE(limitTranslate(QStringLiteral("Hourly limit"), QStringLiteral("pl")), QStringLiteral("Limit godzinowy"));
        QCOMPARE(limitTranslate(QStringLiteral("Claude and GPT models — 5-hour limit"), QStringLiteral("pl")),
                 QStringLiteral("Modele Claude i GPT — limit 5-godzinny"));
        // Composite names with a dynamic window part translate both sides.
        QCOMPARE(limitTranslate(QStringLiteral("Gemini Models — Hourly limit"), QStringLiteral("pl")),
                 QStringLiteral("Modele Gemini — limit godzinowy"));
        QCOMPARE(limitTranslate(QStringLiteral("Weekly limit"), QStringLiteral("en")), QStringLiteral("Weekly limit"));
        QCOMPARE(limitTranslate(QStringLiteral("unknown limit"), QStringLiteral("pl")), QStringLiteral("unknown limit"));
    }

    void appletRenewalDateUsesLocalCalendarDate()
    {
        QFile f(QStringLiteral(AIUM_SOURCE_DIR "/plasma-applet/package/contents/ui/timeformat.js"));
        QVERIFY2(f.open(QIODevice::ReadOnly), qPrintable(f.fileName()));
        QJSEngine engine;
        const QJSValue evaluated = engine.evaluate(QString::fromUtf8(f.readAll()));
        QVERIFY2(!evaluated.isError(), qPrintable(evaluated.toString()));
        auto formatLocalDate = [&engine](const QString &iso) {
            return engine.globalObject().property(QStringLiteral("formatLocalDate"))
                .call(QJSValueList{QJSValue(iso)}).toString();
        };

        // TZ=Europe/Warsaw: 23:30 UTC is already the next local day (00:30 CET).
        QCOMPARE(formatLocalDate(QStringLiteral("2027-01-15T23:30:00Z")), QStringLiteral("2027-01-16"));
        // Noon UTC calendar dates (stored by subscription editors) keep their day everywhere.
        QCOMPARE(formatLocalDate(QStringLiteral("2027-01-15T12:00:00Z")), QStringLiteral("2027-01-15"));
        QCOMPARE(formatLocalDate(QStringLiteral("2027-01-15")), QStringLiteral("2027-01-15"));
        // Summer time (CEST, UTC+2) still uses the local calendar day.
        QCOMPARE(formatLocalDate(QStringLiteral("2027-07-15T22:30:00Z")), QStringLiteral("2027-07-16"));
        QCOMPARE(formatLocalDate(QString()), QStringLiteral("—"));
        QCOMPARE(formatLocalDate(QStringLiteral("not-a-date")), QStringLiteral("—"));
    }
};

QTEST_GUILESS_MAIN(TestLocalTime)
#include "test_localtime.moc"
