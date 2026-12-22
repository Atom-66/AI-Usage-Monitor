#pragma once

#include <QObject>

class TestLoginFlow : public QObject {
    Q_OBJECT
private slots:
    void openCodeBrowserLoginStoresOAuthAndRefreshes();
    void codexBrowserLoginPKCEStoresAppSessionAndRefreshes();
    void activationSignals();
};
