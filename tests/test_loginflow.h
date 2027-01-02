#pragma once

#include <QObject>

class TestLoginFlow : public QObject {
    Q_OBJECT
private slots:
    void slowDaemonCallsAreAsyncAndReportResults();
    void noDaemonCallsAreAsyncAndUseLocalBackend();
    void openCodeBrowserLoginStoresOAuthAndRefreshes();
    void openCodeBrowserLoginRejectsInsecureConsoleUrl();
    void openCodeBrowserLoginRejectsForeignVerificationUri();
    void codexBrowserLoginPKCEStoresAppSessionAndRefreshes();
    void activationSignals();
    void settingsValidationErrorSurfacesInQml();
    void wizardSecretErrorIsShownAndBlocksTest();
    void mainCountdownRefreshMalformedSnapshotAndStatusColors();
    void providerRowCountdownFollowsTick();
    void providerDetailCountdownFollowsTick();
    void historyRefreshEmptyStateCurrenciesAndChartScale();
    void subscriptionsEditorValidationAndProviderSync();
    void settingsManualSubscriptionSharesDateLogic();
    void trayMenuAndTooltipFollowLanguage();
    void usageEmptyStateAndProviderFiltering();
};
