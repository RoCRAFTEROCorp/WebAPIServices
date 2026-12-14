#include "network/platform_client.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QUrl>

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

QNetworkReply* PlatformClient::getCurrentUser() {
    return request("GET", "/altoriaplay-service/auth/me", {}, {}, 10000);
}

QNetworkReply* PlatformClient::startStudioPresenceSession() {
    return request("POST", "/altoriaplay-service/presence/sessions/studio/start", "{}", "application/json", 10000);
}

QNetworkReply* PlatformClient::heartbeatStudioPresenceSession(const QString& sessionId) {
    const QString safeId = QString::fromLatin1(QUrl::toPercentEncoding(sessionId));
    return request("POST", QString("/altoriaplay-service/presence/sessions/%1/heartbeat").arg(safeId),
                   "{}", "application/json", 10000);
}

QNetworkReply* PlatformClient::endStudioPresenceSession(const QString& sessionId) {
    const QString safeId = QString::fromLatin1(QUrl::toPercentEncoding(sessionId));
    return request("DELETE", QString("/altoriaplay-service/presence/sessions/%1").arg(safeId),
                   "{}", "application/json", 10000);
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
    return request("GET", QString("/altoriaplay-service/games/%1/download").arg(gameId), {}, {});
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
    return request("GET", QString("/altoriaplay-service/games/%1/versions/%2/download").arg(gameId).arg(versionId), {}, {});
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
