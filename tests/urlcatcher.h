#pragma once

#include <QObject>
#include <QUrl>

class UrlCatcher : public QObject {
    Q_OBJECT
public slots:
    void handleUrl(const QUrl &url)
    {
        lastUrl = url;
        emit urlOpened(url);
    }
signals:
    void urlOpened(const QUrl &url);
public:
    QUrl lastUrl;
};
