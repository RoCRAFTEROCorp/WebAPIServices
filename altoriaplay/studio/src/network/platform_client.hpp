#pragma once

#include <QByteArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QJsonObject>
#include <QString>

namespace altoria::qt {

class PlatformClient {
public:
    PlatformClient(QString apiBase, QString token);

    bool isAuthenticated() const { return !token_.isEmpty(); }
    QString apiBase() const { return apiBase_; }

    QNetworkReply* apiRequest(const QByteArray& method, const QString& path, const QJsonObject& body = {});
    QNetworkReply* uploadGroupImages(const QByteArray& method, const QString& path,
                                     const QJsonObject& fields,
                                     const QString& iconFilePath, const QString& coverFilePath);

    QNetworkReply* getCurrentUser();
    QNetworkReply* getPublicProfile(qint64 userId);
    QNetworkReply* getMyProfile();
    QNetworkReply* listFriends();
    QNetworkReply* sendFriendRequest(qint64 userId);
    QNetworkReply* listIncomingFriendRequests();
    QNetworkReply* acceptFriendRequest(qint64 requestId);
    QNetworkReply* declineFriendRequest(qint64 requestId);

    QNetworkReply* listChats();
    QNetworkReply* openDirectMessage(qint64 userId);
    QNetworkReply* createGroupChat(const QString& name, const QByteArray& participantIdsJson);
    QNetworkReply* inviteFriendToChat(qint64 chatId, qint64 userId);
    QNetworkReply* listChatMessages(qint64 chatId, qint64 beforeMessageId = 0);
    QNetworkReply* sendChatMessage(qint64 chatId, const QString& content);

    QNetworkReply* startPlayerPresenceSession();
    QNetworkReply* startGamePresenceSession(qint64 gameId);
    QNetworkReply* heartbeatActivitySession(const QString& sessionId);
    QNetworkReply* endActivitySession(const QString& sessionId);
    QNetworkReply* startStudioPresenceSession();
    QNetworkReply* heartbeatStudioPresenceSession(const QString& sessionId);
    QNetworkReply* endStudioPresenceSession(const QString& sessionId);

    QNetworkReply* listGames();
    QNetworkReply* listMyGames();
    QNetworkReply* createGame(const QString& name, const QString& description);
    QNetworkReply* updateGame(qint64 gameId, const QString& name, const QString& description);
    QNetworkReply* downloadGame(qint64 gameId);
    QNetworkReply* requestGameJoinTicket(qint64 gameId);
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
    QNetworkReply* getUserAvatar(qint64 userId);
    QNetworkReply* downloadUserAvatarItemAsset(qint64 userId, qint64 itemId);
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
    QNetworkReply* listDevelopmentAssetVersions(qint64 assetId);
    QNetworkReply* createDevelopmentAssetVersion(qint64 assetId, const QString& comment);
    QNetworkReply* downloadDevelopmentAssetVersion(qint64 assetId, qint64 versionId);
    QNetworkReply* createAssetUploadSession(const QString& name, const QString& description,
                                            const QString& assetType, const QString& format,
                                            const QString& visibility, qint64 totalBytes,
                                            qint64 chunkSize, const QString& sha256, qint64 targetAssetId = 0);
    QNetworkReply* uploadAssetChunk(const QString& uploadId, qint64 index, const QByteArray& bytes);
    QNetworkReply* getAssetUploadStatus(const QString& uploadId);
    QNetworkReply* completeAssetUpload(const QString& uploadId);
    QNetworkReply* cancelAssetUpload(const QString& uploadId);

private:
    QNetworkReply* request(const QByteArray& method, const QString& path,
                           const QByteArray& body = {},
                           const QByteArray& contentType = "application/json",
                           int transferTimeoutMs = 0);

    QNetworkAccessManager manager_;
    QString apiBase_;
    QString token_;
};

} // namespace altoria::qt
