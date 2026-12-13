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
    QNetworkReply* getGame(qint64 gameId);
    QNetworkReply* getGamePublishStatus(qint64 gameId);
    QNetworkReply* listGameVersions(qint64 gameId);
    QNetworkReply* downloadGameVersion(qint64 gameId, qint64 versionId);
    QNetworkReply* deleteGame(qint64 gameId);
    QNetworkReply* listGameAssets(qint64 gameId);
    QNetworkReply* setGameAssets(qint64 gameId, const QByteArray& jsonBody);

    QNetworkReply* getMyAvatar();
    QNetworkReply* listCatalog();
    QNetworkReply* getCatalogItem(qint64 itemId);
    QNetworkReply* updateCatalogItem(qint64 itemId, const QString& name,
                                     const QString& description, qint64 priceBricks);
    QNetworkReply* deleteCatalogItem(qint64 itemId);
    QNetworkReply* listMyCatalogItems();
    QNetworkReply* downloadCatalogAsset(qint64 itemId);
    QNetworkReply* createCatalogItem(const QString& name, const QString& description,
                                     qint64 priceBricks, const QString& assetType,
                                     const QByteArray& assetBytes);
    QNetworkReply* publishCatalogItem(qint64 itemId);

    QNetworkReply* listDevelopmentAssets();
    QNetworkReply* getDevelopmentAsset(qint64 assetId);
    QNetworkReply* downloadDevelopmentAsset(qint64 assetId);
    QNetworkReply* createDevelopmentAsset(const QString& name, const QString& description,
                                          const QString& assetType, const QString& format,
                                          const QString& visibility, const QByteArray& bytes);
    QNetworkReply* updateDevelopmentAsset(qint64 assetId, const QString& name,
                                          const QString& description, const QString& visibility);
    QNetworkReply* deleteDevelopmentAsset(qint64 assetId);

private:
    QNetworkReply* request(const QByteArray& method, const QString& path,
                           const QByteArray& body = {},
                           const QByteArray& contentType = "application/json");

    QNetworkAccessManager manager_;
    QString apiBase_;
    QString token_;
};

} // namespace altoria::qt
