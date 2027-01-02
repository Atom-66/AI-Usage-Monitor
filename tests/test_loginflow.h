#pragma once

#include <QObject>

class TestLoginFlow : public QObject {
    Q_OBJECT
private slots:
    void openCodeBrowserLoginStoresOAuthAndRefreshes();
    void openCodeBrowserLoginRejectsInsecureConsoleUrl();
    void openCodeBrowserLoginRejectsForeignVerificationUri();
    void codexBrowserLoginPKCEStoresAppSessionAndRefreshes();
    void activationSignals();
};
