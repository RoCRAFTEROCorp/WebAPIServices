#include "gui/studio_window.hpp"

#include "config/settings.hpp"
#include "core/datamodel/datamodel.hpp"
#include "formats/atpf.hpp"
#include "network/auth.hpp"
#include "network/platform_client.hpp"
#include "scripting/luau_runtime.hpp"
#include "engine/mesh.hpp"
#include "server/dedicated_server.hpp"
#include "platform/asset_versions.hpp"

#include <QAction>
#include <QAbstractItemView>
#include <QApplication>
#include <QColor>
#include <QCryptographicHash>
#include <QKeyEvent>
#include <QTimer>
#include <QDateTime>
#include <QEventLoop>
#include <QActionGroup>
#include <QColorDialog>
#include <QKeySequence>
#include <QShortcut>
#include <QFocusEvent>
#include <QLineEdit>
#include <QLineF>
#include <QLinearGradient>
#include <QPalette>
#include <QPointF>
#include <QStringList>
#include <QWheelEvent>
#include <QHBoxLayout>
#include <QByteArray>
#include <QDockWidget>
#include <QProgressBar>
#include <QCheckBox>
#include <QListWidget>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTemporaryFile>
#include <QToolBar>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>
#include <QWidget>
#include <QHeaderView>
#include <QPainter>
#include <QOpenGLWidget>
#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLShaderProgram>
#include <QOpenGLBuffer>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLShader>
#include <QSurfaceFormat>
#include <QMatrix4x4>
#include <QVector3D>
#include <QVector4D>
#include <QPolygonF>
#include <QSet>
#include <QDir>
#include <QNetworkReply>
#include <QNetworkAccessManager>
#include <QCoreApplication>
#include <QUrl>
#include <QProcess>
#include <QStandardPaths>
#include <QImage>
#include <QSaveFile>
#ifdef ALTORIA_HAS_QT_MULTIMEDIA
#include <QSoundEffect>
#endif

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iterator>
#include <limits>
#include <vector>
#include <map>
#include <set>
#include <utility>
#include <unordered_map>

namespace altoria::gui {
namespace {
QString qstr(const std::string& value) { return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size())); }
std::string utf8(const QString& value) { const QByteArray bytes = value.toUtf8(); return std::string(bytes.constData(), static_cast<size_t>(bytes.size())); }
std::string nativePath(const QString& path) { return QFile::encodeName(path).toStdString(); }
QString documentFilter() { return "Altoria Place (*.atpf);;Altoria XML (*.atxm);;Altoria Model (*.atml);;Legacy Altoria Model (*.atpm);;All files (*.*)"; }

bool isServiceClass(const std::string& className) {
    static const std::set<std::string> services = {
        "Workspace", "Players", "Lighting", "ReplicatedStorage", "ServerScriptService",
        "StarterGui", "SoundService", "ServerStorage", "StarterPlayer", "RunService"
    };
    return services.count(className) != 0;
}

bool readTempDocument(const QByteArray& bytes, const QString& suffix, ATDocument& document, QString& error) {
    QTemporaryFile temporary(QDir::tempPath() + "/altoria-open-XXXXXX" + suffix);
    temporary.setAutoRemove(true);
    if (!temporary.open()) { error = "Could not create a temporary file."; return false; }
    if (temporary.write(bytes) != bytes.size()) { error = "Could not write downloaded data to a temporary file."; return false; }
    temporary.flush();
    const std::string path = nativePath(temporary.fileName());
    std::string formatError;
    bool ok = false;
    if (bytes.startsWith("ATPF")) ok = read_atpf(path, document, formatError);
    else if (bytes.startsWith("ATML")) ok = read_atml(path, document, formatError);
    else if (bytes.startsWith("ATPM")) ok = read_atpm(path, document, formatError);
    else if (bytes.startsWith("<?xml") || bytes.startsWith("<altoria")) ok = read_atxm(path, document, formatError);
    else formatError = "The downloaded file is not a recognized ATPF, ATML, ATPM or ATXM document.";
    if (!ok) error = qstr(formatError);
    return ok;
}

QString replyError(QNetworkReply* reply, const QByteArray& body) {
    if (reply->error() != QNetworkReply::NoError) {
        QJsonParseError parseError{};
        const auto json = QJsonDocument::fromJson(body, &parseError);
        if (parseError.error == QJsonParseError::NoError && json.isObject()) {
            const QString message = json.object().value("error").toString();
            if (!message.isEmpty()) return message;
        }
        return reply->errorString();
    }
    return {};
}

// The Go service consistently wraps successful responses as {"ok":true,"data":...}.
// Keep support for direct arrays/objects as well so older platform deployments remain usable.
QJsonValue apiResponseData(const QByteArray& body) {
    const QJsonDocument document = QJsonDocument::fromJson(body);
    if (document.isArray()) return QJsonValue(document.array());
    if (!document.isObject()) return {};
    const QJsonObject object = document.object();
    return object.contains("data") ? object.value("data") : QJsonValue(object);
}


QStringList parseVector(const QString& value) {
    return value.split(QRegularExpression("[,\\s]+"), Qt::SkipEmptyParts);
}


QStringList coreBackpackEntries(const ATDocument& document) {
    std::unordered_map<std::string, const Instance*> byId;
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
            const QString name = qstr(instance.name).trimmed();
            if (!name.isEmpty()) entries.push_back(name);
        }
    }
    entries.removeDuplicates();
    entries.sort(Qt::CaseInsensitive);
    return entries;
}

} // namespace

class SceneViewport final : public QOpenGLWidget, protected QOpenGLFunctions_3_3_Core {
public:
    explicit SceneViewport(QWidget* parent = nullptr)
        : QOpenGLWidget(parent), cubeBuffer_(QOpenGLBuffer::VertexBuffer),
          lineBuffer_(QOpenGLBuffer::VertexBuffer) {
        setMinimumSize(420, 300);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        QSurfaceFormat format;
        format.setRenderableType(QSurfaceFormat::OpenGL);
        format.setVersion(3, 3);
        format.setProfile(QSurfaceFormat::CoreProfile);
        format.setDepthBufferSize(24);
        format.setStencilBufferSize(8);
        setFormat(format);
        cameraTimer_.setInterval(16);
        QObject::connect(&cameraTimer_, &QTimer::timeout, this, [this] {
            constexpr float dt = 1.0f / 60.0f;
            const float zoomAlpha = 1.0f - std::exp(-12.0f * dt);
            zoom_ += (targetZoom_ - zoom_) * zoomAlpha;
            const QVector3D right(std::cos(cameraYaw_), 0.0f, -std::sin(cameraYaw_));
            const QVector3D forward(-std::sin(cameraYaw_), 0.0f, -std::cos(cameraYaw_));
            const QVector3D cameraUp(-std::sin(cameraYaw_) * std::sin(cameraElevation_),
                                     std::cos(cameraElevation_),
                                     -std::cos(cameraYaw_) * std::sin(cameraElevation_));
            const float speed = std::clamp(cameraDistance() * 0.9f, 4.0f, 120.0f) * dt;
            QVector3D movement;
            if (cameraMoveKeys_.contains(Qt::Key_W)) movement += forward;
            if (cameraMoveKeys_.contains(Qt::Key_S)) movement -= forward;
            if (cameraMoveKeys_.contains(Qt::Key_D)) movement += right;
            if (cameraMoveKeys_.contains(Qt::Key_A)) movement -= right;
            if (cameraMoveKeys_.contains(Qt::Key_E)) movement += cameraUp;
            if (cameraMoveKeys_.contains(Qt::Key_Q)) movement -= cameraUp;
            if (movement.lengthSquared() > 0.0f) cameraTarget_ += movement.normalized() * speed;
            if (!cameraMoveKeys_.isEmpty() || std::abs(targetZoom_ - zoom_) > 0.0005f) update();
        });
        cameraTimer_.start();
    }

    ~SceneViewport() override {
        if (context()) {
            makeCurrent();
            cubeVao_.destroy(); cubeBuffer_.destroy();
            lineVao_.destroy(); lineBuffer_.destroy();
            doneCurrent();
        }
    }

    void setDocument(ATDocument* document) { document_ = document; update(); }
    void setSelectedId(QString id) {
        selectedId_ = std::move(id);
        selectedIds_.clear();
        if (!selectedId_.isEmpty()) selectedIds_.insert(selectedId_.toStdString());
        update();
    }
    void setSelectedIds(const std::set<std::string>& ids, const QString& primary = {}) {
        selectedIds_ = ids;
        selectedId_ = primary;
        if (selectedId_.isEmpty() && !selectedIds_.empty()) selectedId_ = qstr(*selectedIds_.begin());
        update();
    }
    void setSnapSettings(const engine::SnapSettings& settings) { snap_ = settings; }
    void setTerrainBrush(bool enabled, const QString& mode = {}, float radius = 20.0f) {
        if (brushStroke_ && onTerrainStrokeEnd) onTerrainStrokeEnd();
        terrainBrushActive_ = enabled; terrainBrushMode_ = mode; terrainBrushRadius_ = std::clamp(radius, 0.5f, 512.0f);
        brushStroke_ = false; brushCursorValid_ = false; setCursor(enabled ? Qt::CrossCursor : Qt::ArrowCursor); update();
    }
    void setCameraTarget(const QVector3D& target) { cameraTarget_ = target; update(); }
    void setTool(Tool tool) {
        tool_ = tool;
        switch (tool_) {
        case Tool::Move: setCursor(Qt::SizeAllCursor); break;
        case Tool::Rotate: setCursor(Qt::CrossCursor); break;
        case Tool::Scale: setCursor(Qt::SizeFDiagCursor); break;
        default: setCursor(Qt::ArrowCursor); break;
        }
        update();
    }
    std::function<void(const std::string&)> onSelectionChanged;
    std::function<void(const std::vector<std::string>&)> onMultiSelectionChanged;
    std::function<void()> onBeginEdit;
    std::function<void()> onDocumentChanged;
    std::function<void(int, bool)> onPlayKeyChanged;
    std::function<void(float, float)> onTerrainBrushPoint;
    std::function<void()> onTerrainStrokeBegin;
    std::function<void()> onTerrainStrokeEnd;

protected:
    void initializeGL() override {
        initializeOpenGLFunctions();
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glClearColor(0.055f, 0.075f, 0.105f, 1.0f);

        static const char* vertexShader = R"GLSL(#version 330 core
layout(location=0) in vec3 aPosition;
layout(location=1) in vec3 aNormal;
uniform mat4 uMvp;
uniform mat4 uModel;
out vec3 vNormal;
out vec3 vWorldPosition;
void main() {
    vec4 worldPosition = uModel * vec4(aPosition, 1.0);
    gl_Position = uMvp * vec4(aPosition, 1.0);
    vWorldPosition = worldPosition.xyz;
    vNormal = mat3(transpose(inverse(uModel))) * aNormal;
})GLSL";
        static const char* fragmentShader = R"GLSL(#version 330 core
in vec3 vNormal;
in vec3 vWorldPosition;
uniform vec4 uColor;
uniform int uUnlit;
uniform float uMetallic;
uniform float uRoughness;
uniform vec3 uCameraPosition;
out vec4 fragColor;
const float PI = 3.14159265359;
float distributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float ndh = max(dot(N, H), 0.0);
    float denominator = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denominator * denominator, 0.0001);
}
float geometrySchlickGGX(float ndv, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return ndv / max(ndv * (1.0 - k) + k, 0.0001);
}
vec3 fresnelSchlick(float cosTheta, vec3 f0) {
    return f0 + (1.0 - f0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}
void main() {
    vec3 albedo = max(uColor.rgb, vec3(0.0));
    if (uUnlit != 0) { fragColor = vec4(albedo, uColor.a); return; }
    vec3 N = normalize(vNormal);
    vec3 L = normalize(vec3(-0.45, 0.85, 0.35));
    vec3 V = normalize(uCameraPosition - vWorldPosition);
    vec3 H = normalize(V + L);
    float roughness = clamp(uRoughness, 0.04, 1.0);
    float metallic = clamp(uMetallic, 0.0, 1.0);
    float ndl = max(dot(N, L), 0.0);
    float ndv = max(dot(N, V), 0.0);
    vec3 f0 = mix(vec3(0.04), albedo, metallic);
    vec3 F = fresnelSchlick(max(dot(H, V), 0.0), f0);
    float D = distributionGGX(N, H, roughness);
    float G = geometrySchlickGGX(ndv, roughness) * geometrySchlickGGX(ndl, roughness);
    vec3 specular = (D * G * F) / max(4.0 * ndv * ndl, 0.001);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    vec3 ambient = albedo * 0.18;
    vec3 direct = (kD * albedo / PI + specular) * vec3(3.0) * ndl;
    fragColor = vec4(ambient + direct, uColor.a);
})GLSL";
        if (!program_.addShaderFromSourceCode(QOpenGLShader::Vertex, vertexShader) ||
            !program_.addShaderFromSourceCode(QOpenGLShader::Fragment, fragmentShader) ||
            !program_.link()) {
            shaderError_ = program_.log();
            return;
        }

        const auto cube = cubeVertices();
        cubeVao_.create(); cubeVao_.bind();
        cubeBuffer_.create(); cubeBuffer_.bind();
        cubeBuffer_.setUsagePattern(QOpenGLBuffer::StaticDraw);
        cubeBuffer_.allocate(cube.data(), static_cast<int>(cube.size() * sizeof(float)));
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
        cubeBuffer_.release(); cubeVao_.release();

        lineVao_.create(); lineVao_.bind();
        lineBuffer_.create(); lineBuffer_.bind();
        lineBuffer_.setUsagePattern(QOpenGLBuffer::DynamicDraw);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
        lineBuffer_.release(); lineVao_.release();
        glDisable(GL_CULL_FACE);
    }

    void resizeGL(int, int) override { update(); }

    void paintGL() override {
        const qreal dpr = devicePixelRatioF();
        glViewport(0, 0, static_cast<GLsizei>(width() * dpr), static_cast<GLsizei>(height() * dpr));
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (!program_.isLinked()) {
            QPainter painter(this);
            painter.fillRect(rect(), QColor("#111923"));
            painter.setPen(QColor("#ffb4a9"));
            painter.drawText(rect().adjusted(20, 20, -20, -20), Qt::AlignCenter,
                "OpenGL 3.3 viewport could not initialize:\n" + shaderError_);
            return;
        }

        const QMatrix4x4 view = viewMatrix();
        const QMatrix4x4 projection = projectionMatrix();
        const QMatrix4x4 vp = projection * view;
        program_.bind();
        const QVector3D cameraPosition = viewMatrix().inverted().column(3).toVector3D();
        program_.setUniformValue("uCameraPosition", cameraPosition);
        program_.setUniformValue("uUnlit", 1);
        program_.setUniformValue("uModel", QMatrix4x4());
        program_.setUniformValue("uMvp", vp);
        program_.setUniformValue("uColor", QVector4D(0.28f, 0.37f, 0.48f, 0.38f));
        drawGrid();

        if (document_) {
            glEnable(GL_CULL_FACE);
            cubeVao_.bind();
            for (const auto& instance : document_->instances) {
                if (!isRenderable(instance)) continue;
                const QMatrix4x4 model = modelMatrix(instance);
                program_.setUniformValue("uModel", model);
                program_.setUniformValue("uMvp", vp * model);
                program_.setUniformValue("uUnlit", 0);
                program_.setUniformValue("uColor", materialColor(instance));
                program_.setUniformValue("uMetallic", numberProperty(instance, "metallic", 0.0f));
                program_.setUniformValue("uRoughness", numberProperty(instance, "roughness", 0.72f));
                if (instance.class_name == "Terrain" && drawTerrain(instance, vp)) {
                    // Heightfield surfaces are rendered from their serialized grid.
                } else if (instance.class_name == "MeshPart" && drawMeshPart(instance, vp)) {
                    // Imported OBJ mesh was rendered from its source asset data.
                } else {
                    cubeVao_.bind();
                    glDrawArrays(GL_TRIANGLES, 0, 36);
                    cubeVao_.release();
                }
                if (selectedIds_.count(instance.id) != 0) {
                    cubeVao_.bind();
                    program_.setUniformValue("uUnlit", 1);
                    program_.setUniformValue("uColor", QVector4D(1.0f, 0.82f, 0.40f, 1.0f));
                    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
                    glLineWidth(2.0f);
                    glDrawArrays(GL_TRIANGLES, 0, 36);
                    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
                    glLineWidth(1.0f);
                    cubeVao_.release();
                }
            }
            cubeVao_.release();
            drawGizmo(vp);
            glDisable(GL_CULL_FACE);
        }
        program_.release();

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(QColor("#dbe6f2"));
        const QString toolName = tool_ == Tool::Move ? "MOVE" : tool_ == Tool::Rotate ? "ROTATE" :
            tool_ == Tool::Scale ? "SCALE" : "SELECT";
        painter.drawText(QRect(14, 12, width() - 28, 22), Qt::AlignLeft | Qt::AlignVCenter,
            "3D VIEWPORT  •  " + toolName + "  •  Right-drag: orbit   Middle-drag: pan   Wheel: zoom");
        if (terrainBrushActive_ && brushCursorValid_) {
            QPolygonF ring;
            for (int i = 0; i <= 48; ++i) {
                const float angle = static_cast<float>(i) * 6.28318530718f / 48.0f;
                const QVector3D world = brushCursorWorld_ + QVector3D(std::cos(angle) * terrainBrushRadius_, 0.03f,
                                                                      std::sin(angle) * terrainBrushRadius_);
                ring << worldToScreen(world);
            }
            painter.setPen(QPen(QColor("#ffe08a"), 1.5, Qt::DashLine));
            painter.setBrush(QColor(255, 224, 138, 28));
            painter.drawPolygon(ring);
        }
        if (!selectedId_.isEmpty() && document_) {
            if (const Instance* selected = find_instance(*document_, selectedId_.toStdString())) {
                const QPointF label = worldToScreen(QVector3D(selected->transform[12], selected->transform[13] + 1.0f,
                                                                selected->transform[14]));
                painter.setPen(QColor("#ffe08a"));
                painter.drawText(label + QPointF(8, -8), qstr(selected->name));
            }
        }
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::RightButton) { orbiting_ = true; lastMouse_ = event->position(); setCursor(Qt::BlankCursor); event->accept(); return; }
        if (event->button() == Qt::MiddleButton) { panning_ = true; lastMouse_ = event->position(); event->accept(); return; }
        if (event->button() != Qt::LeftButton || !document_) { QOpenGLWidget::mousePressEvent(event); return; }
        const QPointF point = event->position();
        if (terrainBrushActive_) {
            float localX = 0.0f, localZ = 0.0f;
            if (terrainLocalPoint(point, localX, localZ)) {
                brushStroke_ = true;
                if (onTerrainStrokeBegin) onTerrainStrokeBegin();
                applyTerrainBrushPoint(localX, localZ);
            }
            event->accept(); update(); return;
        }
        const engine::Ray ray = screenRay(point);
        if (tool_ == Tool::Move && selectedIds_.count(selectedId_.toStdString()) != 0) {
            activeAxis_ = pickMoveAxis(ray);
            if (activeAxis_ >= 0) {
                dragging_ = true;
                lastMouse_ = point;
                if (onBeginEdit) onBeginEdit();
                update();
                event->accept();
                return;
            }
        }
        activeAxis_ = -1;
        const auto hits = engine::ray_pick(ray, *document_);
        const std::string hit = hits.empty() ? std::string{} : hits.front().instance_id;
        const bool additive = (event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) != 0;
        if (!additive) selectedIds_.clear();
        if (!hit.empty()) {
            if (additive && selectedIds_.count(hit)) {
                selectedIds_.erase(hit);
                selectedId_ = selectedIds_.empty() ? QString{} : qstr(*selectedIds_.begin());
            } else {
                selectedIds_.insert(hit);
                selectedId_ = qstr(hit);
            }
        } else if (!additive) {
            selectedId_.clear();
        }
        std::vector<std::string> selected(selectedIds_.begin(), selectedIds_.end());
        if (onMultiSelectionChanged) onMultiSelectionChanged(selected);
        if (onSelectionChanged) onSelectionChanged(hit);
        dragging_ = !hit.empty() && tool_ != Tool::Select;
        rotationAccumulated_ = 0.0f;
        rotationApplied_ = 0.0f;
        lastMouse_ = point;
        if (dragging_ && onBeginEdit) onBeginEdit();
        update();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        const QPointF now = event->position();
        const QPointF delta = now - lastMouse_;
        if (terrainBrushActive_ && !orbiting_ && !panning_) {
            float localX = 0.0f, localZ = 0.0f;
            brushCursorValid_ = terrainLocalPoint(now, localX, localZ);
            if (brushCursorValid_) {
                const Instance* terrain = findTerrain();
                brushCursorWorld_ = QVector3D(terrain->transform[12] + localX, terrain->transform[13], terrain->transform[14] + localZ);
                if (brushStroke_) applyTerrainBrushPoint(localX, localZ);
            }
            lastMouse_ = now; update(); event->accept(); return;
        }
        if (orbiting_) {
            cameraYaw_ = std::remainder(cameraYaw_ + static_cast<float>(delta.x()) * 0.0065f, 6.28318530718f);
            cameraElevation_ = std::clamp(cameraElevation_ - static_cast<float>(delta.y()) * 0.0055f, 0.06f, 1.50f);
            lastMouse_ = now; update(); return;
        }
        if (panning_) {
            const float unitsPerPixel = cameraDistance() * 0.0018f;
            const QVector3D right(std::cos(cameraYaw_), 0, -std::sin(cameraYaw_));
            const QVector3D cameraUp(-std::sin(cameraYaw_) * std::sin(cameraElevation_),
                                     std::cos(cameraElevation_),
                                     -std::cos(cameraYaw_) * std::sin(cameraElevation_));
            cameraTarget_ += right * static_cast<float>(-delta.x() * unitsPerPixel);
            cameraTarget_ += cameraUp * static_cast<float>(delta.y() * unitsPerPixel);
            lastMouse_ = now; update(); return;
        }
        if (dragging_ && document_) {
            const float unitsPerPixel = cameraDistance() / std::max(300.0f, static_cast<float>(height())) * 1.7f;
            const QVector3D right(std::cos(cameraYaw_), 0, -std::sin(cameraYaw_));
            QVector3D movement = right * static_cast<float>(delta.x() * unitsPerPixel) +
                QVector3D(0, 1, 0) * static_cast<float>(-delta.y() * unitsPerPixel);
            const QVector3D selectionOrigin = selectionPivot();
            if (activeAxis_ >= 0 && !selectedIds_.empty()) {
                {
                    const QVector3D origin = selectionOrigin;
                    const QVector3D axes[3] = {QVector3D(1,0,0), QVector3D(0,1,0), QVector3D(0,0,1)};
                    const QPointF start = worldToScreen(origin);
                    const QPointF end = worldToScreen(origin + axes[activeAxis_] * 3.0f);
                    const QPointF screenAxis = end - start;
                    const qreal length = std::hypot(screenAxis.x(), screenAxis.y());
                    if (length > 1.0) {
                        const qreal projectedPixels = (delta.x() * screenAxis.x() + delta.y() * screenAxis.y()) / length;
                        movement = axes[activeAxis_] * static_cast<float>(projectedPixels * 3.0 / length);
                    }
                }
            }
            float radians = static_cast<float>(delta.x()) * 0.01f;
            if (tool_ == Tool::Rotate && snap_.enabled) {
                rotationAccumulated_ += radians;
                const float step = std::max(0.001f, snap_.rotate_degrees * 0.017453292519943295f);
                const float snapped = std::round(rotationAccumulated_ / step) * step;
                radians = snapped - rotationApplied_;
                rotationApplied_ = snapped;
            }
            const float factor = std::clamp(std::exp(static_cast<float>(-delta.y()) * 0.008f), 0.5f, 2.0f);
            bool changed = false;
            for (auto& instance : document_->instances) {
                if (!selectedIds_.count(instance.id)) continue;
                if (tool_ == Tool::Move) {
                    instance.transform[12] += movement.x();
                    instance.transform[13] += movement.y();
                    instance.transform[14] += movement.z();
                    if (snap_.enabled) {
                        instance.transform[12] = engine::snap_value(instance.transform[12], snap_.move);
                        instance.transform[13] = engine::snap_value(instance.transform[13], snap_.move);
                        instance.transform[14] = engine::snap_value(instance.transform[14], snap_.move);
                    }
                } else if (tool_ == Tool::Rotate) {
                    const float c = std::cos(radians), sn = std::sin(radians);
                    const float px = instance.transform[12] - selectionOrigin.x();
                    const float pz = instance.transform[14] - selectionOrigin.z();
                    instance.transform[12] = selectionOrigin.x() + px * c + pz * sn;
                    instance.transform[14] = selectionOrigin.z() - px * sn + pz * c;
                    const float m0 = instance.transform[0], m2 = instance.transform[2];
                    const float m8 = instance.transform[8], m10 = instance.transform[10];
                    instance.transform[0] = m0 * c + m2 * sn;
                    instance.transform[2] = -m0 * sn + m2 * c;
                    instance.transform[8] = m8 * c + m10 * sn;
                    instance.transform[10] = -m8 * sn + m10 * c;
                } else if (tool_ == Tool::Scale) {
                    instance.transform[12] = selectionOrigin.x() + (instance.transform[12] - selectionOrigin.x()) * factor;
                    instance.transform[13] = selectionOrigin.y() + (instance.transform[13] - selectionOrigin.y()) * factor;
                    instance.transform[14] = selectionOrigin.z() + (instance.transform[14] - selectionOrigin.z()) * factor;
                    QStringList size = parseVector(qstr(instance.properties.count("size") ? instance.properties.at("size") : "4,1,2"));
                    if (size.size() < 3) size = {"4", "1", "2"};
                    QStringList next;
                    for (const QString& component : size) {
                        float value = std::clamp(component.toFloat() * factor, 0.1f, 1000.0f);
                        if (snap_.enabled) value = std::max(0.1f, engine::snap_value(value, snap_.scale));
                        next.push_back(QString::number(value, 'f', 2));
                    }
                    instance.properties["size"] = utf8(next[0] + "," + next[1] + "," + next[2]);
                }
                instance.properties_json.clear();
                changed = true;
            }
            if (changed && onDocumentChanged) onDocumentChanged();
            lastMouse_ = now; update(); return;
        }
        QOpenGLWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) {
            dragging_ = false; activeAxis_ = -1;
            if (brushStroke_) { brushStroke_ = false; if (onTerrainStrokeEnd) onTerrainStrokeEnd(); }
        }
        if (event->button() == Qt::RightButton) { orbiting_ = false; unsetCursor(); }
        if (event->button() == Qt::MiddleButton) panning_ = false;
        QOpenGLWidget::mouseReleaseEvent(event);
    }

    void wheelEvent(QWheelEvent* event) override {
        const float notches = static_cast<float>(event->angleDelta().y()) / 120.0f;
        targetZoom_ = std::clamp(targetZoom_ * std::pow(1.12f, notches), 0.12f, 12.0f);
        event->accept();
    }

    void keyPressEvent(QKeyEvent* event) override {
        const int key = event->key();
        if ((event->modifiers() & Qt::AltModifier) &&
            (key == Qt::Key_W || key == Qt::Key_A || key == Qt::Key_S || key == Qt::Key_D ||
             key == Qt::Key_Q || key == Qt::Key_E)) {
            cameraMoveKeys_.insert(key); event->accept(); return;
        }
        if (key == Qt::Key_F && !selectedIds_.empty()) {
            cameraTarget_ = selectionPivot();
            targetZoom_ = std::clamp(42.0f / std::max(3.0f, cameraDistance() * 0.65f), 0.12f, 12.0f);
            event->accept(); update(); return;
        }
        if (event->key() == Qt::Key_1) setTool(Tool::Select);
        else if (event->key() == Qt::Key_2) setTool(Tool::Move);
        else if (event->key() == Qt::Key_3) setTool(Tool::Rotate);
        else if (event->key() == Qt::Key_4) setTool(Tool::Scale);
        else if (event->key() == Qt::Key_W || event->key() == Qt::Key_A ||
                 event->key() == Qt::Key_S || event->key() == Qt::Key_D ||
                 event->key() == Qt::Key_Space || event->key() == Qt::Key_Shift || event->key() == Qt::Key_H || event->key() == Qt::Key_R) {
            if (!event->isAutoRepeat() && onPlayKeyChanged) onPlayKeyChanged(event->key(), true);
            event->accept();
        } else QOpenGLWidget::keyPressEvent(event);
    }

    void keyReleaseEvent(QKeyEvent* event) override {
        if (cameraMoveKeys_.remove(event->key())) { event->accept(); return; }
        if (event->key() == Qt::Key_W || event->key() == Qt::Key_A ||
            event->key() == Qt::Key_S || event->key() == Qt::Key_D ||
            event->key() == Qt::Key_Space || event->key() == Qt::Key_Shift || event->key() == Qt::Key_H ||
            event->key() == Qt::Key_R) {
            if (onPlayKeyChanged) onPlayKeyChanged(event->key(), false);
            event->accept();
        } else QOpenGLWidget::keyReleaseEvent(event);
    }

    void focusOutEvent(QFocusEvent* event) override {
        cameraMoveKeys_.clear();
        if (onPlayKeyChanged) {
            for (const int key : {Qt::Key_W, Qt::Key_A, Qt::Key_S, Qt::Key_D,
                                  Qt::Key_Space, Qt::Key_Shift, Qt::Key_H, Qt::Key_R})
                onPlayKeyChanged(key, false);
        }
        QOpenGLWidget::focusOutEvent(event);
    }

private:
    const Instance* findTerrain() const {
        if (!document_) return nullptr;
        if (!selectedId_.isEmpty()) {
            const Instance* selected = find_instance(*document_, selectedId_.toStdString());
            if (selected && selected->class_name == "Terrain") return selected;
        }
        for (const auto& instance : document_->instances) if (instance.class_name == "Terrain") return &instance;
        return nullptr;
    }

    bool terrainLocalPoint(const QPointF& point, float& localX, float& localZ) const {
        const Instance* terrain = findTerrain();
        if (!terrain) return false;
        const engine::Ray ray = screenRay(point);
        if (!std::isfinite(ray.direction.y) || std::abs(ray.direction.y) < 1e-6f) return false;
        const float t = (terrain->transform[13] - ray.origin.y) / ray.direction.y;
        if (!std::isfinite(t) || t < 0.0f) return false;
        const float worldX = ray.origin.x + ray.direction.x * t;
        const float worldZ = ray.origin.z + ray.direction.z * t;
        localX = worldX - terrain->transform[12]; localZ = worldZ - terrain->transform[14];
        return std::isfinite(localX) && std::isfinite(localZ);
    }

    void applyTerrainBrushPoint(float localX, float localZ) {
        if (onTerrainBrushPoint) onTerrainBrushPoint(localX, localZ);
    }

    static bool isRenderable(const Instance& instance) {
        const auto hidden = instance.properties.find("render");
        if (hidden != instance.properties.end() && hidden->second == "false") return false;
        return instance.class_name == "Part" || instance.class_name == "MeshPart" ||
               instance.class_name == "SpawnLocation" || instance.class_name == "Terrain";
    }

    static std::vector<float> cubeVertices() {
        // 36 non-indexed triangle vertices; each vertex is position.xyz + normal.xyz.
        static const float cube[] = {
            // front
            -1,-1, 1, 0,0,1,  1,-1, 1, 0,0,1,  1, 1, 1, 0,0,1,
            -1,-1, 1, 0,0,1,  1, 1, 1, 0,0,1, -1, 1, 1, 0,0,1,
            // back
             1,-1,-1, 0,0,-1, -1,-1,-1, 0,0,-1, -1,1,-1, 0,0,-1,
             1,-1,-1, 0,0,-1, -1,1,-1, 0,0,-1, 1,1,-1, 0,0,-1,
            // left
            -1,-1,-1, -1,0,0, -1,-1, 1, -1,0,0, -1,1, 1, -1,0,0,
            -1,-1,-1, -1,0,0, -1,1, 1, -1,0,0, -1,1,-1, -1,0,0,
            // right
             1,-1, 1, 1,0,0, 1,-1,-1, 1,0,0, 1,1,-1, 1,0,0,
             1,-1, 1, 1,0,0, 1,1,-1, 1,0,0, 1,1, 1, 1,0,0,
            // top
            -1,1, 1, 0,1,0, 1,1, 1, 0,1,0, 1,1,-1, 0,1,0,
            -1,1, 1, 0,1,0, 1,1,-1, 0,1,0, -1,1,-1, 0,1,0,
            // bottom
            -1,-1,-1, 0,-1,0, 1,-1,-1, 0,-1,0, 1,-1,1, 0,-1,0,
            -1,-1,-1, 0,-1,0, 1,-1,1, 0,-1,0, -1,-1,1, 0,-1,0
        };
        return std::vector<float>(std::begin(cube), std::end(cube));
    }

    int pickMoveAxis(const engine::Ray& inputRay) const {
        if (!document_ || selectedIds_.empty()) return -1;
        const QVector3D origin = selectionPivot();
        const engine::Ray ray = inputRay;
        const QVector3D rayOrigin(ray.origin.x, ray.origin.y, ray.origin.z);
        const QVector3D rayDirection(ray.direction.x, ray.direction.y, ray.direction.z);
        const QVector3D axes[3] = {QVector3D(1,0,0), QVector3D(0,1,0), QVector3D(0,0,1)};
        int bestAxis = -1;
        float bestDistance = 0.32f;
        for (int axis = 0; axis < 3; ++axis) {
            const QVector3D segment = axes[axis] * 3.0f;
            const QVector3D w = rayOrigin - origin;
            const float a = QVector3D::dotProduct(rayDirection, rayDirection);
            const float b = QVector3D::dotProduct(rayDirection, segment);
            const float c = QVector3D::dotProduct(segment, segment);
            const float d = QVector3D::dotProduct(rayDirection, w);
            const float e = QVector3D::dotProduct(segment, w);
            const float denominator = a * c - b * b;
            if (std::abs(denominator) < 1e-6f) continue;
            float rayT = (b * e - c * d) / denominator;
            float segmentT = (a * e - b * d) / denominator;
            rayT = std::max(0.0f, rayT);
            segmentT = std::clamp(segmentT, 0.0f, 1.0f);
            const QVector3D delta = (rayOrigin + rayDirection * rayT) - (origin + segment * segmentT);
            const float distance = delta.length();
            if (distance < bestDistance) { bestDistance = distance; bestAxis = axis; }
        }
        return bestAxis;
    }

    engine::Ray screenRay(const QPointF& point) const {
        const float nx = 2.0f * static_cast<float>(point.x()) / std::max(1, width()) - 1.0f;
        const float ny = 1.0f - 2.0f * static_cast<float>(point.y()) / std::max(1, height());
        bool invertible = false;
        const QMatrix4x4 inverse = (projectionMatrix() * viewMatrix()).inverted(&invertible);
        if (!invertible) return {};
        QVector4D nearPoint = inverse * QVector4D(nx, ny, -1.0f, 1.0f);
        QVector4D farPoint = inverse * QVector4D(nx, ny, 1.0f, 1.0f);
        if (std::abs(nearPoint.w()) < 1e-7f || std::abs(farPoint.w()) < 1e-7f) return {};
        const QVector3D origin = nearPoint.toVector3DAffine();
        const QVector3D direction = (farPoint.toVector3DAffine() - origin).normalized();
        return {{origin.x(), origin.y(), origin.z()}, {direction.x(), direction.y(), direction.z()}};
    }

    static float numberProperty(const Instance& instance, const char* name, float fallback) {
        const auto it = instance.properties.find(name);
        if (it == instance.properties.end()) return fallback;
        bool ok = false;
        const float value = QString::fromStdString(it->second).toFloat(&ok);
        return ok && std::isfinite(value) ? value : fallback;
    }

    bool drawTerrain(const Instance& instance, const QMatrix4x4& vp) {
        engine::TerrainGrid terrain;
        std::string error;
        if (!engine::TerrainGrid::from_instance(instance, terrain, error)) return false;
        std::map<std::string, std::vector<float>> materialBatches;
        const float halfX = float(terrain.width() - 1) * terrain.cell_size() * 0.5f;
        const float halfZ = float(terrain.depth() - 1) * terrain.cell_size() * 0.5f;
        const float originX = instance.transform[12], originY = instance.transform[13], originZ = instance.transform[14];
        auto point = [&](std::size_t x, std::size_t z) {
            return QVector3D(originX + float(x) * terrain.cell_size() - halfX,
                originY + terrain.height(x, z), originZ + float(z) * terrain.cell_size() - halfZ);
        };
        auto normal = [&](std::size_t x, std::size_t z) {
            const std::size_t xl = x > 0 ? x - 1 : x;
            const std::size_t xr = std::min(x + 1, terrain.width() - 1);
            const std::size_t zd = z > 0 ? z - 1 : z;
            const std::size_t zu = std::min(z + 1, terrain.depth() - 1);
            const QVector3D dx = point(xr, z) - point(xl, z);
            const QVector3D dz = point(x, zu) - point(x, zd);
            return QVector3D::crossProduct(dz, dx).normalized();
        };
        auto addVertex = [](std::vector<float>& batch, const QVector3D& p, const QVector3D& n) {
            batch.insert(batch.end(), {p.x(), p.y(), p.z(), n.x(), n.y(), n.z()});
        };
        for (std::size_t z = 0; z + 1 < terrain.depth(); ++z) {
            for (std::size_t x = 0; x + 1 < terrain.width(); ++x) {
                auto& vertices = materialBatches[terrain.material(x, z)];
                const QVector3D p00 = point(x, z), p10 = point(x + 1, z);
                const QVector3D p01 = point(x, z + 1), p11 = point(x + 1, z + 1);
                addVertex(vertices, p00, normal(x, z)); addVertex(vertices, p01, normal(x, z + 1)); addVertex(vertices, p10, normal(x + 1, z));
                addVertex(vertices, p10, normal(x + 1, z)); addVertex(vertices, p01, normal(x, z + 1)); addVertex(vertices, p11, normal(x + 1, z + 1));
            }
        }
        lineVao_.bind(); lineBuffer_.bind();
        program_.setUniformValue("uModel", QMatrix4x4());
        program_.setUniformValue("uMvp", vp);
        for (const auto& batch : materialBatches) {
            const QString materialName = qstr(batch.first).toLower();
            QColor color = materialName == "grass" ? QColor("#668c54") :
                materialName == "sand" ? QColor("#c7b27a") :
                materialName == "rock" ? QColor("#777d83") :
                materialName == "snow" ? QColor("#e5edf2") :
                materialName == "mud" ? QColor("#72543c") : QColor("#92979d");
            program_.setUniformValue("uColor", QVector4D(color.redF(), color.greenF(), color.blueF(), 1.0f));
            lineBuffer_.allocate(batch.second.data(), static_cast<int>(batch.second.size() * sizeof(float)));
            glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(batch.second.size() / 6));
        }
        lineBuffer_.release(); lineVao_.release();
        return true;
    }

    bool drawMeshPart(const Instance& instance, const QMatrix4x4& vp) {
        const auto encoded = instance.properties.find("mesh_data_b64");
        if (encoded == instance.properties.end() || encoded->second.empty()) return false;
        const auto format = instance.properties.find("mesh_format");
        const std::string formatName = format == instance.properties.end() ? "WavefrontOBJ" : format->second;
        auto sourceIt = meshSources_.find(instance.id);
        if (sourceIt == meshSources_.end() || sourceIt->second != encoded->second) {
            const QByteArray bytes = QByteArray::fromBase64(QByteArray::fromStdString(encoded->second));
            engine::MeshData mesh;
            std::string error;
            const std::string meshSource(bytes.constData(), static_cast<std::size_t>(bytes.size()));
            bool parsed = false;
            if (formatName == "GLB") parsed = engine::parse_glb(meshSource, mesh, error);
            else if (formatName == "STL") parsed = engine::parse_stl(meshSource, mesh, error);
            else if (formatName == "PLY") parsed = engine::parse_ply_ascii(meshSource, mesh, error);
            else parsed = engine::parse_obj(meshSource, mesh, error);
            if (!parsed) {
                meshCache_.erase(instance.id);
                meshSources_.erase(instance.id);
                return false;
            }
            meshCache_[instance.id] = std::move(mesh);
            meshSources_[instance.id] = encoded->second;
        }
        const auto found = meshCache_.find(instance.id);
        if (found == meshCache_.end()) return false;
        const auto& mesh = found->second;
        std::vector<engine::MeshPrimitive> primitives = mesh.primitives;
        if (primitives.empty()) primitives.push_back({0u, static_cast<std::uint32_t>(mesh.indices.size()), 0u});
        if (mesh.indices.empty()) return false;
        const QMatrix4x4 model = modelMatrix(instance);
        lineVao_.bind(); lineBuffer_.bind();
        program_.setUniformValue("uModel", model);
        program_.setUniformValue("uMvp", vp * model);
        for (const auto& primitive : primitives) {
            if (primitive.first_index > mesh.indices.size() || primitive.index_count > mesh.indices.size() - primitive.first_index) continue;
            const engine::MeshMaterial* glbMaterial = primitive.material_index < mesh.materials.size()
                ? &mesh.materials[primitive.material_index] : nullptr;
            if (glbMaterial && formatName == "GLB") {
                program_.setUniformValue("uColor", QVector4D(glbMaterial->base_color[0], glbMaterial->base_color[1],
                    glbMaterial->base_color[2], glbMaterial->base_color[3]));
                program_.setUniformValue("uMetallic", glbMaterial->metallic);
                program_.setUniformValue("uRoughness", glbMaterial->roughness);
            } else {
                program_.setUniformValue("uColor", materialColor(instance));
                program_.setUniformValue("uMetallic", numberProperty(instance, "metallic", 0.0f));
                program_.setUniformValue("uRoughness", numberProperty(instance, "roughness", 0.72f));
            }
            std::vector<float> vertices;
            vertices.reserve(static_cast<std::size_t>(primitive.index_count) * 6u);
            const std::size_t end = static_cast<std::size_t>(primitive.first_index) + primitive.index_count;
            for (std::size_t i = primitive.first_index; i < end; ++i) {
                const std::uint32_t vertexIndex = mesh.indices[i];
                if (vertexIndex >= mesh.vertices.size()) continue;
                const auto& vertex = mesh.vertices[vertexIndex];
                vertices.insert(vertices.end(), {vertex.position[0], vertex.position[1], vertex.position[2],
                    vertex.normal[0], vertex.normal[1], vertex.normal[2]});
            }
            if (!vertices.empty()) {
                lineBuffer_.allocate(vertices.data(), static_cast<int>(vertices.size() * sizeof(float)));
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size() / 6));
            }
        }
        lineBuffer_.release(); lineVao_.release();
        return true;
    }

    QMatrix4x4 viewMatrix() const {
        const float distance = cameraDistance();
        const float horizontal = std::cos(cameraElevation_) * distance;
        const QVector3D eye = cameraTarget_ + QVector3D(std::sin(cameraYaw_) * horizontal,
            std::sin(cameraElevation_) * distance, std::cos(cameraYaw_) * horizontal);
        QMatrix4x4 view;
        view.lookAt(eye, cameraTarget_, QVector3D(0, 1, 0));
        return view;
    }

    QMatrix4x4 projectionMatrix() const {
        QMatrix4x4 projection;
        projection.perspective(45.0f, static_cast<float>(std::max(1, width())) /
            static_cast<float>(std::max(1, height())), 0.05f, 20000.0f);
        return projection;
    }

    float cameraDistance() const { return 42.0f / zoom_; }

    QPointF worldToScreen(const QVector3D& point) const {
        const QVector4D clip = projectionMatrix() * viewMatrix() * QVector4D(point, 1.0f);
        if (std::abs(clip.w()) < 1e-5f) return QPointF(-10000, -10000);
        const QVector3D ndc = clip.toVector3DAffine();
        return QPointF((ndc.x() * 0.5f + 0.5f) * width(), (1.0f - (ndc.y() * 0.5f + 0.5f)) * height());
    }

    QMatrix4x4 modelMatrix(const Instance& instance) const {
        QMatrix4x4 model;
        // Instance transforms use a column-major 4x4 array (translation at 12..14).
        for (int column = 0; column < 4; ++column)
            for (int row = 0; row < 4; ++row)
                model(row, column) = instance.transform[column * 4 + row];
        const QStringList dimensions = parseVector(qstr(instance.properties.count("size") ? instance.properties.at("size") : "4,1,2"));
        const float sx = dimensions.size() > 0 ? std::clamp(std::abs(dimensions[0].toFloat()), 0.1f, 1000.0f) : 4.0f;
        const float sy = dimensions.size() > 1 ? std::clamp(std::abs(dimensions[1].toFloat()), 0.1f, 1000.0f) : 1.0f;
        const float sz = dimensions.size() > 2 ? std::clamp(std::abs(dimensions[2].toFloat()), 0.1f, 1000.0f) : 2.0f;
        model.scale(sx * 0.5f, sy * 0.5f, sz * 0.5f);
        return model;
    }

    QVector4D materialColor(const Instance& instance) const {
        QColor color("#5b9bd5");
        const auto material = instance.properties.find("material");
        if (material != instance.properties.end()) {
            const QString name = qstr(material->second).toLower();
            if (name == "grass") color = QColor("#668c54");
            else if (name == "wood") color = QColor("#9a7046");
            else if (name == "metal") color = QColor("#9da8b4");
            else if (name == "concrete") color = QColor("#92979d");
            else if (name == "glass") color = QColor(120, 190, 225, 125);
            else if (name == "neon") color = QColor("#69d9d4");
            else if (name == "fabric") color = QColor("#9a7eaa");
        }
        const auto custom = instance.properties.find("color");
        if (custom != instance.properties.end()) {
            const QColor parsed(qstr(custom->second));
            if (parsed.isValid()) color = parsed;
        }
        return QVector4D(color.redF(), color.greenF(), color.blueF(), color.alphaF());
    }

    void drawGrid() {
        std::vector<float> vertices;
        vertices.reserve(49 * 4 * 6);
        const auto add = [&vertices](float x, float y, float z) {
            vertices.insert(vertices.end(), {x, y, z, 0.0f, 1.0f, 0.0f});
        };
        for (int i = -24; i <= 24; ++i) {
            add(static_cast<float>(i), 0, -24); add(static_cast<float>(i), 0, 24);
            add(-24, 0, static_cast<float>(i)); add(24, 0, static_cast<float>(i));
        }
        lineVao_.bind(); lineBuffer_.bind();
        lineBuffer_.allocate(vertices.data(), static_cast<int>(vertices.size() * sizeof(float)));
        program_.setUniformValue("uUnlit", 1);
        program_.setUniformValue("uColor", QVector4D(0.31f, 0.39f, 0.49f, 0.32f));
        glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(vertices.size() / 6));
        lineBuffer_.release(); lineVao_.release();

        const std::vector<float> axes = {
            0,0,0,0,0,0, 8,0,0,0,0,0,
            0,0,0,0,0,0, 0,8,0,0,0,0,
            0,0,0,0,0,0, 0,0,8,0,0,0
        };
        drawLines(axes, {0.85f, 0.38f, 0.34f, 1.0f}, vpUniformPlaceholder());
    }

    // Draws dynamic line vertices in world coordinates with the supplied view-projection matrix.
    void drawLines(const std::vector<float>& vertices, const QVector4D& color, const QMatrix4x4& vp) {
        if (vertices.empty()) return;
        lineVao_.bind(); lineBuffer_.bind();
        lineBuffer_.allocate(vertices.data(), static_cast<int>(vertices.size() * sizeof(float)));
        program_.setUniformValue("uModel", QMatrix4x4());
        program_.setUniformValue("uMvp", vp);
        program_.setUniformValue("uUnlit", 1);
        program_.setUniformValue("uColor", color);
        glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(vertices.size() / 6));
        lineBuffer_.release(); lineVao_.release();
    }

    QMatrix4x4 vpUniformPlaceholder() const { return projectionMatrix() * viewMatrix(); }

    QVector3D selectionPivot() const {
        if (!document_ || selectedIds_.empty()) return {};
        for (const auto& instance : document_->instances) {
            if (!selectedIds_.count(instance.id)) continue;
            const auto custom = instance.properties.find("custom_pivot");
            if (custom == instance.properties.end()) continue;
            const QStringList values = parseVector(qstr(custom->second));
            if (values.size() >= 3) return {values[0].toFloat(), values[1].toFloat(), values[2].toFloat()};
        }
        QVector3D center; int count = 0;
        for (const auto& instance : document_->instances) if (selectedIds_.count(instance.id)) {
            center += QVector3D(instance.transform[12], instance.transform[13], instance.transform[14]); ++count;
        }
        return count > 0 ? center / static_cast<float>(count) : QVector3D{};
    }

    void drawGizmo(const QMatrix4x4& vp) {
        if (selectedIds_.empty() || !document_) return;
        const QVector3D origin = selectionPivot();
        const float x = origin.x(), y = origin.y(), z = origin.z();
        const std::vector<float> xAxis = {x,y,z,0,0,0, x+3,y,z,0,0,0};
        const std::vector<float> yAxis = {x,y,z,0,0,0, x,y+3,z,0,0,0};
        const std::vector<float> zAxis = {x,y,z,0,0,0, x,y,z+3,0,0,0};
        drawLines(xAxis, {0.90f,0.35f,0.34f,1}, vp);
        drawLines(yAxis, {0.35f,0.82f,0.53f,1}, vp);
        drawLines(zAxis, {0.40f,0.61f,0.92f,1}, vp);
    }

    QOpenGLShaderProgram program_;
    QOpenGLVertexArrayObject cubeVao_;
    QOpenGLBuffer cubeBuffer_;
    QOpenGLVertexArrayObject lineVao_;
    QOpenGLBuffer lineBuffer_;
    QString shaderError_;
    ATDocument* document_ = nullptr;
    QString selectedId_;
    std::set<std::string> selectedIds_;
    std::map<std::string, engine::MeshData> meshCache_;
    std::map<std::string, std::string> meshSources_;
    engine::SnapSettings snap_{};
    bool terrainBrushActive_ = false;
    bool brushStroke_ = false;
    bool brushCursorValid_ = false;
    QString terrainBrushMode_;
    float terrainBrushRadius_ = 20.0f;
    QVector3D brushCursorWorld_;
    float rotationAccumulated_ = 0.0f;
    float rotationApplied_ = 0.0f;
    int activeAxis_ = -1;
    Tool tool_ = Tool::Select;
    bool dragging_ = false;
    bool orbiting_ = false;
    bool panning_ = false;
    float zoom_ = 1.0f;
    float targetZoom_ = 1.0f;
    float cameraYaw_ = 0.75f;
    float cameraElevation_ = 0.68f;
    QVector3D cameraTarget_{0, 0, 0};
    QPointF lastMouse_;
    QSet<int> cameraMoveKeys_;
    QTimer cameraTimer_;
};

StudioWindow::~StudioWindow() {
    stopStudioPresenceTracking(true);
    if (playing_) stopPlay();
    if (localServerProcess_ && localServerProcess_->state() != QProcess::NotRunning) {
        localServerProcess_->terminate();
        if (!localServerProcess_->waitForFinished(1500)) localServerProcess_->kill();
    }
}

StudioWindow::StudioWindow(QWidget* parent) : QMainWindow(parent) {
    document_ = make_default_document();
    apiBase_ = apiBaseUrl();
    playTimer_ = new QTimer(this);
    playTimer_->setInterval(16);
    connect(playTimer_, &QTimer::timeout, this, [this]() { stepPlay(); });
    presenceHeartbeatTimer_ = new QTimer(this);
    presenceHeartbeatTimer_->setInterval(15000);
    connect(presenceHeartbeatTimer_, &QTimer::timeout, this, [this]() { heartbeatStudioPresence(); });
    buildUi();
    buildActions();
    const QString recoveryDirectory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/recovery";
    recoveryStore_ = std::make_unique<platform::ProjectRecoveryStore>(nativePath(recoveryDirectory));
    ATDocument recoveredDocument;
    std::string recoveryPath, recoveryError;
    if (recoveryStore_->load("active-session", recoveredDocument, recoveryPath, recoveryError)) {
        const auto answer = QMessageBox::question(this, "Recover previous session",
            "AltoriaPlay Studio found an autosaved project from an earlier session. Recover it?",
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (answer == QMessageBox::Yes) {
            setDocument(std::move(recoveredDocument));
            dirty_ = true;
            autoSaveNow();
            appendOutput("Recovered the most recent autosaved Studio session.");
        } else {
            recoveryStore_->clear("active-session", recoveryError);
        }
    }
    autoSaveTimer_ = new QTimer(this);
    autoSaveTimer_->setInterval(30000);
    connect(autoSaveTimer_, &QTimer::timeout, this, [this]() { autoSaveNow(); });
    autoSaveTimer_->start();
    refreshExplorer();
    if (auto* workspace = find_service(document_, "Workspace")) selectedId_ = qstr(workspace->id);
    refreshExplorer();
    refreshProperties();
    refreshViewport();
    setWindowTitle("AltoriaPlay Studio — Untitled Place");
    resize(1440, 900);

    // Resume the saved account automatically when Studio opens. Presence must
    // follow the lifetime of the editor, not only the moment of manual login.
    QTimer::singleShot(0, this, [this]() { restoreSavedPlatformSession(); });
}

void StudioWindow::buildUi() {
    setDockNestingEnabled(true);
    setStyleSheet(R"(
        QMainWindow, QDockWidget::widget { background: #18212d; color: #e6edf6; }
        QMenuBar, QMenu, QToolBar { background: #202c3b; color: #edf3fa; border: 0; }
        QMenu::item:selected { background: #365879; }
        QToolButton { color: #edf3fa; padding: 5px 8px; }
        QToolButton:hover { background: #344a61; }
        QTreeWidget, QTableWidget, QPlainTextEdit { background: #111923; color: #e4ebf3; border: 1px solid #334455; selection-background-color: #315a7d; }
        QHeaderView::section { background: #243346; color: #dce6f1; padding: 5px; border: 0; }
        QDockWidget::title { background: #253447; color: #edf3fa; padding: 7px; }
        QStatusBar { background: #202c3b; color: #aebed1; }
        QPushButton { background: #315f85; color: white; border: 0; padding: 7px 12px; border-radius: 3px; }
        QPushButton:hover { background: #3e78a7; }
    )");

    viewport_ = new SceneViewport(this);
    viewport_->setDocument(&document_);
    setCentralWidget(viewport_);

    auto* corePlayerListShortcut = new QShortcut(QKeySequence(Qt::Key_Tab), this);
    corePlayerListShortcut->setContext(Qt::WindowShortcut);
    connect(corePlayerListShortcut, &QShortcut::activated, this, [this]() {
        if (!playing_ || QApplication::activeModalWidget() || (coreEscapeDialog_ && coreEscapeDialog_->isVisible())) return;
        toggleCorePlayerList();
    });
    auto* coreEscapeShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    coreEscapeShortcut->setContext(Qt::WindowShortcut);
    connect(coreEscapeShortcut, &QShortcut::activated, this, [this]() {
        if (!playing_ || QApplication::activeModalWidget()) return;
        toggleCoreEscapeMenu();
    });
    viewport_->onMultiSelectionChanged = [this](const std::vector<std::string>& ids) {
        selectedIds_.clear();
        selectedIds_.insert(ids.begin(), ids.end());
        if (selectedIds_.empty()) selectedId_.clear();
        else if (!selectedIds_.count(selectedId_.toStdString())) selectedId_ = qstr(*selectedIds_.begin());
    };
    viewport_->onSelectionChanged = [this](const std::string& id) {
        if (!id.empty() && selectedIds_.count(id)) selectedId_ = qstr(id);
        else selectedId_ = selectedIds_.empty() ? QString{} : qstr(*selectedIds_.begin());
        refreshExplorer();
        selectionChanged();
    };
    viewport_->onBeginEdit = [this]() { pushUndoState(); };
    viewport_->onDocumentChanged = [this]() { dirty_ = true; refreshProperties(); updateWindowTitle(); };
    viewport_->onTerrainStrokeBegin = [this]() {
        if (playing_) return;
        pushUndoState(); terrainStrokeChanged_ = false;
    };
    viewport_->onTerrainBrushPoint = [this](float localX, float localZ) {
        if (!playing_) applyTerrainBrushPoint(localX, localZ);
    };
    viewport_->onTerrainStrokeEnd = [this]() {
        if (terrainStrokeChanged_) {
            dirty_ = true; refreshProperties(); refreshViewport(); updateWindowTitle();
            appendOutput(QString("Completed terrain %1 brush stroke.").arg(terrainBrushMode_));
        } else if (!undoStack_.empty()) {
            undoStack_.pop_back();
        }
        terrainStrokeChanged_ = false;
    };
    viewport_->onPlayKeyChanged = [this](int key, bool pressed) {
        if (!playing_) return;
        if (key == Qt::Key_H && pressed) {
            auto controllerIt = playCharacters_.end();
            for (const auto& player : document_.instances) {
                if (player.class_name != "Player") continue;
                const auto local = player.properties.find("local_player");
                const auto character = player.properties.find("character_id");
                if (local != player.properties.end() && local->second == "true" && character != player.properties.end()) {
                    controllerIt = playCharacters_.find(character->second);
                    break;
                }
            }
            if (controllerIt == playCharacters_.end() && !playCharacters_.empty()) controllerIt = playCharacters_.begin();
            if (controllerIt != playCharacters_.end()) {
                controllerIt->second.take_damage(25.0f);
                refreshCoreHealth();
                appendOutput("Debug damage applied to the local playtest character (H: 25 damage).");
            }
            return;
        }
        if (key == Qt::Key_R && pressed) {
            resetCoreCharacter();
            return;
        }
        if (pressed) pressedPlayKeys_.insert(key);
        else pressedPlayKeys_.erase(key);
    };

    explorerDock_ = new QDockWidget("Explorer", this);
    explorerDock_->setObjectName("ExplorerDock");
    explorer_ = new QTreeWidget(explorerDock_);
    explorer_->setHeaderLabel("DataModel");
    explorer_->setIndentation(18);
    explorer_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    explorerDock_->setWidget(explorer_);
    addDockWidget(Qt::LeftDockWidgetArea, explorerDock_);
    connect(explorer_, &QTreeWidget::itemSelectionChanged, this, [this]() {
        selectedIds_.clear();
        for (QTreeWidgetItem* item : explorer_->selectedItems()) {
            const QString id = item->data(0, Qt::UserRole).toString();
            if (!id.isEmpty()) selectedIds_.insert(id.toStdString());
        }
        QTreeWidgetItem* current = explorer_->currentItem();
        selectedId_ = current ? current->data(0, Qt::UserRole).toString() : QString{};
        if (viewport_) viewport_->setSelectedIds(selectedIds_, selectedId_);
        selectionChanged();
    });

    propertiesDock_ = new QDockWidget("Properties", this);
    propertiesDock_->setObjectName("PropertiesDock");
    properties_ = new QTableWidget(0, 2, propertiesDock_);
    properties_->setHorizontalHeaderLabels({"Property", "Value"});
    properties_->horizontalHeader()->setStretchLastSection(true);
    properties_->verticalHeader()->setVisible(false);
    properties_->setSelectionBehavior(QAbstractItemView::SelectRows);
    properties_->setAlternatingRowColors(true);
    propertiesDock_->setWidget(properties_);
    addDockWidget(Qt::RightDockWidgetArea, propertiesDock_);
    connect(properties_, &QTableWidget::cellChanged, this, [this](int row, int column) { propertyChanged(row, column); });

    scriptDock_ = new QDockWidget("Luau Script Editor", this);
    scriptDock_->setObjectName("LuauScriptDock");
    auto* scriptContent = new QWidget(scriptDock_);
    auto* scriptLayout = new QVBoxLayout(scriptContent);
    scriptLayout->setContentsMargins(5, 5, 5, 5);
    auto* scriptToolbar = new QWidget(scriptContent);
    auto* scriptToolbarLayout = new QHBoxLayout(scriptToolbar);
    scriptToolbarLayout->setContentsMargins(0, 0, 0, 0);
    auto* runButton = new QPushButton("Run Luau", scriptToolbar);
    auto* saveScriptButton = new QPushButton("Apply to Script", scriptToolbar);
    scriptToolbarLayout->addWidget(runButton);
    scriptToolbarLayout->addWidget(saveScriptButton);
    scriptToolbarLayout->addStretch(1);
    scriptEditor_ = new QPlainTextEdit(scriptContent);
    scriptEditor_->setPlaceholderText("Select a Script or LocalScript in Explorer to edit its Luau source...");
    scriptEditor_->setTabStopDistance(32);
    scriptLayout->addWidget(scriptToolbar);
    scriptLayout->addWidget(scriptEditor_, 1);
    scriptDock_->setWidget(scriptContent);
    addDockWidget(Qt::BottomDockWidgetArea, scriptDock_);
    connect(runButton, &QPushButton::clicked, this, [this]() { runSelectedScript(); });
    connect(saveScriptButton, &QPushButton::clicked, this, [this]() {
        if (auto* instance = selectedInstance()) {
            if (instance->class_name == "Script" || instance->class_name == "LocalScript") {
                instance->properties["source"] = utf8(scriptEditor_->toPlainText());
                scriptEditUndoId_.clear();
                instance->properties_json.clear();
                dirty_ = true;
                updateWindowTitle();
                appendOutput("Script source applied to " + qstr(instance->name));
            }
        }
    });
    connect(scriptEditor_, &QPlainTextEdit::textChanged, this, [this]() {
        if (auto* instance = selectedInstance()) {
            if (instance->class_name == "Script" || instance->class_name == "LocalScript") {
                if (scriptEditUndoId_ != selectedId_) {
                    pushUndoState();
                    scriptEditUndoId_ = selectedId_;
                }
                instance->properties["source"] = utf8(scriptEditor_->toPlainText());
                instance->properties_json.clear();
                dirty_ = true;
                updateWindowTitle();
            }
        }
    });

    outputDock_ = new QDockWidget("Output", this);
    outputDock_->setObjectName("OutputDock");
    output_ = new QPlainTextEdit(outputDock_);
    output_->setReadOnly(true);
    output_->setMaximumBlockCount(4000);
    outputDock_->setWidget(output_);
    addDockWidget(Qt::BottomDockWidgetArea, outputDock_);
    tabifyDockWidget(scriptDock_, outputDock_);
    scriptDock_->raise();
    statusBar()->showMessage("Ready — create a Part, add a Script, or open an Altoria project.");
}

void StudioWindow::buildActions() {
    auto* file = menuBar()->addMenu("&File");
    auto* newAction = file->addAction("New Place"); newAction->setShortcut(QKeySequence::New);
    auto* openAction = file->addAction("Open Place..."); openAction->setShortcut(QKeySequence::Open);
    auto* saveAction = file->addAction("Save"); saveAction->setShortcut(QKeySequence::Save);
    auto* saveAsAction = file->addAction("Save As..."); saveAsAction->setShortcut(QKeySequence::SaveAs);
    file->addSeparator();
    file->addAction("Import Model...", this, [this]() { importModel(); });
    file->addAction("Import 3D Mesh (OBJ/STL/PLY/GLB)...", this, [this]() { importMesh(); });
    file->addAction("Export Selected as GLB...", this, [this]() { exportSelectedGlb(); });
    file->addAction("Export Selected as ATML...", this, [this]() { exportSelectedModel(); });
    file->addAction("Manage Local Project Branches...", this, [this]() { manageProjectBranches(); });
    file->addAction("Capture Viewport Thumbnail...", this, [this]() { captureProjectThumbnail(); });
    file->addAction("Browse Local Versions...", this, [this]() {
        if (filePath_.isEmpty()) { QMessageBox::information(this, "Local Versions", "Save this place first to create a local version history."); return; }
        const QString history = QFileInfo(filePath_).absolutePath() + "/.altoria_versions";
        const QString path = QFileDialog::getOpenFileName(this, "Open Local Version", history, documentFilter());
        if (!path.isEmpty()) openProjectFile(path);
    });
    file->addSeparator();
    file->addAction("Exit", this, &QWidget::close);
    connect(newAction, &QAction::triggered, this, [this]() { createNewProject(); });
    connect(openAction, &QAction::triggered, this, [this]() { openProject(); });
    connect(saveAction, &QAction::triggered, this, [this]() { saveProject(); });
    connect(saveAsAction, &QAction::triggered, this, [this]() { saveProjectAs(); });

    auto* edit = menuBar()->addMenu("&Edit");
    auto* undoAction = edit->addAction("Undo"); undoAction->setShortcut(QKeySequence::Undo);
    auto* redoAction = edit->addAction("Redo"); redoAction->setShortcut(QKeySequence::Redo);
    connect(undoAction, &QAction::triggered, this, [this]() { undo(); });
    connect(redoAction, &QAction::triggered, this, [this]() { redo(); });
    edit->addSeparator();
    edit->addAction("Add Part", this, [this]() { addPart(); });
    edit->addAction("Add Folder", this, [this]() { addFolder(); });
    edit->addAction("Add Script", this, [this]() { addScript(false); });
    edit->addAction("Add LocalScript", this, [this]() { addScript(true); });
    edit->addAction("Delete Selected", this, [this]() { deleteSelected(); }, QKeySequence::Delete);

    auto* model = menuBar()->addMenu("&Model");
    const auto currentSelection = [this]() {
        engine::SelectionSet selection;
        for (const auto& id : selectedIds_) selection.add(id);
        if (selection.ids().empty() && !selectedId_.isEmpty()) selection.add(utf8(selectedId_));
        return selection;
    };
    const auto finishModelEdit = [this]() {
        dirty_ = true;
        refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
    };
    model->addAction("Duplicate Selection", this, [this, currentSelection, finishModelEdit]() {
        if (playing_) return;
        auto selection = currentSelection(); engine::SelectionSet duplicated; std::string error;
        if (selection.ids().empty()) { appendOutput("Select one or more instances to duplicate."); return; }
        pushUndoState();
        if (!engine::duplicate_selection(document_, selection, {2.0f, 0.0f, 2.0f}, duplicated, error)) {
            undoStack_.pop_back(); appendOutput(qstr(error)); return;
        }
        selectedIds_.clear(); for (const auto& id : duplicated.ids()) selectedIds_.insert(id);
        selectedId_ = duplicated.ids().empty() ? QString{} : qstr(duplicated.ids().front());
        finishModelEdit(); appendOutput(QString("Duplicated %1 selected hierarchy root(s).").arg(duplicated.ids().size()));
    }, QKeySequence("Ctrl+D"));
    model->addAction("Group Selection", this, [this, currentSelection, finishModelEdit]() {
        if (playing_) return;
        bool ok = false; const QString name = QInputDialog::getText(this, "Group Selection", "Model name:", QLineEdit::Normal, "Model", &ok);
        if (!ok) return;
        const auto selection = currentSelection(); std::string id, error;
        pushUndoState();
        if (!engine::group_selection(document_, selection, utf8(name.trimmed()), id, error)) {
            undoStack_.pop_back(); appendOutput(qstr(error)); return;
        }
        selectedId_ = qstr(id); selectedIds_ = {id}; finishModelEdit(); appendOutput("Grouped selection into a Model.");
    }, QKeySequence("Ctrl+G"));
    model->addAction("Ungroup Selected Models", this, [this, currentSelection, finishModelEdit]() {
        if (playing_) return;
        auto selection = currentSelection(); engine::SelectionSet children; std::string error; pushUndoState();
        if (!engine::ungroup_selection(document_, selection, children, error)) {
            undoStack_.pop_back(); appendOutput(qstr(error)); return;
        }
        selectedIds_.clear(); for (const auto& id : children.ids()) selectedIds_.insert(id);
        selectedId_ = children.ids().empty() ? QString{} : qstr(children.ids().front());
        finishModelEdit(); appendOutput(QString("Ungrouped into %1 child instance(s).").arg(children.ids().size()));
    });
    auto* alignMenu = model->addMenu("Align Selection");
    for (const char axis : {'x','y','z'}) {
        auto* axisMenu = alignMenu->addMenu(QString("Axis %1").arg(QChar::fromLatin1(axis)));
        for (const auto mode : {engine::AlignmentMode::Minimum, engine::AlignmentMode::Center, engine::AlignmentMode::Maximum}) {
            const QString label = mode == engine::AlignmentMode::Minimum ? "Minimum edges" :
                mode == engine::AlignmentMode::Center ? "Centers" : "Maximum edges";
            axisMenu->addAction(label, this, [this, currentSelection, finishModelEdit, axis, mode]() {
                if (playing_) return;
                const auto selection = currentSelection(); std::string error; pushUndoState();
                if (!engine::align_selection(document_, selection, axis, mode, error)) {
                    undoStack_.pop_back(); appendOutput(qstr(error)); return;
                }
                finishModelEdit(); appendOutput(QString("Aligned selection on %1.").arg(QChar::fromLatin1(axis)));
            });
        }
    }
    model->addAction("Set Pivot to Selection Center", this, [this, currentSelection, finishModelEdit]() {
        if (playing_) return;
        const auto selection = currentSelection(); QVector3D center; int count = 0;
        for (const auto& instance : document_.instances) if (selection.contains(instance.id)) {
            center += QVector3D(instance.transform[12], instance.transform[13], instance.transform[14]); ++count;
        }
        if (count == 0) return; center /= static_cast<float>(count); std::string error; pushUndoState();
        if (!engine::set_selection_pivot(document_, selection, {center.x(), center.y(), center.z()}, error)) {
            undoStack_.pop_back(); appendOutput(qstr(error)); return;
        }
        finishModelEdit(); appendOutput("Stored a custom world-space pivot for the selection.");
    });
    model->addAction("Reset Selected Pivot", this, [this, currentSelection, finishModelEdit]() {
        if (playing_) return; const auto selection = currentSelection(); pushUndoState();
        if (!engine::reset_selection_pivot(document_, selection)) { undoStack_.pop_back(); return; }
        finishModelEdit(); appendOutput("Reset custom selection pivots.");
    });
    model->addSeparator();
    model->addAction("Rotate Selected 15°", this, [this]() { rotateSelected(); });
    model->addAction("Scale Selected 10%", this, [this]() { scaleSelected(); });
    model->addSeparator();
    model->addAction("Create Sculptable Terrain", this, [this]() { createTerrain(); });
    model->addAction("Raise Terrain Brush", this, [this]() { sculptTerrain("raise"); });
    model->addAction("Lower Terrain Brush", this, [this]() { sculptTerrain("lower"); });
    model->addAction("Flatten Terrain Brush", this, [this]() { sculptTerrain("flatten"); });
    model->addAction("Smooth Terrain Brush", this, [this]() { sculptTerrain("smooth"); });
    model->addAction("Paint Terrain Material...", this, [this]() { paintTerrain(); });
    model->addSeparator();
    model->addAction("Interactive Raise Brush...", this, [this]() { startTerrainBrush("raise"); });
    model->addAction("Interactive Lower Brush...", this, [this]() { startTerrainBrush("lower"); });
    model->addAction("Interactive Flatten Brush...", this, [this]() { startTerrainBrush("flatten"); });
    model->addAction("Interactive Smooth Brush...", this, [this]() { startTerrainBrush("smooth"); });
    model->addAction("Interactive Paint Brush...", this, [this]() { startTerrainBrush("paint"); });
    model->addAction("Stop Terrain Brush", this, [this]() {
        if (viewport_) viewport_->setTerrainBrush(false);
        terrainBrushMode_.clear(); statusBar()->showMessage("Terrain brush disabled.", 2500);
    });
    model->addSeparator();
    auto* snapping = model->addAction("Enable Transform Snapping");
    snapping->setCheckable(true); snapping->setChecked(snapSettings_.enabled);
    connect(snapping, &QAction::toggled, this, [this](bool enabled) {
        snapSettings_.enabled = enabled;
        if (viewport_) viewport_->setSnapSettings(snapSettings_);
        statusBar()->showMessage(enabled ? "Transform snapping enabled." : "Transform snapping disabled.", 2500);
    });
    model->addAction("Set Move Snap Increment...", this, [this]() {
        bool ok = false; const double value = QInputDialog::getDouble(this, "Move Snap", "Grid increment:", snapSettings_.move, 0.01, 1000.0, 2, &ok);
        if (ok) { snapSettings_.move = static_cast<float>(value); viewport_->setSnapSettings(snapSettings_); }
    });
    model->addAction("Set Rotate Snap Increment...", this, [this]() {
        bool ok = false; const double value = QInputDialog::getDouble(this, "Rotate Snap", "Degrees:", snapSettings_.rotate_degrees, 1.0, 180.0, 1, &ok);
        if (ok) { snapSettings_.rotate_degrees = static_cast<float>(value); viewport_->setSnapSettings(snapSettings_); }
    });
    model->addAction("Set Scale Snap Increment...", this, [this]() {
        bool ok = false; const double value = QInputDialog::getDouble(this, "Scale Snap", "Size increment:", snapSettings_.scale, 0.01, 100.0, 2, &ok);
        if (ok) { snapSettings_.scale = static_cast<float>(value); viewport_->setSnapSettings(snapSettings_); }
    });
    model->addSeparator();
    model->addAction("Set Material Color...", this, [this]() { chooseMaterial(); });

    auto* avatar = menuBar()->addMenu("&Avatar");
    avatar->addAction("Insert Basic R15 Avatar", this, [this]() { insertBasicAvatar(); });
    avatar->addAction("Insert My Current AltoriaPlay Avatar...", this, [this]() { fetchMyAvatar(false); });

    auto* audio = menuBar()->addMenu("&Audio");
    audio->addAction("Insert WAV Sound...", this, [this]() { importSound(); });
    audio->addAction("Preview Selected Sound", this, [this]() { previewSelectedSound(); });
    audio->addAction("Stop Audio Preview", this, [this]() {
#ifdef ALTORIA_HAS_QT_MULTIMEDIA
        if (previewSound_) previewSound_->stop();
#endif
    });

    auto* test = menuBar()->addMenu("&Test");
    test->addAction("Play", this, [this]() { startPlay(); }, QKeySequence("F6"));
    test->addAction("Spawn My Avatar in Playtest...", this, [this]() { fetchMyAvatar(true); });
    test->addAction("Stop", this, [this]() { stopPlay(); }, QKeySequence("Shift+F6"));
    test->addAction("Start / Stop Local Dedicated Server...", this, [this]() { runLocalDedicatedServer(); });
    test->addAction("Run Selected Luau Script", this, [this]() { runSelectedScript(); }, QKeySequence("F5"));

    auto* publish = menuBar()->addMenu("&Publish");
    publish->addAction("Sign in to AltoriaPlay...", this, [this]() { loginToPlatform(); });
    publish->addAction("Sign out of AltoriaPlay", this, [this]() { logoutFromPlatform(); });
    publish->addAction("Create Online Game...", this, [this]() { createOnlineGame(); });
    publish->addAction("Open Published Game...", this, [this]() { browseOnlineGames(); });
    publish->addAction("Manage My Games...", this, [this]() { manageOnlineGames(); });
    publish->addAction("Manage Game Assets...", this, [this]() { manageGameAssets(); });
    publish->addAction("Update Online Game Details...", this, [this]() { updateOnlineGameDetails(); });
    publish->addSeparator();
    publish->addAction("Save Draft to Platform", this, [this]() { saveGameDraft(); });
    publish->addAction("Publish Game", this, [this]() { publishCurrentGame(); });
    publish->addSeparator();
    publish->addAction("Browse Model Catalog...", this, [this]() { browseModels(); });
    publish->addAction("Manage My Models...", this, [this]() { manageMyModels(); });
    publish->addAction("Publish Selected Model...", this, [this]() { publishSelectedModel(); });
    publish->addSeparator();
    publish->addAction("Upload Selected as Development Asset...", this, [this]() { uploadSelectedModelAsset(); });
    publish->addAction("Manage Development Assets...", this, [this]() { manageDevelopmentAssets(); });

    auto* view = menuBar()->addMenu("&View");
    view->addAction(explorerDock_->toggleViewAction());
    view->addAction(propertiesDock_->toggleViewAction());
    view->addAction(scriptDock_->toggleViewAction());
    view->addAction(outputDock_->toggleViewAction());

    auto* toolbar = addToolBar("Studio Tools");
    toolbar->setMovable(false);
    toolbar->addAction(newAction);
    toolbar->addAction(openAction);
    toolbar->addAction(saveAction);
    toolbar->addSeparator();
    toolbar->addAction("Add Part", this, [this]() { addPart(); });
    toolbar->addAction("Add Folder", this, [this]() { addFolder(); });
    toolbar->addAction("Add Script", this, [this]() { addScript(false); });
    toolbar->addAction("Run Script", this, [this]() { runSelectedScript(); });
    toolbar->addSeparator();
    auto* tools = new QActionGroup(this);
    tools->setExclusive(true);
    const auto addTool = [this, toolbar, tools](const QString& label, Tool tool, bool checked = false) {
        QAction* action = toolbar->addAction(label);
        action->setCheckable(true);
        action->setChecked(checked);
        tools->addAction(action);
        connect(action, &QAction::triggered, this, [this, tool]() {
            viewport_->setTool(tool);
            statusBar()->showMessage("Tool: " + QString::fromLatin1(tool == Tool::Move ? "Move" :
                tool == Tool::Rotate ? "Rotate" : tool == Tool::Scale ? "Scale" : "Select"));
        });
    };
    addTool("Select [1]", Tool::Select, true);
    addTool("Move [2]", Tool::Move);
    addTool("Rotate [3]", Tool::Rotate);
    addTool("Scale [4]", Tool::Scale);
    toolbar->addAction("Terrain", this, [this]() { createTerrain(); });
    toolbar->addAction("Material", this, [this]() { chooseMaterial(); });
    toolbar->addAction("Play", this, [this]() { startPlay(); });
    toolbar->addAction("Stop", this, [this]() { stopPlay(); });
    toolbar->addSeparator();
    toolbar->addAction("Save Draft", this, [this]() { saveGameDraft(); });
    toolbar->addAction("Publish Game", this, [this]() { publishCurrentGame(); });
}

void StudioWindow::createNewProject() {
    if (dirty_) {
        const auto answer = QMessageBox::question(this, "Unsaved changes", "Save changes before creating a new place?",
                                                   QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        if (answer == QMessageBox::Cancel) return;
        if (answer == QMessageBox::Save && !saveProject()) return;
    }
    setDocument(make_default_document("Untitled Place"));
    appendOutput("Created a new AltoriaPlay place with the standard service DataModel.");
}

void StudioWindow::openProject() {
    const QString path = QFileDialog::getOpenFileName(this, "Open AltoriaPlay Place", {}, documentFilter());
    if (!path.isEmpty()) openProjectFile(path);
}

bool StudioWindow::openProjectFile(const QString& path) {
    if (dirty_) {
        const auto answer = QMessageBox::question(this, "Unsaved changes", "Save changes before opening another place?",
                                                   QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        if (answer == QMessageBox::Cancel) return false;
        if (answer == QMessageBox::Save && !saveProject()) return false;
    }
    ATDocument loaded;
    QString error;
    if (!readDocumentFile(path, loaded, error)) {
        QMessageBox::critical(this, "Could not open place", error);
        return false;
    }
    if (!find_service(loaded, "Workspace")) {
        ATDocument defaults = make_default_document(loaded.name);
        for (auto& service : defaults.instances) loaded.instances.push_back(std::move(service));
    }
    setDocument(std::move(loaded), path);
    appendOutput("Opened " + QFileInfo(path).fileName());
    return true;
}

bool StudioWindow::saveProject() {
    if (filePath_.isEmpty()) return saveProjectAs();
    saveLocalVersion();
    QString error;
    if (!writeDocumentFile(filePath_, document_, error)) {
        QMessageBox::critical(this, "Could not save place", error);
        return false;
    }
    dirty_ = false;
    if (recoveryStore_) { std::string recoveryError; recoveryStore_->clear("active-session", recoveryError); }
    updateWindowTitle();
    statusBar()->showMessage("Saved " + filePath_, 4000);
    return true;
}

bool StudioWindow::saveProjectAs() {
    QString path = QFileDialog::getSaveFileName(this, "Save AltoriaPlay Place", filePath_.isEmpty() ? "Untitled.atpf" : filePath_, documentFilter());
    if (path.isEmpty()) return false;
    if (QFileInfo(path).suffix().isEmpty()) path += ".atpf";
    if (QFileInfo::exists(path)) {
        const QString oldPath = filePath_;
        filePath_ = path;
        saveLocalVersion();
        filePath_ = oldPath;
    }
    QString error;
    if (!writeDocumentFile(path, document_, error)) {
        QMessageBox::critical(this, "Could not save place", error);
        return false;
    }
    filePath_ = path;
    dirty_ = false;
    if (recoveryStore_) { std::string recoveryError; recoveryStore_->clear("active-session", recoveryError); }
    updateWindowTitle();
    statusBar()->showMessage("Saved " + filePath_, 4000);
    return true;
}

bool StudioWindow::writeDocumentFile(const QString& path, const ATDocument& document, QString& error) {
    const std::string native = nativePath(path);
    std::string formatError;
    const QString suffix = QFileInfo(path).suffix().toLower();
    bool ok = false;
    if (suffix == "atpf") ok = write_atpf(native, document, formatError);
    else if (suffix == "atxm") ok = write_atxm(native, document, formatError);
    else if (suffix == "atml") ok = write_atml(native, document, formatError);
    else if (suffix == "atpm") ok = write_atpm(native, document, formatError);
    else formatError = "Unsupported file extension. Use .ATPF, .ATXM, .ATML or legacy .ATPM.";
    if (!ok) error = qstr(formatError);
    return ok;
}

bool StudioWindow::readDocumentFile(const QString& path, ATDocument& document, QString& error) {
    const std::string native = nativePath(path);
    std::string formatError;
    const QString suffix = QFileInfo(path).suffix().toLower();
    bool ok = false;
    if (suffix == "atpf") ok = read_atpf(native, document, formatError);
    else if (suffix == "atxm") ok = read_atxm(native, document, formatError);
    else if (suffix == "atml") ok = read_atml(native, document, formatError);
    else if (suffix == "atpm") ok = read_atpm(native, document, formatError);
    else formatError = "Unsupported file extension. Use .ATPF, .ATXM, .ATML or .ATPM.";
    if (!ok) error = qstr(formatError);
    return ok;
}

void StudioWindow::importModel() {
    const QString path = QFileDialog::getOpenFileName(this, "Import AltoriaPlay Model", {},
        "Altoria Models (*.atml *.atpm *.atxm);;All files (*.*)");
    if (path.isEmpty()) return;
    pushUndoState();
    ATDocument imported;
    QString error;
    if (!readDocumentFile(path, imported, error)) { QMessageBox::critical(this, "Import failed", error); return; }

    Instance model;
    model.id = generate_instance_id();
    model.class_name = "Model";
    model.name = QFileInfo(path).completeBaseName().toStdString();
    if (model.name.empty()) model.name = "ImportedModel";
    if (auto* workspace = find_service(document_, "Workspace")) model.parent_id = workspace->id;
    const std::string modelId = model.id;
    document_.instances.push_back(model);

    std::map<std::string, std::string> remap;
    for (const auto& item : imported.instances) remap[item.id] = generate_instance_id();
    const Instance* importedWorkspace = nullptr;
    for (const auto& item : imported.instances) {
        if (item.class_name == "Workspace" && item.parent_id.empty()) { importedWorkspace = &item; break; }
    }
    for (const auto& source : imported.instances) {
        if (isServiceClass(source.class_name) && source.parent_id.empty()) continue;
        Instance copy = source;
        copy.id = remap[source.id];
        if (source.parent_id.empty() || (importedWorkspace && source.parent_id == importedWorkspace->id)) copy.parent_id = modelId;
        else copy.parent_id = remap.count(source.parent_id) ? remap[source.parent_id] : modelId;
        document_.instances.push_back(std::move(copy));
    }
    dirty_ = true;
    selectedId_ = qstr(modelId);
    refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
    appendOutput("Imported model " + QFileInfo(path).fileName());
}

void StudioWindow::importMesh() {
    if (playing_) return;
    const QString path = QFileDialog::getOpenFileName(this, "Import 3D Mesh", {},
        "Supported Meshes (*.glb *.obj *.stl *.ply);;glTF Binary (*.glb);;Wavefront OBJ (*.obj);;STL (*.stl);;PLY ASCII (*.ply);;All files (*.*)");
    if (path.isEmpty()) return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) { QMessageBox::critical(this, "Mesh Import", file.errorString()); return; }
    constexpr qint64 maxMeshImportBytes = 128LL * 1024LL * 1024LL;
    if (file.size() <= 0 || file.size() > maxMeshImportBytes) {
        QMessageBox::critical(this, "Mesh Import", "The selected mesh is empty or exceeds the 128 MiB import limit.");
        return;
    }
    const QByteArray bytes = file.readAll();
    const QString extension = QFileInfo(path).suffix().toLower();
    engine::MeshData mesh;
    std::string error;
    const std::string source(bytes.constData(), static_cast<std::size_t>(bytes.size()));
    bool parsed = false;
    QString formatLabel;
    if (extension == "glb") { parsed = engine::parse_glb(source, mesh, error); formatLabel = "GLB"; }
    else if (extension == "stl") { parsed = engine::parse_stl(source, mesh, error); formatLabel = "STL"; }
    else if (extension == "ply") { parsed = engine::parse_ply_ascii(source, mesh, error); formatLabel = "PLY"; }
    else { parsed = engine::parse_obj(source, mesh, error); formatLabel = "WavefrontOBJ"; }
    if (!parsed) {
        QMessageBox::critical(this, "Mesh Import", qstr(error)); return;
    }
    pushUndoState();
    Instance meshPart;
    meshPart.id = generate_instance_id();
    meshPart.class_name = "MeshPart";
    meshPart.name = QFileInfo(path).completeBaseName().toStdString();
    if (meshPart.name.empty()) meshPart.name = "ImportedMesh";
    if (auto* workspace = find_service(document_, "Workspace")) meshPart.parent_id = workspace->id;
    meshPart.properties["mesh_format"] = utf8(formatLabel);
    meshPart.properties["mesh_data_b64"] = bytes.toBase64().toStdString();
    meshPart.properties["mesh_vertex_count"] = std::to_string(mesh.vertices.size());
    meshPart.properties["mesh_triangle_count"] = std::to_string(mesh.indices.size() / 3);
    meshPart.properties["size"] = "2,2,2";
    meshPart.properties["anchored"] = "true";
    meshPart.properties["material"] = "Custom";
    meshPart.properties["color"] = "#9AAFC5";
    document_.instances.push_back(std::move(meshPart));
    selectedId_ = qstr(document_.instances.back().id);
    selectedIds_ = {document_.instances.back().id};
    dirty_ = true; refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
    appendOutput(QString("Imported %1 mesh '%2': %3 vertices, %4 triangles.")
        .arg(formatLabel, QFileInfo(path).fileName()).arg(mesh.vertices.size()).arg(mesh.indices.size() / 3));
}

void StudioWindow::exportSelectedModel() {
    const Instance* selected = selectedInstance();
    if (!selected) { QMessageBox::information(this, "Export Model", "Select a model or part in Explorer first."); return; }
    QSet<QString> subtree;
    subtree.insert(qstr(selected->id));
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& instance : document_.instances) {
            if (subtree.contains(qstr(instance.parent_id)) && !subtree.contains(qstr(instance.id))) {
                subtree.insert(qstr(instance.id)); changed = true;
            }
        }
    }
    ATDocument model;
    model.name = selected->name;
    model.description = "Model exported from AltoriaPlay Studio";
    std::map<std::string, std::string> remap;
    for (const auto& instance : document_.instances) if (subtree.contains(qstr(instance.id))) remap[instance.id] = generate_instance_id();
    for (const auto& instance : document_.instances) {
        if (!subtree.contains(qstr(instance.id))) continue;
        Instance copy = instance;
        copy.id = remap[instance.id];
        copy.parent_id = instance.id == selected->id ? std::string{} : remap[instance.parent_id];
        model.instances.push_back(std::move(copy));
    }
    const QString suggested = QFileInfo(filePath_).absolutePath() + "/" + qstr(selected->name) + ".atml";
    const QString path = QFileDialog::getSaveFileName(this, "Export ATML Model", suggested,
                                                       "Altoria Model (*.atml)");
    if (path.isEmpty()) return;
    QString error;
    if (!writeDocumentFile(path, model, error)) QMessageBox::critical(this, "Export failed", error);
    else appendOutput("Exported model to " + path);
}

bool StudioWindow::buildSelectedGlbMesh(engine::MeshData& mesh, QString& error) const {
    const Instance* selected = selectedInstance();
    if (!selected) { error = "Select a Model, Part, or MeshPart first."; return false; }
    QSet<QString> subtree{qstr(selected->id)};
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& instance : document_.instances) {
            if (subtree.contains(qstr(instance.parent_id)) && !subtree.contains(qstr(instance.id))) {
                subtree.insert(qstr(instance.id)); changed = true;
            }
        }
    }

    auto parseFloatProperty = [](const Instance& instance, const char* key, float fallback) {
        const auto it = instance.properties.find(key);
        if (it == instance.properties.end()) return fallback;
        bool ok = false; const float value = qstr(it->second).toFloat(&ok);
        return ok && std::isfinite(value) ? value : fallback;
    };
    auto makeBox = []() {
        engine::MeshData box;
        struct Face { float p[4][3]; float n[3]; };
        const Face faces[] = {
            {{{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}}, {0,0,1}},
            {{{1,-1,-1},{-1,-1,-1},{-1,1,-1},{1,1,-1}}, {0,0,-1}},
            {{{-1,-1,-1},{-1,-1,1},{-1,1,1},{-1,1,-1}}, {-1,0,0}},
            {{{1,-1,1},{1,-1,-1},{1,1,-1},{1,1,1}}, {1,0,0}},
            {{{-1,1,1},{1,1,1},{1,1,-1},{-1,1,-1}}, {0,1,0}},
            {{{-1,-1,-1},{1,-1,-1},{1,-1,1},{-1,-1,1}}, {0,-1,0}}
        };
        for (const auto& face : faces) {
            const std::uint32_t base = static_cast<std::uint32_t>(box.vertices.size());
            for (const auto& position : face.p) {
                engine::MeshVertex vertex;
                for (int axis = 0; axis < 3; ++axis) { vertex.position[axis] = position[axis]; vertex.normal[axis] = face.n[axis]; }
                box.vertices.push_back(vertex);
            }
            const std::uint32_t local[] = {0,1,2,0,2,3};
            for (std::uint32_t index : local) box.indices.push_back(base + index);
        }
        box.primitives.push_back({0u, static_cast<std::uint32_t>(box.indices.size()), 0u});
        return box;
    };

    mesh = engine::MeshData{};
    mesh.bounds_min[0] = mesh.bounds_min[1] = mesh.bounds_min[2] = std::numeric_limits<float>::max();
    mesh.bounds_max[0] = mesh.bounds_max[1] = mesh.bounds_max[2] = std::numeric_limits<float>::lowest();

    for (const auto& instance : document_.instances) {
        if (!subtree.contains(qstr(instance.id))) continue;
        engine::MeshData source;
        if (instance.class_name == "MeshPart") {
            const auto encoded = instance.properties.find("mesh_data_b64");
            if (encoded == instance.properties.end() || encoded->second.empty()) continue;
            const QByteArray bytes = QByteArray::fromBase64(QByteArray::fromStdString(encoded->second));
            const std::string raw(bytes.constData(), static_cast<std::size_t>(bytes.size()));
            const auto format = instance.properties.find("mesh_format");
            const std::string formatName = format == instance.properties.end() ? "WavefrontOBJ" : format->second;
            std::string parseError; bool parsed = false;
            if (formatName == "GLB") parsed = engine::parse_glb(raw, source, parseError);
            else if (formatName == "STL") parsed = engine::parse_stl(raw, source, parseError);
            else if (formatName == "PLY") parsed = engine::parse_ply_ascii(raw, source, parseError);
            else parsed = engine::parse_obj(raw, source, parseError);
            if (!parsed) { error = QString("Could not export mesh '%1': %2").arg(qstr(instance.name), qstr(parseError)); return false; }
        } else if (instance.class_name == "Part" || instance.class_name == "SpawnLocation") {
            source = makeBox();
        } else {
            continue;
        }
        if (source.vertices.empty()) continue;
        if (source.indices.empty()) {
            if (source.vertices.size() % 3u != 0u) { error = "A mesh has vertices that cannot be exported as triangles."; return false; }
            source.indices.resize(source.vertices.size());
            for (std::size_t i = 0; i < source.indices.size(); ++i) source.indices[i] = static_cast<std::uint32_t>(i);
        }
        if (source.indices.size() % 3u != 0u) { error = "A mesh contains a non-triangle index range."; return false; }
        if (mesh.vertices.size() + source.vertices.size() > 2'000'000u) { error = "Selected model exceeds the 2,000,000 vertex export limit."; return false; }

        std::vector<engine::MeshMaterial> sourceMaterials = source.materials;
        if (sourceMaterials.empty()) {
            engine::MeshMaterial material;
            material.name = instance.name.empty() ? "Material" : instance.name;
            QColor color("#5b9bd5");
            const auto colorIt = instance.properties.find("color");
            if (colorIt != instance.properties.end()) { const QColor parsed(qstr(colorIt->second)); if (parsed.isValid()) color = parsed; }
            material.base_color[0] = color.redF(); material.base_color[1] = color.greenF();
            material.base_color[2] = color.blueF(); material.base_color[3] = color.alphaF();
            material.metallic = std::clamp(parseFloatProperty(instance, "metallic", 0.0f), 0.0f, 1.0f);
            material.roughness = std::clamp(parseFloatProperty(instance, "roughness", 0.72f), 0.04f, 1.0f);
            sourceMaterials.push_back(std::move(material));
        }
        const std::uint32_t materialBase = static_cast<std::uint32_t>(mesh.materials.size());
        mesh.materials.insert(mesh.materials.end(), sourceMaterials.begin(), sourceMaterials.end());

        const QStringList dimensions = parseVector(qstr(instance.properties.count("size") ? instance.properties.at("size") : "4,1,2"));
        float scale[3] = {2.0f, 0.5f, 1.0f};
        for (int axis = 0; axis < 3 && axis < dimensions.size(); ++axis) {
            bool ok = false; const float value = dimensions[axis].toFloat(&ok);
            if (ok && std::isfinite(value)) scale[axis] = std::max(0.1f, std::abs(value)) * 0.5f;
        }
        const float* m = instance.transform;
        const float a=m[0]*scale[0], b=m[4]*scale[1], c=m[8]*scale[2];
        const float d=m[1]*scale[0], e=m[5]*scale[1], f=m[9]*scale[2];
        const float g=m[2]*scale[0], h=m[6]*scale[1], i=m[10]*scale[2];
        const float det=a*(e*i-f*h)-b*(d*i-f*g)+c*(d*h-e*g);
        for (auto vertex : source.vertices) {
            const float x=vertex.position[0]*scale[0], y=vertex.position[1]*scale[1], z=vertex.position[2]*scale[2];
            const float position[3] = {m[0]*x+m[4]*y+m[8]*z+m[12], m[1]*x+m[5]*y+m[9]*z+m[13], m[2]*x+m[6]*y+m[10]*z+m[14]};
            for (int axis=0; axis<3; ++axis) {
                if (!std::isfinite(position[axis])) { error = "Selected model contains non-finite transforms."; return false; }
                vertex.position[axis]=position[axis];
                mesh.bounds_min[axis]=std::min(mesh.bounds_min[axis],position[axis]);
                mesh.bounds_max[axis]=std::max(mesh.bounds_max[axis],position[axis]);
            }
            if (std::abs(det) > 1e-10f) {
                const float nx=vertex.normal[0], ny=vertex.normal[1], nz=vertex.normal[2];
                float normal[3] = {
                    ((e*i-f*h)*nx+(f*g-d*i)*ny+(d*h-e*g)*nz)/det,
                    ((c*h-b*i)*nx+(a*i-c*g)*ny+(b*g-a*h)*nz)/det,
                    ((b*f-c*e)*nx+(c*d-a*f)*ny+(a*e-b*d)*nz)/det
                };
                const float length=std::sqrt(normal[0]*normal[0]+normal[1]*normal[1]+normal[2]*normal[2]);
                if (length>1e-10f) for (int axis=0;axis<3;++axis) vertex.normal[axis]=normal[axis]/length;
            }
            mesh.vertices.push_back(vertex);
        }
        std::vector<engine::MeshPrimitive> sourcePrimitives = source.primitives;
        if (sourcePrimitives.empty()) sourcePrimitives.push_back({0u, static_cast<std::uint32_t>(source.indices.size()), 0u});
        const std::uint32_t vertexOffset = static_cast<std::uint32_t>(mesh.vertices.size() - source.vertices.size());
        for (const auto& primitive : sourcePrimitives) {
            if (primitive.first_index > source.indices.size() || primitive.index_count > source.indices.size() - primitive.first_index || primitive.index_count == 0 || primitive.index_count % 3u != 0u) {
                error = "Selected mesh contains an invalid primitive range."; return false;
            }
            engine::MeshPrimitive merged;
            merged.first_index = static_cast<std::uint32_t>(mesh.indices.size());
            merged.index_count = primitive.index_count;
            merged.material_index = materialBase + (primitive.material_index < sourceMaterials.size() ? primitive.material_index : 0u);
            for (std::size_t index = primitive.first_index; index < static_cast<std::size_t>(primitive.first_index) + primitive.index_count; ++index) {
                if (source.indices[index] >= source.vertices.size()) { error = "Selected mesh contains an out-of-range index."; return false; }
                mesh.indices.push_back(vertexOffset + source.indices[index]);
            }
            mesh.primitives.push_back(merged);
        }
    }
    if (mesh.vertices.empty() || mesh.indices.empty()) { error = "The selected hierarchy contains no exportable Part or MeshPart geometry."; return false; }
    error.clear(); return true;
}

void StudioWindow::exportSelectedGlb() {
    if (playing_) return;
    const Instance* selected = selectedInstance();
    if (!selected) { QMessageBox::information(this, "Export GLB", "Select a model, part, or mesh first."); return; }
    engine::MeshData mesh; QString error;
    if (!buildSelectedGlbMesh(mesh, error)) { QMessageBox::critical(this, "Export GLB", error); return; }
    std::string encoded, encodeError;
    if (!engine::encode_glb(mesh, encoded, encodeError, selected->name)) { QMessageBox::critical(this, "Export GLB", qstr(encodeError)); return; }
    QString suggested = QFileInfo(filePath_).absolutePath() + "/" + qstr(selected->name) + ".glb";
    const QString path = QFileDialog::getSaveFileName(this, "Export Selected as glTF Binary", suggested, "glTF Binary (*.glb)");
    if (path.isEmpty()) return;
    const QByteArray bytes(encoded.data(), static_cast<qsizetype>(encoded.size()));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        QMessageBox::critical(this, "Export GLB", "Could not atomically write the GLB file."); return;
    }
    appendOutput(QString("Exported '%1' as GLB (%2 vertices, %3 triangles).").arg(qstr(selected->name)).arg(mesh.vertices.size()).arg(mesh.indices.size()/3u));
    statusBar()->showMessage("GLB model exported.", 4000);
}

void StudioWindow::addPart() {
    pushUndoState();
    editor_.add_part(document_, 0.0f, 0.5f, 0.0f);
    selectedId_ = qstr(document_.instances.back().id);
    selectedIds_ = {selectedId_.toStdString()};
    dirty_ = true; refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
}

void StudioWindow::addFolder() {
    pushUndoState();
    std::string parent = selectedInstanceId().toStdString();
    if (parent.empty()) { if (auto* workspace = find_service(document_, "Workspace")) parent = workspace->id; }
    editor_.add_folder(document_, parent);
    selectedId_ = qstr(document_.instances.back().id);
    selectedIds_ = {selectedId_.toStdString()};
    dirty_ = true; refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
}

void StudioWindow::addScript(bool localScript) {
    pushUndoState();
    std::string parent;
    if (localScript) {
        if (auto* service = find_service(document_, "StarterGui")) parent = service->id;
    } else {
        if (auto* service = find_service(document_, "ServerScriptService")) parent = service->id;
    }
    if (const auto* selected = selectedInstance(); selected &&
        (selected->class_name == "Folder" || selected->class_name == "Model" || isServiceClass(selected->class_name))) parent = selected->id;
    editor_.add_script(document_, parent, localScript);
    selectedId_ = qstr(document_.instances.back().id);
    selectedIds_ = {selectedId_.toStdString()};
    dirty_ = true; refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
    selectionChanged();
    scriptDock_->raise();
}


void StudioWindow::insertBasicAvatar() {
    QJsonObject appearance;
    appearance.insert("user_id", 0);
    appearance.insert("body_colors", QJsonObject{
        {"head", "#F2C9A5"}, {"torso", "#F2C9A5"},
        {"left_arm", "#F2C9A5"}, {"right_arm", "#F2C9A5"},
        {"left_leg", "#334B78"}, {"right_leg", "#334B78"}
    });
    appearance.insert("items", QJsonArray{});
    insertAvatarFromAppearance(appearance, false);
}

void StudioWindow::fetchMyAvatar(bool runtimeSpawn) {
    if (!ensurePlatformClient()) return;
    if (runtimeSpawn && !playing_) {
        QMessageBox::information(this, "Playtest Avatar", "Start Play before spawning your account avatar into the runtime.");
        return;
    }
    auto* reply = platform_->getMyAvatar();
    connect(reply, &QNetworkReply::finished, this, [this, reply, runtimeSpawn]() {
        const QByteArray body = reply->readAll();
        const QString error = replyError(reply, body);
        reply->deleteLater();
        if (!error.isEmpty()) {
            appendOutput("Avatar request failed: " + error);
            QMessageBox::warning(this, "Avatar", "Could not fetch your current AltoriaPlay avatar:\n" + error);
            return;
        }
        const QJsonValue data = apiResponseData(body);
        if (!data.isObject()) {
            QMessageBox::warning(this, "Avatar", "The avatar service returned an invalid response.");
            return;
        }
        insertAvatarFromAppearance(data.toObject(), runtimeSpawn);
    });
    statusBar()->showMessage("Fetching your current AltoriaPlay avatar…", 4000);
}

void StudioWindow::insertAvatarFromAppearance(const QJsonObject& appearance, bool runtimeSpawn) {
    if (runtimeSpawn && !playing_) return;
    if (!runtimeSpawn) pushUndoState();

    Instance* workspace = find_service(document_, "Workspace");
    if (!workspace) {
        QMessageBox::warning(this, "Avatar", "Workspace service is missing from this place.");
        return;
    }

    if (runtimeSpawn) {
        std::vector<std::string> oldAvatars;
        for (const auto& candidate : document_.instances) {
            const auto source = candidate.properties.find("avatar_source");
            if (candidate.class_name == "Model" && source != candidate.properties.end())
                oldAvatars.push_back(candidate.id);
        }
        for (const auto& oldId : oldAvatars) {
            playCharacters_.erase(oldId);
            playAnimationClock_.erase(oldId);
            playGroundHeights_.erase(oldId);
            playCharacterRestPose_.erase(oldId);
            remove_instance_tree(document_, oldId);
        }
    }
    const qint64 userId = static_cast<qint64>(appearance.value("user_id").toDouble(0));
    const QString modelName = userId > 0 ? QString("PlayerAvatar_%1").arg(userId) : QString("BasicR15Avatar");
    Instance model;
    model.id = generate_instance_id();
    model.class_name = "Model";
    model.name = utf8(modelName);
    model.properties["rig_type"] = "R15";
    model.properties["avatar_source"] = userId > 0 ? "AltoriaPlayAccount" : "StudioDefault";
    std::string error;
    if (!add_instance(document_, model, workspace->id, error)) {
        QMessageBox::warning(this, "Avatar", qstr(error));
        return;
    }
    const std::string modelId = model.id;
    if (runtimeSpawn) {
        const qint64 appearanceUserId = static_cast<qint64>(appearance.value("user_id").toDouble(0));
        for (auto& candidate : document_.instances) {
            if (candidate.class_name == "Player" && candidate.properties.count("local_player") &&
                candidate.properties["local_player"] == "true") {
                candidate.properties["character_id"] = modelId;
                candidate.properties["user_id"] = std::to_string(appearanceUserId);
                const QString displayName = appearance.value("display_name").toString().trimmed();
                if (!displayName.isEmpty()) candidate.properties["display_name"] = utf8(displayName);
                candidate.properties_json.clear();
                break;
            }
        }
    }

    QJsonObject colors = appearance.value("body_colors").toObject();
    const auto colorFor = [&colors](const QString& key, const QString& fallback) {
        const QString value = colors.value(key).toString(fallback).trimmed();
        return QColor(value).isValid() ? value : fallback;
    };
    const QString headColor = colorFor("head", "#F2C9A5");
    const QString torsoColor = colorFor("torso", "#F2C9A5");
    const QString leftArmColor = colorFor("left_arm", torsoColor);
    const QString rightArmColor = colorFor("right_arm", torsoColor);
    const QString leftLegColor = colorFor("left_leg", "#334B78");
    const QString rightLegColor = colorFor("right_leg", "#334B78");

    Instance humanoid;
    humanoid.class_name = "Humanoid";
    humanoid.name = "Humanoid";
    humanoid.properties["health"] = "100";
    humanoid.properties["max_health"] = "100";
    humanoid.properties["walk_speed"] = "16";
    humanoid.properties["jump_power"] = "50";
    humanoid.properties["rig_type"] = "R15";
    humanoid.properties["display_name"] = appearance.value("display_name").toString().toStdString();
    humanoid.properties["avatar_user_id"] = std::to_string(userId);
    humanoid.properties["appearance_items_json"] =
        QString::fromUtf8(QJsonDocument(appearance.value("items").toArray()).toJson(QJsonDocument::Compact)).toStdString();
    if (!add_instance(document_, std::move(humanoid), modelId, error)) {
        remove_instance_tree(document_, modelId);
        QMessageBox::warning(this, "Avatar", qstr(error));
        return;
    }

    struct BodyPart { const char* name; float x, y, z, sx, sy, sz; const char* color; };
    const BodyPart parts[] = {
        {"HumanoidRootPart", 0, 3.2f, 0, 1.0f, 2.0f, 0.6f, "#000000"},
        {"Head", 0, 5.65f, 0, 1.0f, 1.0f, 1.0f, nullptr},
        {"UpperTorso", 0, 4.35f, 0, 1.35f, 1.25f, 0.65f, nullptr},
        {"LowerTorso", 0, 3.45f, 0, 1.15f, 0.65f, 0.6f, nullptr},
        {"LeftUpperArm", -0.95f, 4.45f, 0, 0.48f, 0.8f, 0.5f, nullptr},
        {"LeftLowerArm", -0.95f, 3.65f, 0, 0.42f, 0.8f, 0.45f, nullptr},
        {"LeftHand", -0.95f, 3.15f, 0, 0.44f, 0.3f, 0.45f, nullptr},
        {"RightUpperArm", 0.95f, 4.45f, 0, 0.48f, 0.8f, 0.5f, nullptr},
        {"RightLowerArm", 0.95f, 3.65f, 0, 0.42f, 0.8f, 0.45f, nullptr},
        {"RightHand", 0.95f, 3.15f, 0, 0.44f, 0.3f, 0.45f, nullptr},
        {"LeftUpperLeg", -0.34f, 2.55f, 0, 0.55f, 0.95f, 0.58f, nullptr},
        {"LeftLowerLeg", -0.34f, 1.6f, 0, 0.48f, 0.9f, 0.52f, nullptr},
        {"LeftFoot", -0.34f, 0.95f, 0.16f, 0.5f, 0.35f, 0.85f, nullptr},
        {"RightUpperLeg", 0.34f, 2.55f, 0, 0.55f, 0.95f, 0.58f, nullptr},
        {"RightLowerLeg", 0.34f, 1.6f, 0, 0.48f, 0.9f, 0.52f, nullptr},
        {"RightFoot", 0.34f, 0.95f, 0.16f, 0.5f, 0.35f, 0.85f, nullptr}
    };
    for (const BodyPart& part : parts) {
        Instance limb;
        limb.class_name = "Part";
        limb.name = part.name;
        limb.transform[12] = part.x;
        limb.transform[13] = part.y;
        limb.transform[14] = part.z;
        limb.properties["size"] = std::to_string(part.sx) + "," + std::to_string(part.sy) + "," + std::to_string(part.sz);
        limb.properties["anchored"] = "true";
        limb.properties["can_collide"] = "false";
        limb.properties["material"] = "Fabric";
        limb.properties["body_part"] = part.name;
        if (std::string(part.name) == "HumanoidRootPart") {
            limb.properties["render"] = "false";
        } else if (std::string(part.name) == "Head") {
            limb.properties["color"] = utf8(headColor);
        } else if (std::string(part.name).find("Arm") != std::string::npos ||
                   std::string(part.name).find("Hand") != std::string::npos) {
            const bool left = std::string(part.name).rfind("Left", 0) == 0;
            limb.properties["color"] = utf8(left ? leftArmColor : rightArmColor);
        } else if (std::string(part.name).find("Leg") != std::string::npos ||
                   std::string(part.name).find("Foot") != std::string::npos) {
            const bool left = std::string(part.name).rfind("Left", 0) == 0;
            limb.properties["color"] = utf8(left ? leftLegColor : rightLegColor);
        } else {
            limb.properties["color"] = utf8(torsoColor);
        }
        const auto initialColor = limb.properties.find("color");
        if (initialColor != limb.properties.end())
            limb.properties["core_original_color"] = initialColor->second;
        if (!add_instance(document_, std::move(limb), modelId, error)) {
            remove_instance_tree(document_, modelId);
            QMessageBox::warning(this, "Avatar", qstr(error));
            return;
        }
    }

    auto& restPose = playCharacterRestPose_[modelId];
    for (const auto& bodyPart : document_.instances) {
        if (bodyPart.parent_id != modelId) continue;
        const auto partName = bodyPart.properties.find("body_part");
        if (partName == bodyPart.properties.end()) continue;
        restPose[partName->second] = {bodyPart.transform[12], bodyPart.transform[13], bodyPart.transform[14]};
    }

    // R15 articulation metadata. Motor6D records reference the named body parts;
    // the viewport uses the same rig to drive a procedural preview during play.
    engine::add_r15_joints(document_, modelId);

    Instance animations;
    animations.id = generate_instance_id();
    animations.class_name = "Folder";
    animations.name = "Animations";
    if (add_instance(document_, animations, modelId, error)) {
        for (const std::string clipName : {"Idle", "Walk", "Jump", "Fall"}) {
            Instance clip;
            clip.class_name = "Animation";
            clip.name = clipName;
            clip.properties["animation_type"] = "R15ProceduralPreview";
            clip.properties["looped"] = clipName == "Idle" || clipName == "Walk";
            clip.properties["duration"] = clipName == "Idle" ? "2.0" : "1.0";
            add_instance(document_, std::move(clip), animations.id, error);
        }
    }

    // The avatar endpoint returns catalog metadata, not mesh payloads. Keep the
    // accessory hierarchy editable and visibly represented with placeholder handles.
    const QJsonArray equippedItems = appearance.value("items").toArray();
    for (const QJsonValue& value : equippedItems) {
        const QJsonObject item = value.toObject();
        const qint64 catalogId = static_cast<qint64>(item.value("catalog_item_id").toDouble(0));
        const QString itemName = item.value("name").toString().trimmed();
        Instance accessory;
        accessory.class_name = "Accessory";
        accessory.name = utf8(itemName.isEmpty() ? QString("Accessory_%1").arg(catalogId) : itemName);
        accessory.properties["catalog_item_id"] = std::to_string(catalogId);
        accessory.properties["asset_type"] = item.value("asset_type").toString().toStdString();
        accessory.properties["creator_id"] = QString::number(item.value("creator_id").toVariant().toLongLong()).toStdString();
        if (!add_instance(document_, accessory, modelId, error)) continue;
        Instance handle;
        handle.class_name = "MeshPart";
        handle.name = "Handle";
        handle.transform[13] = 5.9f;
        handle.properties["size"] = "0.55,0.55,0.55";
        handle.properties["anchored"] = "true";
        handle.properties["can_collide"] = "false";
        handle.properties["material"] = "Metal";
        handle.properties["color"] = "#C5A46D";
        handle.properties["accessory_placeholder"] = "true";
        handle.properties["catalog_item_id"] = std::to_string(catalogId);
        add_instance(document_, std::move(handle), accessory.id, error);
    }

    if (runtimeSpawn) {
        engine::CharacterController controller;
        float walkSpeed = 16.0f, jumpPower = 50.0f, maxHealth = 100.0f;
        for (const auto& instance : document_.instances) {
            if (instance.class_name != "Humanoid" || instance.parent_id != modelId) continue;
            const auto number = [&instance](const char* key, float fallback) {
                const auto it = instance.properties.find(key);
                if (it == instance.properties.end()) return fallback;
                char* end = nullptr; const float value = std::strtof(it->second.c_str(), &end);
                return end && *end == '\0' && std::isfinite(value) ? value : fallback;
            };
            walkSpeed = number("walk_speed", walkSpeed);
            jumpPower = number("jump_power", jumpPower);
            maxHealth = number("max_health", maxHealth);
            break;
        }
        controller.configure(walkSpeed, jumpPower, maxHealth);
        float spawnX = 0.0f, spawnY = 3.2f, spawnZ = 0.0f;
        for (const auto& spawn : document_.instances) {
            if (spawn.class_name != "SpawnLocation") continue;
            spawnX = spawn.transform[12];
            spawnY = spawn.transform[13] + 0.5f;
            spawnZ = spawn.transform[14];
            const auto size = spawn.properties.find("size");
            if (size != spawn.properties.end()) {
                const QStringList dimensions = parseVector(qstr(size->second));
                if (dimensions.size() >= 2)
                    spawnY = spawn.transform[13] + std::max(0.1f, std::abs(dimensions[1].toFloat()) * 0.5f);
            }
            break;
        }
        controller.set_position(spawnX, spawnY, spawnZ);
        playCharacters_[modelId] = controller;
        playAnimationClock_[modelId] = 0.0f;
        playGroundHeights_[modelId] = spawnY;
    }

    if (runtimeSpawn) {
        std::string characterAddedId;
        for (const auto& candidate : document_.instances) {
            if (candidate.class_name != "Player" || candidate.parent_id.empty() ||
                !candidate.properties.count("local_player") || candidate.properties.at("local_player") != "true") continue;
            for (const auto& child : document_.instances) {
                if (child.parent_id == candidate.id && child.class_name == "BindableEvent" && child.name == "CharacterAdded") {
                    characterAddedId = child.id;
                    break;
                }
            }
            break;
        }
        if (!characterAddedId.empty()) {
            if (serverLuauSession_ && serverLuauSession_->running()) {
                const ScriptResult signal = serverLuauSession_->fire_event_instance(characterAddedId, modelId);
                if (!signal.output.empty()) appendOutput(qstr(signal.output));
            }
            if (clientLuauSession_ && clientLuauSession_->running()) {
                const ScriptResult signal = clientLuauSession_->fire_event_instance(characterAddedId, modelId);
                if (!signal.output.empty()) appendOutput(qstr(signal.output));
            }
        }
    }

    selectedId_ = qstr(modelId);
    selectedIds_ = {modelId};
    if (!runtimeSpawn) dirty_ = true;
    refreshExplorer();
    refreshProperties();
    refreshViewport();
    updateWindowTitle();
    const int itemCount = appearance.value("items").toArray().size();
    appendOutput(QString("%1 %2 (R15) with 15 Motor6D joints, procedural animation clips, Humanoid and %3 accessory placeholder(s).")
        .arg(QString::fromLatin1(runtimeSpawn ? "Spawned runtime avatar" : "Inserted avatar"))
        .arg(modelName).arg(itemCount));
    statusBar()->showMessage(runtimeSpawn ? "Your avatar was spawned in the playtest." : "Avatar inserted into Workspace.", 5000);
}

void StudioWindow::deleteSelected() {
    if (selectedIds_.empty() && !selectedId_.isEmpty()) selectedIds_.insert(selectedId_.toStdString());
    if (selectedIds_.empty()) return;
    for (const auto& id : selectedIds_) {
        const Instance* selected = find_instance(document_, id);
        if (selected && selected->parent_id.empty() && isServiceClass(selected->class_name)) {
            QMessageBox::information(this, "Delete Instance", "Core DataModel services cannot be deleted.");
            return;
        }
    }
    pushUndoState();
    // Remove only selected roots; descendants are deleted recursively by the DataModel.
    std::vector<std::string> roots;
    for (const auto& id : selectedIds_) {
        const Instance* selected = find_instance(document_, id);
        if (!selected) continue;
        bool hasSelectedAncestor = false;
        for (std::string parent = selected->parent_id; !parent.empty();) {
            if (selectedIds_.count(parent)) { hasSelectedAncestor = true; break; }
            const Instance* ancestor = find_instance(document_, parent);
            parent = ancestor ? ancestor->parent_id : std::string{};
        }
        if (!hasSelectedAncestor) roots.push_back(id);
    }
    for (const auto& id : roots) remove_instance_tree(document_, id);
    selectedIds_.clear(); selectedId_.clear(); dirty_ = true;
    refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
    appendOutput(QString("Deleted %1 selected instance(s) and their descendants.").arg(roots.size()));
}

void StudioWindow::rotateSelected() {
    if (selectedIds_.empty() && !selectedId_.isEmpty()) selectedIds_.insert(selectedId_.toStdString());
    if (selectedIds_.empty()) return;
    pushUndoState();
    const float radians = 15.0f * 3.14159265358979323846f / 180.0f;
    const float c = std::cos(radians), s = std::sin(radians);
    for (auto& selected : document_.instances) {
        if (!selectedIds_.count(selected.id)) continue;
        const float m0 = selected.transform[0], m2 = selected.transform[2];
        const float m8 = selected.transform[8], m10 = selected.transform[10];
        selected.transform[0] = m0 * c + m2 * s;
        selected.transform[2] = -m0 * s + m2 * c;
        selected.transform[8] = m8 * c + m10 * s;
        selected.transform[10] = -m8 * s + m10 * c;
        selected.properties_json.clear();
    }
    dirty_ = true; refreshViewport(); updateWindowTitle();
}

void StudioWindow::scaleSelected() {
    if (selectedIds_.empty() && !selectedId_.isEmpty()) selectedIds_.insert(selectedId_.toStdString());
    if (selectedIds_.empty()) return;
    pushUndoState();
    for (auto& selected : document_.instances) {
        if (!selectedIds_.count(selected.id)) continue;
        QStringList size = parseVector(qstr(selected.properties["size"]));
        if (size.size() < 3) size = {"4", "1", "2"};
        for (QString& component : size) {
            float value = std::clamp(component.toFloat() * 1.1f, 0.1f, 1000.0f);
            if (snapSettings_.enabled) value = std::max(0.1f, engine::snap_value(value, snapSettings_.scale));
            component = QString::number(value, 'f', 2);
        }
        selected.properties["size"] = utf8(size[0] + "," + size[1] + "," + size[2]);
        selected.properties_json.clear();
    }
    dirty_ = true; refreshProperties(); refreshViewport(); updateWindowTitle();
}

void StudioWindow::pushUndoState() {
    if (playing_ || applyingHistory_) return;
    undoStack_.push_back(document_);
    if (undoStack_.size() > 100) undoStack_.erase(undoStack_.begin());
    redoStack_.clear();
}

void StudioWindow::undo() {
    if (playing_) { appendOutput("Stop the simulation before undoing editor changes."); return; }
    if (undoStack_.empty()) return;
    applyingHistory_ = true;
    redoStack_.push_back(document_);
    document_ = std::move(undoStack_.back());
    undoStack_.pop_back();
    std::erase_if(selectedIds_, [this](const std::string& id) { return !find_instance(document_, id); });
    if (!find_instance(document_, selectedId_.toStdString()))
        selectedId_ = selectedIds_.empty() ? QString{} : qstr(*selectedIds_.begin());
    applyingHistory_ = false;
    dirty_ = true; refreshExplorer(); refreshProperties(); refreshViewport(); selectionChanged(); updateWindowTitle();
    appendOutput("Undo completed.");
}

void StudioWindow::redo() {
    if (playing_) { appendOutput("Stop the simulation before redoing editor changes."); return; }
    if (redoStack_.empty()) return;
    applyingHistory_ = true;
    undoStack_.push_back(document_);
    document_ = std::move(redoStack_.back());
    redoStack_.pop_back();
    std::erase_if(selectedIds_, [this](const std::string& id) { return !find_instance(document_, id); });
    if (!find_instance(document_, selectedId_.toStdString()))
        selectedId_ = selectedIds_.empty() ? QString{} : qstr(*selectedIds_.begin());
    applyingHistory_ = false;
    dirty_ = true; refreshExplorer(); refreshProperties(); refreshViewport(); selectionChanged(); updateWindowTitle();
    appendOutput("Redo completed.");
}

void StudioWindow::manageProjectBranches() {
    if (filePath_.isEmpty()) {
        QMessageBox::information(this, "Project Branches", "Save this project locally before creating branches.");
        return;
    }
    platform::ProjectBranchStore store(nativePath(filePath_));
    std::string error;
    const auto branches = store.list(error);
    if (!error.empty()) { QMessageBox::critical(this, "Project Branches", qstr(error)); return; }
    QStringList names;
    for (const auto& branch : branches)
        names.push_back(QString("%1 (%2 snapshots)").arg(qstr(branch.name)).arg(branch.snapshots));
    QStringList actions = {"Create Branch", "Commit Current State", "Checkout Branch", "Delete Branch"};
    bool ok = false;
    const QString action = QInputDialog::getItem(this, "Project Branches", "Action:", actions, 0, false, &ok);
    if (!ok) return;
    if (action == "Create Branch") {
        const QString name = QInputDialog::getText(this, "Create Branch", "Branch name:", QLineEdit::Normal, "feature-work", &ok);
        if (!ok || name.trimmed().isEmpty()) return;
        if (!store.create(utf8(name.trimmed()), document_, error)) QMessageBox::critical(this, "Project Branches", qstr(error));
        else appendOutput("Created local branch " + name.trimmed());
        return;
    }
    if (names.isEmpty()) { QMessageBox::information(this, "Project Branches", "No local branches exist yet."); return; }
    const QString selected = QInputDialog::getItem(this, "Project Branches", "Branch:", names, 0, false, &ok);
    if (!ok) return;
    const int index = names.indexOf(selected);
    if (index < 0) return;
    const std::string name = branches[static_cast<std::size_t>(index)].name;
    if (action == "Commit Current State") {
        if (!store.commit(name, document_, error)) QMessageBox::critical(this, "Project Branches", qstr(error));
        else appendOutput("Committed snapshot to local branch " + qstr(name));
    } else if (action == "Checkout Branch") {
        if (dirty_ && QMessageBox::question(this, "Checkout Branch", "Discard current unsaved changes and checkout this branch?") != QMessageBox::Yes) return;
        ATDocument branchDocument;
        if (!store.checkout(name, branchDocument, error)) QMessageBox::critical(this, "Project Branches", qstr(error));
        else setDocument(std::move(branchDocument), filePath_);
    } else if (action == "Delete Branch") {
        if (QMessageBox::question(this, "Delete Branch", "Delete local branch '" + qstr(name) + "'?") != QMessageBox::Yes) return;
        if (!store.remove(name, error)) QMessageBox::critical(this, "Project Branches", qstr(error));
        else appendOutput("Deleted local branch " + qstr(name));
    }
}

void StudioWindow::captureProjectThumbnail() {
    if (!viewport_) return;
    QString suggestion = filePath_.isEmpty() ? QDir::currentPath() + "/AltoriaThumbnail.png" :
        QFileInfo(filePath_).absolutePath() + "/" + QFileInfo(filePath_).completeBaseName() + ".png";
    const QString path = QFileDialog::getSaveFileName(this, "Capture Viewport Thumbnail", suggestion, "PNG Image (*.png)");
    if (path.isEmpty()) return;
    const QImage image = viewport_->grabFramebuffer();
    if (image.isNull() || !image.save(path, "PNG")) {
        QMessageBox::critical(this, "Thumbnail", "The viewport image could not be saved.");
        return;
    }
    appendOutput("Saved viewport thumbnail to " + path);
}

void StudioWindow::runLocalDedicatedServer() {
    if (localServerProcess_ && localServerProcess_->state() != QProcess::NotRunning) {
        localServerProcess_->terminate();
        if (!localServerProcess_->waitForFinished(3000)) localServerProcess_->kill();
        appendOutput("Stopped the local dedicated server process.");
        return;
    }
    if (dirty_ && QMessageBox::question(this, "Dedicated Server", "Save the current place before starting the server?") == QMessageBox::Yes) {
        if (!saveProject()) return;
    }
    QString placePath = filePath_;
    if (placePath.isEmpty() || dirty_) {
        auto* temporary = new QTemporaryFile(QDir::tempPath() + "/AltoriaPlayServer-XXXXXX.atpf", this);
        temporary->setAutoRemove(false);
        if (!temporary->open()) { QMessageBox::critical(this, "Dedicated Server", "Could not create a temporary ATPF file."); temporary->deleteLater(); return; }
        placePath = temporary->fileName();
        temporary->close();
        QString error;
        if (!writeDocumentFile(placePath, document_, error)) {
            QMessageBox::critical(this, "Dedicated Server", error); QFile::remove(placePath); temporary->deleteLater(); return;
        }
        temporary->deleteLater();
    }
    const QString executable = QCoreApplication::applicationDirPath() + "/altoria-game-server.exe";
    if (!QFileInfo::exists(executable)) {
        QMessageBox::warning(this, "Dedicated Server", "altoria-game-server.exe was not found beside Studio. Build/package the altoria-game-server target first.");
        return;
    }
    bool ok = false;
    const int port = QInputDialog::getInt(this, "Dedicated Server", "TCP/ENet port:", 27015, 1, 65535, 1, &ok);
    if (!ok) return;
    localServerProcess_ = new QProcess(this);
    connect(localServerProcess_, &QProcess::readyReadStandardOutput, this, [this]() {
        appendOutput(QString::fromUtf8(localServerProcess_->readAllStandardOutput()).trimmed());
    });
    connect(localServerProcess_, &QProcess::readyReadStandardError, this, [this]() {
        appendOutput(QString::fromUtf8(localServerProcess_->readAllStandardError()).trimmed());
    });
    connect(localServerProcess_, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
        [this](int code, QProcess::ExitStatus) { appendOutput(QString("Dedicated server exited with code %1.").arg(code)); });
    localServerProcess_->start(executable, {"--place", placePath, "--port", QString::number(port)});
    if (!localServerProcess_->waitForStarted(3000)) {
        QMessageBox::critical(this, "Dedicated Server", "The dedicated server process could not be started: " + localServerProcess_->errorString());
        localServerProcess_->deleteLater(); localServerProcess_ = nullptr; return;
    }
    appendOutput(QString("Started local dedicated server on port %1 for %2.").arg(port).arg(placePath));
}

void StudioWindow::createTerrain() {
    if (playing_) return;
    pushUndoState();
    Instance terrain;
    terrain.id = generate_instance_id();
    terrain.class_name = "Terrain";
    terrain.name = "Terrain";
    if (auto* workspace = find_service(document_, "Workspace")) terrain.parent_id = workspace->id;
    terrain.transform[13] = -1.0f;
    engine::TerrainGrid grid;
    if (!grid.create(33, 33, 4.0f, 0.0f)) {
        appendOutput("Could not allocate the terrain heightfield.");
        return;
    }
    grid.apply_to(terrain);
    document_.instances.push_back(std::move(terrain));
    selectedId_ = qstr(document_.instances.back().id);
    selectedIds_ = {document_.instances.back().id};
    dirty_ = true; refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
    appendOutput("Created a 33 × 33 editable terrain heightfield. Use Model > Terrain Brush tools to sculpt and paint.");
}

void StudioWindow::sculptTerrain(const QString& mode) {
    if (playing_) return;
    auto it = std::find_if(document_.instances.begin(), document_.instances.end(), [this](const Instance& instance) {
        return instance.class_name == "Terrain" && (selectedId_.isEmpty() || instance.id == selectedId_.toStdString());
    });
    if (it == document_.instances.end()) it = std::find_if(document_.instances.begin(), document_.instances.end(),
        [](const Instance& instance) { return instance.class_name == "Terrain"; });
    if (it == document_.instances.end()) {
        QMessageBox::information(this, "Terrain", "Create a sculptable terrain first.");
        return;
    }
    bool ok = false;
    const double radius = QInputDialog::getDouble(this, "Terrain Brush", "Brush radius:", 20.0, 1.0, 256.0, 1, &ok);
    if (!ok) return;
    const double strength = QInputDialog::getDouble(this, "Terrain Brush", "Brush strength:", 1.5, 0.05, 100.0, 2, &ok);
    if (!ok) return;
    const double centerX = QInputDialog::getDouble(this, "Terrain Brush", "Center X (terrain-local):", 0.0, -10000.0, 10000.0, 2, &ok);
    if (!ok) return;
    const double centerZ = QInputDialog::getDouble(this, "Terrain Brush", "Center Z (terrain-local):", 0.0, -10000.0, 10000.0, 2, &ok);
    if (!ok) return;
    engine::TerrainGrid grid;
    std::string error;
    if (!engine::TerrainGrid::from_instance(*it, grid, error)) {
        QMessageBox::critical(this, "Terrain", qstr(error)); return;
    }
    pushUndoState();
    if (!grid.sculpt(static_cast<float>(centerX), static_cast<float>(centerZ),
                     static_cast<float>(radius), static_cast<float>(strength), utf8(mode), 0.0f)) {
        appendOutput("Terrain brush did not change any cells."); return;
    }
    grid.apply_to(*it); dirty_ = true; refreshProperties(); refreshViewport(); updateWindowTitle();
    appendOutput(QString("Applied terrain %1 brush at local X=%2, Z=%3.").arg(mode).arg(centerX).arg(centerZ));
}

void StudioWindow::paintTerrain() {
    if (playing_) return;
    auto it = std::find_if(document_.instances.begin(), document_.instances.end(), [this](const Instance& instance) {
        return instance.class_name == "Terrain" && (selectedId_.isEmpty() || instance.id == selectedId_.toStdString());
    });
    if (it == document_.instances.end()) it = std::find_if(document_.instances.begin(), document_.instances.end(),
        [](const Instance& instance) { return instance.class_name == "Terrain"; });
    if (it == document_.instances.end()) { QMessageBox::information(this, "Terrain", "Create a sculptable terrain first."); return; }
    bool ok = false;
    const QString material = QInputDialog::getItem(this, "Paint Terrain", "Material:",
        QStringList{"Grass", "Rock", "Sand", "Snow", "Mud", "Water"}, 0, false, &ok);
    if (!ok) return;
    const double radius = QInputDialog::getDouble(this, "Paint Terrain", "Brush radius:", 20.0, 1.0, 256.0, 1, &ok);
    if (!ok) return;
    const double centerX = QInputDialog::getDouble(this, "Paint Terrain", "Center X (terrain-local):", 0.0, -10000.0, 10000.0, 2, &ok);
    if (!ok) return;
    const double centerZ = QInputDialog::getDouble(this, "Paint Terrain", "Center Z (terrain-local):", 0.0, -10000.0, 10000.0, 2, &ok);
    if (!ok) return;
    engine::TerrainGrid grid; std::string error;
    if (!engine::TerrainGrid::from_instance(*it, grid, error)) { QMessageBox::critical(this, "Terrain", qstr(error)); return; }
    pushUndoState();
    grid.paint(static_cast<float>(centerX), static_cast<float>(centerZ), static_cast<float>(radius), utf8(material));
    grid.apply_to(*it); dirty_ = true; refreshProperties(); refreshViewport(); updateWindowTitle();
    appendOutput(QString("Painted terrain material %1 at local X=%2, Z=%3.").arg(material).arg(centerX).arg(centerZ));
}

void StudioWindow::startTerrainBrush(const QString& mode) {
    if (playing_ || !viewport_) return;
    const auto terrain = std::find_if(document_.instances.begin(), document_.instances.end(), [this](const Instance& instance) {
        return instance.class_name == "Terrain" && (selectedId_.isEmpty() || instance.id == selectedId_.toStdString());
    });
    const auto fallback = std::find_if(document_.instances.begin(), document_.instances.end(), [](const Instance& instance) {
        return instance.class_name == "Terrain";
    });
    if (terrain == document_.instances.end() && fallback == document_.instances.end()) {
        QMessageBox::information(this, "Terrain Brush", "Create a sculptable terrain first."); return;
    }
    bool ok = false;
    const double radius = QInputDialog::getDouble(this, "Interactive Terrain Brush", "Brush radius:", terrainBrushRadius_, 0.5, 512.0, 1, &ok);
    if (!ok) return;
    double strength = terrainBrushStrength_;
    if (mode != "paint") {
        strength = QInputDialog::getDouble(this, "Interactive Terrain Brush", "Brush strength:", terrainBrushStrength_, 0.01, 100.0, 2, &ok);
        if (!ok) return;
    } else {
        const QString material = QInputDialog::getItem(this, "Interactive Terrain Brush", "Material:",
            QStringList{"Grass", "Rock", "Sand", "Snow", "Mud", "Water"}, 0, false, &ok);
        if (!ok) return;
        terrainBrushMaterial_ = material;
    }
    terrainBrushMode_ = mode; terrainBrushRadius_ = static_cast<float>(radius); terrainBrushStrength_ = static_cast<float>(strength);
    viewport_->setTerrainBrush(true, mode, terrainBrushRadius_);
    statusBar()->showMessage(QString("Terrain %1 brush active — left-drag to paint/sculpt; choose Model > Stop Terrain Brush to exit.").arg(mode));
}

void StudioWindow::applyTerrainBrushPoint(float localX, float localZ) {
    if (playing_ || terrainBrushMode_.isEmpty() || !std::isfinite(localX) || !std::isfinite(localZ)) return;
    auto it = std::find_if(document_.instances.begin(), document_.instances.end(), [this](const Instance& instance) {
        return instance.class_name == "Terrain" && (selectedId_.isEmpty() || instance.id == selectedId_.toStdString());
    });
    if (it == document_.instances.end()) it = std::find_if(document_.instances.begin(), document_.instances.end(),
        [](const Instance& instance) { return instance.class_name == "Terrain"; });
    if (it == document_.instances.end()) return;
    engine::TerrainGrid grid; std::string error;
    if (!engine::TerrainGrid::from_instance(*it, grid, error)) { appendOutput(qstr(error)); return; }
    bool changed = false;
    if (terrainBrushMode_ == "paint") {
        changed = grid.paint(localX, localZ, terrainBrushRadius_, utf8(terrainBrushMaterial_));
    } else {
        changed = grid.sculpt(localX, localZ, terrainBrushRadius_, terrainBrushStrength_, utf8(terrainBrushMode_), 0.0f);
    }
    if (!changed) return;
    grid.apply_to(*it); terrainStrokeChanged_ = true; dirty_ = true;
    if (viewport_) viewport_->update();
}

void StudioWindow::importSound() {
#ifndef ALTORIA_HAS_QT_MULTIMEDIA
    QMessageBox::information(this, "Audio Preview", "This Qt installation does not include Qt Multimedia. Install the Qt Multimedia component and rebuild Studio to enable WAV preview.");
#else
    const QString source = QFileDialog::getOpenFileName(this, "Insert WAV Sound", {}, "Wave audio (*.wav)");
    if (source.isEmpty()) return;
    const QFileInfo sourceInfo(source);
    QString storedPath = sourceInfo.absoluteFilePath();
    if (!filePath_.isEmpty()) {
        const QString assetDirectory = QFileInfo(filePath_).absolutePath() + "/.altoria_assets/audio";
        if (!QDir().mkpath(assetDirectory)) {
            QMessageBox::warning(this, "Insert Sound", "Could not create the project's audio asset directory.");
            return;
        }
        const QString destination = assetDirectory + "/" + sourceInfo.fileName();
        if (QFileInfo::exists(destination) && !QFile::remove(destination)) {
            QMessageBox::warning(this, "Insert Sound", "Could not replace the existing audio asset.");
            return;
        }
        if (!QFile::copy(source, destination)) {
            QMessageBox::warning(this, "Insert Sound", "Could not copy the audio file into the project.");
            return;
        }
        storedPath = QDir(QFileInfo(filePath_).absolutePath()).relativeFilePath(destination);
    }
    pushUndoState();
    Instance sound;
    sound.class_name = "Sound";
    sound.name = utf8(sourceInfo.completeBaseName());
    sound.properties["sound_file"] = utf8(storedPath);
    sound.properties["volume"] = "0.8";
    sound.properties["looped"] = "false";
    auto* service = find_service(document_, "SoundService");
    std::string error;
    if (!service || !add_instance(document_, sound, service->id, error)) {
        QMessageBox::warning(this, "Insert Sound", qstr(error.empty() ? "SoundService is unavailable." : error));
        return;
    }
    selectedId_ = qstr(document_.instances.back().id);
    selectedIds_ = {selectedId_.toStdString()};
    if (!previewSound_) previewSound_ = new QSoundEffect(this);
    previewSound_->setSource(QUrl::fromLocalFile(QFileInfo(storedPath).isAbsolute()
        ? storedPath : QFileInfo(filePath_).absolutePath() + "/" + storedPath));
    previewSound_->setVolume(0.8f);
    previewSound_->play();
    dirty_ = true;
    refreshExplorer(); selectionChanged(); updateWindowTitle();
    appendOutput(QString("Inserted WAV sound asset: %1").arg(storedPath));
#endif
}

void StudioWindow::previewSelectedSound() {
#ifndef ALTORIA_HAS_QT_MULTIMEDIA
    QMessageBox::information(this, "Audio Preview", "Install Qt Multimedia in your Qt 6.12.1 MSVC kit and rebuild to enable audio preview.");
#else
    const auto* sound = selectedInstance();
    if (!sound || sound->class_name != "Sound") {
        QMessageBox::information(this, "Audio Preview", "Select a Sound instance in Explorer first.");
        return;
    }
    const auto pathIt = sound->properties.find("sound_file");
    if (pathIt == sound->properties.end() || pathIt->second.empty()) {
        QMessageBox::warning(this, "Audio Preview", "The selected Sound has no sound_file asset path.");
        return;
    }
    QString path = qstr(pathIt->second);
    if (QFileInfo(path).isRelative()) path = QFileInfo(filePath_).absolutePath() + "/" + path;
    if (!QFileInfo::exists(path)) {
        QMessageBox::warning(this, "Audio Preview", "Audio file was not found: " + path);
        return;
    }
    if (!previewSound_) previewSound_ = new QSoundEffect(this);
    bool ok = false;
    float volume = 0.8f;
    const auto volumeIt = sound->properties.find("volume");
    if (volumeIt != sound->properties.end()) {
        const float candidate = QString::fromStdString(volumeIt->second).toFloat(&ok);
        if (ok && std::isfinite(candidate)) volume = std::clamp(candidate, 0.0f, 1.0f);
    }
    const auto loopIt = sound->properties.find("looped");
    const bool looped = loopIt != sound->properties.end() && loopIt->second == "true";
    previewSound_->stop();
    previewSound_->setSource(QUrl::fromLocalFile(path));
    previewSound_->setLoopCount(looped ? QSoundEffect::Infinite : 1);
    previewSound_->setVolume(volume);
    previewSound_->play();
    appendOutput("Previewing sound: " + path);
#endif
}

void StudioWindow::chooseMaterial() {
    Instance* instance = selectedInstance();
    if (!instance) { QMessageBox::information(this, "Material", "Select a Part first."); return; }
    const QColor initial(qstr(instance->properties.count("color") ? instance->properties.at("color") : "#5b9bd5"));
    const QColor selected = QColorDialog::getColor(initial, this, "Part Material Color", QColorDialog::ShowAlphaChannel);
    if (!selected.isValid()) return;
    pushUndoState();
    instance->properties["color"] = selected.name(QColor::HexArgb).toStdString();
    instance->properties["material"] = "Custom";
    instance->properties_json.clear(); dirty_ = true;
    refreshProperties(); refreshViewport(); updateWindowTitle();
    appendOutput("Applied custom material color to " + qstr(instance->name));
}

void StudioWindow::toggleCorePlayerList() {
    if (!playing_ || !corePlayersDock_) return;
    corePlayersDock_->setVisible(!corePlayersDock_->isVisible());
    if (corePlayersDock_->isVisible()) corePlayersDock_->raise();
    if (viewport_) viewport_->setFocus(Qt::ShortcutFocusReason);
}

void StudioWindow::toggleCoreEscapeMenu() {
    if (!playing_) return;
    pressedPlayKeys_.clear();
    if (coreEscapeDialog_ && coreEscapeDialog_->isVisible()) {
        coreEscapeDialog_->hide();
        if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
        return;
    }
    if (!coreEscapeDialog_) {
        coreEscapeDialog_ = new QDialog(this);
        coreEscapeDialog_->setWindowTitle("Playtest menu");
        coreEscapeDialog_->setModal(false);
        auto* menuLayout = new QVBoxLayout(coreEscapeDialog_);
        auto* resume = new QPushButton("Resume playtest", coreEscapeDialog_);
        auto* playerList = new QPushButton("Player list", coreEscapeDialog_);
        auto* controls = new QPushButton("CoreControls — Help", coreEscapeDialog_);
        auto* settings = new QPushButton("In-game settings", coreEscapeDialog_);
        auto* reset = new QPushButton("Reset character", coreEscapeDialog_);
        auto* respawn = new QPushButton("Respawn", coreEscapeDialog_);
        auto* report = new QPushButton("Report player", coreEscapeDialog_);
        auto* exit = new QPushButton("Stop playtest", coreEscapeDialog_);
        for (auto* button : {resume, playerList, controls, settings, reset, respawn, report, exit})
            menuLayout->addWidget(button);
        connect(resume, &QPushButton::clicked, this, [this] {
            if (coreEscapeDialog_) coreEscapeDialog_->hide();
            pressedPlayKeys_.clear();
            if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
        });
        connect(playerList, &QPushButton::clicked, this, [this] {
            if (coreEscapeDialog_) coreEscapeDialog_->hide();
            if (corePlayersDock_) { corePlayersDock_->show(); corePlayersDock_->raise(); }
            if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
        });
        connect(controls, &QPushButton::clicked, this, [this] {
            QMessageBox::information(this, "CoreControls",
                "WASD: move\nSpace: jump\nShift: sprint\nH: debug damage (Studio only)\nR: respawn\nTab: player list\nEsc: game menu");
            if (coreEscapeDialog_) coreEscapeDialog_->raise();
        });
        connect(settings, &QPushButton::clicked, this, [this] {
            QDialog dialog(this);
            dialog.setWindowTitle("Playtest settings");
            auto* layout = new QVBoxLayout(&dialog);
            auto* hud = new QCheckBox("Show CoreGUI health and backpack", &dialog);
            hud->setChecked(coreGuiDock_ && coreGuiDock_->isVisible());
            auto* players = new QCheckBox("Show player list", &dialog);
            players->setChecked(corePlayersDock_ && corePlayersDock_->isVisible());
            layout->addWidget(hud);
            layout->addWidget(players);
            auto* apply = new QPushButton("Apply", &dialog);
            layout->addWidget(apply);
            connect(apply, &QPushButton::clicked, &dialog, &QDialog::accept);
            if (dialog.exec() == QDialog::Accepted) {
                if (coreGuiDock_) coreGuiDock_->setVisible(hud->isChecked());
                if (corePlayersDock_) corePlayersDock_->setVisible(players->isChecked());
            }
            if (coreEscapeDialog_) coreEscapeDialog_->raise();
        });
        connect(reset, &QPushButton::clicked, this, [this] {
            if (coreEscapeDialog_) coreEscapeDialog_->hide();
            resetCoreCharacter();
        });
        connect(respawn, &QPushButton::clicked, this, [this] {
            if (coreEscapeDialog_) coreEscapeDialog_->hide();
            resetCoreCharacter();
        });
        connect(report, &QPushButton::clicked, this, [this] {
            QMessageBox::information(this, "Report player",
                "This Studio Playtest is a local single-player simulation. There is no remote player to report.");
            if (coreEscapeDialog_) coreEscapeDialog_->raise();
        });
        connect(exit, &QPushButton::clicked, this, [this] {
            if (coreEscapeDialog_) coreEscapeDialog_->hide();
            stopPlay();
        });
        auto* escapeShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), coreEscapeDialog_);
        escapeShortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(escapeShortcut, &QShortcut::activated, this, [this] {
            if (coreEscapeDialog_) coreEscapeDialog_->hide();
            pressedPlayKeys_.clear();
            if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
        });
        auto* playerListShortcut = new QShortcut(QKeySequence(Qt::Key_Tab), coreEscapeDialog_);
        playerListShortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(playerListShortcut, &QShortcut::activated, this, [this] {
            if (coreEscapeDialog_) coreEscapeDialog_->hide();
            if (corePlayersDock_) { corePlayersDock_->show(); corePlayersDock_->raise(); }
            pressedPlayKeys_.clear();
            if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
        });
    }
    coreEscapeDialog_->show();
    coreEscapeDialog_->raise();
}

void StudioWindow::resetCoreCharacter() {
    if (!playing_ || playCharacters_.empty()) return;
    auto controllerIt = playCharacters_.end();
    for (const auto& player : document_.instances) {
        if (player.class_name != "Player") continue;
        const auto local = player.properties.find("local_player");
        const auto character = player.properties.find("character_id");
        if (local != player.properties.end() && local->second == "true" && character != player.properties.end()) {
            controllerIt = playCharacters_.find(character->second);
            break;
        }
    }
    if (controllerIt == playCharacters_.end()) controllerIt = playCharacters_.begin();
    float spawnX = 0.0f, spawnY = 3.2f, spawnZ = 0.0f;
    for (const auto& instance : document_.instances) {
        if (instance.class_name != "SpawnLocation") continue;
        spawnX = instance.transform[12];
        spawnY = instance.transform[13] + 0.5f;
        spawnZ = instance.transform[14];
        const auto size = instance.properties.find("size");
        if (size != instance.properties.end()) {
            const QStringList dimensions = parseVector(qstr(size->second));
            if (dimensions.size() >= 2) spawnY = instance.transform[13] + std::max(0.1f, std::abs(dimensions[1].toFloat()) * 0.5f);
        }
        break;
    }
    controllerIt->second.respawn(spawnX, spawnY, spawnZ);
    playGroundHeights_[controllerIt->first] = spawnY;
    pressedPlayKeys_.clear();
    refreshCoreHealth();
    appendOutput("Local Playtest character respawned at the active spawn location.");
    if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
}

void StudioWindow::refreshCoreHealth() {
    if (!coreHealthBar_) return;
    auto controllerIt = playCharacters_.end();
    for (const auto& player : document_.instances) {
        if (player.class_name != "Player") continue;
        const auto local = player.properties.find("local_player");
        const auto character = player.properties.find("character_id");
        if (local != player.properties.end() && local->second == "true" && character != player.properties.end()) {
            controllerIt = playCharacters_.find(character->second);
            break;
        }
    }
    if (controllerIt == playCharacters_.end() && !playCharacters_.empty()) controllerIt = playCharacters_.begin();
    if (controllerIt == playCharacters_.end()) {
        coreHealthBar_->setRange(0, 100);
        coreHealthBar_->setValue(0);
        coreHealthBar_->setFormat("Health unavailable");
        return;
    }
    const auto& character = controllerIt->second;
    const int maximum = qBound(1, qRound(character.max_health()), 100000);
    const int current = qBound(0, qRound(character.health()), maximum);
    coreHealthBar_->setRange(0, maximum);
    coreHealthBar_->setValue(current);
    coreHealthBar_->setFormat(QString("Health %1 / %2").arg(current).arg(maximum));
}

void StudioWindow::startPlay() {
    if (playing_) return;
    // Capture the edit-time document first. Script changes and physics results are
    // runtime-only and are rolled back when Stop is pressed.
    playSnapshot_ = document_;
    playWasDirty_ = dirty_;

    struct StartupScript { std::string name; std::string source; bool local = false; };
    std::vector<StartupScript> startupScripts;
    for (const auto& instance : document_.instances) {
        if (instance.class_name != "Script" && instance.class_name != "LocalScript") continue;
        const auto source = instance.properties.find("source");
        if (source != instance.properties.end() && !source->second.empty())
            startupScripts.push_back({instance.name, source->second, instance.class_name == "LocalScript"});
    }
    // Older ATPF documents may predate RunService. Add its runtime signals for
    // this session only; Stop restores the captured edit document.
    if (!find_service(document_, "RunService")) {
        Instance service;
        service.class_name = "RunService"; service.name = "RunService";
        service.properties["service"] = "true";
        std::string error;
        if (!add_instance(document_, service, {}, error)) appendOutput("Could not create RunService: " + qstr(error));
    }
    if (auto* runService = find_service(document_, "RunService")) {
        const std::string runServiceId = runService->id;
        for (const char* signalName : {"Heartbeat", "Stepped", "RenderStepped"}) {
            const bool exists = std::any_of(document_.instances.begin(), document_.instances.end(), [&](const Instance& item) {
                return item.parent_id == runServiceId && item.name == signalName && item.class_name == "BindableEvent";
            });
            if (!exists) {
                Instance signal; signal.class_name = "BindableEvent"; signal.name = signalName;
                signal.properties["engine_signal"] = "true";
                std::string error;
                if (!add_instance(document_, signal, runServiceId, error)) appendOutput("Could not create RunService signal: " + qstr(error));
            }
        }
    }

    if (!physicsWorld_) physicsWorld_ = create_physics_world();
    if (!physicsWorld_ || !physicsWorld_->init(PhysicsConfig{})) {
        QMessageBox::critical(this, "Play", "Could not initialize the physics world.");
        physicsWorld_.reset();
        serverLuauSession_.reset(); clientLuauSession_.reset();
        document_ = std::move(playSnapshot_); dirty_ = playWasDirty_;
        refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
        return;
    }
    playBodies_.clear();
    playCharacters_.clear(); playAnimationClock_.clear(); playGroundHeights_.clear(); playCharacterRestPose_.clear();
    for (const auto& instance : document_.instances) {
        if (instance.class_name != "Part" && instance.class_name != "MeshPart" && instance.class_name != "SpawnLocation") continue;
        // The current R15 placeholder rig is a visual assembly; do not let its
        // individual body-part proxies fall independently in the box physics world.
        if (instance.properties.count("body_part")) continue;
        RigidBodyDesc body;
        const auto anchoredIt = instance.properties.find("anchored");
        const bool anchored = anchoredIt != instance.properties.end() && anchoredIt->second == "true";
        body.type = anchored ? BodyType::Static : BodyType::Dynamic;
        body.use_gravity = !anchored;
        body.position = {instance.transform[12], instance.transform[13], instance.transform[14]};
        QStringList dimensions = parseVector(qstr(instance.properties.count("size") ? instance.properties.at("size") : "4,1,2"));
        if (dimensions.size() >= 3) {
            body.half_extents = {std::max(0.05f, dimensions[0].toFloat() * 0.5f),
                                 std::max(0.05f, dimensions[1].toFloat() * 0.5f),
                                 std::max(0.05f, dimensions[2].toFloat() * 0.5f)};
        }
        body.mass = 1.0f;
        body.restitution = 0.15f;
        body.friction = 0.65f;
        const BodyID id = physicsWorld_->add_body(body);
        if (id != kInvalidBody) playBodies_.emplace_back(instance.id, id);
    }
    playing_ = true;
    if (!coreGuiDock_) {
        coreGuiDock_ = new QDockWidget("CoreGUI · Playtest", this);
        coreGuiDock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
        auto* panel = new QWidget(coreGuiDock_);
        auto* layout = new QVBoxLayout(panel);
        coreUserLabel_ = new QLabel("LocalPlayer", panel);
        coreUserLabel_->setObjectName("CoreGuiUserLabel");
        layout->addWidget(coreUserLabel_);
        coreHealthBar_ = new QProgressBar(panel);
        coreHealthBar_->setRange(0, 100);
        coreHealthBar_->setValue(100);
        coreHealthBar_->setFormat("Health %v / %m");
        layout->addWidget(coreHealthBar_);
        auto* backpack = new QPushButton("Backpack", panel);
        layout->addWidget(backpack);
        connect(backpack, &QPushButton::clicked, this, [this] {
            const QStringList items = coreBackpackEntries(document_);
            QMessageBox::information(this, "Backpack",
                items.isEmpty() ? "Your backpack is empty. Tools under StarterPack, StarterGear or the local Player's Backpack appear here."
                                : items.join("\n"));
            if (viewport_) viewport_->setFocus(Qt::OtherFocusReason);
        });
        coreGuiDock_->setWidget(panel);
        addDockWidget(Qt::TopDockWidgetArea, coreGuiDock_);
        corePlayersDock_ = new QDockWidget("Players (Tab)", this);
        corePlayersList_ = new QListWidget(corePlayersDock_);
        corePlayersDock_->setWidget(corePlayersList_);
        addDockWidget(Qt::RightDockWidgetArea, corePlayersDock_);
        corePlayersDock_->hide();
    } else {
        coreGuiDock_->show();
    }
    if (coreUserLabel_) coreUserLabel_->setText("LocalPlayer");
    if (coreHealthBar_) { coreHealthBar_->setRange(0, 100); coreHealthBar_->setValue(100); }
    if (corePlayersList_) {
        corePlayersList_->clear();
        auto* localItem = new QListWidgetItem("You · LocalPlayer", corePlayersList_);
        localItem->setData(Qt::UserRole, QStringLiteral("local"));
    }

    // Refresh the account identity for the in-game CoreGUI without prompting for login.
    if (platform_ && platform_->isAuthenticated()) {
        if (QNetworkReply* reply = platform_->getCurrentUser()) {
            connect(reply, &QNetworkReply::finished, this, [this, reply]() {
                const QByteArray body = reply->readAll();
                const QString error = replyError(reply, body);
                const QJsonValue data = apiResponseData(body);
                reply->deleteLater();
                if (!playing_ || !error.isEmpty() || !data.isObject()) return;
                const QJsonObject user = data.toObject();
                QString displayName = user.value("display_name").toString().trimmed();
                if (displayName.isEmpty()) displayName = user.value("username").toString().trimmed();
                if (displayName.isEmpty()) return;
                qint64 accountId = user.value("id").toVariant().toLongLong();
                if (accountId <= 0) accountId = user.value("user_id").toVariant().toLongLong();
                for (auto& instance : document_.instances) {
                    if (instance.class_name != "Player") continue;
                    const auto local = instance.properties.find("local_player");
                    if (local == instance.properties.end() || local->second != "true") continue;
                    instance.properties["display_name"] = utf8(displayName);
                    if (accountId > 0) instance.properties["user_id"] = std::to_string(accountId);
                    instance.properties_json.clear();
                    break;
                }
                if (coreUserLabel_) coreUserLabel_->setText(QString("LocalPlayer · %1").arg(displayName));
                if (corePlayersList_ && corePlayersList_->count() > 0)
                    corePlayersList_->item(0)->setText(QString("You · %1").arg(displayName));
            });
        }
    }
    pressedPlayKeys_.clear();
    playVerticalVelocity_.clear();

    // Provide the Play session with a local Player before Luau VMs are built,
    // so client scripts can inspect Players.LocalPlayer.Character at startup.
    if (Instance* playersService = find_service(document_, "Players")) {
        const std::string playersServiceId = playersService->id;
        Instance player;
        player.class_name = "Player";
        player.name = "LocalPlayer";
        player.properties["local_player"] = "true";
        player.properties["user_id"] = "0";
        player.properties["display_name"] = "Player";
        std::string playerError;
        if (add_instance(document_, player, playersServiceId, playerError)) {
            Instance characterAdded;
            characterAdded.class_name = "BindableEvent";
            characterAdded.name = "CharacterAdded";
            characterAdded.properties["engine_signal"] = "true";
            if (!add_instance(document_, characterAdded, player.id, playerError))
                appendOutput("Could not create Player.CharacterAdded: " + qstr(playerError));
        } else {
            appendOutput("Could not create local Player: " + qstr(playerError));
        }
    }

    QJsonObject defaultAppearance;
    defaultAppearance.insert("user_id", 0);
    defaultAppearance.insert("display_name", "Player");
    defaultAppearance.insert("body_colors", QJsonObject{
        {"head", "#F2C9A5"}, {"torso", "#F2C9A5"},
        {"left_arm", "#F2C9A5"}, {"right_arm", "#F2C9A5"},
        {"left_leg", "#334B78"}, {"right_leg", "#334B78"}
    });
    defaultAppearance.insert("items", QJsonArray{});
    insertAvatarFromAppearance(defaultAppearance, true);

    if (LuauRuntime::available()) {
        serverLuauSession_ = std::make_unique<LuauPlaySession>();
        clientLuauSession_ = std::make_unique<LuauPlaySession>();
        std::string error;
        if (!serverLuauSession_->begin(document_, LuauScriptContext::Server, 4, error)) {
            appendOutput("Server Luau VM could not start: " + qstr(error));
            serverLuauSession_.reset();
        }
        if (!clientLuauSession_->begin(document_, LuauScriptContext::Client, 4, error)) {
            appendOutput("Client Luau VM could not start: " + qstr(error));
            clientLuauSession_.reset();
        }
        for (const auto& script : startupScripts) {
            LuauPlaySession* session = script.local ? clientLuauSession_.get() : serverLuauSession_.get();
            if (!session) continue;
            const ScriptResult result = session->start_script(script.name, script.source);
            appendOutput(QString("--- Play %1: %2 ---\n%3")
                .arg(script.local ? "Client" : "Server", qstr(script.name), qstr(result.output)));
            if (!result.ok) appendOutput(QString("Startup script '%1' reported a Luau error.").arg(qstr(script.name)));
        }
        refreshExplorer(); refreshProperties(); refreshViewport();
    } else if (!startupScripts.empty()) {
        appendOutput("Luau is not embedded in this build; Script and LocalScript execution is disabled.");
    }
    if (!qstr(altoria::load_studio_token()).isEmpty()) fetchMyAvatar(true);
    playTimer_->start();
    if (viewport_) viewport_->setFocus();
    statusBar()->showMessage(QString("Playing — physics backend: %1 — WASD to move, Space to jump").arg(physicsWorld_->backend_name()));
    appendOutput(QString("Play started (%1 physics bodies). WASD moves the R15 test character; Space jumps. Changes are discarded when Stop is pressed.").arg(playBodies_.size()));
}

void StudioWindow::stepPlay() {
    if (!playing_ || !physicsWorld_) return;
    refreshCoreHealth();
    constexpr float dt = 1.0f / 60.0f;
    physicsWorld_->step(dt);
    for (const auto& entry : playBodies_) {
        Instance* instance = find_instance(document_, entry.first);
        if (!instance) continue;
        const Transform transform = physicsWorld_->get_transform(entry.second);
        instance->transform[12] = transform.position.x;
        instance->transform[13] = transform.position.y;
        instance->transform[14] = transform.position.z;
    }

    for (const auto& humanoid : document_.instances) {
        if (humanoid.class_name != "Humanoid" || humanoid.parent_id.empty()) continue;
        auto controllerIt = playCharacters_.find(humanoid.parent_id);
        if (controllerIt == playCharacters_.end()) continue;
        auto& controller = controllerIt->second;
        const auto groundIt = playGroundHeights_.find(humanoid.parent_id);
        const float groundRootY = groundIt != playGroundHeights_.end() ? groundIt->second : 3.2f;
        engine::CharacterInput input;
        if (pressedPlayKeys_.count(Qt::Key_A)) input.move_x -= 1.0f;
        if (pressedPlayKeys_.count(Qt::Key_D)) input.move_x += 1.0f;
        if (pressedPlayKeys_.count(Qt::Key_W)) input.move_z -= 1.0f;
        if (pressedPlayKeys_.count(Qt::Key_S)) input.move_z += 1.0f;
        input.jump = pressedPlayKeys_.count(Qt::Key_Space) != 0;
        input.sprint = pressedPlayKeys_.count(Qt::Key_Shift) != 0;
        const auto before = controller.motion();
        controller.step(dt, input, groundRootY);
        const auto& motion = controller.motion();
        auto health = document_.instances.end();
        for (auto it = document_.instances.begin(); it != document_.instances.end(); ++it) {
            if (it->class_name == "Humanoid" && it->parent_id == humanoid.parent_id) { health = it; break; }
        }
        if (health != document_.instances.end()) {
            health->properties["health"] = QString::number(controller.health(), 'f', 1).toStdString();
            const char* state = motion.state == engine::HumanoidState::Idle ? "Idle" :
                motion.state == engine::HumanoidState::Running ? "Running" :
                motion.state == engine::HumanoidState::Jumping ? "Jumping" :
                motion.state == engine::HumanoidState::Falling ? "Falling" : "Dead";
            health->properties["state"] = state;
        }
        const float dx = motion.x - before.x;
        const float dy = motion.y - before.y;
        const float dz = motion.z - before.z;
        const float phase = (playAnimationClock_[humanoid.parent_id] += dt *
            (motion.state == engine::HumanoidState::Running ? 8.0f : 2.0f));
        const float swing = motion.state == engine::HumanoidState::Running ? std::sin(phase) * 0.36f :
            (motion.state == engine::HumanoidState::Jumping ? 0.24f : 0.0f);
        for (auto& bodyPart : document_.instances) {
            if (bodyPart.parent_id != humanoid.parent_id || bodyPart.class_name != "Part") continue;
            const auto partName = bodyPart.properties.find("body_part");
            if (partName == bodyPart.properties.end()) continue;
            const auto baseModel = playCharacterRestPose_.find(humanoid.parent_id);
            if (baseModel == playCharacterRestPose_.end()) continue;
            const auto base = baseModel->second.find(partName->second);
            if (base == baseModel->second.end()) continue;
            float zOffset = 0.0f;
            float yOffset = 0.0f;
            if (partName->second == "LeftUpperArm" || partName->second == "LeftLowerArm") zOffset = swing;
            else if (partName->second == "RightUpperArm" || partName->second == "RightLowerArm") zOffset = -swing;
            else if (partName->second == "LeftUpperLeg" || partName->second == "LeftLowerLeg") zOffset = -swing * 0.7f;
            else if (partName->second == "RightUpperLeg" || partName->second == "RightLowerLeg") zOffset = swing * 0.7f;
            if (motion.state == engine::HumanoidState::Jumping) yOffset = 0.08f;
            bodyPart.transform[12] = motion.x + base->second[0];
            // The authored R15 rest pose is based at Y=3.2. Keep that local
            // offset independent of the actual SpawnLocation height.
            bodyPart.transform[13] = motion.y + (base->second[1] - 3.2f) + yOffset;
            bodyPart.transform[14] = motion.z + base->second[2] + zOffset;
            if (motion.state == engine::HumanoidState::Dead) {
                bodyPart.properties["color"] = "#777777";
            } else {
                const auto originalColor = bodyPart.properties.find("core_original_color");
                if (originalColor != bodyPart.properties.end()) bodyPart.properties["color"] = originalColor->second;
            }
        }
        // Motor6D.Transform carries the same procedural pose for scripts/tools that inspect the rig.
        for (auto& joint : document_.instances) {
            if (joint.class_name != "Motor6D" || joint.parent_id != humanoid.parent_id) continue;
            float angle = 0.0f;
            if (joint.name.find("LeftShoulder") != std::string::npos || joint.name.find("LeftHip") != std::string::npos) angle = swing;
            if (joint.name.find("RightShoulder") != std::string::npos || joint.name.find("RightHip") != std::string::npos) angle = -swing;
            joint.properties["transform"] = "0,0," + std::to_string(angle);
        }
        for (auto& accessory : document_.instances) {
            if (accessory.class_name == "MeshPart" && accessory.parent_id.size() > 0) {
                const auto placeholder = accessory.properties.find("accessory_placeholder");
                if (placeholder != accessory.properties.end() && placeholder->second == "true") {
                    accessory.transform[12] = motion.x;
                    accessory.transform[13] = motion.y + 2.7f;
                    accessory.transform[14] = motion.z;
                }
            }
        }
        Instance* rootPart = nullptr;
        for (auto& candidate : document_.instances) {
            if (candidate.parent_id == humanoid.parent_id && candidate.name == "HumanoidRootPart") { rootPart = &candidate; break; }
        }
        if (rootPart) {
            rootPart->transform[12] = motion.x;
            rootPart->transform[13] = motion.y;
            rootPart->transform[14] = motion.z;
        }
        if (viewport_) viewport_->setCameraTarget(QVector3D(motion.x, motion.y + 1.0f, motion.z));
    }
    auto drainSession = [this](const char* label, const ScriptResult& result) {
        if (!result.output.empty()) appendOutput(QString("[%1] %2").arg(QString::fromLatin1(label), qstr(result.output)));
    };
    if (serverLuauSession_ && serverLuauSession_->running()) {
        drainSession("Server Luau", serverLuauSession_->step(dt));
    }
    if (clientLuauSession_ && clientLuauSession_->running()) {
        drainSession("Client Luau", clientLuauSession_->step(dt));
    }
    if (auto* runService = find_service(document_, "RunService")) {
        const std::string serviceId = runService->id;
        std::map<std::string, std::string> signalIds;
        for (const auto& signal : document_.instances) {
            if (signal.parent_id == serviceId && signal.class_name == "BindableEvent")
                signalIds[signal.name] = signal.id;
        }
        const auto fire = [&](LuauPlaySession* session, const char* signalName) {
            const auto signal = signalIds.find(signalName);
            if (session && signal != signalIds.end())
                drainSession("RunService", session->fire_event(signal->second, dt));
        };
        fire(serverLuauSession_.get(), "Heartbeat");
        fire(serverLuauSession_.get(), "Stepped");
        fire(clientLuauSession_.get(), "Heartbeat");
        fire(clientLuauSession_.get(), "RenderStepped");
    }
    refreshViewport();
}

void StudioWindow::stopPlay() {
    if (!playing_) return;
    if (coreGuiDock_) coreGuiDock_->hide();
    if (corePlayersDock_) corePlayersDock_->hide();
    if (coreEscapeDialog_) coreEscapeDialog_->hide();
    pressedPlayKeys_.clear();
    if (coreHealthBar_) { coreHealthBar_->setRange(0, 100); coreHealthBar_->setValue(100); }
    if (coreUserLabel_) coreUserLabel_->setText("LocalPlayer · not playing");
    playTimer_->stop();
    if (physicsWorld_) physicsWorld_->shutdown();
    physicsWorld_.reset();
    playBodies_.clear();
    pressedPlayKeys_.clear();
    playVerticalVelocity_.clear();
    playCharacters_.clear(); playAnimationClock_.clear(); playGroundHeights_.clear(); playCharacterRestPose_.clear();
    serverLuauSession_.reset(); clientLuauSession_.reset();
    document_ = std::move(playSnapshot_);
    playing_ = false;
    dirty_ = playWasDirty_;
    refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
    statusBar()->showMessage("Simulation stopped — editor document restored.", 4000);
    appendOutput("Play stopped. Runtime transforms were discarded; the edit-time place was restored.");
}

void StudioWindow::autoSaveNow() {
    if (!recoveryStore_ || !dirty_ || playing_) return;
    std::string storedPath, error;
    if (!recoveryStore_->save("active-session", document_, storedPath, error)) {
        appendOutput("Autosave failed: " + qstr(error));
        return;
    }
    statusBar()->showMessage("Autosaved recovery snapshot.", 2500);
}

void StudioWindow::saveLocalVersion() {
    if (filePath_.isEmpty() || !QFileInfo::exists(filePath_)) return;
    const QFileInfo info(filePath_);
    const QString historyDir = info.absolutePath() + "/.altoria_versions";
    if (!QDir().mkpath(historyDir)) return;
    const QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz");
    const QString versionPath = historyDir + "/" + info.completeBaseName() + "_" + stamp + "." + info.suffix();
    if (QFile::copy(filePath_, versionPath))
        appendOutput("Saved local version snapshot: " + QFileInfo(versionPath).fileName());
}

void StudioWindow::refreshExplorer() {
    if (!explorer_) return;
    if (!selectedId_.isEmpty() && !selectedIds_.count(selectedId_.toStdString())) {
        if (selectedIds_.empty()) selectedIds_.insert(selectedId_.toStdString());
        else selectedId_ = qstr(*selectedIds_.begin());
    }
    const QSignalBlocker blocker(explorer_);
    explorer_->clear();
    auto* root = new QTreeWidgetItem(explorer_, {"DataModel"});
    root->setFlags(root->flags() & ~Qt::ItemIsSelectable);
    root->setExpanded(true);

    std::map<std::string, QTreeWidgetItem*> nodes;
    for (const auto& instance : document_.instances) {
        auto* item = new QTreeWidgetItem({qstr(instance.name)});
        item->setData(0, Qt::UserRole, qstr(instance.id));
        item->setData(0, Qt::UserRole + 1, qstr(instance.class_name));
        item->setToolTip(0, qstr(instance.class_name) + "  •  " + qstr(instance.id));
        nodes[instance.id] = item;
    }
    for (const auto& instance : document_.instances) {
        auto* item = nodes[instance.id];
        auto parent = nodes.find(instance.parent_id);
        if (instance.parent_id.empty() || parent == nodes.end() || parent->second == item) root->addChild(item);
        else parent->second->addChild(item);
    }
    root->setExpanded(true);
    for (auto it = nodes.begin(); it != nodes.end(); ++it) {
        if (it->second->text(0).isEmpty()) continue;
        it->second->setExpanded(true);
        if (qstr(it->first) == selectedId_) explorer_->setCurrentItem(it->second);
        if (selectedIds_.count(it->first) != 0) it->second->setSelected(true);
    }
}

void StudioWindow::refreshProperties() {
    if (!properties_) return;
    const QSignalBlocker blocker(properties_);
    const auto* instance = selectedInstance();
    properties_->clearContents();
    const bool isHumanoid = instance && instance->class_name == "Humanoid";
    const bool isSound = instance && instance->class_name == "Sound";
    const bool hasPbr = instance && (instance->class_name == "Part" || instance->class_name == "MeshPart" ||
        instance->class_name == "Terrain" || instance->class_name == "SpawnLocation");
    properties_->setRowCount(instance ? (isHumanoid ? 12 : (isSound || hasPbr ? 8 : 6)) : 0);
    if (!instance) return;

    QStringList size = parseVector(qstr(instance->properties.count("size") ? instance->properties.at("size") : "4,1,2"));
    if (size.size() < 3) size = {"4", "1", "2"};
    const QString position = QString("%1, %2, %3").arg(instance->transform[12], 0, 'f', 2)
        .arg(instance->transform[13], 0, 'f', 2).arg(instance->transform[14], 0, 'f', 2);
    const QString sizeText = size[0] + ", " + size[1] + ", " + size[2];
    const QString anchored = qstr(instance->properties.count("anchored") ? instance->properties.at("anchored") : "false");
    const QString material = qstr(instance->properties.count("material") ? instance->properties.at("material") : "Plastic");
    QStringList labels = {"Name", "ClassName", "Position", "Size", "Anchored", "Material"};
    QStringList values = {qstr(instance->name), qstr(instance->class_name), position, sizeText, anchored, material};
    const auto propertyValue = [instance](const char* key, const char* fallback) {
        const auto it = instance->properties.find(key);
        return it == instance->properties.end() ? QString::fromLatin1(fallback) : qstr(it->second);
    };
    if (isHumanoid) {
        labels << "Health" << "MaxHealth" << "WalkSpeed" << "JumpPower" << "Metallic" << "Roughness";
        values << propertyValue("health", "100") << propertyValue("max_health", "100")
               << propertyValue("walk_speed", "16") << propertyValue("jump_power", "50")
               << propertyValue("metallic", "0.0") << propertyValue("roughness", "0.65");
    } else if (isSound) {
        labels << "Volume" << "Looped";
        values << propertyValue("volume", "0.8") << propertyValue("looped", "false");
    } else if (hasPbr) {
        labels << "Metallic" << "Roughness";
        values << propertyValue("metallic", "0.0") << propertyValue("roughness", "0.65");
    }
    for (int row = 0; row < labels.size(); ++row) {
        auto* name = new QTableWidgetItem(labels[row]);
        name->setFlags(name->flags() & ~Qt::ItemIsEditable);
        auto* value = new QTableWidgetItem(values[row]);
        if (row == 1) value->setFlags(value->flags() & ~Qt::ItemIsEditable);
        properties_->setItem(row, 0, name);
        properties_->setItem(row, 1, value);
    }
}

void StudioWindow::refreshViewport() {
    if (!viewport_) return;
    viewport_->setDocument(&document_);
    viewport_->setSelectedIds(selectedIds_, selectedId_);
    viewport_->setSnapSettings(snapSettings_);
    viewport_->update();
}

void StudioWindow::selectionChanged() {
    refreshProperties(); refreshViewport();
    const auto* instance = selectedInstance();
    const bool isScript = instance && (instance->class_name == "Script" || instance->class_name == "LocalScript");
    const QSignalBlocker blocker(scriptEditor_);
    scriptEditUndoId_.clear();
    scriptEditor_->setEnabled(isScript);
    scriptEditor_->setPlainText(isScript && instance->properties.count("source")
        ? qstr(instance->properties.at("source")) : QString{});
    if (isScript) statusBar()->showMessage("Editing " + qstr(instance->class_name) + " — Luau");
}

void StudioWindow::propertyChanged(int row, int column) {
    if (column != 1) return;
    auto* instance = selectedInstance();
    if (!instance) return;
    const QString value = properties_->item(row, 1) ? properties_->item(row, 1)->text() : QString{};
    if (row != 1) pushUndoState();
    if (row == 0) instance->name = utf8(value.trimmed());
    else if (row == 2) {
        const QStringList components = parseVector(value);
        if (components.size() < 3) { refreshProperties(); return; }
        bool okX = false, okY = false, okZ = false;
        const float x = components[0].toFloat(&okX), y = components[1].toFloat(&okY), z = components[2].toFloat(&okZ);
        if (!(okX && okY && okZ) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) { refreshProperties(); return; }
        instance->transform[12] = x; instance->transform[13] = y; instance->transform[14] = z;
    } else if (row == 3) {
        const QStringList components = parseVector(value);
        if (components.size() < 3) { refreshProperties(); return; }
        for (int i = 0; i < 3; ++i) {
            bool ok = false; const float component = components[i].toFloat(&ok);
            if (!ok || !std::isfinite(component) || component <= 0 || component > 1000) { refreshProperties(); return; }
        }
        instance->properties["size"] = components[0].toStdString() + "," + components[1].toStdString() + "," + components[2].toStdString();
    } else if (row == 4) {
        const QString normalized = value.trimmed().toLower();
        if (normalized != "true" && normalized != "false") { refreshProperties(); return; }
        instance->properties["anchored"] = normalized.toStdString();
    } else if (row == 5) {
        static const QSet<QString> materials = {"Plastic", "Wood", "Metal", "Grass", "Concrete", "Glass", "Neon", "Fabric", "Custom"};
        if (!materials.contains(value.trimmed())) { refreshProperties(); return; }
        instance->properties["material"] = utf8(value.trimmed());
    } else if (row >= 6 && row <= 9 && instance->class_name == "Humanoid") {
        bool ok = false;
        const double number = value.trimmed().toDouble(&ok);
        if (!ok || !std::isfinite(number) || number < 0.0 || number > 100000.0) { refreshProperties(); return; }
        static const char* keys[] = {"health", "max_health", "walk_speed", "jump_power"};
        instance->properties[keys[row - 6]] = utf8(QString::number(number));
    } else if (instance->class_name == "Sound" && row == 6) {
        bool ok = false;
        const double number = value.trimmed().toDouble(&ok);
        if (!ok || !std::isfinite(number) || number < 0.0 || number > 1.0) { refreshProperties(); return; }
        instance->properties["volume"] = utf8(QString::number(number));
    } else if (instance->class_name == "Sound" && row == 7) {
        const QString normalized = value.trimmed().toLower();
        if (normalized != "true" && normalized != "false") { refreshProperties(); return; }
        instance->properties["looped"] = utf8(normalized);
    } else if ((instance->class_name == "Humanoid" && row >= 10 && row <= 11) ||
               ((instance->class_name == "Part" || instance->class_name == "MeshPart" ||
                 instance->class_name == "Terrain" || instance->class_name == "SpawnLocation") && row >= 6 && row <= 7)) {
        bool ok = false;
        const double number = value.trimmed().toDouble(&ok);
        if (!ok || !std::isfinite(number)) { refreshProperties(); return; }
        const bool metallic = (instance->class_name == "Humanoid" ? row == 10 : row == 6);
        if (number < 0.0 || number > 1.0) { refreshProperties(); return; }
        instance->properties[metallic ? "metallic" : "roughness"] = utf8(QString::number(number));
    }
    instance->properties_json.clear();
    dirty_ = true;
    refreshExplorer(); refreshViewport(); updateWindowTitle();
}

void StudioWindow::runSelectedScript() {
    auto* instance = selectedInstance();
    if (!instance || (instance->class_name != "Script" && instance->class_name != "LocalScript")) {
        QMessageBox::information(this, "Run Luau", "Select a Script or LocalScript in Explorer first.");
        return;
    }
    if (instance->properties["source"] != utf8(scriptEditor_->toPlainText()) && scriptEditUndoId_ != selectedId_) pushUndoState();
    instance->properties["source"] = utf8(scriptEditor_->toPlainText());
    scriptEditUndoId_.clear();
    instance->properties_json.clear();
    dirty_ = true;
    const QString scriptName = qstr(instance->name);
    const QString scriptClass = qstr(instance->class_name);
    const LuauRuntime runtime;
    const ScriptResult result = runtime.execute(scriptEditor_->toPlainText().toUtf8().toStdString(), document_);
    appendOutput(QString("--- %1 (%2) ---\n%3").arg(scriptName, scriptClass, qstr(result.output)));
    if (!result.ok && !LuauRuntime::available())
        QMessageBox::warning(this, "Luau runtime unavailable", qstr(result.output));
    statusBar()->showMessage(result.ok ? "Luau script completed." : "Luau script failed — see Output.", 5000);
}

void StudioWindow::appendOutput(const QString& text) {
    if (output_) output_->appendPlainText(text);
}

bool StudioWindow::ensurePlatformClient() {
    if (platform_ && platformSessionReady_ && platform_->isAuthenticated()) {
        startStudioPresenceTracking();
        return true;
    }
    if (platformSessionValidationPending_) {
        statusBar()->showMessage("Validating the saved AltoriaPlay session...");
        return false;
    }
    if (platform_) {
        stopStudioPresenceTracking(false);
        presenceStartPending_ = false;
        presenceHeartbeatPending_ = false;
        platform_.reset();
    }
    platformSessionReady_ = false;

    apiBase_ = apiBaseUrl();
    std::string tokenValue = altoria::load_studio_token();
    if (!tokenValue.empty()) {
        const auto session = altoria::studio_me(utf8(apiBase_), tokenValue);
        if (session.ok) {
            platform_ = std::make_unique<altoria::qt::PlatformClient>(apiBase_, qstr(tokenValue));
            platformSessionReady_ = true;
            startStudioPresenceTracking();
            return true;
        }
        if (session.http_status == 401) {
            std::string clearError;
            if (!altoria::clear_studio_token(clearError))
                appendOutput("The saved AltoriaPlay session expired, and its local credential could not be cleared: " + qstr(clearError));
            tokenValue.clear();
        } else {
            QMessageBox::warning(this, "AltoriaPlay connection unavailable",
                QString("Studio could not validate the saved session.\nHTTP %1\nAPI: %2\n%3")
                    .arg(session.http_status).arg(apiBase_, qstr(session.body)));
            return false;
        }
    }

    loginToPlatform();
    return platform_ && platformSessionReady_ && platform_->isAuthenticated();
}

void StudioWindow::restoreSavedPlatformSession() {
    if (platform_ || platformSessionValidationPending_) return;
    const std::string token = altoria::load_studio_token();
    if (token.empty()) return; // A user who is not signed in should not be prompted on startup.

    apiBase_ = apiBaseUrl();
    std::string securityError;
    if (!altoria::secure_api_base(utf8(apiBase_), securityError)) {
        appendOutput("Saved AltoriaPlay session was not restored: " + qstr(securityError));
        return;
    }

    platform_ = std::make_unique<altoria::qt::PlatformClient>(apiBase_, qstr(token));
    platformSessionValidationPending_ = true;
    QNetworkReply* reply = platform_->getCurrentUser();
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString error = replyError(reply, body);
        reply->deleteLater();
        platformSessionValidationPending_ = false;

        if (error.isEmpty() && status >= 200 && status < 300) {
            platformSessionReady_ = true;
            appendOutput("Restored the saved AltoriaPlay account session.");
            startStudioPresenceTracking();
            return;
        }

        if (status == 401) {
            std::string clearError;
            if (!altoria::clear_studio_token(clearError))
                appendOutput("The saved AltoriaPlay token is expired; local cleanup failed: " + qstr(clearError));
            else
                appendOutput("The saved AltoriaPlay session expired. Sign in again to restore Studio presence.");
        } else {
            appendOutput(QString("Could not restore the saved AltoriaPlay session (HTTP %1): %2. Studio will retry.")
                .arg(status).arg(error.isEmpty() ? QString::fromUtf8(body) : error));
        }
        platformSessionReady_ = false;
        platform_.reset();
        if (status != 401) {
            QTimer::singleShot(30000, this, [this]() { restoreSavedPlatformSession(); });
        }
    });
}

void StudioWindow::startStudioPresenceTracking() {
    presenceTrackingEnabled_ = true;
    if (!platform_ || !platformSessionReady_ || !platform_->isAuthenticated() ||
        !presenceSessionId_.isEmpty() || presenceStartPending_) {
        return;
    }

    presenceStartPending_ = true;
    QNetworkReply* reply = platform_->startStudioPresenceSession();
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString error = replyError(reply, body);
        reply->deleteLater();
        presenceStartPending_ = false;

        const QJsonObject data = apiResponseData(body).toObject();
        const QString sessionId = data.value("session_id").toString();
        if (error.isEmpty() && status >= 200 && status < 300 && !sessionId.isEmpty()) {
            if (!presenceTrackingEnabled_) {
                // The user signed out or closed Studio while the start request
                // was in flight. Do not leave a newly-created lease behind.
                QNetworkReply* endReply = platform_
                    ? platform_->endStudioPresenceSession(sessionId) : nullptr;
                if (endReply) endReply->deleteLater();
                return;
            }
            presenceSessionId_ = sessionId;
            const int heartbeatSeconds = std::clamp(
                data.value("heartbeat_interval_seconds").toInt(15), 5, 30);
            if (presenceHeartbeatTimer_) {
                presenceHeartbeatTimer_->setInterval(heartbeatSeconds * 1000);
                presenceHeartbeatTimer_->start();
            }
            appendOutput("AltoriaPlay Studio activity session started; presence is in_studio.");
            return;
        }

        if (status == 401) {
            presenceTrackingEnabled_ = false;
            presenceSessionId_.clear();
            if (presenceHeartbeatTimer_) presenceHeartbeatTimer_->stop();
            platformSessionReady_ = false;
            appendOutput("Studio presence could not start because the API rejected the saved session (HTTP 401). Sign in again.");
            return;
        }

        appendOutput(QString("Studio is signed in, but its presence session could not start (HTTP %1): %2. It will retry.")
            .arg(status).arg(error.isEmpty() ? QString::fromUtf8(body) : error));
        if (presenceTrackingEnabled_ && presenceHeartbeatTimer_) {
            presenceHeartbeatTimer_->setInterval(15000);
            presenceHeartbeatTimer_->start();
        }
    });
}

void StudioWindow::heartbeatStudioPresence() {
    if (!presenceTrackingEnabled_ || !platform_ || !platformSessionReady_ || presenceHeartbeatPending_) return;
    if (presenceSessionId_.isEmpty()) {
        startStudioPresenceTracking();
        return;
    }

    presenceHeartbeatPending_ = true;
    const QString sessionId = presenceSessionId_;
    QNetworkReply* reply = platform_->heartbeatStudioPresenceSession(sessionId);
    connect(reply, &QNetworkReply::finished, this, [this, reply, sessionId]() {
        const QByteArray body = reply->readAll();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString error = replyError(reply, body);
        reply->deleteLater();
        presenceHeartbeatPending_ = false;

        if (error.isEmpty() && status >= 200 && status < 300) return;
        if (status == 404 && presenceTrackingEnabled_ && presenceSessionId_ == sessionId) {
            presenceSessionId_.clear();
            appendOutput("The Studio presence lease expired; opening a new activity session.");
            startStudioPresenceTracking();
            return;
        }
        if (status == 401) {
            presenceTrackingEnabled_ = false;
            presenceSessionId_.clear();
            if (presenceHeartbeatTimer_) presenceHeartbeatTimer_->stop();
            platformSessionReady_ = false;
            appendOutput("Studio presence heartbeat was rejected (HTTP 401). Sign in again to restore presence.");
            return;
        }

        // Keep the timer running after transient network/server failures. The
        // server lease lasts 60 seconds, so subsequent heartbeats can recover.
        appendOutput(QString("Studio presence heartbeat failed (HTTP %1): %2. Retrying.")
            .arg(status).arg(error.isEmpty() ? QString::fromUtf8(body) : error));
    });
}

void StudioWindow::stopStudioPresenceTracking(bool waitForServer) {
    presenceTrackingEnabled_ = false;
    if (presenceHeartbeatTimer_) presenceHeartbeatTimer_->stop();
    const QString sessionId = presenceSessionId_;
    presenceSessionId_.clear();
    if (!waitForServer || sessionId.isEmpty() || !platform_ || !platform_->isAuthenticated()) return;

    QNetworkReply* reply = platform_->endStudioPresenceSession(sessionId);
    if (!reply) return;

    // Gracefully end the lease on normal application shutdown. Forced exits or
    // network loss are still handled by the backend's 60-second lease expiry.
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    timeout.start(1500);
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    reply->deleteLater();
}

QString StudioWindow::apiBaseUrl() const {
    const QByteArray executable = QCoreApplication::applicationFilePath().toLocal8Bit();
    return qstr(altoria::load_api_base_url(executable.constData()));
}

void StudioWindow::loginToPlatform() {
    const QString enteredIdentity = QInputDialog::getText(
        this, "AltoriaPlay Sign In", "Username or email:", QLineEdit::Normal).trimmed();
    if (enteredIdentity.isEmpty()) return;
    // Do not trim the password: leading/trailing spaces may be part of it.
    const QString password = QInputDialog::getText(
        this, "AltoriaPlay Sign In", "Password:", QLineEdit::Password);
    if (password.isEmpty()) return;

    apiBase_ = apiBaseUrl();
    std::string securityError;
    if (!altoria::secure_api_base(utf8(apiBase_), securityError)) {
        QMessageBox::critical(this, "Invalid API URL", qstr(securityError));
        return;
    }

    const auto result = altoria::studio_login(utf8(apiBase_), utf8(enteredIdentity), utf8(password));
    if (!result.ok || result.token.empty()) {
        const bool emailIdentity = enteredIdentity.contains('@');
        const QString identityField = emailIdentity ? "email" : "username";
        const QString explanation = result.http_status == 401
            ? "The API rejected this identifier and password. Verify that Studio is using the same API host and credentials as your working client."
            : "Studio could not complete authentication with the API.";
        QMessageBox::critical(this, "Sign in failed",
            QString("%1\nHTTP %2\nAPI: %3\nIdentifier field: %4\n%5")
                .arg(explanation).arg(result.http_status).arg(apiBase_, identityField, qstr(result.body)));
        return;
    }

    // Confirm that the returned bearer token is valid before persisting it. This
    // also distinguishes a login response-contract mismatch from bad credentials.
    const auto verified = altoria::studio_me(utf8(apiBase_), result.token);
    if (!verified.ok) {
        QMessageBox::critical(this, "Session verification failed",
            QString("The login endpoint returned a token, but /auth/me did not accept it.\nHTTP %1\nAPI: %2\n%3")
                .arg(verified.http_status).arg(apiBase_, qstr(verified.body)));
        return;
    }

    std::string saveError;
    if (!altoria::save_studio_token(result.token, saveError)) {
        QMessageBox::critical(this, "Could not save session", qstr(saveError));
        return;
    }
    stopStudioPresenceTracking(true);
    presenceStartPending_ = false;
    presenceHeartbeatPending_ = false;
    platformSessionValidationPending_ = false;
    platform_ = std::make_unique<altoria::qt::PlatformClient>(apiBase_, qstr(result.token));
    platformSessionReady_ = true;
    startStudioPresenceTracking();
    appendOutput("Signed in to AltoriaPlay. Studio presence tracking is starting.");
    statusBar()->showMessage("Signed in to AltoriaPlay", 4000);
}

void StudioWindow::logoutFromPlatform() {
    const std::string token = altoria::load_studio_token();
    if (token.empty()) {
        stopStudioPresenceTracking(false);
        platformSessionValidationPending_ = false;
        platformSessionReady_ = false;
        platform_.reset();
        QMessageBox::information(this, "AltoriaPlay", "There is no saved Studio session.");
        return;
    }

    if (presenceHeartbeatTimer_) presenceHeartbeatTimer_->stop();
    const auto result = altoria::studio_logout(utf8(apiBaseUrl()), token);
    if (!result.ok && result.http_status != 401) {
        const auto choice = QMessageBox::question(
            this, "Sign out", 
            QString("The API could not revoke the current session.\nHTTP %1\n%2\n\nClear the session from this computer anyway? The server-side token may remain active until it expires.")
                .arg(result.http_status).arg(qstr(result.body)),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (choice != QMessageBox::Yes) {
            presenceTrackingEnabled_ = true;
            if (!presenceSessionId_.isEmpty() && presenceHeartbeatTimer_) {
                presenceHeartbeatTimer_->start();
            } else {
                startStudioPresenceTracking();
            }
            return;
        }
    }

    presenceTrackingEnabled_ = false;
    presenceSessionId_.clear();
    presenceStartPending_ = false;
    presenceHeartbeatPending_ = false;
    platformSessionValidationPending_ = false;
    platformSessionReady_ = false;
    std::string clearError;
    if (!altoria::clear_studio_token(clearError)) {
        QMessageBox::critical(this, "Sign out failed", qstr(clearError));
        return;
    }
    platform_.reset();
    appendOutput(result.ok ? "Signed out of AltoriaPlay." : "Cleared the local AltoriaPlay session; the remote token may still be active.");
    statusBar()->showMessage("Signed out of AltoriaPlay", 4000);
}

void StudioWindow::createOnlineGame() {
    if (!ensurePlatformClient()) return;
    const QString name = QInputDialog::getText(this, "Create Online Game", "Game name:", QLineEdit::Normal, qstr(document_.name));
    if (name.trimmed().isEmpty()) return;
    const QString description = QInputDialog::getText(this, "Create Online Game", "Description:", QLineEdit::Normal, qstr(document_.description));
    QNetworkReply* reply = platform_->createGame(name.trimmed(), description);
    statusBar()->showMessage("Creating game on AltoriaPlay...");
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray bytes = reply->readAll();
        const QString error = replyError(reply, bytes);
        reply->deleteLater();
        if (!error.isEmpty()) { QMessageBox::critical(this, "Game creation failed", error); return; }
        const qint64 id = apiResponseData(bytes).toObject().value("id").toVariant().toLongLong();
        if (id <= 0) { QMessageBox::critical(this, "Game creation failed", "The API did not return a valid game id."); return; }
        document_.platform_game_id = static_cast<uint64_t>(id);
        dirty_ = true; updateWindowTitle();
        appendOutput(QString("Created online game #%1. Save the place to keep its platform link.").arg(id));
        QMessageBox::information(this, "Online Game Created", QString("Game ID: %1\nUse Publish > Publish Game to upload the current ATPF place.").arg(id));
    });
}

void StudioWindow::saveGameDraft() {
    if (!ensurePlatformClient()) return;
    if (document_.platform_game_id == 0) {
        QMessageBox::information(this, "Save Draft", "Create an online game first using Publish > Create Online Game.");
        return;
    }
    QTemporaryFile temporary(QDir::tempPath() + "/altoria-draft-XXXXXX.atpf");
    temporary.setAutoRemove(true);
    if (!temporary.open()) { QMessageBox::critical(this, "Save Draft", "Could not create a temporary ATPF file."); return; }
    const QString tempPath = temporary.fileName();
    temporary.close();
    std::string formatError;
    if (!write_atpf(nativePath(tempPath), document_, formatError)) {
        QMessageBox::critical(this, "Save Draft", qstr(formatError));
        return;
    }
    QFile file(tempPath);
    if (!file.open(QIODevice::ReadOnly)) { QMessageBox::critical(this, "Save Draft", "Could not read the generated ATPF file."); return; }
    const QByteArray bytes = file.readAll();
    file.close();
    QNetworkReply* reply = platform_->saveGameDraft(static_cast<qint64>(document_.platform_game_id), bytes);
    statusBar()->showMessage("Saving private game draft to AltoriaPlay...");
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        const QString error = replyError(reply, body);
        reply->deleteLater();
        if (!error.isEmpty()) { QMessageBox::critical(this, "Draft save failed", error); return; }
        appendOutput("Game draft saved to AltoriaPlay (not published).");
        statusBar()->showMessage("Draft saved to AltoriaPlay.", 5000);
        QMessageBox::information(this, "Draft Saved", "The private game draft was saved to your AltoriaPlay account. It is not public until you publish it.");
    });
}

void StudioWindow::publishCurrentGame() {
    if (!ensurePlatformClient()) return;
    if (document_.platform_game_id == 0) {
        QMessageBox::information(this, "Publish Game", "Create an online game first using Publish > Create Online Game.");
        return;
    }
    QTemporaryFile temporary(QDir::tempPath() + "/altoria-publish-XXXXXX.atpf");
    temporary.setAutoRemove(true);
    if (!temporary.open()) { QMessageBox::critical(this, "Publish failed", "Could not create a temporary ATPF file."); return; }
    const QString tempPath = temporary.fileName();
    temporary.close();
    std::string formatError;
    if (!write_atpf(nativePath(tempPath), document_, formatError)) {
        QMessageBox::critical(this, "Publish failed", qstr(formatError)); return;
    }
    QFile file(tempPath);
    if (!file.open(QIODevice::ReadOnly)) { QMessageBox::critical(this, "Publish failed", "Could not read the generated ATPF file."); return; }
    const QByteArray atpfBytes = file.readAll();
    file.close();
    QNetworkReply* reply = platform_->publishGame(static_cast<qint64>(document_.platform_game_id), atpfBytes);
    statusBar()->showMessage("Publishing game to AltoriaPlay...");
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray bytes = reply->readAll();
        const QString error = replyError(reply, bytes);
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        reply->deleteLater();
        if (!error.isEmpty()) { QMessageBox::critical(this, "Game publication failed", QString("HTTP %1\n%2").arg(status).arg(error)); return; }
        appendOutput("Game published successfully: " + QString::fromUtf8(bytes));
        statusBar()->showMessage("Game published successfully.", 6000);
        QMessageBox::information(this, "Game Published", QString("AltoriaPlay game #%1 was published.").arg(document_.platform_game_id));
    });
}

void StudioWindow::browseOnlineGames() {
    if (!ensurePlatformClient()) return;
    QNetworkReply* reply = platform_->listGames();
    statusBar()->showMessage("Loading published games...");
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray bytes = reply->readAll();
        const QString error = replyError(reply, bytes);
        reply->deleteLater();
        if (!error.isEmpty()) { QMessageBox::critical(this, "Could not load games", error); return; }
        const QJsonValue data = apiResponseData(bytes);
        if (!data.isArray()) { QMessageBox::warning(this, "Games", "The platform returned an unexpected games response."); return; }
        QList<QPair<QString, qint64>> choices;
        QStringList labels;
        for (const auto value : data.toArray()) {
            if (!value.isObject()) continue;
            const QJsonObject object = value.toObject();
            const qint64 id = object.value("id").toVariant().toLongLong();
            if (id <= 0) continue;
            choices.push_back({object.value("name").toString(), id});
            labels.push_back(QString("%1  —  %2  [ID %3]").arg(object.value("name").toString(), object.value("description").toString()).arg(id));
        }
        if (labels.isEmpty()) { QMessageBox::information(this, "Games", "No published games are currently visible. Use Publish > Manage My Games to see your own private drafts."); return; }
        bool ok = false;
        const QString selected = QInputDialog::getItem(this, "Open Published Game", "Select a game:", labels, 0, false, &ok);
        if (!ok) return;
        const int index = labels.indexOf(selected);
        if (index < 0) return;
        const qint64 gameId = choices[index].second;
        QNetworkReply* download = platform_->downloadGame(gameId);
        statusBar()->showMessage(QString("Downloading game #%1...").arg(gameId));
        connect(download, &QNetworkReply::finished, this, [this, download, gameId]() {
            const QByteArray data = download->readAll();
            const QString error = replyError(download, data);
            download->deleteLater();
            if (!error.isEmpty()) { QMessageBox::critical(this, "Game download failed", error); return; }
            ATDocument remote;
            QString parseError;
            if (!readTempDocument(data, ".atpf", remote, parseError)) { QMessageBox::critical(this, "Invalid downloaded game", parseError); return; }
            remote.platform_game_id = static_cast<uint64_t>(gameId);
            setDocument(std::move(remote));
            appendOutput(QString("Downloaded published game #%1.").arg(gameId));
        });
    });
}

void StudioWindow::manageOnlineGames() {
    if (!ensurePlatformClient()) return;
    QNetworkReply* reply = platform_->listMyGames();
    statusBar()->showMessage("Loading your AltoriaPlay games and drafts...");
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray bytes = reply->readAll();
        const QString error = replyError(reply, bytes);
        reply->deleteLater();
        if (!error.isEmpty()) { QMessageBox::critical(this, "My Games", error); return; }
        const QJsonValue data = apiResponseData(bytes);
        if (!data.isArray()) { QMessageBox::warning(this, "My Games", "The platform returned an unexpected response."); return; }
        struct GameEntry { qint64 id; QString name; bool published; };
        QList<GameEntry> games;
        QStringList labels;
        for (const auto value : data.toArray()) {
            if (!value.isObject()) continue;
            const QJsonObject object = value.toObject();
            const qint64 id = object.value("id").toVariant().toLongLong();
            if (id <= 0) continue;
            const bool published = object.value("published").toBool();
            const QString name = object.value("name").toString();
            games.push_back({id, name, published});
            labels.push_back(QString("%1  [%2]  —  ID %3").arg(name, published ? "PUBLISHED" : "DRAFT").arg(id));
        }
        if (labels.isEmpty()) { QMessageBox::information(this, "My Games", "You do not have any games yet. Create one with Publish > Create Online Game."); return; }
        bool ok = false;
        const QString selected = QInputDialog::getItem(this, "My AltoriaPlay Games", "Open a game or draft:", labels, 0, false, &ok);
        if (!ok) return;
        const int index = labels.indexOf(selected);
        if (index < 0) return;
        const GameEntry entry = games[index];
        QStringList actions{"Open current game version", "Browse published version history", "Delete game"};
        const QString action = QInputDialog::getItem(this, "Manage Online Game", "Action:", actions, 0, false, &ok);
        if (!ok) return;
        if (action == "Delete game") {
            if (QMessageBox::question(this, "Delete Online Game",
                    QString("Permanently delete '%1' (ID %2) and its published version history?").arg(entry.name).arg(entry.id),
                    QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
            QNetworkReply* remove = platform_->deleteGame(entry.id);
            connect(remove, &QNetworkReply::finished, this, [this, remove, entry]() {
                const QByteArray body = remove->readAll();
                const QString removeError = replyError(remove, body);
                remove->deleteLater();
                if (!removeError.isEmpty()) { QMessageBox::critical(this, "Game deletion failed", removeError); return; }
                if (document_.platform_game_id == static_cast<uint64_t>(entry.id)) {
                    document_.platform_game_id = 0;
                    dirty_ = true;
                    updateWindowTitle();
                }
                appendOutput(QString("Deleted online game #%1 (%2).").arg(entry.id).arg(entry.name));
                QMessageBox::information(this, "Game Deleted", "The online game and its stored publication versions were deleted.");
            });
            return;
        }
        if (action == "Browse published version history") {
            QNetworkReply* versionsReply = platform_->listGameVersions(entry.id);
            connect(versionsReply, &QNetworkReply::finished, this, [this, versionsReply, entry]() {
                const QByteArray body = versionsReply->readAll();
                const QString versionsError = replyError(versionsReply, body);
                versionsReply->deleteLater();
                if (!versionsError.isEmpty()) { QMessageBox::critical(this, "Version History", versionsError); return; }
                const QJsonValue versionsData = apiResponseData(body);
                if (!versionsData.isArray()) { QMessageBox::warning(this, "Version History", "Unexpected version history response."); return; }
                struct VersionEntry { qint64 id; qint64 number; QString digest; };
                QList<VersionEntry> versions;
                QStringList labels;
                for (const auto value : versionsData.toArray()) {
                    const QJsonObject object = value.toObject();
                    const qint64 versionId = object.value("id").toVariant().toLongLong();
                    const qint64 number = object.value("version").toVariant().toLongLong();
                    if (versionId <= 0 || number <= 0) continue;
                    const QString digest = object.value("sha256").toString();
                    versions.push_back({versionId, number, digest});
                    labels.push_back(QString("Version %1  •  SHA-256 %2").arg(number).arg(digest.left(16)));
                }
                if (labels.isEmpty()) { QMessageBox::information(this, "Version History", "This game has no published versions yet."); return; }
                bool versionOk = false;
                const QString selectedVersion = QInputDialog::getItem(this, "Published Versions", "Select a snapshot to open:", labels, 0, false, &versionOk);
                if (!versionOk) return;
                const int versionIndex = labels.indexOf(selectedVersion);
                if (versionIndex < 0) return;
                const VersionEntry version = versions[versionIndex];
                QNetworkReply* versionDownload = platform_->downloadGameVersion(entry.id, version.id);
                connect(versionDownload, &QNetworkReply::finished, this, [this, versionDownload, entry, version]() {
                    const QByteArray data = versionDownload->readAll();
                    const QString downloadError = replyError(versionDownload, data);
                    versionDownload->deleteLater();
                    if (!downloadError.isEmpty()) { QMessageBox::critical(this, "Version Download", downloadError); return; }
                    ATDocument remote;
                    QString parseError;
                    if (!readTempDocument(data, ".atpf", remote, parseError)) { QMessageBox::critical(this, "Invalid Version", parseError); return; }
                    remote.platform_game_id = static_cast<uint64_t>(entry.id);
                    setDocument(std::move(remote));
                    appendOutput(QString("Opened game #%1 version %2.").arg(entry.id).arg(version.number));
                });
            });
            return;
        }
        QNetworkReply* download = platform_->downloadGame(entry.id);
        statusBar()->showMessage(QString("Downloading your game #%1...").arg(entry.id));
        connect(download, &QNetworkReply::finished, this, [this, download, entry]() {
            const QByteArray data = download->readAll();
            const QString error = replyError(download, data);
            download->deleteLater();
            if (!error.isEmpty()) { QMessageBox::critical(this, "Game download failed", error); return; }
            ATDocument remote;
            QString parseError;
            if (!readTempDocument(data, ".atpf", remote, parseError)) { QMessageBox::critical(this, "Invalid game", parseError); return; }
            remote.platform_game_id = static_cast<uint64_t>(entry.id);
            setDocument(std::move(remote));
            appendOutput(QString("Opened your AltoriaPlay game #%1 (%2).").arg(entry.id).arg(entry.published ? "published" : "draft"));
        });
    });
}

void StudioWindow::manageGameAssets() {
    if (document_.platform_game_id == 0) {
        QMessageBox::information(this, "Game Assets", "Create or open an online game first. This place is not linked to an online game.");
        return;
    }
    if (!ensurePlatformClient()) return;
    const qint64 gameId = static_cast<qint64>(document_.platform_game_id);
    QNetworkReply* reply = platform_->listGameAssets(gameId);
    statusBar()->showMessage(QString("Loading dependencies for game #%1...").arg(gameId));
    connect(reply, &QNetworkReply::finished, this, [this, reply, gameId]() {
        const QByteArray bytes = reply->readAll();
        const QString error = replyError(reply, bytes);
        reply->deleteLater();
        if (!error.isEmpty()) { QMessageBox::critical(this, "Game Assets", error); return; }
        const QJsonValue data = apiResponseData(bytes);
        if (!data.isArray()) { QMessageBox::warning(this, "Game Assets", "The platform returned an unexpected dependency response."); return; }

        QJsonArray dependencies;
        QStringList linkedLabels;
        for (const QJsonValue& value : data.toArray()) {
            const QJsonObject wrapper = value.toObject();
            const QJsonObject asset = wrapper.value("asset").toObject();
            const qint64 id = asset.value("id").toVariant().toLongLong();
            if (id <= 0) continue;
            const bool required = wrapper.value("required").toBool(true);
            dependencies.append(QJsonObject{{"asset_id", id}, {"required", required}});
            linkedLabels.push_back(QString("%1 — ID %2%3")
                .arg(asset.value("name").toString(), QString::number(id), required ? " [required]" : " [optional]"));
        }

        QStringList actions{"Link an owned development asset", "Unlink a development asset", "Done"};
        bool ok = false;
        const QString action = QInputDialog::getItem(this, "Manage Game Assets",
            QString("Game #%1 has %2 linked development asset(s). Select an action:")
                .arg(gameId).arg(dependencies.size()), actions, 0, false, &ok);
        if (!ok || action == "Done") return;

        auto saveDependencies = [this, gameId](const QJsonArray& assets) {
            const QByteArray payload = QJsonDocument(QJsonObject{{"assets", assets}}).toJson(QJsonDocument::Compact);
            QNetworkReply* update = platform_->setGameAssets(gameId, payload);
            connect(update, &QNetworkReply::finished, this, [this, update, gameId]() {
                const QByteArray result = update->readAll();
                const QString updateError = replyError(update, result);
                update->deleteLater();
                if (!updateError.isEmpty()) { QMessageBox::critical(this, "Game Assets", updateError); return; }
                const QJsonObject response = apiResponseData(result).toObject();
                const bool republish = response.value("republish_required").toBool(true);
                appendOutput(QString("Updated development asset dependencies for game #%1.").arg(gameId));
                QMessageBox::information(this, "Game Assets", republish
                    ? "Dependencies updated. Publish the game again for the new dependency set to take effect."
                    : "Game dependencies updated.");
            });
        };

        if (action == "Unlink a development asset") {
            if (linkedLabels.isEmpty()) { QMessageBox::information(this, "Game Assets", "This game has no linked development assets."); return; }
            const QString selected = QInputDialog::getItem(this, "Unlink Game Asset", "Select a dependency to remove:", linkedLabels, 0, false, &ok);
            if (!ok) return;
            const int index = linkedLabels.indexOf(selected);
            if (index < 0) return;
            QJsonArray remaining;
            for (qsizetype i = 0; i < dependencies.size(); ++i) if (i != index) remaining.append(dependencies.at(i));
            if (QMessageBox::question(this, "Confirm Dependency Removal",
                    "Remove the selected asset from this game's dependency list? The asset itself will not be deleted.",
                    QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes) saveDependencies(remaining);
            return;
        }

        QNetworkReply* assetsReply = platform_->listDevelopmentAssets();
        connect(assetsReply, &QNetworkReply::finished, this, [this, assetsReply, dependencies, saveDependencies]() {
            const QByteArray assetBytes = assetsReply->readAll();
            const QString assetsError = replyError(assetsReply, assetBytes);
            assetsReply->deleteLater();
            if (!assetsError.isEmpty()) { QMessageBox::critical(this, "Game Assets", assetsError); return; }
            const QJsonValue assetsData = apiResponseData(assetBytes);
            if (!assetsData.isArray()) { QMessageBox::warning(this, "Game Assets", "The platform returned an unexpected development-asset response."); return; }
            QSet<qint64> alreadyLinked;
            for (const QJsonValue& dependency : dependencies) alreadyLinked.insert(dependency.toObject().value("asset_id").toVariant().toLongLong());
            QJsonArray candidates;
            QStringList candidateLabels;
            for (const QJsonValue& value : assetsData.toArray()) {
                const QJsonObject asset = value.toObject();
                const qint64 id = asset.value("id").toVariant().toLongLong();
                if (id <= 0 || alreadyLinked.contains(id)) continue;
                candidates.append(asset);
                candidateLabels.push_back(QString("%1 — %2 / %3 — ID %4")
                    .arg(asset.value("name").toString(), asset.value("asset_type").toString().toUpper(),
                         asset.value("visibility").toString().toUpper()).arg(id));
            }
            if (candidateLabels.isEmpty()) {
                QMessageBox::information(this, "Game Assets", "No additional development assets are available. Upload a model or create an asset first.");
                return;
            }
            bool selectedOk = false;
            const QString selected = QInputDialog::getItem(this, "Link Development Asset", "Select an asset to link:", candidateLabels, 0, false, &selectedOk);
            if (!selectedOk) return;
            const int index = candidateLabels.indexOf(selected);
            if (index < 0) return;
            const QJsonObject chosen = candidates.at(index).toObject();
            const qint64 ownerId = chosen.value("owner_id").toVariant().toLongLong();
            QJsonArray updated = dependencies;
            updated.append(QJsonObject{{"asset_id", chosen.value("id")}, {"required", true}});
            if (QMessageBox::question(this, "Confirm Dependency",
                    QString("Link '%1' as a required dependency? The server only accepts assets owned by the owner of this game (asset owner ID %2).")
                        .arg(chosen.value("name").toString()).arg(ownerId),
                    QMessageBox::Yes | QMessageBox::No) == QMessageBox::Yes) saveDependencies(updated);
        });
    });
}

void StudioWindow::browseModels() {
    if (!ensurePlatformClient()) return;
    QNetworkReply* reply = platform_->listCatalog();
    statusBar()->showMessage("Loading model catalog...");
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray bytes = reply->readAll();
        const QString error = replyError(reply, bytes);
        reply->deleteLater();
        if (!error.isEmpty()) { QMessageBox::critical(this, "Catalog error", error); return; }
        const QJsonValue data = apiResponseData(bytes);
        if (!data.isArray()) { QMessageBox::warning(this, "Catalog", "The platform returned an unexpected catalog response."); return; }
        struct CatalogEntry { qint64 id; QString name; QString type; };
        QList<CatalogEntry> entries;
        QStringList labels;
        for (const auto value : data.toArray()) {
            if (!value.isObject()) continue;
            const QJsonObject object = value.toObject();
            const QString type = object.value("asset_type").toString().toLower();
            if (type != "atml" && type != "atpm" && type != "atxm" && type != "model" && type != "mesh" && type != "meshpart") continue;
            const qint64 id = object.value("id").toVariant().toLongLong();
            if (id <= 0) continue;
            entries.push_back({id, object.value("name").toString(), type});
            labels.push_back(QString("%1  —  %2  [ID %3]").arg(object.value("name").toString(), type.toUpper()).arg(id));
        }
        if (labels.isEmpty()) { QMessageBox::information(this, "Model Catalog", "No published Altoria or GLB models were found in the public catalog."); return; }
        bool ok = false;
        const QString selected = QInputDialog::getItem(this, "Model Catalog", "Select a model to download:", labels, 0, false, &ok);
        if (!ok) return;
        const int index = labels.indexOf(selected);
        if (index < 0) return;
        const auto entry = entries[index];
        QNetworkReply* download = platform_->downloadCatalogAsset(entry.id);
        statusBar()->showMessage(QString("Downloading model #%1...").arg(entry.id));
        connect(download, &QNetworkReply::finished, this, [this, download, entry]() {
            const QByteArray data = download->readAll();
            const QString error = replyError(download, data);
            download->deleteLater();
            if (!error.isEmpty()) { QMessageBox::critical(this, "Model download failed", error); return; }
            if (data.startsWith("glTF")) {
                const QString path = QFileDialog::getSaveFileName(this, "Save downloaded GLB model", entry.name + ".glb", "glTF Binary (*.glb)");
                if (path.isEmpty()) return;
                QSaveFile file(path);
                if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
                    QMessageBox::critical(this, "Save failed", "Could not atomically save the downloaded GLB file."); return;
                }
                appendOutput(QString("Downloaded catalog GLB model #%1 to %2").arg(entry.id).arg(path));
                QMessageBox::information(this, "GLB Model Downloaded", "The model was saved. Use File > Import 3D Mesh to add it to the current place.");
                return;
            }
            ATDocument model;
            QString parseError;
            if (!readTempDocument(data, ".atml", model, parseError)) { QMessageBox::critical(this, "Invalid model", parseError); return; }
            const QString path = QFileDialog::getSaveFileName(this, "Save downloaded model", entry.name + ".atml",
                                                              "Altoria Model (*.atml);;Altoria XML (*.atxm);;Legacy Model (*.atpm)");
            if (path.isEmpty()) return;
            if (!writeDocumentFile(path, model, parseError)) QMessageBox::critical(this, "Save failed", parseError);
            else { appendOutput(QString("Downloaded catalog model #%1 to %2").arg(entry.id).arg(path)); QMessageBox::information(this, "Model Downloaded", "The model was saved. Use File > Import Model to add it to the current place."); }
        });
    });
}

void StudioWindow::manageMyModels() {
    if (!ensurePlatformClient()) return;
    QNetworkReply* reply = platform_->listMyCatalogItems();
    statusBar()->showMessage("Loading your catalog models...");
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray bytes = reply->readAll();
        const QString error = replyError(reply, bytes);
        reply->deleteLater();
        if (!error.isEmpty()) { QMessageBox::critical(this, "My Models", error); return; }
        const QJsonValue data = apiResponseData(bytes);
        if (!data.isArray()) { QMessageBox::warning(this, "My Models", "The platform returned an unexpected response."); return; }
        struct ModelEntry { qint64 id; QString name; QString type; bool published; };
        QList<ModelEntry> models;
        QStringList labels;
        for (const auto value : data.toArray()) {
            if (!value.isObject()) continue;
            const QJsonObject object = value.toObject();
            const QString type = object.value("asset_type").toString().toLower();
            if (type != "atml" && type != "atpm" && type != "atxm" && type != "model" && type != "mesh" && type != "meshpart") continue;
            const qint64 id = object.value("id").toVariant().toLongLong();
            if (id <= 0) continue;
            const bool published = object.value("published").toBool();
            const QString name = object.value("name").toString();
            models.push_back({id, name, type, published});
            labels.push_back(QString("%1  [%2]  %3  —  ID %4").arg(name, published ? "PUBLISHED" : "DRAFT", type.toUpper()).arg(id));
        }
        if (labels.isEmpty()) { QMessageBox::information(this, "My Models", "You have not uploaded any catalog models yet."); return; }
        bool ok = false;
        const QString selected = QInputDialog::getItem(this, "My AltoriaPlay Models", "Select a model:", labels, 0, false, &ok);
        if (!ok) return;
        const int index = labels.indexOf(selected);
        if (index < 0) return;
        const ModelEntry entry = models[index];
        QStringList actions{"Download to computer", "Edit catalog details", "Delete catalog item"};
        if (!entry.published) actions.push_back("Publish to catalog");
        const QString action = QInputDialog::getItem(this, "Manage Model", "Action:", actions, 0, false, &ok);
        if (!ok) return;
        if (action == "Edit catalog details") {
            const QString name = QInputDialog::getText(this, "Edit Catalog Model", "Name:", QLineEdit::Normal, entry.name, &ok);
            if (!ok || name.trimmed().isEmpty()) return;
            const QString description = QInputDialog::getMultiLineText(this, "Edit Catalog Model", "Description:", "Model in the AltoriaPlay catalog", &ok);
            if (!ok) return;
            const int price = QInputDialog::getInt(this, "Edit Catalog Model", "Price in Bricks:", 0, 0, 100000000, 1, &ok);
            if (!ok) return;
            QNetworkReply* update = platform_->updateCatalogItem(entry.id, name.trimmed(), description, price);
            connect(update, &QNetworkReply::finished, this, [this, update, entry]() {
                const QByteArray body = update->readAll();
                const QString updateError = replyError(update, body);
                update->deleteLater();
                if (!updateError.isEmpty()) QMessageBox::critical(this, "Catalog update failed", updateError);
                else { appendOutput(QString("Updated catalog model #%1 (%2).").arg(entry.id).arg(entry.name));
                       QMessageBox::information(this, "Catalog Updated", "Model metadata and price were updated."); }
            });
            return;
        }
        if (action == "Delete catalog item") {
            if (QMessageBox::question(this, "Delete Catalog Model",
                    QString("Delete '%1' from the catalog? Items in user inventories cannot be deleted.").arg(entry.name),
                    QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
            QNetworkReply* remove = platform_->deleteCatalogItem(entry.id);
            connect(remove, &QNetworkReply::finished, this, [this, remove, entry]() {
                const QByteArray body = remove->readAll();
                const QString removeError = replyError(remove, body);
                remove->deleteLater();
                if (!removeError.isEmpty()) QMessageBox::critical(this, "Catalog deletion failed", removeError);
                else { appendOutput(QString("Deleted catalog model #%1 (%2).").arg(entry.id).arg(entry.name));
                       QMessageBox::information(this, "Model Deleted", "The catalog model was deleted."); }
            });
            return;
        }
        if (action == "Publish to catalog") {
            QNetworkReply* publishReply = platform_->publishCatalogItem(entry.id);
            connect(publishReply, &QNetworkReply::finished, this, [this, publishReply, entry]() {
                const QByteArray body = publishReply->readAll();
                const QString publishError = replyError(publishReply, body);
                publishReply->deleteLater();
                if (!publishError.isEmpty()) { QMessageBox::critical(this, "Model publication failed", publishError); return; }
                appendOutput(QString("Published catalog model #%1.").arg(entry.id));
                QMessageBox::information(this, "Model Published", QString("%1 is now published in the AltoriaPlay catalog.").arg(entry.name));
            });
            return;
        }
        QNetworkReply* download = platform_->downloadCatalogAsset(entry.id);
        connect(download, &QNetworkReply::finished, this, [this, download, entry]() {
            const QByteArray data = download->readAll();
            const QString downloadError = replyError(download, data);
            download->deleteLater();
            if (!downloadError.isEmpty()) { QMessageBox::critical(this, "Model download failed", downloadError); return; }
            if (data.startsWith("glTF")) {
                const QString path = QFileDialog::getSaveFileName(this, "Save GLB Model", entry.name + ".glb", "glTF Binary (*.glb)");
                if (path.isEmpty()) return;
                QSaveFile file(path);
                if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
                    QMessageBox::critical(this, "Save failed", "Could not atomically save the downloaded GLB file."); return;
                }
                appendOutput(QString("Downloaded your catalog GLB model #%1 to %2.").arg(entry.id).arg(path));
                return;
            }
            ATDocument model;
            QString parseError;
            if (!readTempDocument(data, ".atml", model, parseError)) { QMessageBox::critical(this, "Invalid model", parseError); return; }
            const QString suggestedExtension = entry.type == "atxm" ? ".atxm" : (entry.type == "atpm" || entry.type == "model" || entry.type == "mesh" ? ".atpm" : ".atml");
            const QString path = QFileDialog::getSaveFileName(this, "Save Model", entry.name + suggestedExtension,
                "Altoria Model (*.atml);;Legacy Model (*.atpm);;Altoria XML (*.atxm)");
            if (path.isEmpty()) return;
            if (!writeDocumentFile(path, model, parseError)) QMessageBox::critical(this, "Save failed", parseError);
            else { appendOutput(QString("Downloaded your catalog model #%1 to %2.").arg(entry.id).arg(path)); }
        });
    });
}

void StudioWindow::manageDevelopmentAssets() {
    if (!ensurePlatformClient()) return;
    QNetworkReply* reply = platform_->listDevelopmentAssets();
    statusBar()->showMessage("Loading development assets...");
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray bytes = reply->readAll();
        const QString error = replyError(reply, bytes);
        reply->deleteLater();
        if (!error.isEmpty()) { QMessageBox::critical(this, "Development Assets", error); return; }
        const QJsonValue data = apiResponseData(bytes);
        if (!data.isArray()) { QMessageBox::warning(this, "Development Assets", "The platform returned an unexpected response."); return; }
        struct AssetEntry { qint64 id; QString name; QString description; QString type; QString format; QString visibility; };
        QList<AssetEntry> assets;
        QStringList labels;
        for (const auto value : data.toArray()) {
            if (!value.isObject()) continue;
            const QJsonObject object = value.toObject();
            const qint64 id = object.value("id").toVariant().toLongLong();
            if (id <= 0) continue;
            AssetEntry entry{id, object.value("name").toString(), object.value("description").toString(),
                             object.value("asset_type").toString(), object.value("format").toString(),
                             object.value("visibility").toString()};
            labels.push_back(QString("%1  [%2 / %3]  ID %4").arg(entry.name, entry.type.toUpper(), entry.visibility.toUpper()).arg(id));
            assets.push_back(std::move(entry));
        }
        if (labels.isEmpty()) { QMessageBox::information(this, "Development Assets", "No development assets are available for this account."); return; }
        bool ok = false;
        const QString selected = QInputDialog::getItem(this, "Development Asset Manager", "Select an asset:", labels, 0, false, &ok);
        if (!ok) return;
        const int index = labels.indexOf(selected);
        if (index < 0) return;
        const AssetEntry entry = assets[index];
        QMessageBox actionBox(this);
        actionBox.setWindowTitle("Manage Development Asset");
        actionBox.setText(QString("%1\nType: %2\nFormat: %3\nVisibility: %4\nID: %5")
            .arg(entry.name, entry.type, entry.format, entry.visibility).arg(entry.id));
        auto* editButton = actionBox.addButton("Edit metadata", QMessageBox::AcceptRole);
        auto* downloadButton = actionBox.addButton("Download", QMessageBox::ActionRole);
        auto* localVersionsButton = actionBox.addButton("Local versions", QMessageBox::ActionRole);
        auto* cloudVersionsButton = actionBox.addButton("Cloud versions", QMessageBox::ActionRole);
        auto* createCloudVersionButton = actionBox.addButton("Upload new version...", QMessageBox::ActionRole);
        auto* deleteButton = actionBox.addButton("Delete", QMessageBox::DestructiveRole);
        actionBox.addButton(QMessageBox::Close);
        actionBox.exec();
        if (actionBox.clickedButton() == editButton) {
            const QString name = QInputDialog::getText(this, "Edit Asset", "Name:", QLineEdit::Normal, entry.name, &ok);
            if (!ok || name.trimmed().isEmpty()) return;
            const QString description = QInputDialog::getMultiLineText(this, "Edit Asset", "Description:", entry.description, &ok);
            if (!ok) return;
            const QString visibility = QInputDialog::getItem(this, "Edit Asset", "Visibility:", {"private", "public"},
                entry.visibility == "public" ? 1 : 0, false, &ok);
            if (!ok) return;
            QNetworkReply* update = platform_->updateDevelopmentAsset(entry.id, name.trimmed(), description, visibility);
            connect(update, &QNetworkReply::finished, this, [this, update, entry]() {
                const QByteArray body = update->readAll();
                const QString updateError = replyError(update, body);
                update->deleteLater();
                if (!updateError.isEmpty()) QMessageBox::critical(this, "Asset update failed", updateError);
                else appendOutput(QString("Updated development asset #%1 (%2).").arg(entry.id).arg(entry.name));
            });
        } else if (actionBox.clickedButton() == deleteButton) {
            if (QMessageBox::question(this, "Delete Development Asset",
                    QString("Delete '%1'? This cannot be undone. Assets referenced by games cannot be deleted.").arg(entry.name),
                    QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
            QNetworkReply* remove = platform_->deleteDevelopmentAsset(entry.id);
            connect(remove, &QNetworkReply::finished, this, [this, remove, entry]() {
                const QByteArray body = remove->readAll();
                const QString removeError = replyError(remove, body);
                remove->deleteLater();
                if (!removeError.isEmpty()) QMessageBox::critical(this, "Asset deletion failed", removeError);
                else { appendOutput(QString("Deleted development asset #%1 (%2).").arg(entry.id).arg(entry.name));
                       QMessageBox::information(this, "Asset Deleted", "The development asset was deleted."); }
            });
        } else if (actionBox.clickedButton() == localVersionsButton) {
            manageLocalAssetVersions(entry.id);
        } else if (actionBox.clickedButton() == createCloudVersionButton) {
            const QString filePath = QFileDialog::getOpenFileName(this, "Choose replacement asset payload", {},
                QString("*.") + (entry.format.isEmpty() ? "*" : entry.format.toLower()) + ";;All files (*.*)");
            if (filePath.isEmpty()) return;
            QFile source(filePath);
            if (!source.open(QIODevice::ReadOnly)) { QMessageBox::critical(this, "Upload New Version", "Could not read the selected asset file."); return; }
            const QByteArray payload = source.readAll();
            if (payload.isEmpty()) { QMessageBox::warning(this, "Upload New Version", "The selected asset file is empty."); return; }
            uploadDevelopmentAssetBytes(entry.name, entry.description, entry.type, entry.format,
                                        entry.visibility, payload, entry.id);
        } else if (actionBox.clickedButton() == cloudVersionsButton) {
            QNetworkReply* versionsReply = platform_->listDevelopmentAssetVersions(entry.id);
            connect(versionsReply, &QNetworkReply::finished, this, [this, versionsReply, entry]() {
                const QByteArray body = versionsReply->readAll();
                const QString error = replyError(versionsReply, body);
                versionsReply->deleteLater();
                if (!error.isEmpty()) { QMessageBox::critical(this, "Cloud Asset Versions", error); return; }
                const QJsonValue value = apiResponseData(body);
                if (!value.isArray() || value.toArray().isEmpty()) {
                    QMessageBox::information(this, "Cloud Asset Versions", "No cloud versions were returned for this asset."); return;
                }
                const QJsonArray rows = value.toArray();
                QStringList labels;
                QList<qint64> ids;
                for (const QJsonValue& row : rows) {
                    const QJsonObject version = row.toObject();
                    const qint64 id = version.value("id").toVariant().toLongLong();
                    const int number = version.value("version_number").toInt();
                    if (id <= 0) continue;
                    ids.push_back(id);
                    labels.push_back(QString("Version %1 · %2 bytes · %3")
                        .arg(number).arg(version.value("bytes").toVariant().toLongLong())
                        .arg(version.value("comment").toString()));
                }
                if (labels.isEmpty()) { QMessageBox::information(this, "Cloud Asset Versions", "No valid versions found."); return; }
                bool accepted = false;
                const QString selectedVersion = QInputDialog::getItem(this, "Cloud Asset Versions", "Choose a version to download:", labels, 0, false, &accepted);
                if (!accepted) return;
                const int index = labels.indexOf(selectedVersion);
                if (index < 0 || index >= ids.size()) return;
                const qint64 selectedVersionId = ids[index];
                QNetworkReply* versionDownload = platform_->downloadDevelopmentAssetVersion(entry.id, selectedVersionId);
                connect(versionDownload, &QNetworkReply::finished, this, [this, versionDownload, entry, selectedVersionId]() {
                    const QByteArray data = versionDownload->readAll();
                    const QString downloadError = replyError(versionDownload, data);
                    versionDownload->deleteLater();
                    if (!downloadError.isEmpty()) { QMessageBox::critical(this, "Version download failed", downloadError); return; }
                    const QString suffix = entry.format.isEmpty() ? "bin" : entry.format.toLower();
                    const QString path = QFileDialog::getSaveFileName(this, "Save Cloud Asset Version",
                        entry.name + "-version-" + QString::number(selectedVersionId) + "." + suffix, "All files (*.*)");
                    if (path.isEmpty()) return;
                    QSaveFile file(path);
                    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
                        QMessageBox::critical(this, "Version download failed", "Could not atomically save the selected version."); return;
                    }
                    appendOutput(QString("Downloaded cloud version %1 for development asset #%2 to %3.").arg(selectedVersionId).arg(entry.id).arg(path));
                });
            });
        } else if (actionBox.clickedButton() == downloadButton) {
            QNetworkReply* download = platform_->downloadDevelopmentAsset(entry.id);
            connect(download, &QNetworkReply::finished, this, [this, download, entry]() {
                const QByteArray data = download->readAll();
                const QString downloadError = replyError(download, data);
                download->deleteLater();
                if (!downloadError.isEmpty()) { QMessageBox::critical(this, "Asset download failed", downloadError); return; }
                const QString suffix = entry.format.isEmpty() ? "bin" : entry.format.toLower();
                const QString path = QFileDialog::getSaveFileName(this, "Save Development Asset", entry.name + "." + suffix,
                    "All files (*.*)");
                if (path.isEmpty()) return;
                QString appDataRoot = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
                if (appDataRoot.isEmpty()) appDataRoot = QDir::homePath() + "/.altoriaplay";
                const QString versionRoot = appDataRoot + "/asset_versions";
                platform::AssetVersionStore versions(nativePath(versionRoot));
                if (QFileInfo::exists(path)) {
                    std::string stored, versionError;
                    if (!versions.snapshot(entry.id, nativePath(path), stored, versionError)) {
                        QMessageBox::critical(this, "Asset download failed",
                            "Could not preserve the previous local file: " + qstr(versionError));
                        return;
                    }
                    appendOutput("Saved previous asset file as local version: " + qstr(stored));
                }
                QSaveFile file(path);
                if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
                    QMessageBox::critical(this, "Asset download failed", "Could not atomically write the asset to disk."); return;
                }
                appendOutput(QString("Downloaded development asset #%1 to %2.").arg(entry.id).arg(path));
            });
        }
    });
}

void StudioWindow::manageLocalAssetVersions(qint64 assetId) {
    QString appDataRoot = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (appDataRoot.isEmpty()) appDataRoot = QDir::homePath() + "/.altoriaplay";
    const QString versionRoot = appDataRoot + "/asset_versions";
    platform::AssetVersionStore store(nativePath(versionRoot));
    std::string error;
    const auto versions = store.list(assetId, error);
    if (!error.empty()) { QMessageBox::critical(this, "Local Asset Versions", qstr(error)); return; }
    if (versions.empty()) {
        QMessageBox::information(this, "Local Asset Versions",
            "No local snapshots exist for this asset yet. A snapshot is created automatically before an existing downloaded file is replaced.");
        return;
    }
    QStringList labels;
    for (const auto& version : versions)
        labels.push_back(QString("%1  (%2 bytes)").arg(qstr(version.file_name)).arg(static_cast<qulonglong>(version.size_bytes)));
    bool ok = false;
    const QString selected = QInputDialog::getItem(this, "Local Asset Versions", "Choose a local version to restore:", labels, 0, false, &ok);
    if (!ok) return;
    const int index = labels.indexOf(selected);
    if (index < 0) return;
    const auto& version = versions[static_cast<std::size_t>(index)];
    const QString suggestion = qstr(version.file_name);
    const QString destination = QFileDialog::getSaveFileName(this, "Restore Asset Version", suggestion, "All files (*.*)");
    if (destination.isEmpty()) return;
    if (!store.restore(assetId, version.stored_path, nativePath(destination), error)) {
        QMessageBox::critical(this, "Restore Asset Version", qstr(error)); return;
    }
    appendOutput(QString("Restored local version of asset #%1 to %2.").arg(assetId).arg(destination));
    QMessageBox::information(this, "Asset Version Restored", "The selected local asset snapshot was restored.");
}

void StudioWindow::uploadDevelopmentAssetBytes(const QString& name, const QString& description,
                                                   const QString& assetType, const QString& format,
                                                   const QString& visibility, const QByteArray& bytes,
                                                   qint64 targetAssetId) {
    if (!ensurePlatformClient()) return;
    if (bytes.isEmpty()) { QMessageBox::warning(this, "Asset Upload", "The asset payload is empty."); return; }
    constexpr qsizetype maxPlatformAssetBytes = 50 * 1024 * 1024;
    if (bytes.size() > maxPlatformAssetBytes) {
        QMessageBox::warning(this, "Asset Upload", "The platform accepts assets up to 50 MiB. Reduce the file size before uploading or creating a new version.");
        return;
    }
    constexpr qint64 preferredChunkSize = 1024 * 1024;
    const QByteArray digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    statusBar()->showMessage(targetAssetId > 0 ? "Creating resumable asset-version upload..." : "Creating resumable asset upload session...");
    QNetworkReply* sessionReply = platform_->createAssetUploadSession(name, description, assetType, format,
        visibility, bytes.size(), preferredChunkSize, QString::fromLatin1(digest), targetAssetId);
    connect(sessionReply, &QNetworkReply::finished, this, [this, sessionReply, bytes, name, targetAssetId]() {
        const QByteArray body = sessionReply->readAll();
        const QString sessionError = replyError(sessionReply, body);
        sessionReply->deleteLater();
        if (!sessionError.isEmpty()) { statusBar()->clearMessage(); QMessageBox::critical(this, "Asset upload failed", sessionError); return; }
        const QJsonObject session = apiResponseData(body).toObject();
        const QString uploadId = session.value("upload_id").toString();
        const qint64 chunkSize = session.value("chunk_size").toVariant().toLongLong();
        if (uploadId.isEmpty() || chunkSize < 64 * 1024) {
            statusBar()->clearMessage(); QMessageBox::critical(this, "Asset upload failed", "The platform returned an invalid upload session."); return;
        }
        auto payload = std::make_shared<QByteArray>(bytes);
        auto nextIndex = std::make_shared<qint64>(0);
        const qint64 chunkCount = (payload->size() + chunkSize - 1) / chunkSize;
        auto sender = std::make_shared<std::function<void()>>();
        auto cancelSession = std::make_shared<std::function<void()>>();
        *cancelSession = [this, uploadId]() {
            QNetworkReply* cancelReply = platform_->cancelAssetUpload(uploadId);
            connect(cancelReply, &QNetworkReply::finished, cancelReply, &QObject::deleteLater);
        };
        *sender = [this, payload, nextIndex, sender, cancelSession, uploadId, chunkSize, chunkCount, name, targetAssetId]() {
            if (*nextIndex >= chunkCount) {
                statusBar()->showMessage("Finalizing asset upload...");
                QNetworkReply* finishReply = platform_->completeAssetUpload(uploadId);
                connect(finishReply, &QNetworkReply::finished, this, [this, finishReply, sender, cancelSession, payload, name, targetAssetId]() {
                    const QByteArray finishBody = finishReply->readAll();
                    const QString finishError = replyError(finishReply, finishBody);
                    finishReply->deleteLater();
                    *sender = {};
                    *cancelSession = {};
                    payload->clear();
                    statusBar()->clearMessage();
                    if (!finishError.isEmpty()) { QMessageBox::critical(this, "Asset upload failed", finishError); return; }
                    const QJsonObject result = apiResponseData(finishBody).toObject();
                    const qint64 id = result.value("id").toVariant().toLongLong();
                    const qint64 version = result.value("version").toVariant().toLongLong();
                    appendOutput(targetAssetId > 0
                        ? QString("Uploaded version %1 of development asset #%2.").arg(version).arg(id)
                        : QString("Uploaded development asset #%1 using resumable chunks.").arg(id));
                    QMessageBox::information(this, targetAssetId > 0 ? "Asset Version Uploaded" : "Asset Uploaded",
                        targetAssetId > 0
                            ? QString("New immutable version %1 was uploaded for asset #%2.").arg(version).arg(id)
                            : QString("%1 was uploaded and version 1 was created. Asset ID: %2").arg(name).arg(id));
                });
                return;
            }
            const qsizetype offset = static_cast<qsizetype>(*nextIndex * chunkSize);
            const QByteArray chunk = payload->mid(offset, static_cast<qsizetype>(chunkSize));
            QNetworkReply* chunkReply = platform_->uploadAssetChunk(uploadId, *nextIndex, chunk);
            connect(chunkReply, &QNetworkReply::finished, this, [this, chunkReply, sender, cancelSession, payload, nextIndex, uploadId, chunkCount]() {
                const QByteArray responseBody = chunkReply->readAll();
                const QString error = replyError(chunkReply, responseBody);
                chunkReply->deleteLater();
                if (!error.isEmpty()) {
                    const QMessageBox::StandardButton choice = QMessageBox::question(this, "Asset Upload Interrupted",
                        error + "\n\nRetry this upload session? The Studio will query the server for received chunks first.",
                        QMessageBox::Retry | QMessageBox::Cancel, QMessageBox::Retry);
                    if (choice == QMessageBox::Retry) {
                        QNetworkReply* statusReply = platform_->getAssetUploadStatus(uploadId);
                        connect(statusReply, &QNetworkReply::finished, this, [this, statusReply, sender, payload, nextIndex, chunkCount, cancelSession]() {
                            const QByteArray statusBody = statusReply->readAll();
                            const QString statusError = replyError(statusReply, statusBody);
                            statusReply->deleteLater();
                            if (!statusError.isEmpty()) {
                                QMessageBox::critical(this, "Asset Upload Resume", statusError);
                                *sender = {}; *cancelSession = {}; payload->clear(); statusBar()->clearMessage(); return;
                            }
                            const QJsonArray received = apiResponseData(statusBody).toObject().value("received_chunks").toArray();
                            QSet<qint64> receivedIndices;
                            for (const QJsonValue& item : received) receivedIndices.insert(item.toVariant().toLongLong());
                            qint64 firstMissing = 0;
                            while (firstMissing < chunkCount && receivedIndices.contains(firstMissing)) ++firstMissing;
                            *nextIndex = firstMissing;
                            statusBar()->showMessage(QString("Resuming asset upload at chunk %1 of %2...").arg(firstMissing + 1).arg(chunkCount));
                            (*sender)();
                        });
                    } else {
                        (*cancelSession)();
                        *sender = {}; *cancelSession = {}; payload->clear(); statusBar()->clearMessage();
                        QMessageBox::information(this, "Asset Upload", "The upload session was cancelled.");
                    }
                    return;
                }
                ++(*nextIndex);
                statusBar()->showMessage(QString("Uploading asset: %1 / %2 chunks").arg(*nextIndex).arg(chunkCount));
                (*sender)();
            });
        };
        (*sender)();
    });
}

void StudioWindow::uploadSelectedModelAsset() {
    const Instance* selected = selectedInstance();
    if (!selected) { QMessageBox::information(this, "Upload Asset", "Select a model or part in Explorer first."); return; }
    if (!ensurePlatformClient()) return;
    bool ok = false;
    const QString selectedFormat = QInputDialog::getItem(this, "Upload Development Asset", "Model format:",
        {"Altoria Model (.atml)", "glTF Binary (.glb)"}, 0, false, &ok);
    if (!ok) return;
    QByteArray bytes;
    QString format;
    QString assetType;
    if (selectedFormat.startsWith("glTF")) {
        engine::MeshData mesh; QString buildError;
        if (!buildSelectedGlbMesh(mesh, buildError)) { QMessageBox::critical(this, "Upload Asset", buildError); return; }
        std::string encoded, encodeError;
        if (!engine::encode_glb(mesh, encoded, encodeError, selected->name)) { QMessageBox::critical(this, "Upload Asset", qstr(encodeError)); return; }
        bytes = QByteArray(encoded.data(), static_cast<qsizetype>(encoded.size()));
        constexpr qsizetype maxPlatformAssetBytes = 50 * 1024 * 1024;
        if (bytes.size() > maxPlatformAssetBytes) {
            QMessageBox::warning(this, "Upload Asset", "The generated GLB exceeds the platform's 50 MiB asset limit. Export it locally instead or reduce the mesh size.");
            return;
        }
        format = "glb"; assetType = "mesh";
    } else {
        QSet<QString> subtree{qstr(selected->id)};
        bool changed = true;
        while (changed) {
            changed = false;
            for (const auto& instance : document_.instances) {
                if (subtree.contains(qstr(instance.parent_id)) && !subtree.contains(qstr(instance.id))) {
                    subtree.insert(qstr(instance.id)); changed = true;
                }
            }
        }
        ATDocument model;
        model.name = selected->name;
        model.description = "Development asset uploaded from AltoriaPlay Studio";
        std::map<std::string, std::string> remap;
        for (const auto& instance : document_.instances)
            if (subtree.contains(qstr(instance.id))) remap[instance.id] = generate_instance_id();
        for (const auto& instance : document_.instances) {
            if (!subtree.contains(qstr(instance.id))) continue;
            Instance copy = instance;
            copy.id = remap[instance.id];
            copy.parent_id = instance.id == selected->id ? std::string{} : remap[instance.parent_id];
            model.instances.push_back(std::move(copy));
        }
        QTemporaryFile temporary(QDir::tempPath() + "/altoria-devasset-XXXXXX.atml");
        if (!temporary.open()) { QMessageBox::critical(this, "Upload Asset", "Could not create a temporary ATML file."); return; }
        const QString tempPath = temporary.fileName(); temporary.close();
        std::string formatError;
        if (!write_atml(nativePath(tempPath), model, formatError)) { QMessageBox::critical(this, "Upload Asset", qstr(formatError)); return; }
        QFile file(tempPath);
        if (!file.open(QIODevice::ReadOnly)) { QMessageBox::critical(this, "Upload Asset", "Could not read the generated ATML file."); return; }
        bytes = file.readAll(); file.close();
        format = "atml"; assetType = "model";
    }
    const QString name = QInputDialog::getText(this, "Upload Development Asset", "Asset name:", QLineEdit::Normal, qstr(selected->name), &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    const QString description = QInputDialog::getMultiLineText(this, "Upload Development Asset", "Description:", "Model uploaded from AltoriaPlay Studio", &ok);
    if (!ok) return;
    const QString visibility = QInputDialog::getItem(this, "Upload Development Asset", "Visibility:", {"private", "public"}, 0, false, &ok);
    if (!ok) return;
    uploadDevelopmentAssetBytes(name.trimmed(), description, assetType, format, visibility, bytes);
}

void StudioWindow::publishSelectedModel() {
    const Instance* selected = selectedInstance();
    if (!selected) { QMessageBox::information(this, "Publish Model", "Select a model or part in Explorer first."); return; }
    if (!ensurePlatformClient()) return;
    bool ok = false;
    const QString selectedFormat = QInputDialog::getItem(this, "Publish Model", "Catalog model format:",
        {"Altoria Model (.atml)", "glTF Binary (.glb)"}, 0, false, &ok);
    if (!ok) return;
    QByteArray bytes;
    QString catalogAssetType;
    if (selectedFormat.startsWith("glTF")) {
        engine::MeshData mesh; QString buildError;
        if (!buildSelectedGlbMesh(mesh, buildError)) { QMessageBox::critical(this, "Publish Model", buildError); return; }
        std::string encoded, encodeError;
        if (!engine::encode_glb(mesh, encoded, encodeError, selected->name)) { QMessageBox::critical(this, "Publish Model", qstr(encodeError)); return; }
        bytes = QByteArray(encoded.data(), static_cast<qsizetype>(encoded.size()));
        constexpr qsizetype maxCatalogAssetBytes = 50 * 1024 * 1024;
        if (bytes.size() > maxCatalogAssetBytes) {
            QMessageBox::warning(this, "Publish Model", "The generated GLB exceeds the catalog's 50 MiB asset limit. Export it locally instead or reduce the mesh size.");
            return;
        }
        catalogAssetType = "meshpart";
    } else {
        QSet<QString> subtree{qstr(selected->id)};
        bool changed = true;
        while (changed) {
            changed = false;
            for (const auto& instance : document_.instances) {
                if (subtree.contains(qstr(instance.parent_id)) && !subtree.contains(qstr(instance.id))) {
                    subtree.insert(qstr(instance.id)); changed = true;
                }
            }
        }
        ATDocument model;
        model.name = selected->name;
        model.description = "Model published with AltoriaPlay Studio";
        std::map<std::string, std::string> remap;
        for (const auto& instance : document_.instances) if (subtree.contains(qstr(instance.id))) remap[instance.id] = generate_instance_id();
        for (const auto& instance : document_.instances) {
            if (!subtree.contains(qstr(instance.id))) continue;
            Instance copy = instance;
            copy.id = remap[instance.id];
            copy.parent_id = instance.id == selected->id ? std::string{} : remap[instance.parent_id];
            model.instances.push_back(std::move(copy));
        }
        QTemporaryFile temporary(QDir::tempPath() + "/altoria-model-XXXXXX.atml");
        if (!temporary.open()) { QMessageBox::critical(this, "Publish Model", "Could not create a temporary model file."); return; }
        const QString tempPath = temporary.fileName(); temporary.close();
        std::string formatError;
        if (!write_atml(nativePath(tempPath), model, formatError)) { QMessageBox::critical(this, "Publish Model", qstr(formatError)); return; }
        QFile file(tempPath);
        if (!file.open(QIODevice::ReadOnly)) { QMessageBox::critical(this, "Publish Model", "Could not read the generated ATML file."); return; }
        bytes = file.readAll(); file.close();
        catalogAssetType = "atml";
    }

    const QString name = QInputDialog::getText(this, "Publish Model", "Catalog item name:", QLineEdit::Normal, qstr(selected->name));
    if (name.trimmed().isEmpty()) return;
    const QString description = QInputDialog::getText(this, "Publish Model", "Description:", QLineEdit::Normal, "Model created with AltoriaPlay Studio");
    bool priceOk = false;
    const int price = QInputDialog::getInt(this, "Publish Model", "Price in Bricks (0 = free):", 0, 0, 100000000, 1, &priceOk);
    if (!priceOk) return;
    QNetworkReply* reply = platform_->createCatalogItem(name.trimmed(), description, price, catalogAssetType, bytes);
    statusBar()->showMessage(selectedFormat.startsWith("glTF") ? "Uploading GLB model to catalog..." : "Uploading ATML model to catalog...");
    connect(reply, &QNetworkReply::finished, this, [this, reply, selectedFormat]() {
        const QByteArray body = reply->readAll();
        const QString error = replyError(reply, body);
        reply->deleteLater();
        if (!error.isEmpty()) { QMessageBox::critical(this, "Model upload failed", error); return; }
        const qint64 id = apiResponseData(body).toObject().value("id").toVariant().toLongLong();
        if (id <= 0) { QMessageBox::critical(this, "Model upload failed", "The API did not return a catalog item ID."); return; }
        QNetworkReply* publishReply = platform_->publishCatalogItem(id);
        connect(publishReply, &QNetworkReply::finished, this, [this, publishReply, id, selectedFormat]() {
            const QByteArray publishBody = publishReply->readAll();
            const QString publishError = replyError(publishReply, publishBody);
            publishReply->deleteLater();
            if (!publishError.isEmpty()) { QMessageBox::critical(this, "Model upload completed, publication failed", QString("Catalog item #%1 was created but could not be published:\n%2").arg(id).arg(publishError)); return; }
            const QString formatName = selectedFormat.startsWith("glTF") ? "GLB" : "ATML";
            appendOutput(QString("%1 catalog model #%2 uploaded and published.").arg(formatName).arg(id));
            QMessageBox::information(this, "Model Published", QString("%1 model published to the AltoriaPlay catalog. Item ID: %2").arg(formatName).arg(id));
        });
    });
}

void StudioWindow::updateOnlineGameDetails() {
    if (document_.platform_game_id == 0) {
        QMessageBox::information(this, "Update Game", "This place is not linked to an online game. Use Publish > Create Online Game first.");
        return;
    }
    if (!ensurePlatformClient()) return;
    const QString name = QInputDialog::getText(this, "Update Online Game", "Game name:", QLineEdit::Normal, qstr(document_.name));
    if (name.trimmed().isEmpty()) return;
    const QString description = QInputDialog::getText(this, "Update Online Game", "Description:", QLineEdit::Normal, qstr(document_.description));
    QNetworkReply* reply = platform_->updateGame(static_cast<qint64>(document_.platform_game_id), name, description);
    connect(reply, &QNetworkReply::finished, this, [this, reply, name, description]() {
        const QByteArray body = reply->readAll();
        const QString error = replyError(reply, body);
        reply->deleteLater();
        if (!error.isEmpty()) { QMessageBox::critical(this, "Update failed", error); return; }
        document_.name = utf8(name.trimmed());
        document_.description = utf8(description);
        dirty_ = true;
        updateWindowTitle();
        appendOutput("Online game metadata updated.");
        QMessageBox::information(this, "Game Updated", "The platform game metadata was updated.");
    });
}

void StudioWindow::setDocument(ATDocument document, const QString& path) {
    if (playing_) stopPlay();
    undoStack_.clear();
    redoStack_.clear();
    scriptEditUndoId_.clear();
    document_ = std::move(document);
    filePath_ = path;
    selectedId_.clear();
    selectedIds_.clear();
    if (auto* workspace = find_service(document_, "Workspace")) { selectedId_ = qstr(workspace->id); selectedIds_.insert(workspace->id); }
    platform_.reset();
    dirty_ = false;
    if (recoveryStore_) { std::string recoveryError; recoveryStore_->clear("active-session", recoveryError); }
    refreshExplorer(); refreshProperties(); refreshViewport(); selectionChanged(); updateWindowTitle();
    statusBar()->showMessage(path.isEmpty() ? "Opened a platform place (not yet saved locally)." : "Project loaded.", 5000);
}

const Instance* StudioWindow::selectedInstance() const {
    return find_instance(document_, selectedId_.toStdString());
}
Instance* StudioWindow::selectedInstance() {
    return find_instance(document_, selectedId_.toStdString());
}
QString StudioWindow::selectedInstanceId() const { return selectedId_; }

void StudioWindow::updateWindowTitle() {
    const QString name = qstr(document_.name);
    setWindowTitle(QString("%1%2 — AltoriaPlay Studio").arg(dirty_ ? "*" : "").arg(name));
}

} // namespace altoria::gui
