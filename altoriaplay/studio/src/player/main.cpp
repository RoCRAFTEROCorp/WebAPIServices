#include "formats/atpf.hpp"
#include "network/auth.hpp"
#include "network/auth_dialog.hpp"
#include "network/network.hpp"
#include "network/platform_client.hpp"
#include "engine/character.hpp"
#include "engine/mesh.hpp"
#include "scripting/luau_runtime.hpp"
#include "core/datamodel/datamodel.hpp"

#include <QApplication>
#include <QByteArray>
#include <QCloseEvent>
#include <QColor>
#include <QCryptographicHash>
#include <QComboBox>
#include <QCheckBox>
#include <QAbstractItemView>
#include <QUrl>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QGroupBox>
#include <QProgressBar>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QImage>
#include <QKeyEvent>
#include <QNetworkReply>
#include <QSet>
#include <QToolBar>
#include <QVector3D>
#include <QVector4D>
#include <QQuaternion>
#include <QRegularExpression>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMatrix4x4>
#include <QPointF>
#include <QVector>
#include <QHash>
#include <QMainWindow>
#include <QMessageBox>
#include <QMouseEvent>
#include <QOpenGLBuffer>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>
#include <QOpenGLVertexArrayObject>
#include <QSurfaceFormat>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStatusBar>
#include <QShortcut>
#include <QFocusEvent>
#include <QKeySequence>
#include <QStringList>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QElapsedTimer>
#include <QEventLoop>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <limits>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>

namespace {
using altoria::ATDocument;

QString apiBaseFromEnvironment() {
    const QByteArray value = qgetenv("ALTORIA_API_URL");
    return value.isEmpty() ? QStringLiteral("http://localhost:8080") : QString::fromUtf8(value);
}

QJsonDocument parseJson(const QByteArray& bytes) {
    QJsonParseError error{};
    const auto document = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError) return {};
    return document;
}

QJsonValue apiPayload(const QJsonDocument& document) {
    if (!document.isObject()) return {};
    const QJsonObject root = document.object();
    return root.contains(QStringLiteral("data")) ? root.value(QStringLiteral("data")) : QJsonValue(root);
}

QJsonObject apiObjectFrom(const QJsonDocument& document) {
    const QJsonValue payload = apiPayload(document);
    return payload.isObject() ? payload.toObject() : QJsonObject{};
}

void waitForNetworkReply(QNetworkReply* reply, int timeoutMs) {
    if (!reply || reply->isFinished()) return;
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    timeout.start(timeoutMs);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
}

QString apiErrorMessage(QNetworkReply* reply) {
    if (!reply) return QStringLiteral("The request could not be completed.");
    const QByteArray bytes = reply->readAll();
    const auto document = parseJson(bytes);
    const auto object = apiObjectFrom(document);
    for (const QString& key : {QStringLiteral("error"), QStringLiteral("message"), QStringLiteral("detail")}) {
        const QString value = object.value(key).toString().trimmed();
        if (!value.isEmpty()) return value;
    }
    const QString text = QString::fromUtf8(bytes).trimmed();
    return text.isEmpty() ? reply->errorString() : text;
}

QString profileDisplayName(const QJsonObject& profile, qint64 userId) {
    const QString displayName = profile.value(QStringLiteral("display_name")).toString().trimmed();
    if (!displayName.isEmpty()) return displayName;
    const QString username = profile.value(QStringLiteral("username")).toString().trimmed();
    if (!username.isEmpty()) return username;
    return userId > 0 ? QStringLiteral("User #%1").arg(userId) : QStringLiteral("Unknown user");
}

QJsonArray jsonArrayFrom(const QJsonDocument& document, const QString& field = {}) {
    if (document.isArray()) return document.array();
    const QJsonValue payload = apiPayload(document);
    if (payload.isArray()) return payload.toArray();
    if (!field.isEmpty() && payload.isObject()) {
        const QJsonValue value = payload.toObject().value(field);
        if (value.isArray()) return value.toArray();
    }
    return {};
}

QStringList coreBackpackEntries(const ATDocument& document) {
    std::unordered_map<std::string, const altoria::Instance*> byId;
    byId.reserve(document.instances.size());
    for (const auto& instance : document.instances) byId.emplace(instance.id, &instance);

    QStringList entries;
    for (const auto& instance : document.instances) {
        if (instance.class_name != "Tool" && instance.class_name != "HopperBin") continue;
        bool belongsToInventory = false;
        std::string parentId = instance.parent_id;
        for (int depth = 0; depth < 16 && !parentId.empty(); ++depth) {
            const auto parentIt = byId.find(parentId);
            if (parentIt == byId.end()) break;
            const auto& parent = *parentIt->second;
            if (parent.name == "StarterPack") {
                belongsToInventory = true;
                break;
            }
            const auto localPlayer = parent.properties.find("local_player");
            if (parent.class_name == "Player" && localPlayer != parent.properties.end() && localPlayer->second == "true") {
                belongsToInventory = true;
                break;
            }
            parentId = parent.parent_id;
        }
        if (belongsToInventory) {
            const QString name = QString::fromUtf8(instance.name.data(), static_cast<qsizetype>(instance.name.size())).trimmed();
            if (!name.isEmpty()) entries.push_back(name);
        }
    }
    entries.removeDuplicates();
    entries.sort(Qt::CaseInsensitive);
    return entries;
}

QString gameCacheDirectory() {
    const QString root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir dir(root);
    dir.mkpath(QStringLiteral("games"));
    return dir.filePath(QStringLiteral("games"));
}

bool writeAtomically(const QString& path, const QByteArray& data, QString& error) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) { error = file.errorString(); return false; }
    if (file.write(data) != data.size()) { error = file.errorString(); file.cancelWriting(); return false; }
    if (!file.commit()) { error = file.errorString(); return false; }
    return true;
}

bool parseEmbeddedAvatarMesh(const std::string& bytes, altoria::engine::MeshData& mesh,
                             std::string& error) {
    if (bytes.empty() || bytes.size() > 128u * 1024u * 1024u) {
        error = "model asset is empty or exceeds 128 MiB";
        return false;
    }
    if (altoria::engine::is_glb(bytes))
        return altoria::engine::parse_glb(bytes, mesh, error);
    const auto first = bytes.find_first_not_of(" \t\r\n");
    if (first != std::string::npos &&
        (bytes.compare(first, 2, "v ") == 0 || bytes.compare(first, 2, "o ") == 0 ||
         bytes.compare(first, 1, "#") == 0))
        return altoria::engine::parse_obj(bytes, mesh, error);
    return false;
}

bool decodeAtpfInstanceMesh(const ATDocument& document, const std::string& instanceId,
                            altoria::engine::MeshData& output, QString& errorText) {
    using altoria::BinaryAssetRef;
    using altoria::engine::MeshData;
    using altoria::engine::MeshMaterial;
    using altoria::engine::MeshPrimitive;
    using altoria::engine::MeshTexture;
    const auto& tail = document.binary_tail;
    output = MeshData{};
    std::vector<const BinaryAssetRef*> meshRefs;
    for (const auto& reference : document.binary_assets) {
        if (reference.kind == "mesh" && reference.instance_id == instanceId)
            meshRefs.push_back(&reference);
    }
    if (meshRefs.empty()) return false;
    for (const BinaryAssetRef* reference : meshRefs) {
        if (reference->asset_role != "mesh") { output.asset_role = reference->asset_role; break; }
    }

    const auto readU32 = [&tail](uint64_t offset, uint32_t& value) -> bool {
        if (offset > tail.size() || tail.size() - static_cast<std::size_t>(offset) < 4u) return false;
        const auto* p = tail.data() + static_cast<std::size_t>(offset);
        value = static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
                (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
        return true;
    };
    const auto readFloat = [&readU32](uint64_t offset, float& value) -> bool {
        uint32_t bits = 0;
        if (!readU32(offset, bits)) return false;
        std::memcpy(&value, &bits, sizeof(value));
        return std::isfinite(value);
    };
    output.bounds_min[0] = output.bounds_min[1] = output.bounds_min[2] = std::numeric_limits<float>::max();
    output.bounds_max[0] = output.bounds_max[1] = output.bounds_max[2] = std::numeric_limits<float>::lowest();
    std::vector<uint8_t> generatedNormalVertexFlags;

    for (const BinaryAssetRef* reference : meshRefs) {
        const std::size_t baseVertex = output.vertices.size();
        const std::size_t firstIndex = output.indices.size();
        if (baseVertex + reference->vertex_count > 2'000'000u ||
            firstIndex + reference->index_count > 6'000'000u ||
            reference->vertex_offset > tail.size() || reference->vertex_length > tail.size() - reference->vertex_offset ||
            reference->index_offset > tail.size() || reference->index_length > tail.size() - reference->index_offset) {
            errorText = QStringLiteral("ATPF mesh reference exceeds the binary-tail bounds or mesh limits.");
            return false;
        }
        const bool hasNormals = reference->vertex_format != "P3F32";
        const bool hasUv = reference->vertex_format == "P3N3UV2F32";
        const std::size_t stride = reference->vertex_stride;
        for (uint32_t vertexIndex = 0; vertexIndex < reference->vertex_count; ++vertexIndex) {
            const uint64_t offset = reference->vertex_offset + static_cast<uint64_t>(vertexIndex) * stride;
            altoria::engine::MeshVertex vertex{};
            if (!readFloat(offset, vertex.position[0]) || !readFloat(offset + 4, vertex.position[1]) ||
                !readFloat(offset + 8, vertex.position[2])) {
                errorText = QStringLiteral("ATPF vertex buffer contains a truncated or non-finite position.");
                return false;
            }
            if (hasNormals && (!readFloat(offset + 12, vertex.normal[0]) ||
                               !readFloat(offset + 16, vertex.normal[1]) ||
                               !readFloat(offset + 20, vertex.normal[2]))) {
                errorText = QStringLiteral("ATPF vertex buffer contains a truncated or non-finite normal.");
                return false;
            }
            if (hasUv && (!readFloat(offset + 24, vertex.uv[0]) || !readFloat(offset + 28, vertex.uv[1]))) {
                errorText = QStringLiteral("ATPF vertex buffer contains a truncated or non-finite UV coordinate.");
                return false;
            }
            for (int axis = 0; axis < 3; ++axis) {
                output.bounds_min[axis] = std::min(output.bounds_min[axis], vertex.position[axis]);
                output.bounds_max[axis] = std::max(output.bounds_max[axis], vertex.position[axis]);
            }
            output.vertices.push_back(vertex);
            generatedNormalVertexFlags.push_back(hasNormals ? 0u : 1u);
        }
        for (uint32_t index = 0; index < reference->index_count; ++index) {
            uint32_t value = 0;
            const uint64_t offset = reference->index_offset + static_cast<uint64_t>(index) *
                (reference->index_format == "U16" ? 2u : 4u);
            if (reference->index_format == "U16") {
                if (offset > tail.size() || tail.size() - static_cast<std::size_t>(offset) < 2u) {
                    errorText = QStringLiteral("ATPF 16-bit index buffer is truncated.");
                    return false;
                }
                value = static_cast<uint32_t>(tail[static_cast<std::size_t>(offset)]) |
                        (static_cast<uint32_t>(tail[static_cast<std::size_t>(offset + 1)]) << 8);
            } else if (!readU32(offset, value)) {
                errorText = QStringLiteral("ATPF 32-bit index buffer is truncated.");
                return false;
            }
            if (value >= reference->vertex_count) {
                errorText = QStringLiteral("ATPF index references a vertex outside its mesh range.");
                return false;
            }
            output.indices.push_back(static_cast<uint32_t>(baseVertex + value));
        }
        if (reference->material_index >= 1024u) {
            errorText = QStringLiteral("ATPF material index exceeds the Player safety limit.");
            return false;
        }
        if (output.materials.size() <= reference->material_index)
            output.materials.resize(static_cast<std::size_t>(reference->material_index) + 1u);
        auto& meshMaterial = output.materials[reference->material_index];
        std::copy(std::begin(reference->base_color), std::end(reference->base_color), meshMaterial.base_color);
        std::copy(std::begin(reference->emissive), std::end(reference->emissive), meshMaterial.emissive);
        meshMaterial.metallic = reference->metallic;
        meshMaterial.roughness = reference->roughness;
        meshMaterial.alpha_cutoff = reference->alpha_cutoff;
        meshMaterial.normal_scale = reference->normal_scale;
        meshMaterial.occlusion_strength = reference->occlusion_strength;
        meshMaterial.alpha_mask = reference->alpha_mode == "MASK";
        meshMaterial.alpha_blend = reference->alpha_mode == "BLEND";
        meshMaterial.double_sided = reference->double_sided;
        MeshPrimitive primitive;
        primitive.first_index = static_cast<uint32_t>(firstIndex);
        primitive.index_count = reference->index_count;
        primitive.material_index = reference->material_index;
        primitive.first_vertex = static_cast<uint32_t>(baseVertex);
        primitive.vertex_count = reference->vertex_count;
        output.primitives.push_back(primitive);

        if (!reference->attachment_name.empty() && !output.attachment.valid) {
            output.attachment.valid = true;
            output.attachment.name = reference->attachment_name;
            std::copy(std::begin(reference->attachment_translation), std::end(reference->attachment_translation),
                      output.attachment.translation.begin());
            std::copy(std::begin(reference->attachment_rotation), std::end(reference->attachment_rotation),
                      output.attachment.rotation.begin());
            std::copy(std::begin(reference->attachment_scale), std::end(reference->attachment_scale),
                      output.attachment.scale.begin());
        }
    }

    for (const auto& primitive : output.primitives) {
        const std::size_t end = static_cast<std::size_t>(primitive.first_index) + primitive.index_count;
        for (std::size_t i = primitive.first_index; i + 2 < end; i += 3) {
            const uint32_t ia = output.indices[i], ib = output.indices[i + 1], ic = output.indices[i + 2];
            if (ia >= generatedNormalVertexFlags.size() || ib >= generatedNormalVertexFlags.size() || ic >= generatedNormalVertexFlags.size() ||
                !generatedNormalVertexFlags[ia] || !generatedNormalVertexFlags[ib] || !generatedNormalVertexFlags[ic]) continue;
            auto& a = output.vertices[ia]; auto& b = output.vertices[ib]; auto& c = output.vertices[ic];
            const float ux = b.position[0] - a.position[0], uy = b.position[1] - a.position[1], uz = b.position[2] - a.position[2];
            const float vx = c.position[0] - a.position[0], vy = c.position[1] - a.position[1], vz = c.position[2] - a.position[2];
            const float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
            for (auto* vertex : {&a, &b, &c}) { vertex->normal[0] += nx; vertex->normal[1] += ny; vertex->normal[2] += nz; }
        }
    }
    for (std::size_t i = 0; i < output.vertices.size(); ++i) if (generatedNormalVertexFlags[i]) {
        auto& vertex = output.vertices[i];
        const float length = std::sqrt(vertex.normal[0] * vertex.normal[0] + vertex.normal[1] * vertex.normal[1] + vertex.normal[2] * vertex.normal[2]);
        if (length > 1e-7f) for (float& component : vertex.normal) component /= length;
        else { vertex.normal[0] = 0.0f; vertex.normal[1] = 1.0f; vertex.normal[2] = 0.0f; }
    }

    for (const BinaryAssetRef& reference : document.binary_assets) {
        if (reference.kind != "texture" || reference.owner_asset_id.empty()) continue;
        const bool ownerMatches = std::any_of(meshRefs.begin(), meshRefs.end(), [&](const BinaryAssetRef* meshRef) {
            return meshRef->id == reference.owner_asset_id;
        });
        if (!ownerMatches) continue;
        if (reference.data_offset > tail.size() || reference.data_length > tail.size() - reference.data_offset ||
            reference.data_length > 64u * 1024u * 1024u || reference.material_index >= output.materials.size()) {
            errorText = QStringLiteral("ATPF texture reference is outside the tail or references a missing material.");
            return false;
        }
        MeshTexture texture;
        texture.mime_type = reference.mime_type;
        texture.bytes.assign(tail.begin() + static_cast<std::ptrdiff_t>(reference.data_offset),
                             tail.begin() + static_cast<std::ptrdiff_t>(reference.data_offset + reference.data_length));
        const int textureIndex = static_cast<int>(output.textures.size());
        output.textures.push_back(std::move(texture));
        auto& material = output.materials[reference.material_index];
        if (reference.texture_slot == "baseColor") material.base_color_texture = textureIndex;
        else if (reference.texture_slot == "metallicRoughness") material.metallic_roughness_texture = textureIndex;
        else if (reference.texture_slot == "normal") material.normal_texture = textureIndex;
        else if (reference.texture_slot == "occlusion") material.occlusion_texture = textureIndex;
        else if (reference.texture_slot == "emissive") material.emissive_texture = textureIndex;
    }
    if (output.vertices.empty() || output.indices.empty()) {
        errorText = QStringLiteral("ATPF binary mesh manifest contains no usable triangle geometry.");
        return false;
    }
    errorText.clear();
    return true;
}


bool decodeAvatarMeshAsset(const QByteArray& payload, altoria::engine::MeshData& mesh,
                           QString& errorText) {
    if (payload.isEmpty() || payload.size() > 128 * 1024 * 1024) {
        errorText = QStringLiteral("Avatar model is empty or exceeds the 128 MiB client limit.");
        return false;
    }
    const std::string bytes(payload.constData(), static_cast<std::size_t>(payload.size()));
    std::string parseError;
    if (parseEmbeddedAvatarMesh(bytes, mesh, parseError)) return true;

    ATDocument model;
    bool decoded = false;
    if (bytes.size() >= 4 && bytes.compare(0, 4, "ATPM") == 0)
        decoded = altoria::read_atpm_bytes(bytes, model, parseError);
    else if (bytes.size() >= 4 && bytes.compare(0, 4, "ATML") == 0)
        decoded = altoria::read_atml_bytes(bytes, model, parseError);
    else if (bytes.find("<altoria") != std::string::npos)
        decoded = altoria::read_atxm_bytes(bytes, model, parseError);
    else if (bytes.size() >= 4 && bytes.compare(0, 4, "ATPF") == 0)
        decoded = altoria::read_atpf_bytes(bytes, model, parseError);
    if (!decoded) {
        errorText = parseError.empty()
            ? QStringLiteral("The downloaded item is not a supported GLB, OBJ, ATPM, ATML or ATXM model.")
            : QString::fromStdString(parseError);
        return false;
    }

    // ATPF assets may reference raw geometry and texture ranges in their tail.
    for (const auto& instance : model.instances) {
        if (instance.class_name != "MeshPart") continue;
        QString binaryError;
        if (decodeAtpfInstanceMesh(model, instance.id, mesh, binaryError)) return true;
    }

    // Model files can carry mesh bytes as document assets, or as a base64
    // MeshPart property. Preserve the document's instance-to-asset reference
    // instead of treating the complete ATPM/ATML file as one giant mesh.
    std::unordered_map<std::string, std::string> embeddedAssets;
    for (const auto& asset : model.assets) {
        if (asset.id.empty() || asset.data_b64.empty()) continue;
        embeddedAssets.emplace(asset.id, asset.data_b64);
        const QByteArray assetBytes = QByteArray::fromBase64(QByteArray::fromStdString(asset.data_b64));
        std::string embeddedError;
        if (!assetBytes.isEmpty() && parseEmbeddedAvatarMesh(
                std::string(assetBytes.constData(), static_cast<std::size_t>(assetBytes.size())), mesh, embeddedError))
            return true;
    }
    for (const auto& instance : model.instances) {
        if (instance.class_name != "MeshPart" && instance.class_name != "Part") continue;
        QJsonParseError jsonError{};
        const QJsonDocument properties = QJsonDocument::fromJson(
            QByteArray::fromStdString(instance.properties_json), &jsonError);
        if (!properties.isObject()) continue;
        const QJsonObject object = properties.object();
        QString encoded = object.value(QStringLiteral("mesh_data_b64")).toString();
        if (encoded.isEmpty()) encoded = object.value(QStringLiteral("mesh_b64")).toString();
        if (encoded.isEmpty()) {
            const std::string assetId = object.value(QStringLiteral("mesh_asset_id")).toString().toStdString();
            const auto found = embeddedAssets.find(assetId);
            if (found != embeddedAssets.end()) encoded = QString::fromStdString(found->second);
        }
        if (encoded.isEmpty()) continue;
        const QByteArray assetBytes = QByteArray::fromBase64(encoded.toUtf8());
        std::string embeddedError;
        if (!assetBytes.isEmpty() && parseEmbeddedAvatarMesh(
                std::string(assetBytes.constData(), static_cast<std::size_t>(assetBytes.size())), mesh, embeddedError))
            return true;
    }
    errorText = QStringLiteral("The %1 document was valid, but it contains no supported embedded GLB/OBJ mesh.").arg(
        bytes.compare(0, 4, "ATPM") == 0 ? QStringLiteral("ATPM") :
        bytes.compare(0, 4, "ATML") == 0 ? QStringLiteral("ATML") :
        bytes.find("<altoria") != std::string::npos ? QStringLiteral("ATXM") : QStringLiteral("ATPF"));
    return false;
}


class GameViewport final : public QOpenGLWidget, protected QOpenGLFunctions {
    struct AvatarAppearance {
        QColor head{QStringLiteral("#e5b79b")};
        QColor torso{QStringLiteral("#2f65b5")};
        QColor leftArm{QStringLiteral("#e5b79b")};
        QColor rightArm{QStringLiteral("#e5b79b")};
        QColor leftLeg{QStringLiteral("#343d52")};
        QColor rightLeg{QStringLiteral("#343d52")};
    };
    struct RemoteAvatar {
        QVector3D position;
        QVector3D target;
        qint64 accountUserId = 0;
        float gaitPhase = 0.0f;
        bool moving = false;
        bool initialized = false;
    };
    struct AvatarMeshResource {
        qint64 itemId = 0;
        QString assetType;
        QString name;
        altoria::engine::MeshData mesh;
        QOpenGLBuffer vertexBuffer{QOpenGLBuffer::VertexBuffer};
        QOpenGLBuffer indexBuffer{QOpenGLBuffer::IndexBuffer};
        QOpenGLVertexArrayObject vao;
        std::vector<GLuint> textureObjects;
        std::vector<altoria::engine::MeshVertex> frameVertices;
        bool uploaded = false;
        bool hasUploadedFrame = false;
    };
public:
    explicit GameViewport(QWidget* parent = nullptr) : QOpenGLWidget(parent) {
        QSurfaceFormat format;
        format.setRenderableType(QSurfaceFormat::OpenGL);
        format.setVersion(3, 3);
        format.setProfile(QSurfaceFormat::CoreProfile);
        format.setDepthBufferSize(24);
        setFormat(format);
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
    }

    void setDocument(const ATDocument* document) {
        document_ = document;
        groundHeight_ = 0.0f;
        spawnX_ = 0.0f;
        spawnZ_ = 0.0f;
        documentMeshes_.clear();
        if (!document_) return;

        std::unordered_map<std::string, const altoria::Asset*> assetsById;
        for (const auto& asset : document_->assets)
            if (!asset.id.empty()) assetsById.emplace(asset.id, &asset);

        for (const auto& instance : document_->instances) {
            if (instance.class_name == "SpawnLocation") {
                float halfHeight = 0.5f;
                const auto size = instance.properties.find("size");
                if (size != instance.properties.end()) {
                    const auto parts = QString::fromStdString(size->second).split(',');
                    if (parts.size() >= 2) halfHeight = std::max(0.1f, std::abs(parts[1].toFloat()) * 0.5f);
                }
                groundHeight_ = instance.transform[13] + halfHeight;
                spawnX_ = instance.transform[12];
                spawnZ_ = instance.transform[14];
                controller_.respawn(spawnX_, groundHeight_, spawnZ_);
            }
            if (instance.class_name != "MeshPart") continue;

            auto binaryResource = std::make_shared<AvatarMeshResource>();
            QString binaryError;
            if (decodeAtpfInstanceMesh(*document_, instance.id, binaryResource->mesh, binaryError)) {
                binaryResource->name = QString::fromStdString(instance.name);
                for (const auto& reference : document_->binary_assets) {
                    if (reference.kind == "mesh" && reference.instance_id == instance.id && reference.asset_role != "mesh") {
                        binaryResource->assetType = QString::fromStdString(reference.asset_role);
                        break;
                    }
                }
                if (binaryResource->assetType.isEmpty() && !binaryResource->mesh.asset_role.empty())
                    binaryResource->assetType = QString::fromStdString(binaryResource->mesh.asset_role);
                if (binaryResource->assetType.isEmpty()) binaryResource->assetType = QStringLiteral("MeshPart");
                documentMeshes_.emplace(instance.id, std::move(binaryResource));
                continue;
            }

            QByteArray encoded;
            QJsonParseError jsonError{};
            const QJsonDocument properties = QJsonDocument::fromJson(
                QByteArray::fromStdString(instance.properties_json), &jsonError);
            if (properties.isObject()) {
                const QJsonObject object = properties.object();
                QString data = object.value(QStringLiteral("mesh_data_b64")).toString();
                if (data.isEmpty()) data = object.value(QStringLiteral("mesh_b64")).toString();
                if (!data.isEmpty()) encoded = QByteArray::fromBase64(data.toUtf8());
                if (encoded.isEmpty()) {
                    QString assetId = object.value(QStringLiteral("mesh_asset_id")).toString();
                    if (assetId.isEmpty()) assetId = object.value(QStringLiteral("mesh_id")).toString();
                    const auto found = assetsById.find(assetId.toStdString());
                    if (found != assetsById.end())
                        encoded = QByteArray::fromBase64(QByteArray::fromStdString(found->second->data_b64));
                }
            }
            if (encoded.isEmpty()) {
                const auto direct = instance.properties.find("mesh_data_b64");
                if (direct != instance.properties.end())
                    encoded = QByteArray::fromBase64(QByteArray::fromStdString(direct->second));
            }
            if (encoded.isEmpty()) continue;
            auto resource = std::make_shared<AvatarMeshResource>();
            QString decodeError;
            if (!decodeAvatarMeshAsset(encoded, resource->mesh, decodeError)) continue;
            resource->name = QString::fromStdString(instance.name);
            if (!resource->mesh.asset_role.empty())
                resource->assetType = QString::fromStdString(resource->mesh.asset_role);
            documentMeshes_.emplace(instance.id, std::move(resource));
        }
        update();
    }

    void applyServerSnapshot(const QJsonArray& players, qint64 localPlayerId) {
        std::unordered_set<qint64> visiblePlayers;
        for (const auto& value : players) {
            const QJsonObject player = value.toObject();
            const qint64 playerId = player.value(QStringLiteral("id")).toVariant().toLongLong();
            const QJsonArray position = player.value(QStringLiteral("p")).toArray();
            if (position.size() < 3) continue;
            const float x = static_cast<float>(position[0].toDouble());
            const float y = static_cast<float>(position[1].toDouble());
            const float z = static_cast<float>(position[2].toDouble());
            if (playerId == localPlayerId) {
                const float reportedMaxHealth = static_cast<float>(player.value(QStringLiteral("max_health")).toDouble(serverMaxHealth_));
                if (std::isfinite(reportedMaxHealth) && reportedMaxHealth > 0.0f) {
                    serverMaxHealth_ = std::clamp(reportedMaxHealth, 1.0f, 100000.0f);
                    controller_.configure(16.0f, 50.0f, serverMaxHealth_);
                }
                const float serverHealth = static_cast<float>(player.value(QStringLiteral("health")).toDouble(controller_.health()));
                if (serverHealth > 0.0f && !controller_.alive())
                    controller_.respawn(x, y, z);
                if (serverHealth < controller_.health()) controller_.take_damage(controller_.health() - serverHealth);
                else if (serverHealth > controller_.health()) controller_.heal(serverHealth - controller_.health());
                // The dedicated server is authoritative. Correct position from its
                // snapshots while retaining the local input prediction between them.
                const auto& predicted = controller_.motion();
                const float error = std::sqrt((predicted.x - x) * (predicted.x - x) +
                    (predicted.y - y) * (predicted.y - y) + (predicted.z - z) * (predicted.z - z));
                if (error > 1.5f) controller_.set_position(x, y, z);
                else controller_.set_position(predicted.x + (x - predicted.x) * 0.35f,
                                              predicted.y + (y - predicted.y) * 0.35f,
                                              predicted.z + (z - predicted.z) * 0.35f);
                continue;
            }
            visiblePlayers.insert(playerId);
            auto& avatar = remotePlayers_[playerId];
            avatar.accountUserId = player.value(QStringLiteral("account_user_id")).toVariant().toLongLong();
            avatar.target = QVector3D(x, y, z);
            if (!avatar.initialized) {
                avatar.position = avatar.target;
                avatar.initialized = true;
            }
        }
        for (auto it = remotePlayers_.begin(); it != remotePlayers_.end();) {
            if (!visiblePlayers.count(it->first)) it = remotePlayers_.erase(it);
            else ++it;
        }
        update();
    }

    void setLocalAccountUserId(qint64 userId) {
        localAccountUserId_ = std::max<qint64>(0, userId);
        update();
    }

    void setAvatarAppearance(qint64 userId, const QJsonObject& appearance) {
        if (userId <= 0) return;
        AvatarAppearance avatar;
        const QJsonObject colors = appearance.value(QStringLiteral("body_colors")).toObject();
        auto applyColor = [&colors](const QString& key, QColor& target) {
            const QString value = colors.value(key).toString().trimmed();
            const QColor parsed(value);
            if (parsed.isValid()) target = parsed;
        };
        applyColor(QStringLiteral("head"), avatar.head);
        applyColor(QStringLiteral("torso"), avatar.torso);
        applyColor(QStringLiteral("left_arm"), avatar.leftArm);
        applyColor(QStringLiteral("right_arm"), avatar.rightArm);
        applyColor(QStringLiteral("left_leg"), avatar.leftLeg);
        applyColor(QStringLiteral("right_leg"), avatar.rightLeg);
        avatarAppearances_[userId] = std::move(avatar);
        update();
    }

    void setAvatarAccessoryMesh(qint64 userId, qint64 itemId, const QString& assetType,
                                const QString& name, altoria::engine::MeshData mesh) {
        if (userId <= 0 || itemId <= 0 || mesh.vertices.empty() || mesh.indices.empty()) return;
        auto resource = std::make_shared<AvatarMeshResource>();
        resource->itemId = itemId;
        resource->assetType = assetType;
        resource->name = name;
        resource->mesh = std::move(mesh);
        if (!resource->mesh.asset_role.empty() &&
            (resource->assetType.isEmpty() || resource->assetType.compare(QStringLiteral("MeshPart"), Qt::CaseInsensitive) == 0 ||
             resource->assetType.compare(QStringLiteral("Accessory"), Qt::CaseInsensitive) == 0))
            resource->assetType = QString::fromStdString(resource->mesh.asset_role);
        auto& items = avatarMeshes_[userId];
        for (auto& existing : items) {
            if (existing && existing->itemId == itemId) {
                existing = std::move(resource);
                update();
                return;
            }
        }
        items.push_back(std::move(resource));
        update();
    }

    void step(float dt) {
        altoria::engine::CharacterInput input;
        input.move_x = (keys_.contains(Qt::Key_D) ? 1.0f : 0.0f) - (keys_.contains(Qt::Key_A) ? 1.0f : 0.0f);
        input.move_z = (keys_.contains(Qt::Key_S) ? 1.0f : 0.0f) - (keys_.contains(Qt::Key_W) ? 1.0f : 0.0f);
        input.camera_yaw = cameraYaw_;
        input.jump = keys_.contains(Qt::Key_Space);
        input.sprint = keys_.contains(Qt::Key_Shift);
        controller_.step(dt, input, groundHeight_);
        const float localMove = std::abs(input.move_x) + std::abs(input.move_z);
        localMoving_ = localMove > 0.05f;
        if (localMoving_) gaitPhase_ += dt * (input.sprint ? 12.0f : 8.0f);
        else gaitPhase_ *= std::max(0.0f, 1.0f - dt * 5.0f);
        const float interpolation = 1.0f - std::exp(-12.0f * std::clamp(dt, 0.0f, 0.1f));
        for (auto& entry : remotePlayers_) {
            const QVector3D delta = entry.second.target - entry.second.position;
            entry.second.moving = delta.lengthSquared() > 0.0025f;
            if (entry.second.moving) entry.second.gaitPhase += dt * 8.0f;
            else entry.second.gaitPhase *= std::max(0.0f, 1.0f - dt * 5.0f);
            entry.second.position += delta * interpolation;
        }
        update();
    }

    const altoria::engine::CharacterMotion& motion() const { return controller_.motion(); }
    float health() const { return controller_.health(); }
    float maxHealth() const { return serverMaxHealth_; }
    void clearInput() { keys_.clear(); orbiting_ = false; unsetCursor(); update(); }
    void clearRemotePlayers() { remotePlayers_.clear(); update(); }
    void resetServerSession() {
        remotePlayers_.clear();
        keys_.clear();
        serverMaxHealth_ = 100.0f;
        controller_.configure(16.0f, 50.0f, serverMaxHealth_);
        controller_.respawn(spawnX_, groundHeight_, spawnZ_);
        update();
    }
    void applyRespawn(float health, float maxHealth) {
        keys_.clear();
        if (std::isfinite(maxHealth) && maxHealth > 0.0f) {
            serverMaxHealth_ = std::clamp(maxHealth, 1.0f, 100000.0f);
            controller_.configure(16.0f, 50.0f, serverMaxHealth_);
        }
        controller_.respawn(spawnX_, groundHeight_, spawnZ_);
        if (std::isfinite(health) && health >= 0.0f && health < controller_.health())
            controller_.take_damage(controller_.health() - health);
        update();
    }
    ~GameViewport() override {
        if (context()) {
            makeCurrent();
            for (auto& group : avatarMeshes_) {
                for (auto& resource : group.second) {
                    if (!resource) continue;
                    if (!resource->textureObjects.empty())
                        glDeleteTextures(static_cast<GLsizei>(resource->textureObjects.size()), resource->textureObjects.data());
                    resource->vao.destroy();
                    resource->vertexBuffer.destroy();
                    resource->indexBuffer.destroy();
                }
            }
            for (auto& entry : documentMeshes_) {
                if (!entry.second) continue;
                if (!entry.second->textureObjects.empty())
                    glDeleteTextures(static_cast<GLsizei>(entry.second->textureObjects.size()), entry.second->textureObjects.data());
                entry.second->vao.destroy();
                entry.second->vertexBuffer.destroy();
                entry.second->indexBuffer.destroy();
            }
            cubeVao_.destroy();
            cubeBuffer_.destroy();
            doneCurrent();
        }
    }

    float cameraYaw() const { return cameraYaw_; }
    float moveX() const {
        return (keys_.contains(Qt::Key_D) ? 1.0f : 0.0f) - (keys_.contains(Qt::Key_A) ? 1.0f : 0.0f);
    }
    float moveZ() const {
        return (keys_.contains(Qt::Key_S) ? 1.0f : 0.0f) - (keys_.contains(Qt::Key_W) ? 1.0f : 0.0f);
    }
    bool jumping() const { return keys_.contains(Qt::Key_Space); }
    bool sprinting() const { return keys_.contains(Qt::Key_Shift); }

protected:
    void focusOutEvent(QFocusEvent* event) override {
        clearInput();
        QOpenGLWidget::focusOutEvent(event);
    }

    void initializeGL() override {
        initializeOpenGLFunctions();
        glEnable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        const char* vertexShader = R"GLSL(#version 330 core
layout(location=0) in vec3 aPosition;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec2 aUv;
uniform mat4 uMvp;
uniform mat4 uModel;
uniform mat3 uNormalMatrix;
uniform int uMeshMode;
out vec3 vWorldPosition;
out vec3 vWorldNormal;
out vec2 vUv;
void main() {
    vec4 worldPosition = uModel * vec4(aPosition, 1.0);
    vWorldPosition = worldPosition.xyz;
    vWorldNormal = normalize(uNormalMatrix * aNormal);
    vUv = aUv;
    gl_Position = uMvp * vec4(aPosition, 1.0);
}
)GLSL";
        const char* fragmentShader = R"GLSL(#version 330 core
in vec3 vWorldPosition;
in vec3 vWorldNormal;
in vec2 vUv;
out vec4 fragColor;
uniform vec4 uColor;
uniform int uMeshMode;
uniform vec4 uBaseColorFactor;
uniform vec3 uEmissiveFactor;
uniform float uMetallic;
uniform float uRoughness;
uniform float uNormalScale;
uniform float uOcclusionStrength;
uniform float uAlphaCutoff;
uniform int uAlphaMask;
uniform int uDoubleSided;
uniform vec3 uCameraPosition;
uniform int uHasBaseColorTexture;
uniform int uHasMetallicRoughnessTexture;
uniform int uHasNormalTexture;
uniform int uHasOcclusionTexture;
uniform int uHasEmissiveTexture;
uniform sampler2D uBaseColorTexture;
uniform sampler2D uMetallicRoughnessTexture;
uniform sampler2D uNormalTexture;
uniform sampler2D uOcclusionTexture;
uniform sampler2D uEmissiveTexture;
const float PI = 3.14159265359;
vec3 srgbToLinear(vec3 value) {
    vec3 low = value / 12.92;
    vec3 high = pow((value + vec3(0.055)) / 1.055, vec3(2.4));
    return mix(low, high, step(vec3(0.04045), value));
}
float distributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float nDotH = max(dot(N, H), 0.0);
    float nDotH2 = nDotH * nDotH;
    float denominator = nDotH2 * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denominator * denominator, 0.0001);
}
float geometrySchlickGGX(float nDotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return nDotV / max(nDotV * (1.0 - k) + k, 0.0001);
}
vec3 fresnelSchlick(float cosine, vec3 f0) {
    return f0 + (1.0 - f0) * pow(clamp(1.0 - cosine, 0.0, 1.0), 5.0);
}
void main() {
    if (uMeshMode == 0) {
        fragColor = uColor;
        return;
    }
    vec4 baseColor = uColor * uBaseColorFactor;
    if (uHasBaseColorTexture != 0) {
        vec4 sampledBase = texture(uBaseColorTexture, vUv);
        baseColor.rgb *= srgbToLinear(sampledBase.rgb);
        baseColor.a *= sampledBase.a;
    }
    if (uAlphaMask != 0 && baseColor.a < uAlphaCutoff) discard;

    vec3 N = normalize(vWorldNormal);
    if (uDoubleSided != 0 && !gl_FrontFacing) N = -N;
    if (uHasNormalTexture != 0) {
        vec3 dp1 = dFdx(vWorldPosition);
        vec3 dp2 = dFdy(vWorldPosition);
        vec2 duv1 = dFdx(vUv);
        vec2 duv2 = dFdy(vUv);
        float determinant = duv1.x * duv2.y - duv1.y * duv2.x;
        if (abs(determinant) > 0.000001) {
            vec3 T = normalize((dp1 * duv2.y - dp2 * duv1.y) / determinant);
            vec3 B = normalize((-dp1 * duv2.x + dp2 * duv1.x) / determinant);
            vec3 sampledNormal = texture(uNormalTexture, vUv).xyz * 2.0 - 1.0;
            sampledNormal.xy *= uNormalScale;
            N = normalize(mat3(T, B, N) * sampledNormal);
        }
    }

    float metallic = clamp(uMetallic, 0.0, 1.0);
    float roughness = clamp(uRoughness, 0.04, 1.0);
    if (uHasMetallicRoughnessTexture != 0) {
        vec4 mr = texture(uMetallicRoughnessTexture, vUv);
        roughness = clamp(roughness * mr.g, 0.04, 1.0);
        metallic = clamp(metallic * mr.b, 0.0, 1.0);
    }
    float ao = 1.0;
    if (uHasOcclusionTexture != 0) {
        float sampledAo = texture(uOcclusionTexture, vUv).r;
        ao = mix(1.0, sampledAo, clamp(uOcclusionStrength, 0.0, 1.0));
    }
    vec3 emissive = uEmissiveFactor;
    if (uHasEmissiveTexture != 0) emissive *= srgbToLinear(texture(uEmissiveTexture, vUv).rgb);

    vec3 albedo = max(baseColor.rgb, vec3(0.0));
    vec3 V = normalize(uCameraPosition - vWorldPosition);
    vec3 L = normalize(vec3(-0.45, 0.82, 0.35));
    vec3 H = normalize(V + L);
    float nDotL = max(dot(N, L), 0.0);
    float nDotV = max(dot(N, V), 0.001);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    vec3 F = fresnelSchlick(max(dot(H, V), 0.0), F0);
    float D = distributionGGX(N, H, roughness);
    float G = geometrySchlickGGX(nDotV, roughness) * geometrySchlickGGX(nDotL, roughness);
    vec3 specular = (D * G * F) / max(4.0 * nDotV * max(nDotL, 0.001), 0.001);
    vec3 diffuseWeight = (vec3(1.0) - F) * (1.0 - metallic);
    vec3 direct = (diffuseWeight * albedo / PI + specular) * nDotL * vec3(2.2, 2.15, 2.0);
    vec3 ambient = albedo * vec3(0.16, 0.18, 0.22) * ao;
    vec3 linearColor = ambient + direct + emissive;
    vec3 mapped = linearColor / (linearColor + vec3(1.0));
    fragColor = vec4(pow(max(mapped, vec3(0.0)), vec3(1.0 / 2.2)), baseColor.a);
}
)GLSL";
        if (!program_.addShaderFromSourceCode(QOpenGLShader::Vertex, vertexShader) ||
            !program_.addShaderFromSourceCode(QOpenGLShader::Fragment, fragmentShader) ||
            !program_.link()) {
            shaderError_ = program_.log();
            return;
        }
        static const float cube[] = {
            -1,-1,-1, 1,-1,-1, 1,1,-1, -1,-1,-1, 1,1,-1, -1,1,-1,
            -1,-1, 1, 1,1,1, 1,-1,1, -1,-1,1, -1,1,1, 1,1,1,
            -1,-1,-1, -1,1,-1, -1,1,1, -1,-1,-1, -1,1,1, -1,-1,1,
             1,-1,-1, 1,-1,1, 1,1,1, 1,-1,-1, 1,1,1, 1,1,-1,
            -1,-1,-1, -1,-1,1, 1,-1,1, -1,-1,-1, 1,-1,1, 1,-1,-1,
            -1,1,-1, 1,1,-1, 1,1,1, -1,1,-1, 1,1,1, -1,1,1
        };
        cubeVao_.create();
        cubeVao_.bind();
        cubeBuffer_.create();
        cubeBuffer_.bind();
        cubeBuffer_.setUsagePattern(QOpenGLBuffer::StaticDraw);
        cubeBuffer_.allocate(cube, static_cast<int>(sizeof(cube)));
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * static_cast<int>(sizeof(float)), nullptr);
        cubeBuffer_.release();
        cubeVao_.release();
        program_.bind();
        program_.setUniformValue("uBaseColorTexture", 0);
        program_.setUniformValue("uMetallicRoughnessTexture", 1);
        program_.setUniformValue("uNormalTexture", 2);
        program_.setUniformValue("uOcclusionTexture", 3);
        program_.setUniformValue("uEmissiveTexture", 4);
        program_.setUniformValue("uMeshMode", 0);
        program_.release();
        animationClock_.start();
    }

    void resizeGL(int width, int height) override {
        glViewport(0, 0, width, std::max(1, height));
    }

    void paintGL() override {
        glClearColor(0.055f, 0.075f, 0.11f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (!program_.isLinked() || !cubeBuffer_.isCreated()) return;

        const auto& player = controller_.motion();
        QMatrix4x4 view;
        const float distance = cameraDistance_;
        const QVector3D target(player.x, player.y + 1.18f, player.z);
        const QVector3D eye = target + QVector3D(std::sin(cameraYaw_) * distance * std::cos(cameraElevation_),
            std::sin(cameraElevation_) * distance, std::cos(cameraYaw_) * distance * std::cos(cameraElevation_));
        view.lookAt(eye, target, QVector3D(0, 1, 0));
        QMatrix4x4 projection;
        projection.perspective(60.0f, float(std::max(1, width())) / float(std::max(1, height())), 0.05f, 10000.0f);
        const QMatrix4x4 vp = projection * view;

        program_.bind();
        program_.setUniformValue("uMeshMode", 0);
        program_.setUniformValue("uCameraPosition", eye);
        cubeVao_.bind();

        if (document_) {
            for (const auto& instance : document_->instances) {
                if (instance.class_name != "Part" && instance.class_name != "MeshPart" &&
                    instance.class_name != "SpawnLocation" && instance.class_name != "Terrain") continue;
                if (instance.class_name == "MeshPart" && documentMeshes_.find(instance.id) != documentMeshes_.end())
                    continue;
                QMatrix4x4 model;
                for (int column = 0; column < 4; ++column)
                    for (int row = 0; row < 4; ++row)
                        model(row, column) = instance.transform[column * 4 + row];
                const auto size = instance.properties.find("size");
                float sx = 4.0f, sy = 1.0f, sz = 2.0f;
                if (size != instance.properties.end()) {
                    const auto parts = QString::fromStdString(size->second).split(',');
                    if (parts.size() >= 3) {
                        sx = std::clamp(std::abs(parts[0].toFloat()), 0.1f, 10000.0f);
                        sy = std::clamp(std::abs(parts[1].toFloat()), 0.1f, 10000.0f);
                        sz = std::clamp(std::abs(parts[2].toFloat()), 0.1f, 10000.0f);
                    }
                }
                model.scale(sx * 0.5f, sy * 0.5f, sz * 0.5f);
                QColor color = instance.class_name == "SpawnLocation" ? QColor("#4d9870") : QColor("#6686ad");
                const auto colorProperty = instance.properties.find("color");
                if (colorProperty != instance.properties.end()) {
                    QColor parsed(QString::fromStdString(colorProperty->second));
                    if (parsed.isValid()) color = parsed;
                }
                setColor(color);
                program_.setUniformValue("uMeshMode", 0);
                program_.setUniformValue("uModel", model);
                program_.setUniformValue("uNormalMatrix", model.normalMatrix());
                program_.setUniformValue("uMvp", vp * model);
                glDrawArrays(GL_TRIANGLES, 0, 36);
            }
        }

        // The player is a segmented R15-style rig, not the old single blue
        // placeholder block. Each body region is coloured from the platform
        // appearance response; remote rigs use the account ID in server state.
        cubeVao_.release();

        // Draw uploaded, real mesh geometry after cuboids. The same GLB/OBJ
        // mesh pipeline is shared by place MeshParts and catalog accessories.
        if (document_) {
            for (const auto& instance : document_->instances) {
                const auto found = documentMeshes_.find(instance.id);
                if (found == documentMeshes_.end() || !found->second) continue;
                QMatrix4x4 model;
                for (int column = 0; column < 4; ++column)
                    for (int row = 0; row < 4; ++row)
                        model(row, column) = instance.transform[column * 4 + row];
                QVector3D targetSize(1.0f, 1.0f, 1.0f);
                const auto size = instance.properties.find("size");
                if (size != instance.properties.end()) {
                    const auto parts = QString::fromStdString(size->second).split(',');
                    if (parts.size() >= 3)
                        targetSize = QVector3D(std::clamp(std::abs(parts[0].toFloat()), 0.1f, 10000.0f),
                            std::clamp(std::abs(parts[1].toFloat()), 0.1f, 10000.0f),
                            std::clamp(std::abs(parts[2].toFloat()), 0.1f, 10000.0f));
                }
                fitMeshToBox(*found->second, model, targetSize);
                drawMeshResource(*found->second, vp, model, QColor(Qt::white),
                                 static_cast<float>(animationClock_.elapsed()) / 1000.0f);
            }
        }
        const float animationTime = static_cast<float>(animationClock_.elapsed()) / 1000.0f;
        drawAvatarMeshes(vp, localAccountUserId_, QVector3D(player.x, player.y, player.z),
                         gaitPhase_, animationTime, localMoving_);
        for (const auto& entry : remotePlayers_)
            drawAvatarMeshes(vp, entry.second.accountUserId, entry.second.position,
                             entry.second.gaitPhase, animationTime, entry.second.moving);
        program_.release();
    }

    void setColor(const QColor& color) {
        program_.setUniformValue("uColor", QVector4D(color.redF(), color.greenF(), color.blueF(), color.alphaF()));
    }

    void drawCuboid(const QMatrix4x4& vp, const QVector3D& center, const QVector3D& size,
                    const QColor& color, float rotationX = 0.0f) {
        QMatrix4x4 model;
        model.translate(center);
        if (std::abs(rotationX) > 0.001f) model.rotate(rotationX, 1.0f, 0.0f, 0.0f);
        model.scale(size.x() * 0.5f, size.y() * 0.5f, size.z() * 0.5f);
        setColor(color);
        program_.setUniformValue("uMvp", vp * model);
        glDrawArrays(GL_TRIANGLES, 0, 36);
    }

    void drawR15Avatar(const QMatrix4x4& vp, const QVector3D& root, qint64 accountUserId,
                       float gaitPhase, const QSet<QString>& customParts = {}) {
        AvatarAppearance fallback;
        if (accountUserId == 0) {
            fallback.torso = QColor("#d28b39");
            fallback.leftLeg = QColor("#3d4658");
            fallback.rightLeg = QColor("#3d4658");
        }
        const auto found = avatarAppearances_.find(accountUserId);
        const AvatarAppearance& look = found == avatarAppearances_.end() ? fallback : found->second;
        const float sway = std::sin(gaitPhase) * 0.12f;
        const float opposite = -sway;
        const auto at = [&root](float x, float y, float z) {
            return QVector3D(root.x() + x, root.y() + y, root.z() + z);
        };

        if (!customParts.contains(QStringLiteral("leftleg"))) {
            drawCuboid(vp, at(-0.19f, 0.76f, 0.0f), QVector3D(0.32f, 0.55f, 0.34f), look.leftLeg, sway * 40.0f);
            drawCuboid(vp, at(-0.19f, 0.31f, -0.015f), QVector3D(0.29f, 0.45f, 0.30f), look.leftLeg, sway * 24.0f);
            drawCuboid(vp, at(-0.19f, 0.105f, -0.075f), QVector3D(0.34f, 0.20f, 0.52f), look.leftLeg);
        }
        if (!customParts.contains(QStringLiteral("rightleg"))) {
            drawCuboid(vp, at(0.19f, 0.76f, 0.0f), QVector3D(0.32f, 0.55f, 0.34f), look.rightLeg, opposite * 40.0f);
            drawCuboid(vp, at(0.19f, 0.31f, -0.015f), QVector3D(0.29f, 0.45f, 0.30f), look.rightLeg, opposite * 24.0f);
            drawCuboid(vp, at(0.19f, 0.105f, -0.075f), QVector3D(0.34f, 0.20f, 0.52f), look.rightLeg);
        }
        if (!customParts.contains(QStringLiteral("torso"))) {
            drawCuboid(vp, at(0.0f, 1.12f, 0.0f), QVector3D(0.68f, 0.32f, 0.32f), look.torso);
            drawCuboid(vp, at(0.0f, 1.53f, 0.0f), QVector3D(0.76f, 0.58f, 0.35f), look.torso);
        }
        if (!customParts.contains(QStringLiteral("head"))) {
            drawCuboid(vp, at(0.0f, 1.86f, 0.0f), QVector3D(0.18f, 0.16f, 0.18f), look.head);
            drawCuboid(vp, at(0.0f, 2.14f, 0.0f), QVector3D(0.56f, 0.56f, 0.54f), look.head);
            const QColor faceDetail("#292d36");
            drawCuboid(vp, at(-0.12f, 2.17f, -0.273f), QVector3D(0.055f, 0.065f, 0.018f), faceDetail);
            drawCuboid(vp, at(0.12f, 2.17f, -0.273f), QVector3D(0.055f, 0.065f, 0.018f), faceDetail);
            drawCuboid(vp, at(0.0f, 2.015f, -0.276f), QVector3D(0.12f, 0.025f, 0.018f), faceDetail);
        }
        if (!customParts.contains(QStringLiteral("leftarm"))) {
            drawCuboid(vp, at(-0.52f, 1.55f, 0.0f), QVector3D(0.25f, 0.49f, 0.28f), look.leftArm, opposite * 42.0f);
            drawCuboid(vp, at(-0.53f, 1.12f, -0.01f), QVector3D(0.23f, 0.40f, 0.25f), look.leftArm, opposite * 32.0f);
            drawCuboid(vp, at(-0.53f, 0.86f, -0.015f), QVector3D(0.25f, 0.18f, 0.26f), look.leftArm);
        }
        if (!customParts.contains(QStringLiteral("rightarm"))) {
            drawCuboid(vp, at(0.52f, 1.55f, 0.0f), QVector3D(0.25f, 0.49f, 0.28f), look.rightArm, sway * 42.0f);
            drawCuboid(vp, at(0.53f, 1.12f, -0.01f), QVector3D(0.23f, 0.40f, 0.25f), look.rightArm, sway * 32.0f);
            drawCuboid(vp, at(0.53f, 0.86f, -0.015f), QVector3D(0.25f, 0.18f, 0.26f), look.rightArm);
        }
    }

    bool ensureMeshUploaded(AvatarMeshResource& resource) {
        if (resource.uploaded) return true;
        const auto& mesh = resource.mesh;
        if (mesh.vertices.empty() || mesh.indices.empty() ||
            mesh.vertices.size() > static_cast<std::size_t>(std::numeric_limits<int>::max() / sizeof(altoria::engine::MeshVertex)) ||
            mesh.indices.size() > static_cast<std::size_t>(std::numeric_limits<int>::max() / sizeof(uint32_t)))
            return false;
        if (!resource.vao.create() || !resource.vertexBuffer.create() || !resource.indexBuffer.create()) return false;
        resource.vao.bind();
        resource.vertexBuffer.bind();
        resource.vertexBuffer.setUsagePattern((!mesh.nodes.empty() || !mesh.skins.empty() || !mesh.animations.empty())
            ? QOpenGLBuffer::DynamicDraw : QOpenGLBuffer::StaticDraw);
        resource.vertexBuffer.allocate(mesh.vertices.data(), static_cast<int>(mesh.vertices.size() * sizeof(altoria::engine::MeshVertex)));
        const int stride = static_cast<int>(sizeof(altoria::engine::MeshVertex));
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride,
            reinterpret_cast<const void*>(offsetof(altoria::engine::MeshVertex, position)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
            reinterpret_cast<const void*>(offsetof(altoria::engine::MeshVertex, normal)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride,
            reinterpret_cast<const void*>(offsetof(altoria::engine::MeshVertex, uv)));
        resource.indexBuffer.bind();
        resource.indexBuffer.setUsagePattern(QOpenGLBuffer::StaticDraw);
        resource.indexBuffer.allocate(mesh.indices.data(), static_cast<int>(mesh.indices.size() * sizeof(uint32_t)));
        resource.vertexBuffer.release();
        resource.vao.release();

        resource.textureObjects.assign(mesh.textures.size(), 0);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        for (std::size_t index = 0; index < mesh.textures.size(); ++index) {
            const auto& source = mesh.textures[index];
            if (source.bytes.empty() || source.bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
                continue;
            QImage image = QImage::fromData(reinterpret_cast<const uchar*>(source.bytes.data()),
                                            static_cast<int>(source.bytes.size()));
            if (image.isNull()) continue; // KTX2 or unsupported image plugin: material falls back to its factors.
            image = image.convertToFormat(QImage::Format_RGBA8888).mirrored(false, true);
            if (image.isNull() || image.width() <= 0 || image.height() <= 0) continue;
            GLuint texture = 0;
            glGenTextures(1, &texture);
            if (!texture) continue;
            glBindTexture(GL_TEXTURE_2D, texture);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, image.width(), image.height(), 0,
                         GL_RGBA, GL_UNSIGNED_BYTE, image.constBits());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glGenerateMipmap(GL_TEXTURE_2D);
            resource.textureObjects[index] = texture;
        }
        glBindTexture(GL_TEXTURE_2D, 0);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        resource.uploaded = true;
        return true;
    }

    void bindMaterialTexture(AvatarMeshResource& resource, int unit, int textureIndex,
                             const char* uniformName, const char* presentUniform) {
        GLuint texture = 0;
        if (textureIndex >= 0 && static_cast<std::size_t>(textureIndex) < resource.textureObjects.size())
            texture = resource.textureObjects[static_cast<std::size_t>(textureIndex)];
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glBindTexture(GL_TEXTURE_2D, texture);
        program_.setUniformValue(uniformName, unit);
        program_.setUniformValue(presentUniform, texture ? 1 : 0);
    }

    std::size_t selectAnimationClip(const altoria::engine::MeshData& mesh, bool moving) const {
        if (mesh.animations.empty()) return (std::numeric_limits<std::size_t>::max)();
        const QStringList preferred = moving
            ? QStringList{QStringLiteral("walk"), QStringLiteral("run"), QStringLiteral("locomotion"), QStringLiteral("move")}
            : QStringList{QStringLiteral("idle"), QStringLiteral("stand"), QStringLiteral("rest"), QStringLiteral("breath")};
        for (const QString& keyword : preferred) {
            for (std::size_t index = 0; index < mesh.animations.size(); ++index) {
                const QString name = QString::fromStdString(mesh.animations[index].name).toLower();
                if (name.contains(keyword) && !mesh.animations[index].tracks.empty()) return index;
            }
        }
        for (std::size_t index = 0; index < mesh.animations.size(); ++index)
            if (!mesh.animations[index].tracks.empty()) return index;
        return (std::numeric_limits<std::size_t>::max)();
    }

    void drawMeshResource(AvatarMeshResource& resource, const QMatrix4x4& vp,
                          const QMatrix4x4& model, const QColor& fallbackColor,
                          float animationTime = 0.0f, bool moving = false) {
        if (!ensureMeshUploaded(resource)) return;
        const auto& mesh = resource.mesh;
        if (!mesh.nodes.empty()) {
            const std::size_t clip = selectAnimationClip(mesh, moving);
            std::string animationError;
            if (altoria::engine::evaluate_mesh_animation(mesh, clip, animationTime,
                                                         resource.frameVertices, animationError) &&
                resource.frameVertices.size() == mesh.vertices.size() &&
                resource.frameVertices.size() <= static_cast<std::size_t>(std::numeric_limits<int>::max() /
                    sizeof(altoria::engine::MeshVertex))) {
                resource.vertexBuffer.bind();
                resource.vertexBuffer.write(0, resource.frameVertices.data(),
                    static_cast<int>(resource.frameVertices.size() * sizeof(altoria::engine::MeshVertex)));
                resource.vertexBuffer.release();
                resource.hasUploadedFrame = true;
            }
        }

        program_.setUniformValue("uMeshMode", 1);
        program_.setUniformValue("uModel", model);
        program_.setUniformValue("uNormalMatrix", model.normalMatrix());
        program_.setUniformValue("uMvp", vp * model);
        resource.vao.bind();

        const auto drawPrimitive = [&](uint32_t firstIndex, uint32_t indexCount, uint32_t materialIndex) {
            if (!indexCount || static_cast<std::size_t>(firstIndex) + indexCount > mesh.indices.size()) return;
            altoria::engine::MeshMaterial defaultMaterial;
            const altoria::engine::MeshMaterial* material = &defaultMaterial;
            if (materialIndex < mesh.materials.size()) material = &mesh.materials[materialIndex];
            setColor(fallbackColor);
            program_.setUniformValue("uBaseColorFactor", QVector4D(
                std::clamp(material->base_color[0], 0.0f, 1.0f),
                std::clamp(material->base_color[1], 0.0f, 1.0f),
                std::clamp(material->base_color[2], 0.0f, 1.0f),
                std::clamp(material->base_color[3], 0.0f, 1.0f)));
            program_.setUniformValue("uEmissiveFactor", QVector3D(
                std::clamp(material->emissive[0], 0.0f, 1.0f),
                std::clamp(material->emissive[1], 0.0f, 1.0f),
                std::clamp(material->emissive[2], 0.0f, 1.0f)));
            program_.setUniformValue("uMetallic", std::clamp(material->metallic, 0.0f, 1.0f));
            program_.setUniformValue("uRoughness", std::clamp(material->roughness, 0.04f, 1.0f));
            program_.setUniformValue("uNormalScale", std::clamp(material->normal_scale, 0.0f, 8.0f));
            program_.setUniformValue("uOcclusionStrength", std::clamp(material->occlusion_strength, 0.0f, 1.0f));
            program_.setUniformValue("uAlphaCutoff", std::clamp(material->alpha_cutoff, 0.0f, 1.0f));
            program_.setUniformValue("uAlphaMask", material->alpha_mask ? 1 : 0);
            program_.setUniformValue("uDoubleSided", material->double_sided ? 1 : 0);
            bindMaterialTexture(resource, 0, material->base_color_texture, "uBaseColorTexture", "uHasBaseColorTexture");
            bindMaterialTexture(resource, 1, material->metallic_roughness_texture, "uMetallicRoughnessTexture", "uHasMetallicRoughnessTexture");
            bindMaterialTexture(resource, 2, material->normal_texture, "uNormalTexture", "uHasNormalTexture");
            bindMaterialTexture(resource, 3, material->occlusion_texture, "uOcclusionTexture", "uHasOcclusionTexture");
            bindMaterialTexture(resource, 4, material->emissive_texture, "uEmissiveTexture", "uHasEmissiveTexture");
            if (material->double_sided) glDisable(GL_CULL_FACE);
            else glEnable(GL_CULL_FACE);
            if (material->alpha_blend) {
                glEnable(GL_BLEND);
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                glDepthMask(GL_FALSE);
            }
            const std::uintptr_t offset = static_cast<std::uintptr_t>(firstIndex) * sizeof(uint32_t);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(indexCount), GL_UNSIGNED_INT,
                           reinterpret_cast<const void*>(offset));
            if (material->alpha_blend) {
                glDepthMask(GL_TRUE);
                glDisable(GL_BLEND);
            }
            glDisable(GL_CULL_FACE);
        };

        if (mesh.primitives.empty()) {
            drawPrimitive(0, static_cast<uint32_t>(mesh.indices.size()), 0);
        } else {
            for (const auto& primitive : mesh.primitives)
                drawPrimitive(primitive.first_index, primitive.index_count, primitive.material_index);
        }
        for (int unit = 4; unit >= 0; --unit) {
            glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
            glBindTexture(GL_TEXTURE_2D, 0);
        }
        glActiveTexture(GL_TEXTURE0);
        resource.vao.release();
        program_.setUniformValue("uMeshMode", 0);
    }

    void fitMeshToBox(const AvatarMeshResource& resource, QMatrix4x4& model, const QVector3D& targetSize) {
        const auto& mesh = resource.mesh;
        const QVector3D minimum(mesh.bounds_min[0], mesh.bounds_min[1], mesh.bounds_min[2]);
        const QVector3D maximum(mesh.bounds_max[0], mesh.bounds_max[1], mesh.bounds_max[2]);
        const QVector3D extent = maximum - minimum;
        const QVector3D center = (minimum + maximum) * 0.5f;
        const float safeX = std::max(0.001f, extent.x());
        const float safeY = std::max(0.001f, extent.y());
        const float safeZ = std::max(0.001f, extent.z());
        // Uniform scale preserves the original mesh proportions instead of stretching it.
        const float scale = std::min({targetSize.x() / safeX, targetSize.y() / safeY, targetSize.z() / safeZ});
        model.scale(scale);
        model.translate(-center);
    }

    void fitMeshToCharacter(const AvatarMeshResource& resource, QMatrix4x4& model,
                            const QVector3D& root) {
        const auto& mesh = resource.mesh;
        const QVector3D minimum(mesh.bounds_min[0], mesh.bounds_min[1], mesh.bounds_min[2]);
        const QVector3D maximum(mesh.bounds_max[0], mesh.bounds_max[1], mesh.bounds_max[2]);
        const QVector3D extent = maximum - minimum;
        const QVector3D center((minimum.x() + maximum.x()) * 0.5f, minimum.y(),
                               (minimum.z() + maximum.z()) * 0.5f);
        const float scale = 2.4f / std::max(0.001f, extent.y());
        model.translate(root);
        model.scale(scale);
        model.translate(-center);
    }

    QString avatarRoleKey(const AvatarMeshResource& resource) const {
        QString key = resource.assetType + QLatin1Char(' ') + resource.name + QLatin1Char(' ') +
                      QString::fromStdString(resource.mesh.asset_role);
        key = key.toLower();
        key.remove(QRegularExpression(QStringLiteral("[^a-z0-9]")));
        return key;
    }

    QColor avatarPartColor(qint64 userId, const QString& part) const {
        AvatarAppearance fallback;
        if (userId == 0) {
            fallback.torso = QColor("#d28b39");
            fallback.leftLeg = QColor("#3d4658");
            fallback.rightLeg = QColor("#3d4658");
        }
        const auto found = avatarAppearances_.find(userId);
        const AvatarAppearance& appearance = found == avatarAppearances_.end() ? fallback : found->second;
        if (part == QStringLiteral("head")) return appearance.head;
        if (part == QStringLiteral("torso")) return appearance.torso;
        if (part == QStringLiteral("leftarm")) return appearance.leftArm;
        if (part == QStringLiteral("rightarm")) return appearance.rightArm;
        if (part == QStringLiteral("leftleg")) return appearance.leftLeg;
        if (part == QStringLiteral("rightleg")) return appearance.rightLeg;
        return QColor(Qt::white);
    }

    QString avatarBodyPart(const AvatarMeshResource& resource) const {
        const QString key = avatarRoleKey(resource);
        if (key.contains(QStringLiteral("fullbody")) || key.contains(QStringLiteral("avatarbody")) ||
            key.contains(QStringLiteral("bodymesh")) || key == QStringLiteral("body") ||
            key == QStringLiteral("characterbody") || key.contains(QStringLiteral("wholebody")))
            return QStringLiteral("fullbody");
        if (key.contains(QStringLiteral("leftarm")) || key.contains(QStringLiteral("leftupperarm")) ||
            key.contains(QStringLiteral("leftlowerarm")) || key.contains(QStringLiteral("lefthand")))
            return QStringLiteral("leftarm");
        if (key.contains(QStringLiteral("rightarm")) || key.contains(QStringLiteral("rightupperarm")) ||
            key.contains(QStringLiteral("rightlowerarm")) || key.contains(QStringLiteral("righthand")))
            return QStringLiteral("rightarm");
        if (key.contains(QStringLiteral("leftleg")) || key.contains(QStringLiteral("leftupperleg")) ||
            key.contains(QStringLiteral("leftlowerleg")) || key.contains(QStringLiteral("leftfoot")))
            return QStringLiteral("leftleg");
        if (key.contains(QStringLiteral("rightleg")) || key.contains(QStringLiteral("rightupperleg")) ||
            key.contains(QStringLiteral("rightlowerleg")) || key.contains(QStringLiteral("rightfoot")))
            return QStringLiteral("rightleg");
        if (key.contains(QStringLiteral("torso")) || key.contains(QStringLiteral("upperbody")) ||
            key.contains(QStringLiteral("lowerbody")) || key.contains(QStringLiteral("chest")) ||
            key.contains(QStringLiteral("abdomen")))
            return QStringLiteral("torso");
        if (key.contains(QStringLiteral("dynamichead")) || key.contains(QStringLiteral("headmesh")) ||
            key == QStringLiteral("head") || key.contains(QStringLiteral("avatarhead")))
            return QStringLiteral("head");
        return {};
    }

    bool isLayeredClothing(const AvatarMeshResource& resource) const {
        const QString key = avatarRoleKey(resource);
        return key.contains(QStringLiteral("layered")) || key.contains(QStringLiteral("clothing")) ||
            key.contains(QStringLiteral("shirt")) || key.contains(QStringLiteral("pants")) ||
            key.contains(QStringLiteral("jacket")) || key.contains(QStringLiteral("sweater")) ||
            key.contains(QStringLiteral("skirt")) || key.contains(QStringLiteral("dress")) ||
            key.contains(QStringLiteral("coat")) || key.contains(QStringLiteral("hoodie")) ||
            key.contains(QStringLiteral("outerwear"));
    }

    QString inferredAttachment(const AvatarMeshResource& resource) const {
        if (resource.mesh.attachment.valid) return QString::fromStdString(resource.mesh.attachment.name);
        const QString key = avatarRoleKey(resource);
        if (key.contains(QStringLiteral("hat")) || key.contains(QStringLiteral("headwear"))) return QStringLiteral("HatAttachment");
        if (key.contains(QStringLiteral("hair"))) return QStringLiteral("HairAttachment");
        if (key.contains(QStringLiteral("face"))) return QStringLiteral("FaceFrontAttachment");
        if (key.contains(QStringLiteral("back"))) return QStringLiteral("BodyBackAttachment");
        if (key.contains(QStringLiteral("front"))) return QStringLiteral("BodyFrontAttachment");
        if (key.contains(QStringLiteral("leftshoulder"))) return QStringLiteral("LeftShoulderAttachment");
        if (key.contains(QStringLiteral("shoulder"))) return QStringLiteral("RightShoulderAttachment");
        if (key.contains(QStringLiteral("waist")) || key.contains(QStringLiteral("belt"))) return QStringLiteral("WaistFrontAttachment");
        if (key.contains(QStringLiteral("leftgrip"))) return QStringLiteral("LeftGripAttachment");
        if (key.contains(QStringLiteral("rightgrip")) || key.contains(QStringLiteral("tool"))) return QStringLiteral("RightGripAttachment");
        return {};
    }

    QVector3D avatarAttachmentPosition(const QString& name) const {
        if (name == QStringLiteral("HatAttachment")) return QVector3D(0.0f, 2.40f, 0.0f);
        if (name == QStringLiteral("HairAttachment")) return QVector3D(0.0f, 2.39f, -0.035f);
        if (name == QStringLiteral("FaceFrontAttachment")) return QVector3D(0.0f, 2.14f, -0.285f);
        if (name == QStringLiteral("FaceCenterAttachment")) return QVector3D(0.0f, 2.14f, -0.255f);
        if (name == QStringLiteral("NeckAttachment")) return QVector3D(0.0f, 1.91f, 0.0f);
        if (name == QStringLiteral("BodyBackAttachment")) return QVector3D(0.0f, 1.40f, 0.205f);
        if (name == QStringLiteral("BodyFrontAttachment")) return QVector3D(0.0f, 1.40f, -0.19f);
        if (name == QStringLiteral("LeftShoulderAttachment")) return QVector3D(-0.69f, 1.67f, 0.0f);
        if (name == QStringLiteral("RightShoulderAttachment")) return QVector3D(0.69f, 1.67f, 0.0f);
        if (name == QStringLiteral("WaistFrontAttachment")) return QVector3D(0.0f, 0.98f, -0.205f);
        if (name == QStringLiteral("WaistBackAttachment")) return QVector3D(0.0f, 0.98f, 0.205f);
        if (name == QStringLiteral("LeftGripAttachment")) return QVector3D(-0.53f, 0.84f, -0.02f);
        if (name == QStringLiteral("RightGripAttachment")) return QVector3D(0.53f, 0.84f, -0.02f);
        return QVector3D();
    }

    void drawAvatarMeshes(const QMatrix4x4& vp, qint64 userId, const QVector3D& root,
                          float gaitPhase, float animationTime, bool moving) {
        const auto found = avatarMeshes_.find(userId);
        if (found == avatarMeshes_.end()) {
            cubeVao_.bind();
            drawR15Avatar(vp, root, userId, gaitPhase);
            cubeVao_.release();
            return;
        }
        QSet<QString> customParts;
        bool hasFullBody = false;
        for (const auto& resource : found->second) {
            if (!resource) continue;
            const QString part = avatarBodyPart(*resource);
            if (part == QStringLiteral("fullbody")) hasFullBody = true;
            else if (!part.isEmpty()) customParts.insert(part);
        }
        if (!hasFullBody) {
            cubeVao_.bind();
            drawR15Avatar(vp, root, userId, gaitPhase, customParts);
            cubeVao_.release();
        }

        // Render in deterministic layers: body replacement, skinned clothing, then accessories.
        for (int pass = 0; pass < 3; ++pass) {
            for (const auto& resource : found->second) {
                if (!resource) continue;
                const QString part = avatarBodyPart(*resource);
                const bool body = !part.isEmpty();
                const bool clothing = !body && isLayeredClothing(*resource);
                if ((pass == 0 && !body) || (pass == 1 && (body || !clothing)) ||
                    (pass == 2 && (body || clothing))) continue;
                if (hasFullBody && part != QStringLiteral("fullbody") && body) continue;

                QMatrix4x4 model;
                if (part == QStringLiteral("fullbody")) {
                    fitMeshToCharacter(*resource, model, root);
                } else if (part == QStringLiteral("head")) {
                    model.translate(root + QVector3D(0.0f, 2.14f, 0.0f));
                    fitMeshToBox(*resource, model, QVector3D(0.58f, 0.58f, 0.56f));
                } else if (part == QStringLiteral("torso")) {
                    model.translate(root + QVector3D(0.0f, 1.42f, 0.0f));
                    fitMeshToBox(*resource, model, QVector3D(0.80f, 0.82f, 0.40f));
                } else if (part == QStringLiteral("leftarm")) {
                    model.translate(root + QVector3D(-0.52f, 1.25f, 0.0f));
                    fitMeshToBox(*resource, model, QVector3D(0.30f, 0.90f, 0.32f));
                } else if (part == QStringLiteral("rightarm")) {
                    model.translate(root + QVector3D(0.52f, 1.25f, 0.0f));
                    fitMeshToBox(*resource, model, QVector3D(0.30f, 0.90f, 0.32f));
                } else if (part == QStringLiteral("leftleg")) {
                    model.translate(root + QVector3D(-0.19f, 0.60f, 0.0f));
                    fitMeshToBox(*resource, model, QVector3D(0.38f, 1.15f, 0.42f));
                } else if (part == QStringLiteral("rightleg")) {
                    model.translate(root + QVector3D(0.19f, 0.60f, 0.0f));
                    fitMeshToBox(*resource, model, QVector3D(0.38f, 1.15f, 0.42f));
                } else if (clothing) {
                    if (!resource->mesh.skins.empty()) {
                        model.translate(root);
                    } else {
                        fitMeshToCharacter(*resource, model, root);
                    }
                } else {
                    const QString attachmentName = inferredAttachment(*resource);
                    const QVector3D anchor = avatarAttachmentPosition(attachmentName);
                    model.translate(root + anchor);
                    if (resource->mesh.attachment.valid) {
                        const auto& attachment = resource->mesh.attachment;
                        model.translate(QVector3D(attachment.translation[0], attachment.translation[1], attachment.translation[2]));
                        model.rotate(QQuaternion(attachment.rotation[3], attachment.rotation[0],
                                                  attachment.rotation[1], attachment.rotation[2]).normalized());
                        model.scale(attachment.scale[0], attachment.scale[1], attachment.scale[2]);
                    }
                }
                const QColor meshTint = (body && part != QStringLiteral("fullbody"))
                    ? avatarPartColor(userId, part) : QColor(Qt::white);
                drawMeshResource(*resource, vp, model, meshTint, animationTime, moving);
            }
        }
    }

    void keyPressEvent(QKeyEvent* event) override {
        if (event->key() == Qt::Key_W || event->key() == Qt::Key_A || event->key() == Qt::Key_S ||
            event->key() == Qt::Key_D || event->key() == Qt::Key_Space || event->key() == Qt::Key_Shift) {
            keys_.insert(event->key()); event->accept(); return;
        }
        QOpenGLWidget::keyPressEvent(event);
    }

    void keyReleaseEvent(QKeyEvent* event) override {
        keys_.remove(event->key());
        QOpenGLWidget::keyReleaseEvent(event);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::RightButton) { orbiting_ = true; lastMouse_ = event->position(); setCursor(Qt::BlankCursor); event->accept(); return; }
        QOpenGLWidget::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (orbiting_) {
            const QPointF delta = event->position() - lastMouse_;
            cameraYaw_ += float(delta.x()) * 0.008f;
            cameraElevation_ = std::clamp(cameraElevation_ - float(delta.y()) * 0.006f, 0.08f, 1.35f);
            lastMouse_ = event->position(); update(); event->accept(); return;
        }
        QOpenGLWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::RightButton) { orbiting_ = false; unsetCursor(); event->accept(); return; }
        QOpenGLWidget::mouseReleaseEvent(event);
    }

    void wheelEvent(QWheelEvent* event) override {
        cameraDistance_ = std::clamp(cameraDistance_ * (event->angleDelta().y() > 0 ? 0.88f : 1.14f), 3.0f, 80.0f);
        update(); event->accept();
    }

private:
    const ATDocument* document_ = nullptr;
    altoria::engine::CharacterController controller_;
    float groundHeight_ = 0.0f;
    QSet<int> keys_;
    float spawnX_ = 0.0f;
    float spawnZ_ = 0.0f;
    float serverMaxHealth_ = 100.0f;
    QOpenGLShaderProgram program_;
    QOpenGLVertexArrayObject cubeVao_;
    QOpenGLBuffer cubeBuffer_{QOpenGLBuffer::VertexBuffer};
    std::unordered_map<qint64, RemoteAvatar> remotePlayers_;
    std::unordered_map<qint64, AvatarAppearance> avatarAppearances_;
    std::unordered_map<qint64, std::vector<std::shared_ptr<AvatarMeshResource>>> avatarMeshes_;
    std::unordered_map<std::string, std::shared_ptr<AvatarMeshResource>> documentMeshes_;
    qint64 localAccountUserId_ = 0;
    float gaitPhase_ = 0.0f;
    bool localMoving_ = false;
    QElapsedTimer animationClock_;
    QString shaderError_;
    float cameraYaw_ = 0.65f;
    float cameraElevation_ = 0.38f;
    float cameraDistance_ = 12.0f;
    bool orbiting_ = false;
    QPointF lastMouse_;
};

class GameSessionWindow final : public QMainWindow {
public:
    GameSessionWindow(ATDocument document, qint64 gameId, QString gameName,
                      QString apiBase, QString token, QString loggedInName, QWidget* parent = nullptr)
        : QMainWindow(parent), document_(std::move(document)), gameId_(gameId),
          apiBase_(std::move(apiBase)), token_(std::move(token)), loggedInName_(std::move(loggedInName)) {
        setWindowTitle(QStringLiteral("AltoriaPlay Player — %1").arg(gameName));
        resize(1280, 760);
        viewport_ = new GameViewport(this);
        viewport_->setDocument(&document_);
        setCentralWidget(viewport_);
        auto* connectionBar = addToolBar(QStringLiteral("Game connection"));
        connectionStatus_ = new QLabel(QStringLiteral("Waiting for AltoriaPlay matchmaking…"), this);
        connectionBar->addWidget(connectionStatus_);

        auto* chatDock = new QDockWidget(QStringLiteral("In-game chat"), this);
        auto* chatPanel = new QWidget(chatDock);
        auto* chatLayout = new QVBoxLayout(chatPanel);
        gameChatHistory_ = new QListWidget(chatPanel);
        auto* chatCompose = new QHBoxLayout;
        gameChatInput_ = new QLineEdit(chatPanel);
        gameChatInput_->setMaxLength(512);
        gameChatInput_->setPlaceholderText(QStringLiteral("Message everyone in this server"));
        auto* sendGameChat = new QPushButton(QStringLiteral("Send"), chatPanel);
        chatCompose->addWidget(gameChatInput_, 1);
        chatCompose->addWidget(sendGameChat);
        chatLayout->addWidget(gameChatHistory_, 1);
        chatLayout->addLayout(chatCompose);
        chatDock->setWidget(chatPanel);
        chatDock->setMinimumWidth(285);
        addDockWidget(Qt::RightDockWidgetArea, chatDock);
        chatDock_ = chatDock;
        connect(sendGameChat, &QPushButton::clicked, this, [this] { sendInGameChat(); });
        connect(gameChatInput_, &QLineEdit::returnPressed, this, [this] { sendInGameChat(); });

        auto* coreHud = new QDockWidget(QStringLiteral("CoreGUI"), this);
        coreHud->setObjectName(QStringLiteral("AltoriaCoreGuiDock"));
        coreHud->setFeatures(QDockWidget::NoDockWidgetFeatures);
        coreHud->setTitleBarWidget(new QWidget(coreHud));
        auto* hudPanel = new QWidget(coreHud);
        hudPanel->setObjectName(QStringLiteral("AltoriaCoreGui"));
        auto* hudLayout = new QHBoxLayout(hudPanel);
        hudLayout->setContentsMargins(12, 6, 12, 6);
        hudLayout->setSpacing(10);
        userLabel_ = new QLabel(QStringLiteral("Player: connecting…"), hudPanel);
        userLabel_->setObjectName(QStringLiteral("CoreGuiPlayerLabel"));
        userLabel_->setMinimumWidth(190);
        healthBar_ = new QProgressBar(hudPanel);
        healthBar_->setObjectName(QStringLiteral("CoreGuiHealthBar"));
        healthBar_->setRange(0, 100);
        healthBar_->setValue(100);
        healthBar_->setTextVisible(true);
        healthBar_->setMinimumWidth(170);
        healthBar_->setMaximumWidth(260);
        auto* backpackButton = new QPushButton(QStringLiteral("Backpack  [B]"), hudPanel);
        auto* playersButton = new QPushButton(QStringLiteral("Players  [Tab]"), hudPanel);
        auto* chatButton = new QPushButton(QStringLiteral("Chat"), hudPanel);
        for (auto* button : {backpackButton, playersButton, chatButton}) {
            button->setCursor(Qt::PointingHandCursor);
            button->setMinimumHeight(30);
        }
        hudLayout->addWidget(userLabel_);
        hudLayout->addWidget(healthBar_, 1);
        hudLayout->addWidget(backpackButton);
        hudLayout->addWidget(playersButton);
        hudLayout->addWidget(chatButton);
        coreHud->setWidget(hudPanel);
        coreHud->setMinimumHeight(58);
        addDockWidget(Qt::TopDockWidgetArea, coreHud);
        connect(backpackButton, &QPushButton::clicked, this, [this] { showBackpack(); });
        connect(playersButton, &QPushButton::clicked, this, [this] { togglePlayerList(); });
        connect(chatButton, &QPushButton::clicked, this, [this] {
            if (chatDock_) {
                chatDock_->setVisible(!chatDock_->isVisible());
                if (chatDock_->isVisible()) chatDock_->raise();
            }
            if (viewport_) viewport_->setFocus(Qt::ShortcutFocusReason);
        });
        setStyleSheet(QStringLiteral(
            "QDockWidget#AltoriaCoreGuiDock { background:#151b27; border:0; }"
            "QWidget#AltoriaCoreGui { background:#151b27; color:#e7edf7; }"
            "QLabel#CoreGuiPlayerLabel { color:#e7edf7; font-weight:600; padding:4px 8px; }"
            "QProgressBar#CoreGuiHealthBar { background:#283244; border:1px solid #3b4b64; border-radius:6px; color:#f5f7fb; text-align:center; min-height:20px; }"
            "QProgressBar#CoreGuiHealthBar::chunk { background:#2eaa70; border-radius:5px; }"
            "QPushButton { background:#28364b; color:#e7edf7; border:1px solid #42536d; border-radius:5px; padding:5px 11px; }"
            "QPushButton:hover { background:#354762; }"
            "QDockWidget { color:#e7edf7; }"
            "QListWidget { background:#101722; color:#e7edf7; border:1px solid #263449; }"
            "QLineEdit { background:#101722; color:#e7edf7; border:1px solid #354760; border-radius:4px; padding:6px; }"
        ));

        playerListDock_ = new QDockWidget(QStringLiteral("Players (Tab)"), this);
        playerListDock_->setMinimumWidth(230);
        playerList_ = new QListWidget(playerListDock_); playerListDock_->setWidget(playerList_);
        auto* waitingPlayers = new QListWidgetItem(QStringLiteral("Waiting for players…"), playerList_);
        waitingPlayers->setData(Qt::UserRole, qint64(-1));
        addDockWidget(Qt::RightDockWidgetArea, playerListDock_); playerListDock_->hide();
        auto* playerListShortcut = new QShortcut(QKeySequence(Qt::Key_Tab), this);
        playerListShortcut->setContext(Qt::WindowShortcut);
        connect(playerListShortcut, &QShortcut::activated, this, [this] {
            if (QApplication::activeModalWidget() || (escapeMenu_ && escapeMenu_->isVisible())) return;
            togglePlayerList();
        });
        auto* backpackShortcut = new QShortcut(QKeySequence(Qt::Key_B), this);
        backpackShortcut->setContext(Qt::WindowShortcut);
        connect(backpackShortcut, &QShortcut::activated, this, [this] {
            if (!QApplication::activeModalWidget() && !(escapeMenu_ && escapeMenu_->isVisible())) showBackpack();
        });
        auto* escapeShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), this);
        escapeShortcut->setContext(Qt::WindowShortcut);
        connect(escapeShortcut, &QShortcut::activated, this, [this] {
            if (QApplication::activeModalWidget()) return;
            toggleEscapeMenu();
        });
        userLabel_->setText(QStringLiteral("%1 · connecting…").arg(loggedInName_.isEmpty() ? QStringLiteral("Logged-in user") : loggedInName_));

        statusBar()->showMessage(QStringLiteral("WASD: move · Space: jump · Shift: sprint · Right mouse: orbit · Wheel: zoom"));
        startClientScripts();

        frameTimer_.setInterval(16);
        connect(&frameTimer_, &QTimer::timeout, this, [this] { updateFrame(); });
        frameClock_.start();
        frameTimer_.start();
        connect(&heartbeatTimer_, &QTimer::timeout, this, [this] { heartbeatGamePresence(); });
    }

    void setPresenceSession(QString sessionId) {
        presenceSessionId_ = std::move(sessionId);
        if (!presenceSessionId_.isEmpty()) {
            heartbeatTimer_.setInterval(15000);
            heartbeatTimer_.start();
        }
    }

    void attachPlatformClient(altoria::qt::PlatformClient* platform) {
        platform_ = platform;
        loadLocalAvatar();
    }

    void connectToGameServer(const QString& host, quint16 port, const QString& joinTicket, const QString& transport) {
        if (host.trimmed().isEmpty() || port == 0 || joinTicket.size() != 64 ||
            (transport != QStringLiteral("tcp") && transport != QStringLiteral("enet"))) {
            statusBar()->showMessage(QStringLiteral("AltoriaPlay returned invalid matchmaking details."), 7000);
            return;
        }
        if (networkClient_) {
            networkClient_->shutdown();
            networkClient_.reset();
        }
        networkConnected_ = false;
        serverAuthenticated_ = false;
        localPlayerId_ = 0;
        serverJoinTicket_.clear();
        inputSequence_ = 0;
        inputAccumulator_ = 0.0f;
        if (viewport_) viewport_->resetServerSession();
        if (playerList_) {
            playerList_->clear();
            auto* waiting = new QListWidgetItem(QStringLiteral("Waiting for players…"), playerList_);
            waiting->setData(Qt::UserRole, qint64(-1));
        }
        if (healthBar_) { healthBar_->setRange(0, 100); healthBar_->setValue(100); healthBar_->setFormat(QStringLiteral("Health %v / %m")); }
        if (userLabel_) userLabel_->setText(loggedInName_.isEmpty() ? QStringLiteral("Logged-in user · connecting…") : loggedInName_ + QStringLiteral(" · connecting…"));
        networkClient_ = altoria::create_network_client(transport.toStdString());
        if (!networkClient_) {
            statusBar()->showMessage(QStringLiteral("This Player build does not include the server's %1 transport.").arg(transport), 8000);
            return;
        }
        if (!networkClient_->connect(host.toStdString(), port)) {
            networkClient_.reset();
            statusBar()->showMessage(QStringLiteral("Could not connect to the allocated game server."), 7000);
            return;
        }
        serverJoinTicket_ = joinTicket.toStdString();
        networkConnected_ = true;
        if (connectionStatus_) connectionStatus_->setText(QStringLiteral("Connecting to %1:%2…").arg(host).arg(port));
        statusBar()->showMessage(QStringLiteral("Connecting to your allocated AltoriaPlay server…"));
    }

protected:
    void closeEvent(QCloseEvent* event) override {
        closing_ = true;
        heartbeatTimer_.stop();
        frameTimer_.stop();
        if (clientScripts_) { clientScripts_->stop(); clientScripts_.reset(); }
        if (presenceStartReply_) waitForNetworkReply(presenceStartReply_, 1200);
        endGamePresenceSession(true);
        if (networkClient_) networkClient_->shutdown();
        QMainWindow::closeEvent(event);
    }

private:
    void loadLocalAvatar() {
        if (!platform_ || localAvatarRequestInFlight_) return;
        localAvatarRequestInFlight_ = true;
        QNetworkReply* reply = platform_->getMyAvatar();
        if (!reply) { localAvatarRequestInFlight_ = false; return; }
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            localAvatarRequestInFlight_ = false;
            const QJsonDocument json = parseJson(reply->readAll());
            if (reply->error() == QNetworkReply::NoError && json.isObject()) {
                localAvatarAppearance_ = apiObjectFrom(json);
                const qint64 userId = localAvatarAppearance_.value(QStringLiteral("user_id")).toVariant().toLongLong();
                if (userId > 0) {
                    localAccountUserId_ = userId;
                    if (viewport_) {
                        viewport_->setLocalAccountUserId(userId);
                        viewport_->setAvatarAppearance(userId, localAvatarAppearance_);
                    }
                    loadAvatarItemAssets(userId, localAvatarAppearance_);
                }
            } else {
                statusBar()->showMessage(QStringLiteral("The platform could not load your avatar appearance: %1").arg(reply->errorString()), 6500);
            }
            reply->deleteLater();
        });
    }

    void loadRemoteAvatar(qint64 userId) {
        if (!platform_ || userId <= 0 || userId == localAccountUserId_ ||
            avatarLookupsInFlight_.contains(userId) || avatarUsersLoaded_.contains(userId)) return;
        avatarLookupsInFlight_.insert(userId);
        QNetworkReply* reply = platform_->getUserAvatar(userId);
        if (!reply) { avatarLookupsInFlight_.remove(userId); return; }
        connect(reply, &QNetworkReply::finished, this, [this, reply, userId] {
            avatarLookupsInFlight_.remove(userId);
            avatarUsersLoaded_.insert(userId);
            const QJsonDocument json = parseJson(reply->readAll());
            if (reply->error() == QNetworkReply::NoError && json.isObject()) {
                const QJsonObject appearance = apiObjectFrom(json);
                if (viewport_) viewport_->setAvatarAppearance(userId, appearance);
                loadAvatarItemAssets(userId, appearance);
            }
            reply->deleteLater();
        });
    }

    void loadAvatarItemAssets(qint64 userId, const QJsonObject& appearance) {
        if (!platform_ || userId <= 0) return;
        const QJsonArray items = appearance.value(QStringLiteral("items")).toArray();
        for (const auto& value : items) {
            const QJsonObject item = value.toObject();
            const qint64 itemId = item.value(QStringLiteral("catalog_item_id")).toVariant().toLongLong();
            const QString assetType = item.value(QStringLiteral("asset_type")).toString();
            const QString name = item.value(QStringLiteral("name")).toString();
            if (itemId <= 0) continue;
            const QString key = QStringLiteral("%1:%2").arg(userId).arg(itemId);
            if (avatarAssetsInFlight_.contains(key) || avatarAssetsLoaded_.contains(key)) continue;
            avatarAssetsInFlight_.insert(key);
            QNetworkReply* reply = platform_->downloadUserAvatarItemAsset(userId, itemId);
            if (!reply) { avatarAssetsInFlight_.remove(key); continue; }
            connect(reply, &QNetworkReply::finished, this, [this, reply, userId, itemId, assetType, name, key] {
                avatarAssetsInFlight_.remove(key);
                const QByteArray bytes = reply->readAll();
                if (reply->error() == QNetworkReply::NoError && !bytes.isEmpty() && bytes.size() <= 128 * 1024 * 1024) {
                    altoria::engine::MeshData mesh;
                    QString decodeError;
                    if (decodeAvatarMeshAsset(bytes, mesh, decodeError)) {
                        avatarAssetsLoaded_.insert(key);
                        if (viewport_) viewport_->setAvatarAccessoryMesh(userId, itemId, assetType, name, std::move(mesh));
                    }
                }
                reply->deleteLater();
            });
        }
    }

    void startClientScripts() {
        if (!altoria::LuauRuntime::available()) {
            statusBar()->showMessage(QStringLiteral("Luau client scripting is unavailable in this build."), 6000);
            return;
        }
        clientScripts_ = std::make_unique<altoria::LuauPlaySession>();
        std::string error;
        if (!clientScripts_->begin(document_, altoria::LuauScriptContext::Client, 4, error)) {
            statusBar()->showMessage(QStringLiteral("Could not start client Luau: %1").arg(QString::fromStdString(error)), 8000);
            clientScripts_.reset();
            return;
        }
        // LocalScripts execute in the isolated client VM. Script instances are
        // reserved for the dedicated server and are not run on the player.
        std::vector<std::pair<std::string, std::string>> localScripts;
        for (const auto& instance : document_.instances) {
            if (instance.class_name != "LocalScript") continue;
            const auto source = instance.properties.find("source");
            if (source != instance.properties.end() && !source->second.empty())
                localScripts.emplace_back(instance.name, source->second);
        }
        for (const auto& script : localScripts) {
            const auto result = clientScripts_->start_script(script.first, script.second);
            if (!result.ok && !result.output.empty())
                statusBar()->showMessage(QString::fromStdString(result.output), 8000);
        }
        if (const auto* runService = altoria::find_service(document_, "RunService")) {
            for (const auto& child : document_.instances) {
                if (child.parent_id != runService->id || child.class_name != "BindableEvent") continue;
                if (child.name == "Heartbeat") heartbeatEventId_ = child.id;
                else if (child.name == "RenderStepped") renderSteppedEventId_ = child.id;
            }
        }
    }

    void updateFrame() {
        const qint64 elapsedNs = frameClock_.nsecsElapsed();
        frameClock_.restart();
        const float dt = std::clamp(float(elapsedNs) / 1.0e9f, 0.001f, 0.05f);
        viewport_->step(dt);
        if (clientScripts_ && clientScripts_->running()) {
            const auto scheduled = clientScripts_->step(dt);
            if (!scheduled.ok && !scheduled.output.empty())
                statusBar()->showMessage(QString::fromStdString(scheduled.output), 8000);
            if (!heartbeatEventId_.empty()) {
                const auto heartbeat = clientScripts_->fire_event(heartbeatEventId_, dt);
                if (!heartbeat.ok && !heartbeat.output.empty())
                    statusBar()->showMessage(QString::fromStdString(heartbeat.output), 8000);
            }
            if (!renderSteppedEventId_.empty()) {
                const auto render = clientScripts_->fire_event(renderSteppedEventId_, dt);
                if (!render.ok && !render.output.empty())
                    statusBar()->showMessage(QString::fromStdString(render.output), 8000);
            }
        }
        if (!networkClient_ || !networkConnected_) return;

        std::vector<altoria::NetworkEvent> events;
        networkClient_->poll(events);
        for (const auto& event : events) {
            if (event.type == altoria::NetworkEventType::Disconnected) {
                networkConnected_ = false;
                serverAuthenticated_ = false;
                endGamePresenceSession(false);
                if (connectionStatus_) connectionStatus_->setText(QStringLiteral("Disconnected from game server"));
                if (userLabel_) userLabel_->setText(QStringLiteral("%1 · disconnected").arg(loggedInName_.isEmpty() ? QStringLiteral("Player") : loggedInName_));
                localPlayerId_ = 0;
                if (playerList_) {
                    playerList_->clear();
                    auto* waiting = new QListWidgetItem(QStringLiteral("Disconnected"), playerList_);
                    waiting->setData(Qt::UserRole, qint64(-1));
                }
                if (healthBar_) {
                    healthBar_->setRange(0, 100);
                    healthBar_->setValue(0);
                    healthBar_->setFormat(QStringLiteral("Disconnected"));
                }
                if (viewport_) { viewport_->clearInput(); viewport_->clearRemotePlayers(); }
                statusBar()->showMessage(QStringLiteral("Disconnected from game server."));
            } else if (event.type == altoria::NetworkEventType::Connected) {
                // The server's hello message is the point at which the client
                // submits its dedicated-server access credential.
            } else if (event.type == altoria::NetworkEventType::Message) {
                const auto json = parseJson(QByteArray::fromStdString(event.data));
                if (!json.isObject()) continue;
                const QJsonObject object = json.object();
                const QString type = object.value(QStringLiteral("type")).toString();
                if (type == QStringLiteral("hello") && object.value(QStringLiteral("auth_required")).toBool()) {
                    sendServerAuthentication();
                } else if (type == QStringLiteral("welcome")) {
                    serverAuthenticated_ = true;
                    localPlayerId_ = object.value(QStringLiteral("player_id")).toVariant().toLongLong();
                    const qint64 serverAccountUserId = object.value(QStringLiteral("account_user_id")).toVariant().toLongLong();
                    // A guest/standalone game server may not provide a platform account ID.
                    // Preserve the authenticated platform identity loaded from /users/me/avatar.
                    if (serverAccountUserId > 0) localAccountUserId_ = serverAccountUserId;
                    if (viewport_ && localAccountUserId_ > 0) viewport_->setLocalAccountUserId(localAccountUserId_);
                    if (!localAvatarAppearance_.isEmpty() && localAccountUserId_ > 0 && viewport_)
                        viewport_->setAvatarAppearance(localAccountUserId_, localAvatarAppearance_);
                    if (userLabel_) userLabel_->setText(QStringLiteral("%1 · Player ID %2").arg(loggedInName_.isEmpty() ? QStringLiteral("Logged-in user") : loggedInName_).arg(localPlayerId_));
                    if (connectionStatus_) connectionStatus_->setText(QStringLiteral("Connected · server-authoritative session"));
                    statusBar()->showMessage(QStringLiteral("Connected · server-authoritative session"));
                    beginGamePresenceSession();
                } else if (type == QStringLiteral("state")) {
                    const QJsonArray statePlayers = object.value(QStringLiteral("players")).toArray();
                    for (const auto& entry : statePlayers) {
                        const qint64 accountId = entry.toObject().value(QStringLiteral("account_user_id")).toVariant().toLongLong();
                        if (accountId > 0 && accountId != localAccountUserId_) loadRemoteAvatar(accountId);
                    }
                    viewport_->applyServerSnapshot(statePlayers, localPlayerId_);
                    refreshCorePlayerList(statePlayers);
                    if (healthBar_) {
                        const int maximum = qBound(1, qRound(viewport_->maxHealth()), 100000);
                        healthBar_->setRange(0, maximum);
                        healthBar_->setValue(qBound(0, qRound(viewport_->health()), maximum));
                        healthBar_->setFormat(QStringLiteral("Health %1 / %2").arg(qRound(viewport_->health())).arg(maximum));
                    }
                } else if (type == QStringLiteral("chat")) {
                    const qint64 sender = object.value(QStringLiteral("sender_id")).toVariant().toLongLong();
                    const QString body = object.value(QStringLiteral("body")).toString();
                    gameChatHistory_->addItem(QStringLiteral("Player %1: %2").arg(sender).arg(body));
                    gameChatHistory_->scrollToBottom();
                } else if (type == QStringLiteral("character_respawned")) {
                    const float acknowledgedMax = static_cast<float>(object.value(QStringLiteral("max_health")).toDouble(viewport_ ? viewport_->maxHealth() : 100.0f));
                    const float acknowledgedHealth = static_cast<float>(object.value(QStringLiteral("health")).toDouble(acknowledgedMax));
                    if (viewport_) viewport_->applyRespawn(acknowledgedHealth, acknowledgedMax);
                    if (healthBar_ && viewport_) {
                        const int maximum = qBound(1, qRound(viewport_->maxHealth()), 100000);
                        const int current = qBound(0, qRound(viewport_->health()), maximum);
                        healthBar_->setRange(0, maximum);
                        healthBar_->setValue(current);
                        healthBar_->setFormat(QStringLiteral("Health %1 / %2").arg(current).arg(maximum));
                    }
                    statusBar()->showMessage(QStringLiteral("Character respawned."), 3500);
                } else if (type == QStringLiteral("report_result")) {
                    statusBar()->showMessage(object.value(QStringLiteral("ok")).toBool() ? QStringLiteral("Report received by this game server.") : QStringLiteral("Report was rejected."), 5000);
                } else if (type == QStringLiteral("chat_error")) {
                    statusBar()->showMessage(QStringLiteral("The game server rejected that chat message."), 5000);
                } else if (type == QStringLiteral("authentication_failed") || type == QStringLiteral("rejected")) {
                    serverAuthenticated_ = false;
                    statusBar()->showMessage(QStringLiteral("The game server rejected this session."));
                }
            }
        }

        inputAccumulator_ += dt;
        if (serverAuthenticated_ && inputAccumulator_ >= 0.05f) {
            inputAccumulator_ = 0.0f;
            QJsonObject input;
            input.insert(QStringLiteral("type"), QStringLiteral("input"));
            input.insert(QStringLiteral("seq"), double(++inputSequence_));
            input.insert(QStringLiteral("move_x"), viewport_->moveX());
            input.insert(QStringLiteral("move_z"), viewport_->moveZ());
            input.insert(QStringLiteral("camera_yaw"), viewport_->cameraYaw());
            input.insert(QStringLiteral("jump"), viewport_->jumping());
            input.insert(QStringLiteral("sprint"), viewport_->sprinting());
            networkClient_->send_on_channel(QJsonDocument(input).toJson(QJsonDocument::Compact).toStdString(),
                                            altoria::NetworkChannel::Input, false);
        }
    }

    void refreshCorePlayerList(const QJsonArray& players) {
        if (!playerList_) return;
        QHash<qint64, QListWidgetItem*> existing;
        for (int i = 0; i < playerList_->count(); ++i) {
            QListWidgetItem* item = playerList_->item(i);
            const qint64 key = item->data(Qt::UserRole).toLongLong();
            if (key > 0 || key == -1) existing.insert(key, item);
        }
        QSet<qint64> seen;
        for (const auto& value : players) {
            const QJsonObject player = value.toObject();
            const qint64 id = player.value(QStringLiteral("id")).toVariant().toLongLong();
            if (id <= 0) continue;
            seen.insert(id);
            const QString localName = loggedInName_.trimmed().isEmpty()
                ? QStringLiteral("Player %1").arg(id) : loggedInName_.trimmed();
            QString label = id == localPlayerId_ ? QStringLiteral("You · %1").arg(localName)
                                                  : QStringLiteral("Player %1").arg(id);
            QListWidgetItem* item = existing.value(id, nullptr);
            if (!item) {
                item = new QListWidgetItem(playerList_);
                item->setData(Qt::UserRole, id);
            }
            if (item->text() != label) item->setText(label);
            item->setToolTip(QStringLiteral("Server player ID: %1").arg(id));
        }
        for (int i = playerList_->count() - 1; i >= 0; --i) {
            QListWidgetItem* item = playerList_->item(i);
            const qint64 itemId = item->data(Qt::UserRole).toLongLong();
            if (itemId != -1 && !seen.contains(itemId)) delete playerList_->takeItem(i);
        }
        if (seen.isEmpty()) {
            if (!existing.contains(-1)) {
                auto* waiting = new QListWidgetItem(QStringLiteral("Waiting for players…"), playerList_);
                waiting->setData(Qt::UserRole, qint64(-1));
            } else {
                existing.value(-1)->setText(QStringLiteral("Waiting for players…"));
            }
        } else if (existing.contains(-1)) {
            const int row = playerList_->row(existing.value(-1));
            if (row >= 0) delete playerList_->takeItem(row);
        }
    }

    void togglePlayerList() {
        if (!playerListDock_) return;
        playerListDock_->setVisible(!playerListDock_->isVisible());
        if (playerListDock_->isVisible()) playerListDock_->raise();
        if (viewport_) viewport_->setFocus(Qt::ShortcutFocusReason);
    }

    void showBackpack() {
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("Backpack"));
        dialog.setMinimumSize(360, 420);
        auto* layout = new QVBoxLayout(&dialog);
        auto* hint = new QLabel(QStringLiteral("Tools and equipment available to this character"), &dialog);
        hint->setWordWrap(true);
        auto* list = new QListWidget(&dialog);
        const QStringList tools = coreBackpackEntries(document_);
        if (tools.isEmpty()) {
            auto* empty = new QListWidgetItem(QStringLiteral("Your backpack is empty"), list);
            empty->setFlags(Qt::NoItemFlags);
        } else {
            for (int i = 0; i < tools.size(); ++i) {
                auto* item = new QListWidgetItem(QStringLiteral("%1   %2").arg(i + 1, 2, 10, QLatin1Char('0')).arg(tools[i]), list);
                item->setData(Qt::UserRole, i + 1);
            }
        }
        auto* close = new QPushButton(QStringLiteral("Close"), &dialog);
        connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
        layout->addWidget(hint);
        layout->addWidget(list, 1);
        layout->addWidget(close);
        dialog.exec();
        if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
    }

    void requestCharacterAction(const QString& action) {
        if (!networkClient_ || !networkConnected_ || !serverAuthenticated_) {
            statusBar()->showMessage(QStringLiteral("You must be connected to the game server to do that."), 4500);
            if (viewport_) viewport_->setFocus();
            return;
        }
        QJsonObject command;
        command.insert(QStringLiteral("type"), action);
        networkClient_->send_on_channel(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString(),
                                        altoria::NetworkChannel::Control, true);
        if (viewport_) viewport_->setFocus();
    }

    void toggleEscapeMenu() {
        if (escapeMenu_ && escapeMenu_->isVisible()) {
            escapeMenu_->hide();
            if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
            return;
        }
        if (viewport_) viewport_->clearInput();
        if (!escapeMenu_) {
            escapeMenu_ = new QDialog(this);
            escapeMenu_->setWindowTitle(QStringLiteral("Game Menu"));
            escapeMenu_->setModal(false);
            auto* layout = new QVBoxLayout(escapeMenu_);
            auto* resume = new QPushButton(QStringLiteral("Resume game"), escapeMenu_);
            auto* players = new QPushButton(QStringLiteral("Player list"), escapeMenu_);
            auto* settings = new QPushButton(QStringLiteral("In-game settings"), escapeMenu_);
            auto* controls = new QPushButton(QStringLiteral("CoreControls · Help"), escapeMenu_);
            auto* report = new QPushButton(QStringLiteral("Report player"), escapeMenu_);
            auto* reset = new QPushButton(QStringLiteral("Reset character"), escapeMenu_);
            auto* respawn = new QPushButton(QStringLiteral("Respawn"), escapeMenu_);
            auto* exit = new QPushButton(QStringLiteral("Exit game"), escapeMenu_);
            for (auto* b : {resume, players, settings, controls, report, reset, respawn, exit}) layout->addWidget(b);
            connect(resume, &QPushButton::clicked, this, [this] {
                if (escapeMenu_) escapeMenu_->hide();
                if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
            });
            connect(players, &QPushButton::clicked, this, [this] {
                if (escapeMenu_) escapeMenu_->hide();
                if (playerListDock_) { playerListDock_->show(); playerListDock_->raise(); }
                if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
            });
            connect(settings, &QPushButton::clicked, this, [this] { showGameSettings(); });
            connect(controls, &QPushButton::clicked, this, [this] {
                QMessageBox::information(this, QStringLiteral("CoreControls"),
                    QStringLiteral("WASD: move\nSpace: jump\nShift: sprint\nRight mouse: orbit camera\nMouse wheel: zoom\nTab: player list\nEsc: game menu"));
                if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
            });
            connect(report, &QPushButton::clicked, this, [this] { reportPlayer(); });
            connect(reset, &QPushButton::clicked, this, [this] {
                if (escapeMenu_) escapeMenu_->hide();
                requestCharacterAction(QStringLiteral("reset_character"));
            });
            connect(respawn, &QPushButton::clicked, this, [this] {
                if (escapeMenu_) escapeMenu_->hide();
                requestCharacterAction(QStringLiteral("respawn"));
            });
            connect(exit, &QPushButton::clicked, this, [this] { close(); });
            auto* menuEscape = new QShortcut(QKeySequence(Qt::Key_Escape), escapeMenu_);
            menuEscape->setContext(Qt::WidgetWithChildrenShortcut);
            connect(menuEscape, &QShortcut::activated, this, [this] {
                if (escapeMenu_) escapeMenu_->hide();
                if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
            });
            auto* menuPlayers = new QShortcut(QKeySequence(Qt::Key_Tab), escapeMenu_);
            menuPlayers->setContext(Qt::WidgetWithChildrenShortcut);
            connect(menuPlayers, &QShortcut::activated, this, [this] {
                if (escapeMenu_) escapeMenu_->hide();
                if (playerListDock_) { playerListDock_->show(); playerListDock_->raise(); }
                if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
            });
        }
        escapeMenu_->show();
        escapeMenu_->raise();
    }

    void showGameSettings() {
        QDialog dialog(this);
        dialog.setWindowTitle(QStringLiteral("In-game settings"));
        auto* layout = new QVBoxLayout(&dialog);
        QCheckBox* showChat = new QCheckBox(QStringLiteral("Show in-game chat panel"), &dialog);
        showChat->setChecked(chatDock_ && chatDock_->isVisible());
        QCheckBox* showPlayers = new QCheckBox(QStringLiteral("Show player list"), &dialog);
        showPlayers->setChecked(playerListDock_ && playerListDock_->isVisible());
        layout->addWidget(showChat);
        layout->addWidget(showPlayers);
        auto* apply = new QPushButton(QStringLiteral("Apply"), &dialog);
        layout->addWidget(apply);
        connect(apply, &QPushButton::clicked, &dialog, &QDialog::accept);
        if (dialog.exec() == QDialog::Accepted) {
            if (playerListDock_) playerListDock_->setVisible(showPlayers->isChecked());
            if (chatDock_) chatDock_->setVisible(showChat->isChecked());
        }
        if (escapeMenu_) escapeMenu_->raise();
    }

    void reportPlayer() {
        if (!networkClient_ || !networkConnected_ || !serverAuthenticated_ || !playerList_) {
            QMessageBox::information(this, QStringLiteral("Report player"), QStringLiteral("Connect to a game server before reporting a player."));
            return;
        }
        QStringList candidates;
        QList<qint64> candidateIds;
        for (int i = 0; i < playerList_->count(); ++i) {
            const QListWidgetItem* item = playerList_->item(i);
            const qint64 id = item->data(Qt::UserRole).toLongLong();
            if (id > 0 && id != localPlayerId_) {
                candidates.push_back(item->text());
                candidateIds.push_back(id);
            }
        }
        if (candidates.isEmpty()) {
            QMessageBox::information(this, QStringLiteral("Report player"), QStringLiteral("There are no other players in this server."));
            return;
        }
        bool ok = false;
        const QString target = QInputDialog::getItem(this, QStringLiteral("Report player"), QStringLiteral("Player"), candidates, 0, false, &ok);
        if (!ok) return;
        const int selected = candidates.indexOf(target);
        if (selected < 0 || selected >= candidateIds.size()) return;
        QString reason = QInputDialog::getText(this, QStringLiteral("Report player"),
            QStringLiteral("Reason (max 512 UTF-8 bytes):"), QLineEdit::Normal, {}, &ok).trimmed();
        if (!ok || reason.isEmpty()) return;
        while (reason.toUtf8().size() > 512 && !reason.isEmpty()) {
            int removeCount = 1;
            if (reason.size() >= 2 && reason.at(reason.size() - 1).isLowSurrogate() &&
                reason.at(reason.size() - 2).isHighSurrogate()) removeCount = 2;
            reason.chop(removeCount);
        }
        QJsonObject command;
        command.insert(QStringLiteral("type"), QStringLiteral("report_player"));
        command.insert(QStringLiteral("target_player_id"), static_cast<double>(candidateIds[selected]));
        command.insert(QStringLiteral("reason"), reason);
        networkClient_->send_on_channel(QJsonDocument(command).toJson(QJsonDocument::Compact).toStdString(),
                                        altoria::NetworkChannel::Control, true);
        if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
    }

    void sendInGameChat() {
        if (!networkClient_ || !networkConnected_ || !serverAuthenticated_) {
            statusBar()->showMessage(QStringLiteral("Connect to an authenticated game server before chatting."), 5000);
            return;
        }
        const QString body = gameChatInput_->text().trimmed();
        if (body.isEmpty()) return;
        QJsonObject chat;
        chat.insert(QStringLiteral("type"), QStringLiteral("chat"));
        chat.insert(QStringLiteral("body"), body);
        networkClient_->send_on_channel(QJsonDocument(chat).toJson(QJsonDocument::Compact).toStdString(),
                                        altoria::NetworkChannel::Chat, true);
        gameChatInput_->clear();
    }

    void sendServerAuthentication() {
        if (!networkClient_ || serverJoinTicket_.empty()) return;
        QJsonObject auth;
        auth.insert(QStringLiteral("type"), QStringLiteral("authenticate"));
        auth.insert(QStringLiteral("ticket"), QString::fromStdString(serverJoinTicket_));
        networkClient_->send_on_channel(QJsonDocument(auth).toJson(QJsonDocument::Compact).toStdString(),
                                        altoria::NetworkChannel::Control, true);
        // Do not retain or resend a bearer ticket after submitting it once.
        serverJoinTicket_.clear();
    }

    void heartbeatGamePresence() {
        if (!platform_ || presenceSessionId_.isEmpty()) return;
        const QString sessionId = presenceSessionId_;
        QNetworkReply* reply = platform_->heartbeatActivitySession(sessionId);
        if (!reply) return;
        connect(reply, &QNetworkReply::finished, this, [this, reply, sessionId] {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            reply->deleteLater();
            if (status >= 200 && status < 300) return;
            if (status == 404 && presenceSessionId_ == sessionId && serverAuthenticated_ && !closing_) {
                presenceSessionId_.clear();
                heartbeatTimer_.stop();
                beginGamePresenceSession();
            } else if (status == 401 && presenceSessionId_ == sessionId) {
                presenceSessionId_.clear();
                heartbeatTimer_.stop();
                statusBar()->showMessage(QStringLiteral("Game presence authentication expired."), 6000);
            }
        });
    }

    void endGamePresenceSession(bool waitForServer) {
        heartbeatTimer_.stop();
        const QString sessionId = presenceSessionId_;
        presenceSessionId_.clear();
        if (!platform_ || sessionId.isEmpty()) return;
        QNetworkReply* reply = platform_->endActivitySession(sessionId);
        if (!reply) return;
        if (waitForServer) waitForNetworkReply(reply, 1200);
        reply->deleteLater();
    }

    void beginGamePresenceSession() {
        if (!platform_ || !serverAuthenticated_ || closing_ ||
            !presenceSessionId_.isEmpty() || presenceStarting_) return;
        presenceStarting_ = true;
        QNetworkReply* reply = platform_->startGamePresenceSession(gameId_);
        if (!reply) {
            presenceStarting_ = false;
            QTimer::singleShot(15000, this, [this] { beginGamePresenceSession(); });
            return;
        }
        presenceStartReply_ = reply;
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const auto json = parseJson(reply->readAll());
            presenceStarting_ = false;
            if (presenceStartReply_ == reply) presenceStartReply_ = nullptr;
            const QString sessionId = apiObjectFrom(json).value(QStringLiteral("session_id")).toString();
            if (reply->error() == QNetworkReply::NoError && json.isObject() && !sessionId.isEmpty()) {
                if (closing_ || !serverAuthenticated_) {
                    QNetworkReply* endReply = platform_ ? platform_->endActivitySession(sessionId) : nullptr;
                    if (endReply) { waitForNetworkReply(endReply, 1200); endReply->deleteLater(); }
                } else {
                    setPresenceSession(sessionId);
                }
            } else if (!closing_ && serverAuthenticated_) {
                statusBar()->showMessage(QStringLiteral("Connected, but platform presence could not be started; retrying."), 6000);
                QTimer::singleShot(15000, this, [this] { beginGamePresenceSession(); });
            }
            reply->deleteLater();
        });
    }

    ATDocument document_;
    std::unique_ptr<altoria::LuauPlaySession> clientScripts_;
    std::string heartbeatEventId_;
    std::string renderSteppedEventId_;
    qint64 gameId_ = 0;
    QString apiBase_;
    QString token_;
    QString loggedInName_;
    QLabel* userLabel_ = nullptr;
    QProgressBar* healthBar_ = nullptr;
    QDockWidget* playerListDock_ = nullptr;
    QDockWidget* chatDock_ = nullptr;
    QListWidget* playerList_ = nullptr;
    QDialog* escapeMenu_ = nullptr;
    QString presenceSessionId_;
    QNetworkReply* presenceStartReply_ = nullptr;
    std::string serverJoinTicket_;
    bool presenceStarting_ = false;
    bool closing_ = false;
    bool networkConnected_ = false;
    bool serverAuthenticated_ = false;
    qint64 localPlayerId_ = 0;
    qint64 localAccountUserId_ = 0;
    bool localAvatarRequestInFlight_ = false;
    QJsonObject localAvatarAppearance_;
    QSet<qint64> avatarLookupsInFlight_;
    QSet<qint64> avatarUsersLoaded_;
    QSet<QString> avatarAssetsInFlight_;
    QSet<QString> avatarAssetsLoaded_;
    uint32_t inputSequence_ = 0;
    float inputAccumulator_ = 0.0f;
    GameViewport* viewport_ = nullptr;
    QLabel* connectionStatus_ = nullptr;
    QListWidget* gameChatHistory_ = nullptr;
    QLineEdit* gameChatInput_ = nullptr;
    altoria::qt::PlatformClient* platform_ = nullptr;
    std::unique_ptr<altoria::NetworkClient> networkClient_;
    QTimer frameTimer_;
    QTimer heartbeatTimer_;
    QElapsedTimer frameClock_;
};

class PlayerWindow final : public QMainWindow {
public:
    PlayerWindow(QString apiBase, QString token, QWidget* parent = nullptr)
        : QMainWindow(parent), apiBase_(std::move(apiBase)), token_(std::move(token)) {
        platform_ = std::make_unique<altoria::qt::PlatformClient>(apiBase_, token_);
        setWindowTitle(QStringLiteral("AltoriaPlay Player"));
        resize(980, 680);
        auto* tabs = new QTabWidget(this);
        setCentralWidget(tabs);

        auto* gamesPage = new QWidget(tabs);
        auto* gamesLayout = new QVBoxLayout(gamesPage);
        gamesList_ = new QListWidget(gamesPage);
        gameDescription_ = new QLabel(QStringLiteral("Select a game to see its description."), gamesPage);
        gameDescription_->setWordWrap(true);
        auto* gameButtons = new QHBoxLayout;
        auto* refreshGames = new QPushButton(QStringLiteral("Refresh games"), gamesPage);
        auto* downloadGame = new QPushButton(QStringLiteral("Download"), gamesPage);
        auto* playGame = new QPushButton(QStringLiteral("Play"), gamesPage);
        gameButtons->addWidget(refreshGames);
        gameButtons->addStretch(1);
        gameButtons->addWidget(downloadGame);
        gameButtons->addWidget(playGame);
        gamesLayout->addWidget(gamesList_, 1);
        gamesLayout->addWidget(gameDescription_);
        gamesLayout->addLayout(gameButtons);
        tabs->addTab(gamesPage, QStringLiteral("Games"));

        auto* friendsPage = new QWidget(tabs);
        auto* friendsLayout = new QVBoxLayout(friendsPage);
        friendsList_ = new QListWidget(friendsPage);
        requestsList_ = new QListWidget(friendsPage);
        auto* friendButtons = new QHBoxLayout;
        auto* refreshFriends = new QPushButton(QStringLiteral("Refresh friends"), friendsPage);
        auto* refreshRequests = new QPushButton(QStringLiteral("Incoming requests"), friendsPage);
        auto* addFriend = new QPushButton(QStringLiteral("Add friend by ID"), friendsPage);
        auto* messageFriend = new QPushButton(QStringLiteral("Message selected"), friendsPage);
        auto* acceptRequest = new QPushButton(QStringLiteral("Accept selected"), friendsPage);
        auto* declineRequest = new QPushButton(QStringLiteral("Decline selected"), friendsPage);
        friendButtons->addWidget(refreshFriends);
        friendButtons->addWidget(refreshRequests);
        friendButtons->addWidget(addFriend);
        friendButtons->addWidget(messageFriend);
        friendButtons->addWidget(acceptRequest);
        friendButtons->addWidget(declineRequest);
        friendsLayout->addWidget(new QLabel(QStringLiteral("Friends"), friendsPage));
        friendsLayout->addWidget(friendsList_, 1);
        friendsLayout->addWidget(new QLabel(QStringLiteral("Incoming requests"), friendsPage));
        friendsLayout->addWidget(requestsList_, 1);
        friendsLayout->addLayout(friendButtons);
        tabs->addTab(friendsPage, QStringLiteral("Friends"));

        auto* chatPage = new QWidget(tabs);
        auto* chatLayout = new QHBoxLayout(chatPage);
        auto* chatListLayout = new QVBoxLayout;
        chatList_ = new QListWidget(chatPage);
        auto* refreshChats = new QPushButton(QStringLiteral("Refresh chats"), chatPage);
        auto* createGroupChat = new QPushButton(QStringLiteral("Create group"), chatPage);
        auto* inviteToChat = new QPushButton(QStringLiteral("Invite friend"), chatPage);
        chatListLayout->addWidget(chatList_, 1);
        chatListLayout->addWidget(refreshChats);
        chatListLayout->addWidget(createGroupChat);
        chatListLayout->addWidget(inviteToChat);
        auto* messageLayout = new QVBoxLayout;
        messagesList_ = new QListWidget(chatPage);
        auto* composeRow = new QHBoxLayout;
        messageInput_ = new QLineEdit(chatPage);
        messageInput_->setPlaceholderText(QStringLiteral("Write a message…"));
        auto* sendMessage = new QPushButton(QStringLiteral("Send"), chatPage);
        composeRow->addWidget(messageInput_, 1);
        composeRow->addWidget(sendMessage);
        messageLayout->addWidget(messagesList_, 1);
        messageLayout->addLayout(composeRow);
        chatLayout->addLayout(chatListLayout, 1);
        chatLayout->addLayout(messageLayout, 2);

        tabs->addTab(chatPage, QStringLiteral("Chat"));

        auto* groupsPage = new QWidget(tabs);
        auto* groupsLayout = new QVBoxLayout(groupsPage);
        groupsList_ = new QListWidget(groupsPage);
        auto* groupActions = new QHBoxLayout;
        auto* refreshGroups = new QPushButton(QStringLiteral("Refresh"), groupsPage);
        auto* createGroup = new QPushButton(QStringLiteral("Create group"), groupsPage);
        auto* groupDetails = new QPushButton(QStringLiteral("Open / manage"), groupsPage);
        auto* joinGroup = new QPushButton(QStringLiteral("Join selected"), groupsPage);
        auto* leaveGroup = new QPushButton(QStringLiteral("Leave selected"), groupsPage);
        auto* groupInvites = new QPushButton(QStringLiteral("My invitations"), groupsPage);
        for (auto* b : {refreshGroups, createGroup, groupDetails, joinGroup, leaveGroup, groupInvites}) groupActions->addWidget(b);
        groupsLayout->addWidget(new QLabel(QStringLiteral("Community groups (separate from group chats)"), groupsPage));
        groupsLayout->addWidget(groupsList_, 1);
        groupsLayout->addLayout(groupActions);
        tabs->addTab(groupsPage, QStringLiteral("Groups"));

        auto* forumsPage = new QWidget(tabs);
        auto* forumsLayout = new QHBoxLayout(forumsPage);
        auto* forumSide = new QVBoxLayout;
        forumsList_ = new QListWidget(forumsPage);
        auto* refreshForums = new QPushButton(QStringLiteral("Refresh forums"), forumsPage);
        auto* createForum = new QPushButton(QStringLiteral("Create forum (admin)"), forumsPage);
        forumSide->addWidget(forumsList_, 1);
        forumSide->addWidget(refreshForums);
        forumSide->addWidget(createForum);
        auto* forumContent = new QVBoxLayout;
        forumPostsList_ = new QListWidget(forumsPage);
        auto* createForumPost = new QPushButton(QStringLiteral("New post"), forumsPage);
        auto* replyForumPost = new QPushButton(QStringLiteral("Reply to selected post"), forumsPage);
        auto* forumSettings = new QPushButton(QStringLiteral("Forum settings (admin)"), forumsPage);
        forumContent->addWidget(forumPostsList_, 1);
        forumContent->addWidget(createForumPost);
        forumContent->addWidget(replyForumPost);
        forumContent->addWidget(forumSettings);
        forumsLayout->addLayout(forumSide, 1);
        forumsLayout->addLayout(forumContent, 2);
        tabs->addTab(forumsPage, QStringLiteral("Forums"));

        // Economy, catalog, personal inventory, and avatar customization.
        auto* catalogPage = new QWidget(tabs);
        auto* catalogLayout = new QHBoxLayout(catalogPage);
        auto* catalogSide = new QVBoxLayout;
        catalogList_ = new QListWidget(catalogPage);
        auto* refreshCatalog = new QPushButton(QStringLiteral("Refresh catalog"), catalogPage);
        catalogSide->addWidget(catalogList_, 1);
        catalogSide->addWidget(refreshCatalog);
        auto* catalogActions = new QVBoxLayout;
        catalogDetails_ = new QLabel(QStringLiteral("Select an item to see its details."), catalogPage);
        catalogDetails_->setWordWrap(true);
        walletLabel_ = new QLabel(QStringLiteral("Bricks: …"), catalogPage);
        auto* buyItem = new QPushButton(QStringLiteral("Purchase selected item"), catalogPage);
        auto* refreshWallet = new QPushButton(QStringLiteral("Refresh wallet"), catalogPage);
        catalogActions->addWidget(walletLabel_);
        catalogActions->addWidget(catalogDetails_, 1);
        catalogActions->addWidget(buyItem);
        catalogActions->addWidget(refreshWallet);
        catalogLayout->addLayout(catalogSide, 1);
        catalogLayout->addLayout(catalogActions, 2);
        tabs->addTab(catalogPage, QStringLiteral("Catalog"));

        auto* inventoryPage = new QWidget(tabs);
        auto* inventoryLayout = new QVBoxLayout(inventoryPage);
        inventoryList_ = new QListWidget(inventoryPage);
        auto* inventoryActions = new QHBoxLayout;
        auto* refreshInventory = new QPushButton(QStringLiteral("Refresh inventory"), inventoryPage);
        auto* wearItem = new QPushButton(QStringLiteral("Wear selected"), inventoryPage);
        auto* removeWorn = new QPushButton(QStringLiteral("Remove from avatar"), inventoryPage);
        inventoryActions->addWidget(refreshInventory);
        inventoryActions->addWidget(wearItem);
        inventoryActions->addWidget(removeWorn);
        inventoryLayout->addWidget(inventoryList_, 1);
        inventoryLayout->addLayout(inventoryActions);
        tabs->addTab(inventoryPage, QStringLiteral("Inventory"));

        auto* avatarPage = new QWidget(tabs);
        auto* avatarLayout = new QVBoxLayout(avatarPage);
        avatarSummary_ = new QLabel(QStringLiteral("Avatar appearance"), avatarPage);
        avatarSummary_->setWordWrap(true);
        auto* avatarCategoryRow = new QHBoxLayout;
        avatarCategoryFilter_ = new QComboBox(avatarPage);
        avatarCategoryFilter_->addItem(QStringLiteral("All avatar categories"), QString());
        auto* refreshAvatarCategories = new QPushButton(QStringLiteral("Load categories"), avatarPage);
        avatarCategoryRow->addWidget(new QLabel(QStringLiteral("Category:"), avatarPage));
        avatarCategoryRow->addWidget(avatarCategoryFilter_, 1);
        avatarCategoryRow->addWidget(refreshAvatarCategories);
        avatarWearList_ = new QListWidget(avatarPage);
        avatarWearList_->setSelectionMode(QAbstractItemView::NoSelection);
        auto* avatarActions = new QHBoxLayout;
        auto* refreshAvatar = new QPushButton(QStringLiteral("Refresh avatar"), avatarPage);
        auto* editColors = new QPushButton(QStringLiteral("Edit body colors"), avatarPage);
        auto* applyAvatar = new QPushButton(QStringLiteral("Apply selected owned items"), avatarPage);
        avatarActions->addWidget(refreshAvatar);
        avatarActions->addWidget(editColors);
        avatarActions->addWidget(applyAvatar);
        avatarLayout->addWidget(avatarSummary_);
        avatarLayout->addLayout(avatarCategoryRow);
        avatarLayout->addWidget(avatarWearList_, 1);
        avatarLayout->addLayout(avatarActions);
        tabs->addTab(avatarPage, QStringLiteral("Avatar"));

        auto* accountPage = new QWidget(tabs);
        auto* accountLayout = new QVBoxLayout(accountPage);
        auto* accountInfo = new QLabel(QStringLiteral("Authenticated account settings, privacy, notifications and credentials."), accountPage);
        accountInfo->setWordWrap(true);
        auto* editUserSettings = new QPushButton(QStringLiteral("Privacy, visibility and preferences"), accountPage);
        auto* editAccount = new QPushButton(QStringLiteral("Change username / email"), accountPage);
        auto* editProfile = new QPushButton(QStringLiteral("Edit profile and profile images"), accountPage);
        auto* changePassword = new QPushButton(QStringLiteral("Change password"), accountPage);
        auto* switchAccount = new QPushButton(QStringLiteral("Sign in / Create another account…"), accountPage);
        accountLayout->addWidget(accountInfo);
        accountLayout->addWidget(editUserSettings);
        accountLayout->addWidget(editAccount);
        accountLayout->addWidget(editProfile);
        accountLayout->addWidget(changePassword);
        accountLayout->addWidget(switchAccount);
        accountLayout->addStretch(1);
        tabs->addTab(accountPage, QStringLiteral("Account settings"));
        connect(editUserSettings, &QPushButton::clicked, this, [this] { editAuthenticatedUserSettings(); });
        connect(editAccount, &QPushButton::clicked, this, [this] { editAuthenticatedAccount(); });
        connect(editProfile, &QPushButton::clicked, this, [this] { editAuthenticatedProfile(); });
        connect(changePassword, &QPushButton::clicked, this, [this] { changeAuthenticatedPassword(); });
        connect(switchAccount, &QPushButton::clicked, this, [this] {
            if (QMessageBox::question(this, QStringLiteral("Switch AltoriaPlay account"),
                    QStringLiteral("You will sign in or create another account, replace the saved Player session, and close Player. The new account will be active the next time Player starts. Continue?"),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;

            const auto account = altoria::gui::showAuthDialog(this, apiBase_, QStringLiteral("Player"));
            if (!account.authenticated || account.token.empty()) {
                if (!account.error.isEmpty())
                    QMessageBox::warning(this, QStringLiteral("AltoriaPlay authentication"), account.error);
                return;
            }

            std::string saveError;
            if (!altoria::save_player_token(account.token, saveError)) {
                QMessageBox::critical(this, QStringLiteral("Secure storage"), QString::fromStdString(saveError));
                return;
            }

            const auto oldSession = altoria::studio_logout(apiBase_.toStdString(), token_.toStdString());
            if (!oldSession.ok && oldSession.http_status != 401) {
                QMessageBox::warning(this, QStringLiteral("Previous session"),
                    QStringLiteral("The new account was saved, but the previous session could not be revoked (HTTP %1). It may remain valid until its server-side expiry.").arg(oldSession.http_status));
            }
            QMessageBox::information(this, QStringLiteral("AltoriaPlay account"),
                account.accountCreated
                    ? QStringLiteral("Your new account was created and saved. Player will close now; restart it to use the new account.")
                    : QStringLiteral("The new account session was saved. Player will close now; restart it to use the new account."));
            close();
        });

        connect(refreshCatalog, &QPushButton::clicked, this, [this] { loadCatalog(); });
        connect(catalogList_, &QListWidget::currentRowChanged, this, [this](int) { updateCatalogDetails(); });
        connect(buyItem, &QPushButton::clicked, this, [this] { purchaseSelectedCatalogItem(); });
        connect(refreshWallet, &QPushButton::clicked, this, [this] { loadWallet(); });
        connect(refreshInventory, &QPushButton::clicked, this, [this] { loadInventory(); });
        connect(wearItem, &QPushButton::clicked, this, [this] { wearSelectedInventoryItem(); });
        connect(removeWorn, &QPushButton::clicked, this, [this] { removeSelectedAvatarItem(); });
        connect(refreshAvatar, &QPushButton::clicked, this, [this] { loadAvatar(); });
        connect(editColors, &QPushButton::clicked, this, [this] { editAvatarColors(); });
        connect(refreshAvatarCategories, &QPushButton::clicked, this, [this] { loadAvatarCategories(); });
        connect(avatarCategoryFilter_, &QComboBox::currentIndexChanged, this, [this](int) { loadInventory(); });
        connect(applyAvatar, &QPushButton::clicked, this, [this] { applyAvatarItems(); });
        connect(avatarWearList_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
            const qint64 id = item->data(Qt::UserRole).toLongLong();
            if (item->checkState() == Qt::Checked) selectedAvatarWearIds_.insert(id);
            else selectedAvatarWearIds_.remove(id);
        });

        connect(refreshGames, &QPushButton::clicked, this, [this] { loadGames(); });
        connect(downloadGame, &QPushButton::clicked, this, [this] { downloadSelectedGame(); });
        connect(playGame, &QPushButton::clicked, this, [this] { playSelectedGame(); });
        connect(gamesList_, &QListWidget::currentRowChanged, this, [this](int) { updateSelectedGameDescription(); });
        connect(refreshFriends, &QPushButton::clicked, this, [this] { loadFriends(); });
        connect(refreshRequests, &QPushButton::clicked, this, [this] { loadFriendRequests(); });
        connect(addFriend, &QPushButton::clicked, this, [this] { sendFriendRequest(); });
        connect(messageFriend, &QPushButton::clicked, this, [this] { openSelectedFriendChat(); });
        connect(acceptRequest, &QPushButton::clicked, this, [this] { acceptSelectedRequest(); });
        connect(declineRequest, &QPushButton::clicked, this, [this] { declineSelectedRequest(); });
        connect(refreshChats, &QPushButton::clicked, this, [this] { loadChats(); });
        connect(createGroupChat, &QPushButton::clicked, this, [this] { createGroupChatDialog(); });
        connect(inviteToChat, &QPushButton::clicked, this, [this] { inviteFriendToSelectedChat(); });
        connect(chatList_, &QListWidget::currentRowChanged, this, [this](int) { loadSelectedChatMessages(); });
        connect(sendMessage, &QPushButton::clicked, this, [this] { sendCurrentMessage(); });

        connect(messageInput_, &QLineEdit::returnPressed, this, [this] { sendCurrentMessage(); });
        connect(refreshGroups, &QPushButton::clicked, this, [this] { loadGroups(); });
        connect(createGroup, &QPushButton::clicked, this, [this] { createSocialGroup(); });
        connect(groupDetails, &QPushButton::clicked, this, [this] { manageSelectedGroup(); });
        connect(joinGroup, &QPushButton::clicked, this, [this] { joinSelectedGroup(); });
        connect(leaveGroup, &QPushButton::clicked, this, [this] { leaveSelectedGroup(); });
        connect(groupInvites, &QPushButton::clicked, this, [this] { loadGroupInvites(); });
        connect(refreshForums, &QPushButton::clicked, this, [this] { loadForums(); });
        connect(createForum, &QPushButton::clicked, this, [this] { createForumDialog(); });
        connect(forumsList_, &QListWidget::currentRowChanged, this, [this](int) { loadSelectedForumPosts(); });
        connect(createForumPost, &QPushButton::clicked, this, [this] { createForumPostDialog(); });
        connect(replyForumPost, &QPushButton::clicked, this, [this] { replyForumPostDialog(); });
        connect(forumSettings, &QPushButton::clicked, this, [this] { updateSelectedForumSettings(); });

        playerPresenceHeartbeatTimer_.setInterval(15000);
        connect(&playerPresenceHeartbeatTimer_, &QTimer::timeout, this, [this] { heartbeatPlayerPresence(); });
        statusBar()->showMessage(QStringLiteral("Signed in to AltoriaPlay."));
        startPlayerPresenceTracking();
        loadGames(); loadFriends(); loadChats(); loadGroups(); loadForums();
        loadCatalog(); loadWallet(); loadAvatar(); loadAvatarCategories();
        QNetworkReply* me = platform_->getCurrentUser();
        if (me) connect(me, &QNetworkReply::finished, this, [this, me] {
            const auto json = parseJson(me->readAll());
            if (me->error() == QNetworkReply::NoError && json.isObject()) {
                const QJsonObject currentUser = apiObjectFrom(json);
                const qint64 currentUserId = currentUser.value(QStringLiteral("id")).toVariant().toLongLong();
                const QString username = profileDisplayName(currentUser, currentUserId);
                if (currentUserId > 0) { userNameCache_.insert(currentUserId, username); currentUserId_ = currentUserId; loadInventory(); }
                statusBar()->showMessage(QStringLiteral("Signed in as %1").arg(username));
            }
            me->deleteLater();
        });
    }

protected:
    void closeEvent(QCloseEvent* event) override {
        // Closing the Player must also close every detached game window so that
        // its network connection, client VM and platform presence are torn down.
        // GameSessionWindow intentionally has no Q_OBJECT macro. Iterate the
        // QObject children and use RTTI instead of QObject::findChildren<T>(),
        // whose template requires Q_OBJECT on T in Qt 6.
        const auto childObjects = children();
        for (QObject* child : childObjects) {
            if (auto* session = dynamic_cast<GameSessionWindow*>(child)) {
                session->close();
            }
        }
        stopPlayerPresenceTracking(true);
        QMainWindow::closeEvent(event);
    }

private:
    void startPlayerPresenceTracking() {
        playerPresenceTrackingEnabled_ = true;
        if (!platform_ || !platform_->isAuthenticated() ||
            !playerPresenceSessionId_.isEmpty() || playerPresenceStartPending_) return;

        playerPresenceStartPending_ = true;
        QNetworkReply* reply = platform_->startPlayerPresenceSession();
        if (!reply) {
            playerPresenceStartPending_ = false;
            playerPresenceHeartbeatTimer_.start(15000);
            return;
        }
        playerPresenceStartReply_ = reply;
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const QByteArray body = reply->readAll();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QString error = reply->error() == QNetworkReply::NoError
                ? QString{} : reply->errorString();
            reply->deleteLater();
            playerPresenceStartPending_ = false;
            if (playerPresenceStartReply_ == reply) playerPresenceStartReply_ = nullptr;

            const QJsonObject data = apiObjectFrom(parseJson(body));
            const QString sessionId = data.value(QStringLiteral("session_id")).toString();
            if (status >= 200 && status < 300 && !sessionId.isEmpty()) {
                if (!playerPresenceTrackingEnabled_) {
                    QNetworkReply* endReply = platform_ ? platform_->endActivitySession(sessionId) : nullptr;
                    if (endReply) { waitForNetworkReply(endReply, 1200); endReply->deleteLater(); }
                    return;
                }
                playerPresenceSessionId_ = sessionId;
                const int heartbeatSeconds = std::clamp(
                    data.value(QStringLiteral("heartbeat_interval_seconds")).toInt(15), 5, 30);
                playerPresenceHeartbeatTimer_.setInterval(heartbeatSeconds * 1000);
                playerPresenceHeartbeatTimer_.start();
                statusBar()->showMessage(QStringLiteral("Signed in · Online"), 4000);
                return;
            }

            if (status == 401) {
                playerPresenceTrackingEnabled_ = false;
                playerPresenceHeartbeatTimer_.stop();
                statusBar()->showMessage(QStringLiteral("Player presence authentication expired. Sign in again."), 7000);
                return;
            }
            playerPresenceHeartbeatTimer_.start(15000);
            statusBar()->showMessage(QStringLiteral("Presence could not start (%1); retrying.")
                .arg(error.isEmpty() ? QString::number(status) : error), 6000);
        });
    }

    void heartbeatPlayerPresence() {
        if (!playerPresenceTrackingEnabled_ || !platform_ || playerPresenceHeartbeatPending_) return;
        if (playerPresenceSessionId_.isEmpty()) {
            startPlayerPresenceTracking();
            return;
        }
        playerPresenceHeartbeatPending_ = true;
        const QString sessionId = playerPresenceSessionId_;
        QNetworkReply* reply = platform_->heartbeatActivitySession(sessionId);
        if (!reply) {
            playerPresenceHeartbeatPending_ = false;
            return;
        }
        connect(reply, &QNetworkReply::finished, this, [this, reply, sessionId] {
            const QByteArray body = reply->readAll();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QString error = reply->error() == QNetworkReply::NoError
                ? QString{} : reply->errorString();
            reply->deleteLater();
            playerPresenceHeartbeatPending_ = false;
            if (status >= 200 && status < 300) return;
            if (status == 404 && playerPresenceTrackingEnabled_ && playerPresenceSessionId_ == sessionId) {
                playerPresenceSessionId_.clear();
                startPlayerPresenceTracking();
                return;
            }
            if (status == 401) {
                playerPresenceTrackingEnabled_ = false;
                playerPresenceSessionId_.clear();
                playerPresenceHeartbeatTimer_.stop();
                statusBar()->showMessage(QStringLiteral("Player presence was rejected. Sign in again."), 7000);
                return;
            }
            statusBar()->showMessage(QStringLiteral("Presence heartbeat failed (%1); retrying.")
                .arg(error.isEmpty() ? QString::number(status) : error), 5000);
        });
    }

    void stopPlayerPresenceTracking(bool waitForServer) {
        playerPresenceTrackingEnabled_ = false;
        playerPresenceHeartbeatTimer_.stop();
        if (waitForServer && playerPresenceStartPending_ && playerPresenceStartReply_)
            waitForNetworkReply(playerPresenceStartReply_, 1500);
        const QString sessionId = playerPresenceSessionId_;
        playerPresenceSessionId_.clear();
        if (!waitForServer || sessionId.isEmpty() || !platform_ || !platform_->isAuthenticated()) return;

        QNetworkReply* reply = platform_->endActivitySession(sessionId);
        if (!reply) return;
        waitForNetworkReply(reply, 1500);
        reply->deleteLater();
    }

    QJsonArray selectedGameArray() const { return games_; }
    QJsonObject selectedGame() const {
        const int index = gamesList_->currentRow();
        return index >= 0 && index < games_.size() ? games_[index].toObject() : QJsonObject{};
    }
    QString gamePath(qint64 gameId) const { return QDir(gameCacheDirectory()).filePath(QStringLiteral("%1.atpf").arg(gameId)); }

    void loadGames() {
        QNetworkReply* reply = platform_->listGames();
        if (!reply) return;
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const QByteArray data = reply->readAll();
            const auto json = parseJson(data);
            if (reply->error() != QNetworkReply::NoError || (!json.isArray() && !json.isObject())) {
                statusBar()->showMessage(QStringLiteral("Could not load games: %1").arg(reply->errorString()));
                reply->deleteLater(); return;
            }
            games_ = jsonArrayFrom(json);
            gamesList_->clear();
            for (const auto& value : games_) {
                const QJsonObject game = value.toObject();
                const QString label = QStringLiteral("%1  ·  #%2").arg(game.value(QStringLiteral("name")).toString())
                    .arg(game.value(QStringLiteral("id")).toVariant().toLongLong());
                gamesList_->addItem(label);
            }
            statusBar()->showMessage(QStringLiteral("Loaded %1 published games.").arg(games_.size()));
            updateSelectedGameDescription();
            reply->deleteLater();
        });
    }

    void updateSelectedGameDescription() {
        const auto game = selectedGame();
        gameDescription_->setText(game.isEmpty() ? QStringLiteral("Select a game to see its description.")
            : game.value(QStringLiteral("description")).toString());
    }

    void downloadSelectedGame() {
        const auto game = selectedGame();
        const qint64 gameId = game.value(QStringLiteral("id")).toVariant().toLongLong();
        if (gameId <= 0) { QMessageBox::information(this, QStringLiteral("Download"), QStringLiteral("Select a published game first.")); return; }
        QNetworkReply* reply = platform_->downloadGame(gameId);
        if (!reply) return;
        connect(reply, &QNetworkReply::finished, this, [this, reply, gameId] {
            const QByteArray bytes = reply->readAll();
            if (reply->error() != QNetworkReply::NoError || bytes.isEmpty()) {
                QMessageBox::warning(this, QStringLiteral("Download failed"), reply->errorString());
                reply->deleteLater(); return;
            }
            const QString path = gamePath(gameId);
            QString fileError;
            if (!writeAtomically(path, bytes, fileError)) {
                QMessageBox::warning(this, QStringLiteral("Download failed"), fileError);
            } else {
                ATDocument parsed;
                std::string parseError;
                if (!altoria::read_atpf(path.toStdString(), parsed, parseError)) {
                    QFile::remove(path);
                    QMessageBox::warning(this, QStringLiteral("Invalid place"), QString::fromStdString(parseError));
                } else {
                    statusBar()->showMessage(QStringLiteral("Downloaded and validated %1.atpf").arg(gameId), 5000);
                }
            }
            reply->deleteLater();
        });
    }

    void playSelectedGame() {
        if (joiningGame_) return;
        const auto game = selectedGame();
        const qint64 gameId = game.value(QStringLiteral("id")).toVariant().toLongLong();
        if (gameId <= 0) {
            QMessageBox::information(this, QStringLiteral("Player"), QStringLiteral("Select a published game first."));
            return;
        }

        joiningGame_ = true;
        statusBar()->showMessage(QStringLiteral("Finding a server for the latest published build…"));
        QNetworkReply* join = platform_->requestGameJoinTicket(gameId);
        if (!join) { joiningGame_ = false; return; }
        const QString gameName = game.value(QStringLiteral("name")).toString();
        connect(join, &QNetworkReply::finished, this, [this, join, gameId, gameName] {
            const QByteArray responseBytes = join->readAll();
            const auto joinError = join->error();
            const QString joinErrorText = join->errorString();
            join->deleteLater();
            const auto response = parseJson(responseBytes);
            if (joinError != QNetworkReply::NoError || !response.isObject()) {
                const QString apiMessage = response.object().value(QStringLiteral("error")).toString();
                QMessageBox::warning(this, QStringLiteral("Matchmaking unavailable"),
                    apiMessage.isEmpty() ? joinErrorText : apiMessage);
                joiningGame_ = false;
                return;
            }

            const QJsonObject payload = apiObjectFrom(response);
            const QJsonObject server = payload.value(QStringLiteral("server")).toObject();
            const QString host = server.value(QStringLiteral("host")).toString();
            const int portValue = server.value(QStringLiteral("port")).toInt();
            const QString transport = server.value(QStringLiteral("transport")).toString();
            const QString ticket = payload.value(QStringLiteral("ticket")).toString();
            const qint64 versionId = payload.value(QStringLiteral("game_version_id")).toVariant().toLongLong();
            const qint64 versionNumber = payload.value(QStringLiteral("game_version")).toVariant().toLongLong();
            const QString expectedSha256 = payload.value(QStringLiteral("sha256")).toString().toLower();
            if (host.isEmpty() || portValue <= 0 || portValue > 65535 || ticket.size() != 64 ||
                versionId < 0 || versionNumber < 0 || expectedSha256.size() != 64 ||
                (transport != QStringLiteral("tcp") && transport != QStringLiteral("enet"))) {
                QMessageBox::warning(this, QStringLiteral("Matchmaking error"),
                    QStringLiteral("AltoriaPlay returned incomplete or invalid server/build information."));
                joiningGame_ = false;
                return;
            }

            statusBar()->showMessage(QStringLiteral("Downloading published build %1…").arg(versionNumber));
            // Versioned games use the immutable snapshot selected by matchmaking;
            // this prevents a republish between ticket allocation and download from
            // causing the Player and dedicated server to run different builds.
            QNetworkReply* download = versionId > 0
                ? platform_->downloadGameVersion(gameId, versionId)
                : platform_->downloadGame(gameId); // legacy published games without version history
            if (!download) {
                QMessageBox::warning(this, QStringLiteral("Game download failed"),
                    QStringLiteral("Could not start the published build download."));
                joiningGame_ = false;
                return;
            }
            connect(download, &QNetworkReply::finished, this,
                [this, download, gameId, gameName, host, portValue, transport, ticket, expectedSha256] {
                    const QByteArray bytes = download->readAll();
                    const auto downloadError = download->error();
                    const QString downloadErrorText = download->errorString();
                    download->deleteLater();
                    if (downloadError != QNetworkReply::NoError || bytes.isEmpty()) {
                        QMessageBox::warning(this, QStringLiteral("Game download failed"), downloadErrorText);
                        joiningGame_ = false;
                        return;
                    }
                    const QString actualSha256 = QString::fromLatin1(
                        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
                    if (actualSha256.compare(expectedSha256, Qt::CaseInsensitive) != 0) {
                        QMessageBox::warning(this, QStringLiteral("Build integrity error"),
                            QStringLiteral("The downloaded ATPF does not match the build selected by matchmaking. Please retry."));
                        joiningGame_ = false;
                        return;
                    }

                    const QString path = gamePath(gameId);
                    QString fileError;
                    if (!writeAtomically(path, bytes, fileError)) {
                        QMessageBox::warning(this, QStringLiteral("Game download failed"), fileError);
                        joiningGame_ = false;
                        return;
                    }
                    ATDocument document;
                    std::string parseError;
                    if (!altoria::read_atpf(path.toStdString(), document, parseError)) {
                        QFile::remove(path);
                        QMessageBox::warning(this, QStringLiteral("Invalid place"), QString::fromStdString(parseError));
                        joiningGame_ = false;
                        return;
                    }

                    const QString loggedInName = userNameCache_.value(currentUserId_);
                    auto* session = new GameSessionWindow(std::move(document), gameId, gameName,
                        apiBase_, token_, loggedInName, this);
                    session->setWindowFlag(Qt::Window, true);
                    session->attachPlatformClient(platform_.get());
                    session->setAttribute(Qt::WA_DeleteOnClose);
                    session->show();
                    session->connectToGameServer(host, static_cast<quint16>(portValue), ticket, transport);
                    joiningGame_ = false;
                    statusBar()->showMessage(QStringLiteral("Joining %1 via AltoriaPlay matchmaking…").arg(gameName), 6000);
                });
        });
    }


    qint64 selectedCatalogItemId() const {
        const auto* item = catalogList_ ? catalogList_->currentItem() : nullptr;
        return item ? item->data(Qt::UserRole).toLongLong() : 0;
    }
    qint64 selectedInventoryCatalogId() const {
        const auto* item = inventoryList_ ? inventoryList_->currentItem() : nullptr;
        return item ? item->data(Qt::UserRole).toLongLong() : 0;
    }
    void loadCatalog() {
        auto* reply = platform_->listCatalog(); if (!reply) return;
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const auto doc = parseJson(reply->readAll()); catalogItems_ = jsonArrayFrom(doc);
            catalogList_->clear();
            if (reply->error() != QNetworkReply::NoError) showApiFailure("Catalog", reply);
            else for (const auto& v : catalogItems_) { const auto o=v.toObject(); auto* it=new QListWidgetItem(QString("%1  ·  %2 Bricks  ·  #%3").arg(o.value("name").toString()).arg(o.value("price_bricks").toVariant().toLongLong()).arg(o.value("id").toVariant().toLongLong()),catalogList_); it->setData(Qt::UserRole,o.value("id")); }
            reply->deleteLater(); updateCatalogDetails();
        });
    }
    void updateCatalogDetails() {
        const auto id=selectedCatalogItemId(); if(id<=0||!catalogDetails_)return;
        for(const auto& v:catalogItems_){const auto o=v.toObject();if(o.value("id").toVariant().toLongLong()==id){catalogDetails_->setText(QString("%1\n\n%2\n\nType: %3\nPrice: %4 Bricks\nCreator: %5\nItem ID: %6").arg(o.value("name").toString(),o.value("description").toString(),o.value("asset_type").toString()).arg(o.value("price_bricks").toVariant().toLongLong()).arg(o.value("creator_id").toVariant().toLongLong()).arg(id));return;}}
    }
    void purchaseSelectedCatalogItem() {
        const auto id=selectedCatalogItemId();if(id<=0)return;
        if(QMessageBox::question(this,"Purchase item","Purchase this item with Bricks?")!=QMessageBox::Yes)return;
        auto*r=platform_->apiRequest("POST",QString("/altoriaplay-service/catalog/%1/purchase").arg(id));if(!r)return;
        connect(r,&QNetworkReply::finished,this,[this,r]{if(r->error()!=QNetworkReply::NoError)showApiFailure("Purchase",r);else{QMessageBox::information(this,"Catalog","Purchase completed.");loadWallet();loadInventory();}r->deleteLater();});
    }
    void loadWallet(){auto*r=platform_->apiRequest("GET","/altoriaplay-service/economy/wallet");if(!r)return;connect(r,&QNetworkReply::finished,this,[this,r]{auto d=parseJson(r->readAll());auto o=apiObjectFrom(d);if(r->error()!=QNetworkReply::NoError)showApiFailure("Wallet",r);else{qint64 balance=o.value("balance").toVariant().toLongLong();if(balance==0)balance=o.value("bricks").toVariant().toLongLong();walletLabel_->setText(QString("Bricks: %1").arg(balance));}r->deleteLater();});}
    void loadAvatarCategories() {
        if (!platform_ || !avatarCategoryFilter_) return;
        statusBar()->showMessage(QStringLiteral("Loading avatar categories…"));
        auto* reply = platform_->apiRequest("GET", "/altoriaplay-service/avatar/categories");
        if (!reply) {
            statusBar()->showMessage(QStringLiteral("Could not start avatar category request."), 6000);
            return;
        }
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const QByteArray responseBytes = reply->readAll();
            const auto document = parseJson(responseBytes);
            if (reply->error() != QNetworkReply::NoError) {
                showApiFailure("Avatar categories", reply);
                statusBar()->showMessage(QStringLiteral("Avatar categories could not be loaded."), 6000);
                reply->deleteLater();
                return;
            }
            if (document.isNull() || document.isEmpty()) {
                QMessageBox::warning(this, QStringLiteral("Avatar categories"),
                                     QStringLiteral("The avatar categories API returned invalid or empty JSON."));
                reply->deleteLater();
                return;
            }

            // The Go API wraps responses as {"ok":true,"data":{"categories":[...]}}.
            // jsonArrayFrom() unwraps "data", but callers must still name the array field.
            const QJsonArray categories = jsonArrayFrom(document, QStringLiteral("categories"));
            if (categories.isEmpty()) {
                const QJsonObject payload = apiObjectFrom(document);
                const QString detail = payload.value(QStringLiteral("message")).toString(
                    payload.value(QStringLiteral("error")).toString());
                const QString message = detail.isEmpty()
                    ? QStringLiteral("The API response did not contain a non-empty 'data.categories' array. Check that the avatar feature is enabled and categories are configured in config.json.")
                    : detail;
                QMessageBox::warning(this, QStringLiteral("Avatar categories"), message);
                statusBar()->showMessage(QStringLiteral("No avatar categories were returned by the API."), 8000);
                reply->deleteLater();
                return;
            }

            avatarCategories_ = categories;
            const QString previousSelection = avatarCategoryFilter_->currentData().toString();
            avatarCategoryFilter_->clear();
            avatarCategoryFilter_->addItem(QStringLiteral("All categories"), QString());
            for (const QJsonValue& value : avatarCategories_) {
                if (!value.isObject()) continue;
                const QJsonObject category = value.toObject();
                const QString categoryName = category.value(QStringLiteral("displayName")).toString(
                    category.value(QStringLiteral("name")).toString());
                const QString categoryType = category.value(QStringLiteral("categoryType")).toString(
                    category.value(QStringLiteral("name")).toString());
                if (!categoryName.isEmpty())
                    avatarCategoryFilter_->addItem(categoryName, categoryType);

                const QJsonArray subcategories = category.value(QStringLiteral("items")).toArray();
                for (const QJsonValue& subValue : subcategories) {
                    if (!subValue.isObject()) continue;
                    const QJsonObject subcategory = subValue.toObject();
                    const QString subName = subcategory.value(QStringLiteral("displayName")).toString(
                        subcategory.value(QStringLiteral("name")).toString());
                    const QString subType = subcategory.value(QStringLiteral("categoryType")).toString();
                    if (!subName.isEmpty() && !subType.isEmpty())
                        avatarCategoryFilter_->addItem(QStringLiteral("  • ") + subName, subType);
                }
            }
            const int previousIndex = avatarCategoryFilter_->findData(previousSelection);
            if (previousIndex >= 0) avatarCategoryFilter_->setCurrentIndex(previousIndex);
            statusBar()->showMessage(QStringLiteral("Loaded %1 avatar categories.").arg(categories.size()), 5000);
            loadInventory();
            reply->deleteLater();
        });
    }
    void loadInventory(){if(currentUserId_<=0)return;QString path=QString("/altoriaplay-service/users/%1/inventory").arg(currentUserId_);const QString cat=avatarCategoryFilter_?avatarCategoryFilter_->currentData().toString():QString();auto*r=platform_->apiRequest("GET",path);if(!r)return;connect(r,&QNetworkReply::finished,this,[this,r,cat]{auto d=parseJson(r->readAll());inventoryItems_=jsonArrayFrom(d);inventoryList_->clear();avatarWearList_->clear();if(r->error()!=QNetworkReply::NoError)showApiFailure("Inventory",r);else {if(!avatarSelectionInitialized_){for(const auto&owned:inventoryItems_){auto item=owned.toObject();if(item.value("equipped").toBool())selectedAvatarWearIds_.insert(item.value("catalog_item_id").toVariant().toLongLong());}avatarSelectionInitialized_=true;}for(const auto&v:inventoryItems_){auto o=v.toObject();auto id=o.value("catalog_item_id").toVariant().toLongLong();const QString itemCategory=o.value("category_type").toString();const QString categoryName=o.value("category").toString();if(cat.isEmpty()||cat.compare(itemCategory,Qt::CaseInsensitive)==0||cat.compare(categoryName,Qt::CaseInsensitive)==0||cat.compare(o.value("category_display_name").toString(),Qt::CaseInsensitive)==0){auto*it=new QListWidgetItem(QString("%1  ·  %2  ·  #%3%4").arg(o.value("name").toString(),o.value("category_display_name").toString(),QString::number(id),o.value("equipped").toBool()?"  [Equipped]":""));it->setData(Qt::UserRole,id);inventoryList_->addItem(it);}
            const QString type=o.value("asset_type").toString().toLower();const bool wearable=type.contains("hat")||type.contains("accessory")||type=="accessories"||type=="decal"||type.contains("shirt")||type.contains("pants")||type.contains("head")||type.contains("bodyparts")||type.contains("hair")||type.contains("shoe")||type.contains("gear")||type.contains("animation")||type=="faces"||type=="tshirt";if(wearable&&(cat.isEmpty()||cat.compare(itemCategory,Qt::CaseInsensitive)==0||cat.compare(categoryName,Qt::CaseInsensitive)==0||cat.compare(o.value("category_display_name").toString(),Qt::CaseInsensitive)==0)){auto*w=new QListWidgetItem(QString("%1 (#%2)").arg(o.value("name").toString()).arg(id),avatarWearList_);w->setData(Qt::UserRole,id);w->setFlags(w->flags()|Qt::ItemIsUserCheckable);w->setCheckState(selectedAvatarWearIds_.contains(id)?Qt::Checked:Qt::Unchecked);}
        }}r->deleteLater();});}
    void wearSelectedInventoryItem(){auto id=selectedInventoryCatalogId();if(id<=0)return;auto*r=platform_->apiRequest("POST",QString("/altoriaplay-service/users/me/avatar/items/%1/wear").arg(id));if(r)connect(r,&QNetworkReply::finished,this,[this,r]{if(r->error()!=QNetworkReply::NoError)showApiFailure("Wear item",r);else{statusBar()->showMessage("Avatar item equipped.",4000);selectedAvatarWearIds_.clear();avatarSelectionInitialized_=false;loadInventory();loadAvatar();}r->deleteLater();});}
    void removeSelectedAvatarItem(){auto id=selectedInventoryCatalogId();if(id<=0)return;auto*r=platform_->apiRequest("DELETE",QString("/altoriaplay-service/users/me/avatar/items/%1").arg(id));if(r)connect(r,&QNetworkReply::finished,this,[this,r]{if(r->error()!=QNetworkReply::NoError)showApiFailure("Remove avatar item",r);else{statusBar()->showMessage("Avatar item removed.",4000);selectedAvatarWearIds_.clear();avatarSelectionInitialized_=false;loadInventory();loadAvatar();}r->deleteLater();});}
    void applyAvatarItems(){QJsonArray ids;for(qint64 id:selectedAvatarWearIds_)if(id>0)ids.append(static_cast<double>(id));auto*r=platform_->apiRequest("PATCH","/altoriaplay-service/users/me/avatar",{{"catalog_item_ids",ids}});if(r)connect(r,&QNetworkReply::finished,this,[this,r]{if(r->error()!=QNetworkReply::NoError)showApiFailure("Apply avatar",r);else{statusBar()->showMessage("Avatar outfit saved.",4000);selectedAvatarWearIds_.clear();avatarSelectionInitialized_=false;loadAvatar();loadInventory();}r->deleteLater();});}
    void loadAvatar(){auto*r=platform_->getMyAvatar();if(!r)return;connect(r,&QNetworkReply::finished,this,[this,r]{auto d=parseJson(r->readAll());auto o=apiObjectFrom(d);if(r->error()!=QNetworkReply::NoError)showApiFailure("Avatar",r);else{avatarData_=o;const auto colors=o.value("body_colors").toObject();QStringList parts;for(auto it=colors.begin();it!=colors.end();++it)parts<<QString("%1: %2").arg(it.key(),it.value().toString());avatarSummary_->setText(QString("Body colors\n%1\n\nWorn items: %2").arg(parts.join("\n")).arg(o.value("items").toArray().size()));}r->deleteLater();});}
    void editAvatarColors(){
        const auto colors=avatarData_.value("body_colors").toObject();QJsonObject patch;
        const QStringList bodyParts{"head","torso","left_arm","right_arm","left_leg","right_leg"};
        for(const QString&part:bodyParts){bool ok=false;const QString prompt=part+QStringLiteral(" color (#RRGGBB):");const QString current=colors.value(part).toString("#B8B8B8");const QString value=QInputDialog::getText(this,"Avatar body colors",prompt,QLineEdit::Normal,current,&ok);if(!ok)return;if(!value.trimmed().isEmpty())patch.insert(part,value.trimmed());}
        auto*r=platform_->apiRequest("PUT","/altoriaplay-service/users/me/avatar/body-colors",{{"colors",patch}});
        if(r)connect(r,&QNetworkReply::finished,this,[this,r]{if(r->error()!=QNetworkReply::NoError)showApiFailure("Avatar colors",r);else{statusBar()->showMessage("Avatar colors updated.",4000);loadAvatar();}r->deleteLater();});
    }
    void editAuthenticatedUserSettings(){
        auto*r=platform_->apiRequest("GET","/altoriaplay-service/users/me/settings");if(!r)return;
        connect(r,&QNetworkReply::finished,this,[this,r]{auto root=apiObjectFrom(parseJson(r->readAll()));if(r->error()!=QNetworkReply::NoError){showApiFailure("User settings",r);r->deleteLater();return;}auto s=root.value("settings").toObject();bool ok=false;
            const QStringList keys{"friend_request_privacy","message_privacy","presence_visibility","activity_visibility","profile_search_visibility","games_visibility","friends_visibility","chat_visibility","inventory_visibility","groups_visibility","forums_visibility"};
            for(const auto&k:keys){QStringList opts=(k=="profile_search_visibility"||k=="games_visibility"||k=="friends_visibility"||k=="chat_visibility"||k=="inventory_visibility"||k=="groups_visibility"||k=="forums_visibility")?QStringList{"public","friends","nobody"}:QStringList{"everyone","friends","nobody"};auto cur=s.value(k).toString(opts.first());auto val=QInputDialog::getItem(this,"Privacy settings",k,opts,qMax(0,opts.indexOf(cur)),false,&ok);if(!ok){r->deleteLater();return;}s.insert(k,val);}
            auto theme=QInputDialog::getItem(this,"Preferences","theme",{"system","light","dark"},0,false,&ok);if(!ok){r->deleteLater();return;}s.insert("theme",theme);
            auto lang=QInputDialog::getText(this,"Preferences","language (e.g. es-ES):",QLineEdit::Normal,s.value("language").toString("en"),&ok);if(!ok){r->deleteLater();return;}s.insert("language",lang);
            for(const auto&k:QStringList{"show_online_status","allow_group_invites","email_notifications","push_notifications"})s.insert(k,QMessageBox::question(this,"Preferences",k,QMessageBox::Yes|QMessageBox::No)==QMessageBox::Yes);
            auto*save=platform_->apiRequest("PATCH","/altoriaplay-service/users/me/settings",s);if(save)connect(save,&QNetworkReply::finished,this,[this,save]{if(save->error()!=QNetworkReply::NoError)showApiFailure("Save settings",save);else statusBar()->showMessage("User settings saved.",4000);save->deleteLater();});r->deleteLater();
        });
    }
    void editAuthenticatedProfile(){
        auto*r=platform_->apiRequest("GET","/altoriaplay-service/users/me/profile");if(!r)return;
        connect(r,&QNetworkReply::finished,this,[this,r]{auto p=apiObjectFrom(parseJson(r->readAll()));if(r->error()!=QNetworkReply::NoError){showApiFailure("Profile",r);r->deleteLater();return;}bool ok=false;
            QJsonObject body;
            const QStringList keys{"display_name","bio","avatar_url","profile_banner_url","website"};
            const QStringList labels{"Display name","Bio","Avatar image URL","Profile banner URL","Website URL"};
            for(int i=0;i<keys.size();++i){QString current=p.value(keys[i]).toString();QString value;if(keys[i]=="bio")value=QInputDialog::getMultiLineText(this,"Edit profile",labels[i],current,&ok);else value=QInputDialog::getText(this,"Edit profile",labels[i],QLineEdit::Normal,current,&ok);if(!ok){r->deleteLater();return;}body.insert(keys[i],value);}
            auto*save=platform_->apiRequest("PATCH","/altoriaplay-service/users/me/profile",body);if(save)connect(save,&QNetworkReply::finished,this,[this,save]{if(save->error()!=QNetworkReply::NoError)showApiFailure("Save profile",save);else statusBar()->showMessage("Profile updated.",4000);save->deleteLater();});r->deleteLater();
        });
    }
    void editAuthenticatedAccount(){bool ok=false;auto pw=QInputDialog::getText(this,"Account","Current password:",QLineEdit::Password,{},&ok);if(!ok||pw.isEmpty())return;auto un=QInputDialog::getText(this,"Account","New username (blank to keep):",QLineEdit::Normal,{},&ok);if(!ok)return;auto em=QInputDialog::getText(this,"Account","New email (blank to keep):",QLineEdit::Normal,{},&ok);if(!ok||(un.trimmed().isEmpty()&&em.trimmed().isEmpty()))return;QJsonObject body{{"current_password",pw}};if(!un.trimmed().isEmpty())body.insert("username",un.trimmed());if(!em.trimmed().isEmpty())body.insert("email",em.trimmed());auto*r=platform_->apiRequest("PATCH","/altoriaplay-service/users/me/account",body);if(r)connect(r,&QNetworkReply::finished,this,[this,r]{if(r->error()!=QNetworkReply::NoError)showApiFailure("Account",r);else statusBar()->showMessage("Account updated.",4000);r->deleteLater();});}
    void changeAuthenticatedPassword(){bool ok=false;auto old=QInputDialog::getText(this,"Password","Current password:",QLineEdit::Password,{},&ok);if(!ok||old.isEmpty())return;auto next=QInputDialog::getText(this,"Password","New password (8-72 characters):",QLineEdit::Password,{},&ok);if(!ok||next.isEmpty())return;auto*r=platform_->apiRequest("PUT","/altoriaplay-service/users/me/password",{{"current_password",old},{"new_password",next}});if(r)connect(r,&QNetworkReply::finished,this,[this,r]{if(r->error()!=QNetworkReply::NoError)showApiFailure("Password",r);else QMessageBox::information(this,"Password changed","Sessions were revoked; sign in again.");r->deleteLater();});}
    qint64 selectedGroupId() const {
        auto* item = groupsList_ ? groupsList_->currentItem() : nullptr;
        return item ? item->data(Qt::UserRole).toLongLong() : 0;
    }
    qint64 selectedForumId() const {
        auto* item = forumsList_ ? forumsList_->currentItem() : nullptr;
        return item ? item->data(Qt::UserRole).toLongLong() : 0;
    }
    void showApiFailure(const QString& title, QNetworkReply* reply) {
        QMessageBox::warning(this, title, apiErrorMessage(reply));
    }
    void loadGroups() {
        auto* reply = platform_->apiRequest("GET", "/altoriaplay-service/groups");
        if (!reply) return;
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const auto doc = parseJson(reply->readAll());
            groupsList_->clear(); groups_ = {};
            if (reply->error() == QNetworkReply::NoError) {
                groups_ = jsonArrayFrom(doc);
                for (const auto& v : groups_) {
                    const auto o = v.toObject(); const auto id = o.value("id").toVariant().toLongLong();
                    auto* item = new QListWidgetItem(QString("%1  (ID %2)\n%3")
                        .arg(o.value("name").toString()).arg(id).arg(o.value("description").toString()), groupsList_);
                    item->setData(Qt::UserRole, id);
                }
            } else showApiFailure("Groups", reply);
            reply->deleteLater();
        });
    }
    void createSocialGroup() {
        bool ok = false;
        const QString name = QInputDialog::getText(this, "Create group", "Group name:", QLineEdit::Normal, {}, &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        const QString desc = QInputDialog::getMultiLineText(this, "Create group", "Description:").trimmed();
        const QString icon = QFileDialog::getOpenFileName(this, "Choose group icon (optional)", {},
            "Images (*.png *.jpg *.jpeg *.gif *.webp);;All files (*.*)");
        const QString cover = QFileDialog::getOpenFileName(this, "Choose group cover (optional)", {},
            "Images (*.png *.jpg *.jpeg *.gif *.webp);;All files (*.*)");
        const auto fields = QJsonObject{{"name", name}, {"description", desc}};
        auto* reply = platform_->uploadGroupImages("POST", "/altoriaplay-service/groups", fields, icon, cover);
        if (!reply) return;
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            if (reply->error() != QNetworkReply::NoError) showApiFailure("Create group", reply);
            else { statusBar()->showMessage("Group created.", 4000); loadGroups(); }
            reply->deleteLater();
        });
    }
    void joinSelectedGroup() {
        const auto id = selectedGroupId(); if (id <= 0) return;
        auto* reply = platform_->apiRequest("POST", QString("/altoriaplay-service/groups/%1/join").arg(id));
        if (!reply) return;
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            if (reply->error() != QNetworkReply::NoError) showApiFailure("Join group", reply);
            else QMessageBox::information(this, "Groups", "You joined the group.");
            reply->deleteLater(); loadGroups();
        });
    }
    void leaveSelectedGroup() {
        const auto id = selectedGroupId(); if (id <= 0) return;
        if (QMessageBox::question(this, "Leave group", "Are you sure you want to leave this group?") != QMessageBox::Yes) return;
        auto* reply = platform_->apiRequest("POST", QString("/altoriaplay-service/groups/%1/leave").arg(id));
        if (!reply) return;
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            if (reply->error() != QNetworkReply::NoError) showApiFailure("Leave group", reply);
            else statusBar()->showMessage("You left the group.", 4000);
            reply->deleteLater(); loadGroups();
        });
    }
    void loadGroupInvites() {
        auto* reply = platform_->apiRequest("GET", "/altoriaplay-service/groups/me/invites");
        if (!reply) return;
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const auto doc = parseJson(reply->readAll());
            if (reply->error() != QNetworkReply::NoError) showApiFailure("Group invitations", reply);
            else {
                const auto arr = jsonArrayFrom(doc); QStringList choices; QVector<qint64> ids;
                for (const auto& v : arr) { auto o=v.toObject(); choices << QString("%1 — invited by %2").arg(o.value("group_name").toString(),o.value("inviter_username").toString()); ids << o.value("group_id").toVariant().toLongLong(); }
                if (choices.isEmpty()) QMessageBox::information(this,"Group invitations","You have no pending invitations.");
                else { bool ok=false; auto choice=QInputDialog::getItem(this,"Group invitations","Accept invitation:",choices,0,false,&ok); int i=choices.indexOf(choice); if(ok && i>=0) {
                    auto* accept=platform_->apiRequest("POST",QString("/altoriaplay-service/groups/%1/invites/accept").arg(ids[i]));
                    if(accept) connect(accept,&QNetworkReply::finished,this,[this,accept]{if(accept->error()!=QNetworkReply::NoError)showApiFailure("Accept invitation",accept);else statusBar()->showMessage("Group invitation accepted.",4000);accept->deleteLater();loadGroups();});
                }}
            }
            reply->deleteLater();
        });
    }
    void manageSelectedGroup() {
        const auto id=selectedGroupId(); if(id<=0)return;
        auto* reply=platform_->apiRequest("GET",QString("/altoriaplay-service/groups/%1").arg(id));
        if(!reply)return;
        connect(reply,&QNetworkReply::finished,this,[this,reply,id]{
            const auto doc=parseJson(reply->readAll()); if(reply->error()!=QNetworkReply::NoError){showApiFailure("Group details",reply);reply->deleteLater();return;}
            const auto g=apiObjectFrom(doc); const auto members=g.value("members").toArray();
            QString info=QString("%1\n%2\nOwner ID: %3\nMembers: %4\n\n")
                .arg(g.value("name").toString(),g.value("description").toString()).arg(g.value("owner_id").toVariant().toLongLong()).arg(members.size());
            for(const auto& v:members){auto m=v.toObject();info+=QString("%1 (@%2) — %3 [ID %4]\\n").arg(m.value("display_name").toString(),m.value("username").toString(),m.value("role").toString()).arg(m.value("user_id").toVariant().toLongLong());}
            QStringList actions={"Invite friend","Edit group name/description","Upload/replace group icon and cover from files","Set group icon/cover URLs","Change join policy / member cap","View roles","Create role","Edit role","Delete group role","Change member role","Remove member","Ban member","Unban member","Transfer ownership","Delete group"};
            bool ok=false; auto action=QInputDialog::getItem(this,"Manage group",info+"\\nChoose an action:",actions,0,false,&ok);
            if(ok) groupManagementAction(id,g,action);
            reply->deleteLater();
        });
    }
    void groupManagementAction(qint64 id,const QJsonObject& g,const QString& action) {
        auto call=[this](const QByteArray& method,const QString& path,const QJsonObject& body=QJsonObject{}) {
            auto* r=platform_->apiRequest(method,path,body); if(r) connect(r,&QNetworkReply::finished,this,[this,r]{if(r->error()!=QNetworkReply::NoError)showApiFailure("Group operation",r);else statusBar()->showMessage("Group updated.",4000);r->deleteLater();loadGroups();});
        };
        const QString base=QString("/altoriaplay-service/groups/%1").arg(id);
        bool ok=false;
        if(action=="Invite friend"){QStringList names;QVector<qint64> ids;for(int i=0;i<friendsList_->count();++i){auto*it=friendsList_->item(i);names<<it->text();ids<<it->data(Qt::UserRole).toLongLong();}if(names.isEmpty())return;auto n=QInputDialog::getItem(this,"Invite group member","Friend:",names,0,false,&ok);int i=names.indexOf(n);if(ok&&i>=0)call("POST",base+"/invites",{{"user_id",ids[i]}});}
        else if(action=="Edit group name/description") {
            const auto n=QInputDialog::getText(this,"Group settings","Name:",QLineEdit::Normal,g.value("name").toString(),&ok); if(!ok)return;
            const auto d=QInputDialog::getMultiLineText(this,"Group settings","Description:",g.value("description").toString(),&ok); if(!ok)return;
            const auto icon=QFileDialog::getOpenFileName(this,"Choose replacement group icon (Cancel keeps current)",{},"Images (*.png *.jpg *.jpeg *.gif *.webp);;All files (*.*)");
            const auto cover=QFileDialog::getOpenFileName(this,"Choose replacement group cover (Cancel keeps current)",{},"Images (*.png *.jpg *.jpeg *.gif *.webp);;All files (*.*)");
            auto* upload=platform_->uploadGroupImages("PATCH",base+"/settings",{{"name",n},{"description",d}},icon,cover);
            if(upload) connect(upload,&QNetworkReply::finished,this,[this,upload]{if(upload->error()!=QNetworkReply::NoError)showApiFailure("Group settings",upload);else statusBar()->showMessage("Group settings and images updated.",4000);upload->deleteLater();loadGroups();});
            else QMessageBox::warning(this,"Group settings","Could not open one of the selected image files.");
        }
        else if(action=="Upload/replace group icon and cover from files"){
            const QString icon = QFileDialog::getOpenFileName(this, "Choose group icon (Cancel skips icon)", QString(),
                "Images (*.png *.jpg *.jpeg *.gif *.webp);;All files (*.*)");
            const QString cover = QFileDialog::getOpenFileName(this, "Choose group cover/banner (Cancel skips cover)", QString(),
                "Images (*.png *.jpg *.jpeg *.gif *.webp);;All files (*.*)");
            if (icon.isEmpty() && cover.isEmpty()) {
                QMessageBox::information(this, "Group images", "No image was selected. The group was not changed.");
                return;
            }
            auto* upload = platform_->uploadGroupImages("PATCH", base + "/settings", QJsonObject{}, icon, cover);
            if (!upload) {
                QMessageBox::warning(this, "Group images", "Could not open one of the selected image files.");
                return;
            }
            connect(upload, &QNetworkReply::finished, this, [this, upload] {
                if (upload->error() != QNetworkReply::NoError) showApiFailure("Upload group images", upload);
                else statusBar()->showMessage("Group icon/cover uploaded successfully.", 4000);
                upload->deleteLater();
                loadGroups();
            });
        }
        else if(action=="Set group icon/cover URLs"){
            const auto icon=QInputDialog::getText(this,"Group images","Icon URL (empty clears it):",QLineEdit::Normal,g.value("icon_url").toString(),&ok);if(!ok)return;
            const auto cover=QInputDialog::getText(this,"Group images","Cover/banner URL (empty clears it):",QLineEdit::Normal,g.value("cover_url").toString(),&ok);if(!ok)return;
            auto* r=platform_->apiRequest("PATCH",base+"/settings",{{"icon_url",icon.trimmed()},{"cover_url",cover.trimmed()}});
            if(r)connect(r,&QNetworkReply::finished,this,[this,r]{if(r->error()!=QNetworkReply::NoError)showApiFailure("Group images",r);else statusBar()->showMessage("Group icon and cover updated.",4000);r->deleteLater();loadGroups();});
        }
        else if(action=="Change join policy / member cap"){auto p=QInputDialog::getItem(this,"Group config","Join policy:",{"open","invite_only","closed"},0,false,&ok);if(!ok)return;int cap=QInputDialog::getInt(this,"Group config","Maximum members:",g.value("config").toObject().value("max_members").toInt(500),1,10000,1,&ok);if(ok)call("PATCH",base+"/config",{{"config_json",QJsonObject{{"join_policy",p},{"max_members",cap}}}});}
        else if(action=="View roles"){auto*r=platform_->apiRequest("GET",base+"/roles");if(r)connect(r,&QNetworkReply::finished,this,[this,r]{auto d=parseJson(r->readAll());if(r->error()!=QNetworkReply::NoError)showApiFailure("Group roles",r);else QMessageBox::information(this,"Group roles",QString::fromUtf8(QJsonDocument(jsonArrayFrom(d)).toJson(QJsonDocument::Indented)));r->deleteLater();});}
        else if(action=="Create role"){auto n=QInputDialog::getText(this,"Create role","Role name:",QLineEdit::Normal,{},&ok);if(!ok)return;auto raw=QInputDialog::getMultiLineText(this,"Role permissions","Permissions JSON (e.g. {\"invite_members\":true}):","{}",&ok);if(!ok)return;auto parsed=parseJson(raw.toUtf8());if(!parsed.isObject()){QMessageBox::warning(this,"Role permissions","Enter a valid JSON object.");return;}call("POST",base+"/roles",{{"name",n},{"permissions",parsed.object()}});}
        else if(action=="Edit role"){auto n=QInputDialog::getText(this,"Edit role","Existing role name:",QLineEdit::Normal,{},&ok);if(!ok||n.isEmpty())return;auto newName=QInputDialog::getText(this,"Edit role","New name (leave unchanged if not renaming):",QLineEdit::Normal,n,&ok);if(!ok)return;auto raw=QInputDialog::getMultiLineText(this,"Role permissions","Complete permissions JSON (or {}):","{}",&ok);if(!ok)return;auto parsed=parseJson(raw.toUtf8());if(!parsed.isObject()){QMessageBox::warning(this,"Role permissions","Enter a valid JSON object.");return;}call("PATCH",base+"/roles/"+n,{{"name",newName},{"permissions",parsed.object()}});}
        else if(action=="Delete group role"){auto n=QInputDialog::getText(this,"Delete role","Role name (custom roles only):",QLineEdit::Normal,{},&ok);if(ok)call("DELETE",base+"/roles/"+n,{{"reassign_to","member"}});}
        else if(action=="Change member role"){auto uid=QInputDialog::getInt(this,"Member role","Target user ID:",0,1,2147483647,1,&ok);if(!ok)return;auto role=QInputDialog::getText(this,"Member role","Role:",QLineEdit::Normal,"member",&ok);if(ok)call("PUT",base+QString("/members/%1/role").arg(uid),{{"role",role}});}
        else if(action=="Remove member"||action=="Ban member"||action=="Unban member"){auto uid=QInputDialog::getInt(this,"Member moderation","Target user ID:",0,1,2147483647,1,&ok);if(!ok)return;QString path=base+QString("/members/%1").arg(uid);if(action=="Ban member")call("POST",path+"/ban",{{"reason",""}});
            else if(action=="Unban member")call("DELETE",path+"/ban");else call("DELETE",path);}
        else if(action=="Transfer ownership"){auto uid=QInputDialog::getInt(this,"Transfer ownership","New owner user ID (must be a member):",0,1,2147483647,1,&ok);if(ok)call("POST",base+"/transfer-ownership",{{"user_id",uid}});}
        else if(action=="Delete group"){if(QMessageBox::question(this,"Delete group","Permanently delete this group?") == QMessageBox::Yes)call("DELETE",base);}
    }
    void loadForums() {
        auto* reply=platform_->apiRequest("GET","/altoriaplay-service/forums");if(!reply)return;
        connect(reply,&QNetworkReply::finished,this,[this,reply]{auto d=parseJson(reply->readAll());forumsList_->clear();forums_={};if(reply->error()!=QNetworkReply::NoError)showApiFailure("Forums",reply);else{forums_=jsonArrayFrom(d);for(const auto&v:forums_){auto o=v.toObject();auto*it=new QListWidgetItem(QString("%1 (ID %2)").arg(o.value("name").toString()).arg(o.value("id").toVariant().toLongLong()),forumsList_);it->setData(Qt::UserRole,o.value("id"));}}reply->deleteLater();});
    }
    void loadSelectedForumPosts() {
        const auto id=selectedForumId();forumPostsList_->clear();forumPosts_={};if(id<=0)return;
        auto*reply=platform_->apiRequest("GET",QString("/altoriaplay-service/forums/%1/posts").arg(id));if(!reply)return;
        connect(reply,&QNetworkReply::finished,this,[this,reply]{auto d=parseJson(reply->readAll());if(reply->error()!=QNetworkReply::NoError)showApiFailure("Forum posts",reply);else{forumPosts_=jsonArrayFrom(d);for(const auto&v:forumPosts_){auto o=v.toObject();auto*it=new QListWidgetItem(QString("%1 — %2\\n%3").arg(o.value("title").toString(),o.value("author").toString(),o.value("body").toString()),forumPostsList_);it->setData(Qt::UserRole,o.value("id"));}}reply->deleteLater();});
    }
    void createForumDialog() {
        bool ok=false;auto n=QInputDialog::getText(this,"Create forum","Name:",QLineEdit::Normal,{},&ok);if(!ok||n.trimmed().isEmpty())return;
        auto d=QInputDialog::getMultiLineText(this,"Create forum","Description:",{},&ok);if(!ok)return;
        auto*r=platform_->apiRequest("POST","/altoriaplay-service/forums",{{"name",n},{"description",d}});if(r)connect(r,&QNetworkReply::finished,this,[this,r]{if(r->error()!=QNetworkReply::NoError)showApiFailure("Create forum",r);else loadForums();r->deleteLater();});
    }
    void createForumPostDialog() {
        const auto id=selectedForumId();if(id<=0)return;bool ok=false;auto title=QInputDialog::getText(this,"New forum post","Title:",QLineEdit::Normal,{},&ok);if(!ok||title.trimmed().isEmpty())return;
        auto body=QInputDialog::getMultiLineText(this,"New forum post","Message:",{},&ok);if(!ok||body.trimmed().isEmpty())return;
        auto*r=platform_->apiRequest("POST",QString("/altoriaplay-service/forums/%1/posts").arg(id),{{"title",title},{"body",body}});if(r)connect(r,&QNetworkReply::finished,this,[this,r]{if(r->error()!=QNetworkReply::NoError)showApiFailure("Create post",r);else loadSelectedForumPosts();r->deleteLater();});
    }
    void replyForumPostDialog() {
        auto*it=forumPostsList_->currentItem();if(!it)return;const auto id=it->data(Qt::UserRole).toLongLong();bool ok=false;auto body=QInputDialog::getMultiLineText(this,"Reply","Reply:",{},&ok);if(!ok||body.trimmed().isEmpty())return;
        auto*r=platform_->apiRequest("POST",QString("/altoriaplay-service/posts/%1/replies").arg(id),{{"body",body}});if(r)connect(r,&QNetworkReply::finished,this,[this,r]{if(r->error()!=QNetworkReply::NoError)showApiFailure("Forum reply",r);else QMessageBox::information(this,"Forums","Reply published.");r->deleteLater();});
    }
    void updateSelectedForumSettings() {
        const auto id=selectedForumId();if(id<=0)return;bool ok=false;const bool locked=QMessageBox::question(this,"Forum settings","Lock this forum? Choose No to unlock it.")==QMessageBox::Yes;
        const bool allow=QMessageBox::question(this,"Forum settings","Allow replies?") == QMessageBox::Yes;
        auto*r=platform_->apiRequest("PATCH",QString("/altoriaplay-service/forums/%1/settings").arg(id),{{"settings_json",QJsonObject{{"locked",locked},{"allow_replies",allow}}}});
        if(r)connect(r,&QNetworkReply::finished,this,[this,r]{if(r->error()!=QNetworkReply::NoError)showApiFailure("Forum settings",r);else statusBar()->showMessage("Forum settings updated.",4000);r->deleteLater();});
    }

    void loadFriends() {
        QNetworkReply* reply = platform_->listFriends();
        if (!reply) return;
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const auto json = parseJson(reply->readAll());
            friendsList_->clear();
            if (reply->error() == QNetworkReply::NoError) {
                for (const auto& value : jsonArrayFrom(json)) {
                    const auto friendInfo = value.toObject();
                    const qint64 friendId = friendInfo.value(QStringLiteral("id")).toVariant().toLongLong();
                    const QString friendName = profileDisplayName(friendInfo, friendId);
                    if (friendId > 0) userNameCache_.insert(friendId, friendName);
                    auto* item = new QListWidgetItem(QStringLiteral("%1  (#%2)")
                        .arg(friendName)
                        .arg(friendId), friendsList_);
                    item->setData(Qt::UserRole, friendInfo.value(QStringLiteral("id")));
                }
            }
            reply->deleteLater();
        });
    }

    void loadFriendRequests() {
        QNetworkReply* reply = platform_->listIncomingFriendRequests();
        if (!reply) return;
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const auto json = parseJson(reply->readAll());
            requestsList_->clear();
            if (reply->error() == QNetworkReply::NoError) {
                for (const auto& value : jsonArrayFrom(json)) {
                    const auto request = value.toObject();
                    const qint64 fromId = request.value(QStringLiteral("from_user_id")).toVariant().toLongLong();
                    const QString fromName = request.value(QStringLiteral("from_username")).toString().trimmed();
                    auto* item = new QListWidgetItem(QStringLiteral("%1  ·  Request #%2")
                        .arg(fromName.isEmpty() ? QStringLiteral("User #%1").arg(fromId) : fromName)
                        .arg(request.value(QStringLiteral("id")).toVariant().toLongLong()), requestsList_);
                    item->setData(Qt::UserRole, request.value(QStringLiteral("id")));
                }
            }
            reply->deleteLater();
        });
    }

    void sendFriendRequest() {
        bool ok = false;
        const qint64 userId = QInputDialog::getInt(this, QStringLiteral("Add friend"),
            QStringLiteral("AltoriaPlay user ID:"), 1, 1, 2147483647, 1, &ok);
        if (!ok) return;
        QNetworkReply* reply = platform_->sendFriendRequest(userId);
        if (reply) connect(reply, &QNetworkReply::finished, this, [this, reply] {
            if (reply->error() != QNetworkReply::NoError)
                QMessageBox::warning(this, QStringLiteral("Friend request"), apiErrorMessage(reply));
            else {
                statusBar()->showMessage(QStringLiteral("Friend request sent."), 4000);
                loadFriends();
                loadFriendRequests();
            }
            reply->deleteLater();
        });
    }

    void acceptSelectedRequest() {
        auto* item = requestsList_->currentItem();
        if (!item) return;
        const qint64 id = item->data(Qt::UserRole).toLongLong();
        QNetworkReply* reply = platform_->acceptFriendRequest(id);
        if (reply) connect(reply, &QNetworkReply::finished, this, [this, reply] {
            if (reply->error() != QNetworkReply::NoError)
                QMessageBox::warning(this, QStringLiteral("Friend request"), reply->errorString());
            else { loadFriends(); loadFriendRequests(); }
            reply->deleteLater();
        });
    }

    void declineSelectedRequest() {
        auto* item = requestsList_->currentItem();
        if (!item) return;
        const qint64 requestId = item->data(Qt::UserRole).toLongLong();
        QNetworkReply* reply = platform_->declineFriendRequest(requestId);
        if (reply) connect(reply, &QNetworkReply::finished, this, [this, reply] {
            if (reply->error() != QNetworkReply::NoError)
                QMessageBox::warning(this, QStringLiteral("Friend request"), reply->errorString());
            else loadFriendRequests();
            reply->deleteLater();
        });
    }

    void openSelectedFriendChat() {
        auto* item = friendsList_->currentItem();
        if (!item) return;
        const qint64 userId = item->data(Qt::UserRole).toLongLong();
        QNetworkReply* reply = platform_->openDirectMessage(userId);
        if (!reply) return;
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const auto json = parseJson(reply->readAll());
            if (reply->error() != QNetworkReply::NoError || !json.isObject()) {
                QMessageBox::warning(this, QStringLiteral("Direct message"), reply->errorString());
                reply->deleteLater(); return;
            }
            const qint64 chatId = apiObjectFrom(json).value(QStringLiteral("id")).toVariant().toLongLong();
            if (chatId > 0) {
                loadChats();
                currentChatId_ = chatId;
                loadMessagesForChat(chatId);
            }
            reply->deleteLater();
        });
    }

    void createGroupChatDialog() {
        bool ok = false;
        const QString name = QInputDialog::getText(this, QStringLiteral("Create group chat"),
            QStringLiteral("Group name:"), QLineEdit::Normal, {}, &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        const QString rawMembers = QInputDialog::getText(this, QStringLiteral("Create group chat"),
            QStringLiteral("Participant user IDs, separated by commas (include your friends):"),
            QLineEdit::Normal, {}, &ok);
        if (!ok) return;
        QJsonArray members;
        const auto tokens = rawMembers.split(',', Qt::SkipEmptyParts);
        for (const QString& token : tokens) {
            bool valid = false;
            const qint64 userId = token.trimmed().toLongLong(&valid);
            if (valid && userId > 0) members.append(userId);
        }
        if (members.isEmpty()) {
            QMessageBox::information(this, QStringLiteral("Create group chat"),
                QStringLiteral("Enter at least one valid participant ID."));
            return;
        }
        QNetworkReply* reply = platform_->createGroupChat(name, QJsonDocument(members).toJson(QJsonDocument::Compact));
        if (!reply) {
            QMessageBox::warning(this, QStringLiteral("Create group chat"), QStringLiteral("The group request could not be created."));
            return;
        }
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            if (reply->error() != QNetworkReply::NoError)
                QMessageBox::warning(this, QStringLiteral("Create group chat"), reply->errorString());
            else loadChats();
            reply->deleteLater();
        });
    }

    void inviteFriendToSelectedChat() {
        if (currentChatId_ <= 0) {
            QMessageBox::information(this, QStringLiteral("Invite friend"),
                QStringLiteral("Select a group conversation first."));
            return;
        }

        // The API only permits invitations to group chats and (by default) to
        // confirmed friends. Resolve the selected chat before showing the
        // invitation dialog so users cannot accidentally target a DM.
        bool selectedChatIsGroup = false;
        for (const auto& value : chats_) {
            const QJsonObject chat = value.toObject();
            if (chat.value(QStringLiteral("id")).toVariant().toLongLong() == currentChatId_) {
                selectedChatIsGroup = chat.value(QStringLiteral("kind")).toString() == QStringLiteral("group");
                break;
            }
        }
        if (!selectedChatIsGroup) {
            QMessageBox::information(this, QStringLiteral("Invite friend"),
                QStringLiteral("Invitations are only available in group conversations. Select a group chat."));
            return;
        }

        // Build the choices from /friends rather than accepting an arbitrary
        // numeric ID. Every returned entry is already a confirmed friend,
        // matching the server's GroupInviteRequiresFriends policy.
        QStringList friendChoices;
        QVector<qint64> friendIds;
        for (int i = 0; i < friendsList_->count(); ++i) {
            const auto* item = friendsList_->item(i);
            const qint64 id = item->data(Qt::UserRole).toLongLong();
            if (id <= 0) continue;
            friendChoices.append(item->text());
            friendIds.append(id);
        }
        if (friendChoices.isEmpty()) {
            QMessageBox::information(this, QStringLiteral("Invite friend"),
                QStringLiteral("Your friends list is empty. Add and accept a friend before inviting them."));
            return;
        }

        bool ok = false;
        const QString selected = QInputDialog::getItem(this, QStringLiteral("Invite friend"),
            QStringLiteral("Choose a confirmed friend to add to this group:"), friendChoices, 0, false, &ok);
        if (!ok) return;
        const int selectedIndex = friendChoices.indexOf(selected);
        if (selectedIndex < 0 || selectedIndex >= friendIds.size()) return;
        const qint64 userId = friendIds.at(selectedIndex);

        QNetworkReply* reply = platform_->inviteFriendToChat(currentChatId_, userId);
        if (!reply) {
            QMessageBox::warning(this, QStringLiteral("Invite friend"),
                QStringLiteral("The invitation request could not be created. Check the selected chat and friend."));
            return;
        }
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (reply->error() != QNetworkReply::NoError) {
                const QString serverMessage = apiErrorMessage(reply);
                if (httpStatus == 403) {
                    QMessageBox::warning(this, QStringLiteral("Invitation not permitted"),
                        QStringLiteral("The server refused this invitation: %1\n\n"
                                       "Make sure you are a member of this group and that the selected user is a confirmed friend.")
                            .arg(serverMessage));
                } else {
                    QMessageBox::warning(this, QStringLiteral("Invite friend"), serverMessage);
                }
            } else {
                statusBar()->showMessage(QStringLiteral("Friend invited to conversation."), 4000);
                loadChats();
            }
            reply->deleteLater();
        });
    }

    void loadChats() {
        QNetworkReply* reply = platform_->listChats();
        if (!reply) return;
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const auto json = parseJson(reply->readAll());
            chatList_->clear();
            chats_ = QJsonArray{}; // QJsonArray has no clear() member in Qt 6.
            if (reply->error() == QNetworkReply::NoError) {
                chats_ = jsonArrayFrom(json);
                for (const auto& value : chats_) {
                    const auto chat = value.toObject();
                    auto* item = new QListWidgetItem(QStringLiteral("%1  ·  #%2")
                        .arg(chat.value(QStringLiteral("name")).toString(chat.value(QStringLiteral("kind")).toString()))
                        .arg(chat.value(QStringLiteral("id")).toVariant().toLongLong()), chatList_);
                    item->setData(Qt::UserRole, chat.value(QStringLiteral("id")));
                }
            }
            reply->deleteLater();
        });
    }

    void loadSelectedChatMessages() {
        auto* item = chatList_->currentItem();
        messagesList_->clear();
        if (!item) return;
        currentChatId_ = item->data(Qt::UserRole).toLongLong();
        loadMessagesForChat(currentChatId_);
    }

    void loadMessagesForChat(qint64 chatId) {
        messagesList_->clear();
        if (chatId <= 0) return;
        QNetworkReply* reply = platform_->listChatMessages(chatId);
        if (!reply) return;
        connect(reply, &QNetworkReply::finished, this, [this, reply, chatId] {
            const auto json = parseJson(reply->readAll());
            if (reply->error() == QNetworkReply::NoError && currentChatId_ == chatId) {
                for (const auto& value : jsonArrayFrom(json)) {
                    const auto message = value.toObject();
                    const qint64 senderId = message.value(QStringLiteral("sender_id")).toVariant().toLongLong();
                    const QString body = message.value(QStringLiteral("body")).toString();
                    const QString author = message.value(QStringLiteral("display_name")).toString(
                        message.value(QStringLiteral("username")).toString()).trimmed();
                    auto* messageItem = new QListWidgetItem(
                        QStringLiteral("%1: %2").arg(author.isEmpty() ? QStringLiteral("User #%1").arg(senderId) : author, body),
                        messagesList_);
                    if (senderId > 0 && author.isEmpty()) {
                        const auto cached = userNameCache_.constFind(senderId);
                        if (cached != userNameCache_.cend()) {
                            messageItem->setText(QStringLiteral("%1: %2").arg(cached.value(), body));
                        } else if (platform_) {
                            QNetworkReply* profileReply = platform_->getPublicProfile(senderId);
                            if (profileReply) connect(profileReply, &QNetworkReply::finished, this,
                                [this, profileReply, senderId, body, chatId, messageItem] {
                                    const auto profileJson = parseJson(profileReply->readAll());
                                    if (profileReply->error() == QNetworkReply::NoError && profileJson.isObject()) {
                                        const QString name = profileDisplayName(apiObjectFrom(profileJson), senderId);
                                        userNameCache_.insert(senderId, name);
                                        if (currentChatId_ == chatId && messagesList_->row(messageItem) >= 0)
                                            messageItem->setText(QStringLiteral("%1: %2").arg(name, body));
                                    }
                                    profileReply->deleteLater();
                                });
                        }
                    }
                }
                messagesList_->scrollToBottom();
            }
            reply->deleteLater();
        });
    }

    void sendCurrentMessage() {
        if (currentChatId_ <= 0 || messageInput_->text().trimmed().isEmpty()) return;
        QNetworkReply* reply = platform_->sendChatMessage(currentChatId_, messageInput_->text());
        if (!reply) return;
        const QString sentText = messageInput_->text();
        messageInput_->clear();
        connect(reply, &QNetworkReply::finished, this, [this, reply, sentText] {
            if (reply->error() != QNetworkReply::NoError)
                QMessageBox::warning(this, QStringLiteral("Chat"), reply->errorString());
            else loadSelectedChatMessages();
            reply->deleteLater();
        });
    }

    QString apiBase_;
    QString token_;
    std::unique_ptr<altoria::qt::PlatformClient> platform_;
    QString playerPresenceSessionId_;
    QNetworkReply* playerPresenceStartReply_ = nullptr;
    QTimer playerPresenceHeartbeatTimer_;
    bool playerPresenceTrackingEnabled_ = false;
    bool playerPresenceStartPending_ = false;
    bool playerPresenceHeartbeatPending_ = false;
    QListWidget* gamesList_ = nullptr;
    QListWidget* catalogList_ = nullptr;
    QListWidget* inventoryList_ = nullptr;
    QListWidget* avatarWearList_ = nullptr;
    QComboBox* avatarCategoryFilter_ = nullptr;
    QJsonArray avatarCategories_;
    QSet<qint64> selectedAvatarWearIds_;
    bool avatarSelectionInitialized_ = false;
    QLabel* catalogDetails_ = nullptr;
    QLabel* walletLabel_ = nullptr;
    QLabel* avatarSummary_ = nullptr;
    QJsonArray catalogItems_;
    QJsonArray inventoryItems_;
    QJsonObject avatarData_;
    qint64 currentUserId_ = 0;
    QListWidget* groupsList_ = nullptr;
    QListWidget* forumsList_ = nullptr;
    QListWidget* forumPostsList_ = nullptr;
    QJsonArray groups_;
    QJsonArray forums_;
    QJsonArray forumPosts_;
    QListWidget* friendsList_ = nullptr;
    QListWidget* requestsList_ = nullptr;
    QListWidget* chatList_ = nullptr;
    QListWidget* messagesList_ = nullptr;
    QLabel* gameDescription_ = nullptr;
    QLineEdit* messageInput_ = nullptr;
    QJsonArray games_;
    QJsonArray chats_;
    QHash<qint64, QString> userNameCache_;
    bool joiningGame_ = false;
    qint64 currentChatId_ = 0;
};

bool authenticate(QString& apiBase, QString& token) {
    std::string validationError;
    if (!altoria::secure_api_base(apiBase.toStdString(), validationError)) {
        QMessageBox::warning(nullptr, QStringLiteral("AltoriaPlay API"), QString::fromStdString(validationError));
        return false;
    }

    std::string saved = altoria::load_player_token();
    if (!saved.empty()) {
        const auto me = altoria::studio_me(apiBase.toStdString(), saved);
        if (me.ok) {
            token = QString::fromStdString(saved);
            return true;
        }
        if (me.http_status == 401) {
            std::string clearError;
            if (!altoria::clear_player_token(clearError)) {
                QMessageBox::warning(nullptr, QStringLiteral("AltoriaPlay session"),
                    QStringLiteral("The saved session expired, but its local credential could not be cleared: %1")
                        .arg(QString::fromStdString(clearError)));
            }
        } else {
            QMessageBox::warning(nullptr, QStringLiteral("AltoriaPlay connection unavailable"),
                QStringLiteral("The saved session could not be checked.\nHTTP %1\n%2")
                    .arg(me.http_status).arg(QString::fromStdString(me.body)));
            return false;
        }
    }

    const auto account = altoria::gui::showAuthDialog(nullptr, apiBase, QStringLiteral("Player"));
    if (!account.authenticated || account.token.empty()) {
        if (!account.error.isEmpty())
            QMessageBox::warning(nullptr, QStringLiteral("AltoriaPlay authentication"), account.error);
        return false;
    }

    std::string saveError;
    if (!altoria::save_player_token(account.token, saveError)) {
        QMessageBox::warning(nullptr, QStringLiteral("Secure storage"), QString::fromStdString(saveError));
        // Keep the user signed in for this process even when OS keyring storage
        // is unavailable. The token is not written to a plaintext config file.
    }
    token = QString::fromStdString(account.token);
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("AltoriaPlay"));
    QCoreApplication::setApplicationName(QStringLiteral("Player"));

    QString apiBase = apiBaseFromEnvironment();
    const QByteArray apiEnv = qgetenv("ALTORIA_API_URL");
    if (apiEnv.isEmpty()) {
        bool change = false;
        const QString configured = QInputDialog::getText(nullptr, QStringLiteral("AltoriaPlay API"),
            QStringLiteral("API base URL (set ALTORIA_API_URL to skip this prompt):"),
            QLineEdit::Normal, apiBase, &change);
        if (change && !configured.trimmed().isEmpty()) apiBase = configured.trimmed();
    }
    QString token;
    if (!authenticate(apiBase, token)) return 0;

    PlayerWindow window(apiBase, token);
    window.show();
    return app.exec();
}
