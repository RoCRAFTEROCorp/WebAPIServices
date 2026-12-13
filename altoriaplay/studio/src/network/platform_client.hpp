#pragma once

#include <QByteArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QString>

namespace altoria::qt {

class PlatformClient {
public:
    PlatformClient(QString apiBase, QString token);

    bool isAuthenticated() const { return !token_.isEmpty(); }
    QString apiBase() const { return apiBase_; }

    QNetworkReply* listGames();
    QNetworkReply* listMyGames();
    QNetworkReply* createGame(const QString& name, const QString& description);
    QNetworkReply* updateGame(qint64 gameId, const QString& name, const QString& description);
    QNetworkReply* downloadGame(qint64 gameId);
    QNetworkReply* publishGame(qint64 gameId, const QByteArray& atpfBytes);
    QNetworkReply* saveGameDraft(qint64 gameId, const QByteArray& atpfBytes);

    QNetworkReply* listCatalog();
    QNetworkReply* listMyCatalogItems();
    QNetworkReply* downloadCatalogAsset(qint64 itemId);
    QNetworkReply* createCatalogItem(const QString& name, const QString& description,
                                     qint64 priceBricks, const QString& assetType,
                                     const QByteArray& assetBytes);
    QNetworkReply* publishCatalogItem(qint64 itemId);

private:
    QNetworkReply* request(const QByteArray& method, const QString& path,
                           const QByteArray& body = {},
                           const QByteArray& contentType = "application/json");

    QNetworkAccessManager manager_;
    QString apiBase_;
    QString token_;
};

} // namespace altoria::qt
