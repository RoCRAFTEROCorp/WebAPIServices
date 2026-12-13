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
                                       const QByteArray& body, const QByteArray& contentType) {
    QNetworkRequest req(QUrl(apiBase_ + path));
    req.setRawHeader("Accept", "application/json, application/atpf, application/octet-stream");
    req.setRawHeader("User-Agent", "AltoriaPlay-Studio/2.0");
    if (!token_.isEmpty()) req.setRawHeader("Authorization", "Bearer " + token_.toUtf8());
    if (!contentType.isEmpty()) req.setHeader(QNetworkRequest::ContentTypeHeader, contentType);

    if (method == "GET") return manager_.get(req);
    if (method == "POST") return manager_.post(req, body);
    if (method == "PUT") return manager_.put(req, body);
    return manager_.sendCustomRequest(req, method, body);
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

QNetworkReply* PlatformClient::listCatalog() {
    return request("GET", "/altoriaplay-service/catalog", {}, {});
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

} // namespace altoria::qt
