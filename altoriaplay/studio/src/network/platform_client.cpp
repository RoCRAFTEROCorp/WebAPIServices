#include "network/platform_client.hpp"

#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonParseError>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QUrl>
#include <QFile>
#include <QFileInfo>
#include <QHttpMultiPart>
#include <QHttpPart>
#include <QMimeDatabase>

namespace altoria::qt {

PlatformClient::PlatformClient(QString apiBase, QString token)
    : manager_(), apiBase_(std::move(apiBase)), token_(std::move(token)) {
    while (apiBase_.endsWith('/')) apiBase_.chop(1);
}

QNetworkReply* PlatformClient::request(const QByteArray& method, const QString& path,
                                       const QByteArray& body, const QByteArray& contentType,
                                       int transferTimeoutMs) {
    QNetworkRequest req(QUrl(apiBase_ + path));
    if (transferTimeoutMs > 0) req.setTransferTimeout(transferTimeoutMs);
    req.setRawHeader("Accept", "application/json, application/atpf, application/octet-stream");
    req.setRawHeader("User-Agent", "AltoriaPlay-Studio/2.0");
    if (!token_.isEmpty()) req.setRawHeader("Authorization", "Bearer " + token_.toUtf8());
    if (!contentType.isEmpty()) req.setHeader(QNetworkRequest::ContentTypeHeader, contentType);

    if (method == "GET") return manager_.get(req);
    if (method == "POST") return manager_.post(req, body);
    if (method == "PUT") return manager_.put(req, body);
    return manager_.sendCustomRequest(req, method, body);
}


QNetworkReply* PlatformClient::apiRequest(const QByteArray& method, const QString& path, const QJsonObject& body) {
    const QByteArray payload = body.isEmpty() ? QByteArray("{}") :
        QJsonDocument(body).toJson(QJsonDocument::Compact);
    return request(method, path, payload, "application/json", 15000);
}

QNetworkReply* PlatformClient::uploadGroupImages(const QByteArray& method, const QString& path,
                                                        const QJsonObject& fields,
                                                        const QString& iconFilePath, const QString& coverFilePath) {
    auto* multipart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    for (auto it = fields.begin(); it != fields.end(); ++it) {
        QHttpPart part;
        part.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QVariant(QStringLiteral("form-data; name=\"%1\"").arg(it.key())));
        part.setBody(it.value().toVariant().toString().toUtf8());
        multipart->append(part);
    }
    auto appendFile = [multipart](const QString& filePath, const QString& fieldName) -> bool {
        if (filePath.isEmpty()) return true;
        auto* file = new QFile(filePath);
        if (!file->open(QIODevice::ReadOnly)) { delete file; return false; }
        QHttpPart part;
        const QString filename = QFileInfo(filePath).fileName();
        part.setHeader(QNetworkRequest::ContentDispositionHeader,
            QVariant(QStringLiteral("form-data; name=\"%1\"; filename=\"%2\"").arg(fieldName, filename)));
        QMimeDatabase mime;
        part.setHeader(QNetworkRequest::ContentTypeHeader, mime.mimeTypeForFile(filePath).name());
        part.setBodyDevice(file);
        file->setParent(multipart);
        multipart->append(part);
        return true;
    };
    if (!appendFile(iconFilePath, QStringLiteral("icon_file")) ||
        !appendFile(coverFilePath, QStringLiteral("cover_file"))) {
        delete multipart;
        return nullptr;
    }
    QNetworkRequest req(QUrl(apiBase_ + path));
    req.setRawHeader("Accept", "application/json");
    req.setRawHeader("User-Agent", "AltoriaPlay-Player/2.0");
    if (!token_.isEmpty()) req.setRawHeader("Authorization", "Bearer " + token_.toUtf8());
    QNetworkReply* reply = nullptr;
    if (method == "POST") reply = manager_.post(req, multipart);
    else if (method == "PUT") reply = manager_.put(req, multipart);
    else reply = manager_.sendCustomRequest(req, method, multipart);
    multipart->setParent(reply);
    return reply;
}

QNetworkReply* PlatformClient::getCurrentUser() {
    return request("GET", "/altoriaplay-service/auth/me", {}, {}, 10000);
}

QNetworkReply* PlatformClient::getPublicProfile(qint64 userId) {
    if (userId <= 0) return nullptr;
    return request("GET", QString("/altoriaplay-service/users/%1/profile").arg(userId), {}, {}, 10000);
}

QNetworkReply* PlatformClient::getMyProfile() {
    return request("GET", "/altoriaplay-service/users/me/profile", {}, {}, 10000);
}

QNetworkReply* PlatformClient::listFriends() {
    return request("GET", "/altoriaplay-service/friends", {}, {}, 10000);
}

QNetworkReply* PlatformClient::sendFriendRequest(qint64 userId) {
    if (userId <= 0) return nullptr;
    const QJsonObject body{{"to_user_id", userId}};
    return request("POST", "/altoriaplay-service/friend-requests",
                   QJsonDocument(body).toJson(QJsonDocument::Compact));
}

QNetworkReply* PlatformClient::listIncomingFriendRequests() {
    return request("GET", "/altoriaplay-service/friend-requests", {}, {}, 10000);
}

QNetworkReply* PlatformClient::acceptFriendRequest(qint64 requestId) {
    if (requestId <= 0) return nullptr;
    return request("POST", QString("/altoriaplay-service/friend-requests/%1/accept").arg(requestId),
                   "{}", "application/json", 10000);
}

QNetworkReply* PlatformClient::declineFriendRequest(qint64 requestId) {
    if (requestId <= 0) return nullptr;
    return request("POST", QString("/altoriaplay-service/friend-requests/%1/decline").arg(requestId),
                   "{}", "application/json", 10000);
}

QNetworkReply* PlatformClient::listChats() {
    return request("GET", "/altoriaplay-service/chats", {}, {}, 10000);
}

QNetworkReply* PlatformClient::openDirectMessage(qint64 userId) {
    if (userId <= 0) return nullptr;
    const QJsonObject body{{"user_id", userId}};
    return request("POST", "/altoriaplay-service/chats/dm",
                   QJsonDocument(body).toJson(QJsonDocument::Compact), "application/json", 10000);
}

QNetworkReply* PlatformClient::createGroupChat(const QString& name,
                                                const QByteArray& participantIdsJson) {
    QJsonParseError parseError{};
    const QJsonDocument membersDocument = QJsonDocument::fromJson(participantIdsJson, &parseError);
    if (name.trimmed().isEmpty() || name.size() > 80 ||
        parseError.error != QJsonParseError::NoError || !membersDocument.isArray()) return nullptr;
    const QJsonObject body{{"name", name.trimmed()}, {"members", membersDocument.array()}};
    return request("POST", "/altoriaplay-service/chats/group",
                   QJsonDocument(body).toJson(QJsonDocument::Compact), "application/json", 10000);
}

QNetworkReply* PlatformClient::inviteFriendToChat(qint64 chatId, qint64 userId) {
    if (chatId <= 0 || userId <= 0) return nullptr;
    const QJsonObject body{{"user_id", userId}};
    return request("POST", QString("/altoriaplay-service/chats/%1/invite").arg(chatId),
                   QJsonDocument(body).toJson(QJsonDocument::Compact), "application/json", 10000);
}

QNetworkReply* PlatformClient::listChatMessages(qint64 chatId, qint64 beforeMessageId) {
    if (chatId <= 0) return nullptr;
    QString path = QString("/altoriaplay-service/chats/%1/messages").arg(chatId);
    if (beforeMessageId > 0) path += QString("?before_id=%1").arg(beforeMessageId);
    return request("GET", path, {}, {}, 10000);
}

QNetworkReply* PlatformClient::sendChatMessage(qint64 chatId, const QString& content) {
    if (chatId <= 0 || content.trimmed().isEmpty()) return nullptr;
    const QJsonObject body{{"body", content}};
    return request("POST", QString("/altoriaplay-service/chats/%1/messages").arg(chatId),
                   QJsonDocument(body).toJson(QJsonDocument::Compact), "application/json", 10000);
}

QNetworkReply* PlatformClient::startPlayerPresenceSession() {
    return request("POST", "/altoriaplay-service/presence/sessions/player/start", "{}", "application/json", 10000);
}

QNetworkReply* PlatformClient::startGamePresenceSession(qint64 gameId) {
    if (gameId <= 0) return nullptr;
    return request("POST", QString("/altoriaplay-service/presence/sessions/games/%1/start").arg(gameId),
                   "{}", "application/json", 10000);
}

QNetworkReply* PlatformClient::startStudioPresenceSession() {
    return request("POST", "/altoriaplay-service/presence/sessions/studio/start", "{}", "application/json", 10000);
}

QNetworkReply* PlatformClient::heartbeatActivitySession(const QString& sessionId) {
    if (sessionId.trimmed().isEmpty()) return nullptr;
    const QString safeId = QString::fromLatin1(QUrl::toPercentEncoding(sessionId));
    return request("POST", QString("/altoriaplay-service/presence/sessions/%1/heartbeat").arg(safeId),
                   "{}", "application/json", 10000);
}

QNetworkReply* PlatformClient::endActivitySession(const QString& sessionId) {
    if (sessionId.trimmed().isEmpty()) return nullptr;
    const QString safeId = QString::fromLatin1(QUrl::toPercentEncoding(sessionId));
    return request("DELETE", QString("/altoriaplay-service/presence/sessions/%1").arg(safeId),
                   "{}", "application/json", 10000);
}

QNetworkReply* PlatformClient::heartbeatStudioPresenceSession(const QString& sessionId) {
    return heartbeatActivitySession(sessionId);
}

QNetworkReply* PlatformClient::endStudioPresenceSession(const QString& sessionId) {
    return endActivitySession(sessionId);
}

QNetworkReply* PlatformClient::listGames() {
    return request("GET", "/altoriaplay-service/games", {}, {});
}

QNetworkReply* PlatformClient::listMyGames() {
    return request("GET", "/altoriaplay-service/games/mine", {}, {});
}

QNetworkReply* PlatformClient::createGame(const QString& name, const QString& description) {
    const QJsonObject body{{"name", name}, {"description", description}};
    return request("POST", "/altoriaplay-service/games", QJsonDocument(body).toJson(QJsonDocument::Compact));
}

QNetworkReply* PlatformClient::updateGame(qint64 gameId, const QString& name, const QString& description) {
    const QJsonObject body{{"name", name}, {"description", description}};
    return request("PUT", QString("/altoriaplay-service/games/%1").arg(gameId),
                   QJsonDocument(body).toJson(QJsonDocument::Compact));
}

QNetworkReply* PlatformClient::downloadGame(qint64 gameId) {
    if (gameId <= 0) return nullptr;
    return request("GET", QString("/altoriaplay-service/games/%1/download").arg(gameId), {}, {}, 240000);
}

QNetworkReply* PlatformClient::requestGameJoinTicket(qint64 gameId) {
    if (gameId <= 0) return nullptr;
    QJsonArray transports{QStringLiteral("tcp")};
#ifdef ALTORIA_HAS_ENET
    transports.append(QStringLiteral("enet"));
#endif
    const QJsonObject body{{QStringLiteral("transports"), transports}};
    return request("POST", QString("/altoriaplay-service/games/%1/join").arg(gameId),
                   QJsonDocument(body).toJson(QJsonDocument::Compact), "application/json", 15000);
}

QNetworkReply* PlatformClient::publishGame(qint64 gameId, const QByteArray& atpfBytes) {
    return request("POST", QString("/altoriaplay-service/games/%1/publish").arg(gameId),
                   atpfBytes, "application/atpf");
}

QNetworkReply* PlatformClient::saveGameDraft(qint64 gameId, const QByteArray& atpfBytes) {
    return request("PUT", QString("/altoriaplay-service/games/%1/draft").arg(gameId),
                   atpfBytes, "application/atpf");
}


QNetworkReply* PlatformClient::getGame(qint64 gameId) {
    return request("GET", QString("/altoriaplay-service/games/%1").arg(gameId), {}, {});
}

QNetworkReply* PlatformClient::getGamePublishStatus(qint64 gameId) {
    return request("GET", QString("/altoriaplay-service/games/%1/publish/status").arg(gameId), {}, {});
}

QNetworkReply* PlatformClient::listGameVersions(qint64 gameId) {
    return request("GET", QString("/altoriaplay-service/games/%1/versions").arg(gameId), {}, {});
}

QNetworkReply* PlatformClient::downloadGameVersion(qint64 gameId, qint64 versionId) {
    if (gameId <= 0 || versionId <= 0) return nullptr;
    return request("GET", QString("/altoriaplay-service/games/%1/versions/%2/download").arg(gameId).arg(versionId), {}, {}, 240000);
}

QNetworkReply* PlatformClient::deleteGame(qint64 gameId) {
    return request("DELETE", QString("/altoriaplay-service/games/%1").arg(gameId), {}, {});
}

QNetworkReply* PlatformClient::listGameAssets(qint64 gameId) {
    return request("GET", QString("/altoriaplay-service/games/%1/assets").arg(gameId), {}, {});
}

QNetworkReply* PlatformClient::setGameAssets(qint64 gameId, const QByteArray& jsonBody) {
    return request("PUT", QString("/altoriaplay-service/games/%1/assets").arg(gameId), jsonBody);
}

QNetworkReply* PlatformClient::getMyAvatar() {
    return request("GET", "/altoriaplay-service/users/me/avatar", {}, {});
}

QNetworkReply* PlatformClient::getUserAvatar(qint64 userId) {
    if (userId <= 0) return nullptr;
    return request("GET", QString("/altoriaplay-service/users/%1/avatar").arg(userId), {}, {}, 15000);
}

QNetworkReply* PlatformClient::downloadUserAvatarItemAsset(qint64 userId, qint64 itemId) {
    if (userId <= 0 || itemId <= 0) return nullptr;
    return request("GET", QString("/altoriaplay-service/users/%1/avatar/items/%2/asset").arg(userId).arg(itemId), {}, {}, 240000);
}

QNetworkReply* PlatformClient::listCatalog() {
    return request("GET", "/altoriaplay-service/catalog", {}, {});
}

QNetworkReply* PlatformClient::getCatalogItem(qint64 itemId) {
    return request("GET", QString("/altoriaplay-service/catalog/%1").arg(itemId), {}, {});
}

QNetworkReply* PlatformClient::updateCatalogItem(qint64 itemId, const QString& name,
                                                      const QString& description, qint64 priceBricks) {
    const QJsonObject body{{"name", name}, {"description", description},
                           {"price_bricks", static_cast<double>(priceBricks)}};
    return request("PATCH", QString("/altoriaplay-service/catalog/%1").arg(itemId),
                   QJsonDocument(body).toJson(QJsonDocument::Compact));
}

QNetworkReply* PlatformClient::deleteCatalogItem(qint64 itemId) {
    return request("DELETE", QString("/altoriaplay-service/catalog/%1").arg(itemId), {}, {});
}

QNetworkReply* PlatformClient::listMyCatalogItems() {
    return request("GET", "/altoriaplay-service/catalog/mine", {}, {});
}

QNetworkReply* PlatformClient::downloadCatalogAsset(qint64 itemId) {
    return request("GET", QString("/altoriaplay-service/catalog/%1/asset").arg(itemId), {}, {});
}

QNetworkReply* PlatformClient::createCatalogItem(const QString& name, const QString& description,
                                                   qint64 priceBricks, const QString& assetType,
                                                   const QByteArray& assetBytes) {
    const QString encoded = QString::fromLatin1(assetBytes.toBase64());
    const QJsonObject body{{"name", name}, {"description", description},
                           {"price_bricks", static_cast<double>(priceBricks)},
                           {"asset_type", assetType}, {"asset_data_b64", encoded}};
    return request("POST", "/altoriaplay-service/catalog",
                   QJsonDocument(body).toJson(QJsonDocument::Compact));
}

QNetworkReply* PlatformClient::publishCatalogItem(qint64 itemId) {
    return request("POST", QString("/altoriaplay-service/catalog/%1/publish").arg(itemId), "{}");
}

QNetworkReply* PlatformClient::listDevelopmentAssets() {
    return request("GET", "/altoriaplay-service/assets", {}, {});
}

QNetworkReply* PlatformClient::getDevelopmentAsset(qint64 assetId) {
    return request("GET", QString("/altoriaplay-service/assets/%1").arg(assetId), {}, {});
}

QNetworkReply* PlatformClient::downloadDevelopmentAsset(qint64 assetId) {
    return request("GET", QString("/altoriaplay-service/assets/%1/download").arg(assetId), {}, {});
}

QNetworkReply* PlatformClient::createDevelopmentAsset(const QString& name, const QString& description,
                                                        const QString& assetType, const QString& format,
                                                        const QString& visibility, const QByteArray& bytes) {
    const QJsonObject body{{"name", name}, {"description", description}, {"asset_type", assetType},
                           {"format", format}, {"visibility", visibility},
                           {"data_b64", QString::fromLatin1(bytes.toBase64())}};
    return request("POST", "/altoriaplay-service/assets", QJsonDocument(body).toJson(QJsonDocument::Compact));
}

QNetworkReply* PlatformClient::updateDevelopmentAsset(qint64 assetId, const QString& name,
                                                        const QString& description, const QString& visibility) {
    const QJsonObject body{{"name", name}, {"description", description}, {"visibility", visibility}};
    return request("PATCH", QString("/altoriaplay-service/assets/%1").arg(assetId),
                   QJsonDocument(body).toJson(QJsonDocument::Compact));
}

QNetworkReply* PlatformClient::deleteDevelopmentAsset(qint64 assetId) {
    return request("DELETE", QString("/altoriaplay-service/assets/%1").arg(assetId), {}, {});
}

QNetworkReply* PlatformClient::listDevelopmentAssetVersions(qint64 assetId) {
    return request("GET", QString("/altoriaplay-service/assets/%1/versions").arg(assetId), {}, {});
}

QNetworkReply* PlatformClient::createDevelopmentAssetVersion(qint64 assetId, const QString& comment) {
    const QJsonObject body{{"comment", comment}};
    return request("POST", QString("/altoriaplay-service/assets/%1/versions").arg(assetId),
                   QJsonDocument(body).toJson(QJsonDocument::Compact));
}

QNetworkReply* PlatformClient::downloadDevelopmentAssetVersion(qint64 assetId, qint64 versionId) {
    return request("GET", QString("/altoriaplay-service/assets/%1/versions/%2/download").arg(assetId).arg(versionId), {}, {});
}

QNetworkReply* PlatformClient::createAssetUploadSession(const QString& name, const QString& description,
                                                         const QString& assetType, const QString& format,
                                                         const QString& visibility, qint64 totalBytes,
                                                         qint64 chunkSize, const QString& sha256, qint64 targetAssetId) {
    const QJsonObject body{{"asset_id", static_cast<double>(targetAssetId)},
                           {"name", name}, {"description", description}, {"asset_type", assetType},
                           {"format", format}, {"visibility", visibility},
                           {"total_bytes", static_cast<double>(totalBytes)},
                           {"chunk_size", static_cast<double>(chunkSize)}, {"sha256", sha256}};
    return request("POST", "/altoriaplay-service/assets/uploads", QJsonDocument(body).toJson(QJsonDocument::Compact));
}

QNetworkReply* PlatformClient::uploadAssetChunk(const QString& uploadId, qint64 index, const QByteArray& bytes) {
    return request("PUT", QString("/altoriaplay-service/assets/uploads/%1/chunks/%2").arg(uploadId).arg(index),
                   bytes, "application/octet-stream");
}

QNetworkReply* PlatformClient::getAssetUploadStatus(const QString& uploadId) {
    return request("GET", QString("/altoriaplay-service/assets/uploads/%1").arg(uploadId), {}, {});
}

QNetworkReply* PlatformClient::completeAssetUpload(const QString& uploadId) {
    return request("POST", QString("/altoriaplay-service/assets/uploads/%1/complete").arg(uploadId), "{}");
}

QNetworkReply* PlatformClient::cancelAssetUpload(const QString& uploadId) {
    return request("DELETE", QString("/altoriaplay-service/assets/uploads/%1").arg(uploadId), {}, {});
}

} // namespace altoria::qt
