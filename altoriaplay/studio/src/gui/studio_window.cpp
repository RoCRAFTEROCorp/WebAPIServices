#include "gui/studio_window.hpp"

#include "config/settings.hpp"
#include "core/datamodel/datamodel.hpp"
#include "formats/atpf.hpp"
#include "network/auth.hpp"
#include "network/platform_client.hpp"
#include "scripting/luau_runtime.hpp"

#include <QAction>
#include <QAbstractItemView>
#include <QApplication>
#include <QColor>
#include <QKeyEvent>
#include <QTimer>
#include <QDateTime>
#include <QActionGroup>
#include <QColorDialog>
#include <QKeySequence>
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

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iterator>
#include <vector>
#include <map>
#include <set>
#include <utility>

namespace altoria::gui {
namespace {
QString qstr(const std::string& value) { return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size())); }
std::string utf8(const QString& value) { const QByteArray bytes = value.toUtf8(); return std::string(bytes.constData(), static_cast<size_t>(bytes.size())); }
std::string nativePath(const QString& path) { return QFile::encodeName(path).toStdString(); }
QString documentFilter() { return "Altoria Place (*.atpf);;Altoria XML (*.atxm);;Altoria Model (*.atml);;Legacy Altoria Model (*.atpm);;All files (*.*)"; }

bool isServiceClass(const std::string& className) {
    static const std::set<std::string> services = {
        "Workspace", "Players", "Lighting", "ReplicatedStorage", "ServerScriptService",
        "StarterGui", "SoundService", "ServerStorage", "StarterPlayer"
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
    void setSelectedId(QString id) { selectedId_ = std::move(id); update(); }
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
    std::function<void()> onBeginEdit;
    std::function<void()> onDocumentChanged;
    std::function<void(int, bool)> onPlayKeyChanged;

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
void main() {
    gl_Position = uMvp * vec4(aPosition, 1.0);
    vNormal = mat3(transpose(inverse(uModel))) * aNormal;
})GLSL";
        static const char* fragmentShader = R"GLSL(#version 330 core
in vec3 vNormal;
uniform vec4 uColor;
uniform int uUnlit;
out vec4 fragColor;
void main() {
    float diffuse = max(dot(normalize(vNormal), normalize(vec3(-0.45, 0.85, 0.35))), 0.0);
    float light = uUnlit != 0 ? 1.0 : (0.32 + diffuse * 0.68);
    fragColor = vec4(uColor.rgb * light, uColor.a);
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
                glDrawArrays(GL_TRIANGLES, 0, 36);
                if (qstr(instance.id) == selectedId_) {
                    program_.setUniformValue("uUnlit", 1);
                    program_.setUniformValue("uColor", QVector4D(1.0f, 0.82f, 0.40f, 1.0f));
                    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
                    glLineWidth(2.0f);
                    glDrawArrays(GL_TRIANGLES, 0, 36);
                    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
                    glLineWidth(1.0f);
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
        if (event->button() == Qt::RightButton) { orbiting_ = true; lastMouse_ = event->position(); event->accept(); return; }
        if (event->button() == Qt::MiddleButton) { panning_ = true; lastMouse_ = event->position(); event->accept(); return; }
        if (event->button() != Qt::LeftButton || !document_) { QOpenGLWidget::mousePressEvent(event); return; }
        const QPointF point = event->position();
        const Instance* nearest = nullptr;
        qreal bestDistance = 36.0 * 36.0;
        for (const auto& instance : document_->instances) {
            if (!isRenderable(instance)) continue;
            const QPointF center = worldToScreen(QVector3D(instance.transform[12], instance.transform[13], instance.transform[14]));
            const qreal distance = QLineF(center, point).length();
            if (distance * distance < bestDistance) { bestDistance = distance * distance; nearest = &instance; }
        }
        selectedId_ = nearest ? qstr(nearest->id) : QString{};
        if (onSelectionChanged) onSelectionChanged(nearest ? nearest->id : std::string{});
        dragging_ = nearest && tool_ != Tool::Select;
        lastMouse_ = point;
        if (dragging_ && onBeginEdit) onBeginEdit();
        update();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        const QPointF now = event->position();
        const QPointF delta = now - lastMouse_;
        if (orbiting_) {
            cameraYaw_ += static_cast<float>(delta.x()) * 0.008f;
            cameraElevation_ = std::clamp(cameraElevation_ - static_cast<float>(delta.y()) * 0.006f, 0.08f, 1.48f);
            lastMouse_ = now; update(); return;
        }
        if (panning_) {
            const float unitsPerPixel = cameraDistance() * 0.0018f;
            const QVector3D right(std::cos(cameraYaw_), 0, -std::sin(cameraYaw_));
            cameraTarget_ += right * static_cast<float>(-delta.x() * unitsPerPixel);
            cameraTarget_ += QVector3D(0, 1, 0) * static_cast<float>(delta.y() * unitsPerPixel);
            lastMouse_ = now; update(); return;
        }
        if (dragging_ && document_) {
            for (auto& instance : document_->instances) {
                if (qstr(instance.id) != selectedId_) continue;
                if (tool_ == Tool::Move) {
                    const float unitsPerPixel = cameraDistance() / std::max(300.0f, static_cast<float>(height())) * 1.7f;
                    const QVector3D right(std::cos(cameraYaw_), 0, -std::sin(cameraYaw_));
                    const QVector3D movement = right * static_cast<float>(delta.x() * unitsPerPixel) +
                        QVector3D(0, 1, 0) * static_cast<float>(-delta.y() * unitsPerPixel);
                    instance.transform[12] += movement.x();
                    instance.transform[13] += movement.y();
                    instance.transform[14] += movement.z();
                } else if (tool_ == Tool::Rotate) {
                    const float radians = static_cast<float>(delta.x()) * 0.01f;
                    const float c = std::cos(radians), sn = std::sin(radians);
                    const float m0 = instance.transform[0], m2 = instance.transform[2];
                    const float m8 = instance.transform[8], m10 = instance.transform[10];
                    instance.transform[0] = m0 * c + m2 * sn;
                    instance.transform[2] = -m0 * sn + m2 * c;
                    instance.transform[8] = m8 * c + m10 * sn;
                    instance.transform[10] = -m8 * sn + m10 * c;
                } else if (tool_ == Tool::Scale) {
                    QStringList size = parseVector(qstr(instance.properties.count("size") ? instance.properties.at("size") : "4,1,2"));
                    if (size.size() < 3) size = {"4", "1", "2"};
                    const float factor = std::clamp(std::exp(static_cast<float>(-delta.y()) * 0.008f), 0.5f, 2.0f);
                    for (QString& component : size)
                        component = QString::number(std::clamp(component.toFloat() * factor, 0.1f, 1000.0f), 'f', 2);
                    instance.properties["size"] = utf8(size[0] + "," + size[1] + "," + size[2]);
                }
                instance.properties_json.clear();
                if (onDocumentChanged) onDocumentChanged();
                break;
            }
            lastMouse_ = now; update(); return;
        }
        QOpenGLWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) dragging_ = false;
        if (event->button() == Qt::RightButton) orbiting_ = false;
        if (event->button() == Qt::MiddleButton) panning_ = false;
        QOpenGLWidget::mouseReleaseEvent(event);
    }

    void wheelEvent(QWheelEvent* event) override {
        zoom_ = std::clamp(zoom_ * (event->angleDelta().y() > 0 ? 1.12f : 0.89f), 0.12f, 12.0f);
        update(); event->accept();
    }

    void keyPressEvent(QKeyEvent* event) override {
        if (event->key() == Qt::Key_1) setTool(Tool::Select);
        else if (event->key() == Qt::Key_2) setTool(Tool::Move);
        else if (event->key() == Qt::Key_3) setTool(Tool::Rotate);
        else if (event->key() == Qt::Key_4) setTool(Tool::Scale);
        else if (event->key() == Qt::Key_W || event->key() == Qt::Key_A ||
                 event->key() == Qt::Key_S || event->key() == Qt::Key_D ||
                 event->key() == Qt::Key_Space) {
            if (onPlayKeyChanged) onPlayKeyChanged(event->key(), true);
            event->accept();
        } else QOpenGLWidget::keyPressEvent(event);
    }

    void keyReleaseEvent(QKeyEvent* event) override {
        if (event->key() == Qt::Key_W || event->key() == Qt::Key_A ||
            event->key() == Qt::Key_S || event->key() == Qt::Key_D ||
            event->key() == Qt::Key_Space) {
            if (onPlayKeyChanged) onPlayKeyChanged(event->key(), false);
            event->accept();
        } else QOpenGLWidget::keyReleaseEvent(event);
    }

private:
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

    void drawGizmo(const QMatrix4x4& vp) {
        if (selectedId_.isEmpty() || !document_) return;
        const Instance* selected = find_instance(*document_, selectedId_.toStdString());
        if (!selected) return;
        const float x = selected->transform[12], y = selected->transform[13], z = selected->transform[14];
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
    Tool tool_ = Tool::Select;
    bool dragging_ = false;
    bool orbiting_ = false;
    bool panning_ = false;
    float zoom_ = 1.0f;
    float cameraYaw_ = 0.75f;
    float cameraElevation_ = 0.68f;
    QVector3D cameraTarget_{0, 0, 0};
    QPointF lastMouse_;
};

StudioWindow::~StudioWindow() {
    if (playing_) stopPlay();
}

StudioWindow::StudioWindow(QWidget* parent) : QMainWindow(parent) {
    document_ = make_default_document();
    apiBase_ = apiBaseUrl();
    playTimer_ = new QTimer(this);
    playTimer_->setInterval(16);
    connect(playTimer_, &QTimer::timeout, this, [this]() { stepPlay(); });
    buildUi();
    buildActions();
    refreshExplorer();
    if (auto* workspace = find_service(document_, "Workspace")) selectedId_ = qstr(workspace->id);
    refreshExplorer();
    refreshProperties();
    refreshViewport();
    setWindowTitle("AltoriaPlay Studio — Untitled Place");
    resize(1440, 900);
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
    viewport_->onSelectionChanged = [this](const std::string& id) {
        selectedId_ = qstr(id);
        refreshExplorer();
        refreshProperties();
    };
    viewport_->onBeginEdit = [this]() { pushUndoState(); };
    viewport_->onDocumentChanged = [this]() { dirty_ = true; refreshProperties(); updateWindowTitle(); };
    viewport_->onPlayKeyChanged = [this](int key, bool pressed) {
        if (!playing_) return;
        if (pressed) pressedPlayKeys_.insert(key);
        else pressedPlayKeys_.erase(key);
    };

    explorerDock_ = new QDockWidget("Explorer", this);
    explorerDock_->setObjectName("ExplorerDock");
    explorer_ = new QTreeWidget(explorerDock_);
    explorer_->setHeaderLabel("DataModel");
    explorer_->setIndentation(18);
    explorerDock_->setWidget(explorer_);
    addDockWidget(Qt::LeftDockWidgetArea, explorerDock_);
    connect(explorer_, &QTreeWidget::currentItemChanged, this,
        [this](QTreeWidgetItem* current, QTreeWidgetItem*) {
            selectedId_ = current ? current->data(0, Qt::UserRole).toString() : QString{};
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
    file->addAction("Export Selected as ATML...", this, [this]() { exportSelectedModel(); });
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
    model->addAction("Rotate Selected 15°", this, [this]() { rotateSelected(); });
    model->addAction("Scale Selected 10%", this, [this]() { scaleSelected(); });
    model->addSeparator();
    model->addAction("Create Base Terrain", this, [this]() { createTerrain(); });
    model->addAction("Set Material Color...", this, [this]() { chooseMaterial(); });

    auto* avatar = menuBar()->addMenu("&Avatar");
    avatar->addAction("Insert Basic R15 Avatar", this, [this]() { insertBasicAvatar(); });
    avatar->addAction("Insert My Current AltoriaPlay Avatar...", this, [this]() { fetchMyAvatar(false); });

    auto* test = menuBar()->addMenu("&Test");
    test->addAction("Play", this, [this]() { startPlay(); }, QKeySequence("F6"));
    test->addAction("Spawn My Avatar in Playtest...", this, [this]() { fetchMyAvatar(true); });
    test->addAction("Stop", this, [this]() { stopPlay(); }, QKeySequence("Shift+F6"));
    test->addAction("Run Selected Luau Script", this, [this]() { runSelectedScript(); }, QKeySequence("F5"));

    auto* publish = menuBar()->addMenu("&Publish");
    publish->addAction("Sign in to AltoriaPlay...", this, [this]() { loginToPlatform(); });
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

void StudioWindow::addPart() {
    pushUndoState();
    editor_.add_part(document_, 0.0f, 0.5f, 0.0f);
    selectedId_ = qstr(document_.instances.back().id);
    dirty_ = true; refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
}

void StudioWindow::addFolder() {
    pushUndoState();
    std::string parent = selectedInstanceId().toStdString();
    if (parent.empty()) { if (auto* workspace = find_service(document_, "Workspace")) parent = workspace->id; }
    editor_.add_folder(document_, parent);
    selectedId_ = qstr(document_.instances.back().id);
    dirty_ = true; refreshExplorer(); refreshProperties(); updateWindowTitle();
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
    dirty_ = true; refreshExplorer(); refreshProperties(); updateWindowTitle();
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
        for (const auto& oldId : oldAvatars) remove_instance_tree(document_, oldId);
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
        if (!add_instance(document_, std::move(limb), modelId, error)) {
            remove_instance_tree(document_, modelId);
            QMessageBox::warning(this, "Avatar", qstr(error));
            return;
        }
    }

    selectedId_ = qstr(modelId);
    if (!runtimeSpawn) dirty_ = true;
    refreshExplorer();
    refreshProperties();
    refreshViewport();
    updateWindowTitle();
    const int itemCount = appearance.value("items").toArray().size();
    appendOutput(QString("%1 %2 (R15) with Humanoid and %3 equipped appearance item(s).")
        .arg(QString::fromLatin1(runtimeSpawn ? "Spawned runtime avatar" : "Inserted avatar"))
        .arg(modelName).arg(itemCount));
    statusBar()->showMessage(runtimeSpawn ? "Your avatar was spawned in the playtest." : "Avatar inserted into Workspace.", 5000);
}

void StudioWindow::deleteSelected() {
    auto* selected = selectedInstance();
    if (!selected) return;
    if (selected->parent_id.empty() && isServiceClass(selected->class_name)) {
        QMessageBox::information(this, "Delete Instance", "Core DataModel services cannot be deleted.");
        return;
    }
    const QString name = qstr(selected->name);
    pushUndoState();
    if (!remove_instance_tree(document_, selectedId_.toStdString())) return;
    selectedId_.clear(); dirty_ = true;
    refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
    appendOutput("Deleted " + name + " and its descendants.");
}

void StudioWindow::rotateSelected() {
    auto* selected = selectedInstance(); if (!selected) return;
    pushUndoState();
    const float radians = 15.0f * 3.14159265358979323846f / 180.0f;
    const float c = std::cos(radians), s = std::sin(radians);
    const float m0 = selected->transform[0], m2 = selected->transform[2];
    const float m8 = selected->transform[8], m10 = selected->transform[10];
    selected->transform[0] = m0 * c + m2 * s;
    selected->transform[2] = -m0 * s + m2 * c;
    selected->transform[8] = m8 * c + m10 * s;
    selected->transform[10] = -m8 * s + m10 * c;
    selected->properties_json.clear(); dirty_ = true; refreshViewport(); updateWindowTitle();
}

void StudioWindow::scaleSelected() {
    auto* selected = selectedInstance(); if (!selected) return;
    pushUndoState();
    QStringList size = parseVector(qstr(selected->properties["size"]));
    if (size.size() < 3) size = {"4", "1", "2"};
    for (QString& component : size) component = QString::number(std::clamp(component.toFloat() * 1.1f, 0.1f, 1000.0f), 'f', 2);
    selected->properties["size"] = utf8(size[0] + "," + size[1] + "," + size[2]);
    selected->properties_json.clear(); dirty_ = true; refreshProperties(); refreshViewport(); updateWindowTitle();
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
    if (!find_instance(document_, selectedId_.toStdString())) selectedId_.clear();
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
    if (!find_instance(document_, selectedId_.toStdString())) selectedId_.clear();
    applyingHistory_ = false;
    dirty_ = true; refreshExplorer(); refreshProperties(); refreshViewport(); selectionChanged(); updateWindowTitle();
    appendOutput("Redo completed.");
}

void StudioWindow::createTerrain() {
    if (playing_) return;
    pushUndoState();
    Instance terrain;
    terrain.id = generate_instance_id();
    terrain.class_name = "Part";
    terrain.name = "BaseTerrain";
    if (auto* workspace = find_service(document_, "Workspace")) terrain.parent_id = workspace->id;
    terrain.transform[13] = -1.0f;
    terrain.properties["size"] = "128,2,128";
    terrain.properties["anchored"] = "true";
    terrain.properties["color"] = "#55784f";
    terrain.properties["material"] = "Grass";
    document_.instances.push_back(std::move(terrain));
    selectedId_ = qstr(document_.instances.back().id);
    dirty_ = true; refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
    appendOutput("Created a 128 × 2 × 128 anchored terrain baseplate.");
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

void StudioWindow::startPlay() {
    if (playing_) return;
    // Capture the edit-time document first. Script changes and physics results are
    // runtime-only and are rolled back when Stop is pressed.
    playSnapshot_ = document_;
    playWasDirty_ = dirty_;

    std::vector<std::pair<std::string, std::string>> startupScripts;
    for (const auto& instance : document_.instances) {
        if (instance.class_name != "Script" && instance.class_name != "LocalScript") continue;
        const auto source = instance.properties.find("source");
        if (source != instance.properties.end() && !source->second.empty())
            startupScripts.emplace_back(instance.name, source->second);
    }
    if (!startupScripts.empty()) {
        const LuauRuntime runtime;
        for (const auto& script : startupScripts) {
            const ScriptResult result = runtime.execute(script.second, document_, 2000);
            appendOutput(QString("--- Play: %1 ---\n%2").arg(qstr(script.first), qstr(result.output)));
            if (!result.ok && !LuauRuntime::available()) {
                appendOutput("Luau is not embedded in this build; startup scripts were skipped.");
                break;
            }
            if (!result.ok) appendOutput(QString("Startup script '%1' reported an error.").arg(qstr(script.first)));
        }
        refreshExplorer(); refreshProperties(); refreshViewport();
    }

    if (!physicsWorld_) physicsWorld_ = create_physics_world();
    if (!physicsWorld_ || !physicsWorld_->init(PhysicsConfig{})) {
        QMessageBox::critical(this, "Play", "Could not initialize the physics world.");
        physicsWorld_.reset(); document_ = std::move(playSnapshot_); dirty_ = playWasDirty_;
        refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
        return;
    }
    playBodies_.clear();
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
    pressedPlayKeys_.clear();
    playVerticalVelocity_.clear();
    playTimer_->start();
    if (viewport_) viewport_->setFocus();
    // Always give the playtest a controllable R15 character. If this Studio
    // session has an account token, replace its default colors with the
    // authenticated user's latest server-side avatar appearance.
    QJsonObject defaultAppearance;
    defaultAppearance.insert("user_id", 0);
    defaultAppearance.insert("body_colors", QJsonObject{
        {"head", "#F2C9A5"}, {"torso", "#F2C9A5"},
        {"left_arm", "#F2C9A5"}, {"right_arm", "#F2C9A5"},
        {"left_leg", "#334B78"}, {"right_leg", "#334B78"}
    });
    defaultAppearance.insert("items", QJsonArray{});
    insertAvatarFromAppearance(defaultAppearance, true);
    if (!qstr(altoria::load_studio_token()).isEmpty()) fetchMyAvatar(true);
    statusBar()->showMessage(QString("Playing — physics backend: %1 — WASD to move, Space to jump").arg(physicsWorld_->backend_name()));
    appendOutput(QString("Play started (%1 physics bodies). WASD moves the R15 test character; Space jumps. Changes are discarded when Stop is pressed.").arg(playBodies_.size()));
}

void StudioWindow::stepPlay() {
    if (!playing_ || !physicsWorld_) return;
    physicsWorld_->step(1.0f / 60.0f);
    for (const auto& entry : playBodies_) {
        Instance* instance = find_instance(document_, entry.first);
        if (!instance) continue;
        const Transform transform = physicsWorld_->get_transform(entry.second);
        instance->transform[12] = transform.position.x;
        instance->transform[13] = transform.position.y;
        instance->transform[14] = transform.position.z;
    }

    constexpr float dt = 1.0f / 60.0f;
    constexpr float groundRootY = 3.2f;
    constexpr float gravity = 28.0f;
    for (const auto& humanoid : document_.instances) {
        if (humanoid.class_name != "Humanoid" || humanoid.parent_id.empty()) continue;
        Instance* rootPart = nullptr;
        for (auto& candidate : document_.instances) {
            if (candidate.parent_id == humanoid.parent_id && candidate.name == "HumanoidRootPart") {
                rootPart = &candidate;
                break;
            }
        }
        if (!rootPart) continue;
        float dx = 0.0f, dz = 0.0f;
        if (pressedPlayKeys_.count(Qt::Key_A)) dx -= 1.0f;
        if (pressedPlayKeys_.count(Qt::Key_D)) dx += 1.0f;
        if (pressedPlayKeys_.count(Qt::Key_W)) dz -= 1.0f;
        if (pressedPlayKeys_.count(Qt::Key_S)) dz += 1.0f;
        const float length = std::sqrt(dx * dx + dz * dz);
        if (length > 0.0f) { dx /= length; dz /= length; }
        const auto speedIt = humanoid.properties.find("walk_speed");
        const float speed = speedIt == humanoid.properties.end() ? 16.0f :
            std::clamp(std::strtof(speedIt->second.c_str(), nullptr), 0.0f, 100.0f);
        float dy = 0.0f;
        float& verticalVelocity = playVerticalVelocity_[humanoid.parent_id];
        if (pressedPlayKeys_.count(Qt::Key_Space) && rootPart->transform[13] <= groundRootY + 0.001f)
            verticalVelocity = 11.5f;
        verticalVelocity -= gravity * dt;
        dy = verticalVelocity * dt;
        if (rootPart->transform[13] + dy < groundRootY) {
            dy = groundRootY - rootPart->transform[13];
            verticalVelocity = 0.0f;
        }
        const float moveX = dx * speed * dt;
        const float moveZ = dz * speed * dt;
        for (auto& bodyPart : document_.instances) {
            if (bodyPart.parent_id != humanoid.parent_id || bodyPart.class_name != "Part") continue;
            bodyPart.transform[12] += moveX;
            bodyPart.transform[13] += dy;
            bodyPart.transform[14] += moveZ;
        }
        if (viewport_) viewport_->setCameraTarget(QVector3D(
            rootPart->transform[12], rootPart->transform[13] + 1.0f, rootPart->transform[14]));
        break;
    }
    refreshViewport();
}

void StudioWindow::stopPlay() {
    if (!playing_) return;
    playTimer_->stop();
    if (physicsWorld_) physicsWorld_->shutdown();
    physicsWorld_.reset();
    playBodies_.clear();
    pressedPlayKeys_.clear();
    playVerticalVelocity_.clear();
    document_ = std::move(playSnapshot_);
    playing_ = false;
    dirty_ = playWasDirty_;
    refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
    statusBar()->showMessage("Simulation stopped — editor document restored.", 4000);
    appendOutput("Play stopped. Runtime transforms were discarded; the edit-time place was restored.");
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
    }
}

void StudioWindow::refreshProperties() {
    if (!properties_) return;
    const QSignalBlocker blocker(properties_);
    const auto* instance = selectedInstance();
    properties_->clearContents();
    const bool isHumanoid = instance && instance->class_name == "Humanoid";
    properties_->setRowCount(instance ? (isHumanoid ? 10 : 6) : 0);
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
    if (isHumanoid) {
        const auto propertyValue = [instance](const char* key, const char* fallback) {
            const auto it = instance->properties.find(key);
            return it == instance->properties.end() ? QString::fromLatin1(fallback) : qstr(it->second);
        };
        labels << "Health" << "MaxHealth" << "WalkSpeed" << "JumpPower";
        values << propertyValue("health", "100") << propertyValue("max_health", "100")
               << propertyValue("walk_speed", "16") << propertyValue("jump_power", "50");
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
    viewport_->setSelectedId(selectedId_);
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
    QString token = qstr(altoria::load_studio_token());
    if (token.isEmpty()) {
        loginToPlatform();
        token = qstr(altoria::load_studio_token());
    }
    if (token.isEmpty()) return false;
    if (!platform_) platform_ = std::make_unique<altoria::qt::PlatformClient>(apiBase_, token);
    return true;
}

QString StudioWindow::apiBaseUrl() const {
    const QByteArray executable = QCoreApplication::applicationFilePath().toLocal8Bit();
    return qstr(altoria::load_api_base_url(executable.constData()));
}

void StudioWindow::loginToPlatform() {
    const QString username = QInputDialog::getText(this, "AltoriaPlay Sign In", "Username or email:");
    if (username.isEmpty()) return;
    const QString password = QInputDialog::getText(this, "AltoriaPlay Sign In", "Password:", QLineEdit::Password);
    if (password.isEmpty()) return;
    apiBase_ = apiBaseUrl();
    std::string securityError;
    if (!altoria::secure_api_base(utf8(apiBase_), securityError)) {
        QMessageBox::critical(this, "Invalid API URL", qstr(securityError));
        return;
    }
    const auto result = altoria::studio_login(utf8(apiBase_), utf8(username), utf8(password));
    if (!result.ok || result.token.empty()) {
        QMessageBox::critical(this, "Sign in failed", QString("HTTP %1\n%2").arg(result.http_status).arg(qstr(result.body)));
        return;
    }
    std::string saveError;
    if (!altoria::save_studio_token(result.token, saveError)) {
        QMessageBox::critical(this, "Could not save session", qstr(saveError));
        return;
    }
    platform_ = std::make_unique<altoria::qt::PlatformClient>(apiBase_, qstr(result.token));
    appendOutput("Signed in to AltoriaPlay.");
    statusBar()->showMessage("Signed in to AltoriaPlay", 4000);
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
            if (type != "atml" && type != "atpm" && type != "atxm" && type != "model" && type != "mesh") continue;
            const qint64 id = object.value("id").toVariant().toLongLong();
            if (id <= 0) continue;
            entries.push_back({id, object.value("name").toString(), type});
            labels.push_back(QString("%1  —  %2  [ID %3]").arg(object.value("name").toString(), type.toUpper()).arg(id));
        }
        if (labels.isEmpty()) { QMessageBox::information(this, "Model Catalog", "No published ATML/ATPM models were found in the public catalog."); return; }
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
            if (type != "atml" && type != "atpm" && type != "atxm" && type != "model" && type != "mesh") continue;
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
                QFile file(path);
                if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()) {
                    QMessageBox::critical(this, "Asset download failed", "Could not write the asset to disk."); return;
                }
                appendOutput(QString("Downloaded development asset #%1 to %2.").arg(entry.id).arg(path));
            });
        }
    });
}

void StudioWindow::uploadSelectedModelAsset() {
    const Instance* selected = selectedInstance();
    if (!selected) { QMessageBox::information(this, "Upload Asset", "Select a model or part in Explorer first."); return; }
    if (!ensurePlatformClient()) return;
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
    if (!write_atml(nativePath(tempPath), model, formatError)) {
        QMessageBox::critical(this, "Upload Asset", qstr(formatError)); return;
    }
    QFile file(tempPath);
    if (!file.open(QIODevice::ReadOnly)) { QMessageBox::critical(this, "Upload Asset", "Could not read the generated ATML file."); return; }
    const QByteArray bytes = file.readAll(); file.close();
    bool ok = false;
    const QString name = QInputDialog::getText(this, "Upload Development Asset", "Asset name:", QLineEdit::Normal, qstr(selected->name), &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    const QString description = QInputDialog::getMultiLineText(this, "Upload Development Asset", "Description:", "Model uploaded from AltoriaPlay Studio", &ok);
    if (!ok) return;
    const QString visibility = QInputDialog::getItem(this, "Upload Development Asset", "Visibility:", {"private", "public"}, 0, false, &ok);
    if (!ok) return;
    QNetworkReply* upload = platform_->createDevelopmentAsset(name.trimmed(), description, "atml", "atml", visibility, bytes);
    connect(upload, &QNetworkReply::finished, this, [this, upload]() {
        const QByteArray body = upload->readAll();
        const QString uploadError = replyError(upload, body);
        upload->deleteLater();
        if (!uploadError.isEmpty()) { QMessageBox::critical(this, "Asset upload failed", uploadError); return; }
        const qint64 id = apiResponseData(body).toObject().value("id").toVariant().toLongLong();
        appendOutput(QString("Uploaded development asset #%1.").arg(id));
        QMessageBox::information(this, "Asset Uploaded", QString("ATML model stored as a development asset. Asset ID: %1").arg(id));
    });
}

void StudioWindow::publishSelectedModel() {
    const Instance* selected = selectedInstance();
    if (!selected) { QMessageBox::information(this, "Publish Model", "Select a model or part in Explorer first."); return; }
    if (!ensurePlatformClient()) return;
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
    const QByteArray bytes = file.readAll(); file.close();

    const QString name = QInputDialog::getText(this, "Publish Model", "Catalog item name:", QLineEdit::Normal, qstr(selected->name));
    if (name.trimmed().isEmpty()) return;
    const QString description = QInputDialog::getText(this, "Publish Model", "Description:", QLineEdit::Normal, "Model created with AltoriaPlay Studio");
    bool priceOk = false;
    const int price = QInputDialog::getInt(this, "Publish Model", "Price in Bricks (0 = free):", 0, 0, 100000000, 1, &priceOk);
    if (!priceOk) return;
    QNetworkReply* reply = platform_->createCatalogItem(name.trimmed(), description, price, "atml", bytes);
    statusBar()->showMessage("Uploading ATML model to catalog...");
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        const QString error = replyError(reply, body);
        reply->deleteLater();
        if (!error.isEmpty()) { QMessageBox::critical(this, "Model upload failed", error); return; }
        const qint64 id = apiResponseData(body).toObject().value("id").toVariant().toLongLong();
        if (id <= 0) { QMessageBox::critical(this, "Model upload failed", "The API did not return a catalog item ID."); return; }
        QNetworkReply* publishReply = platform_->publishCatalogItem(id);
        connect(publishReply, &QNetworkReply::finished, this, [this, publishReply, id]() {
            const QByteArray publishBody = publishReply->readAll();
            const QString publishError = replyError(publishReply, publishBody);
            publishReply->deleteLater();
            if (!publishError.isEmpty()) { QMessageBox::critical(this, "Model upload completed, publication failed", QString("Catalog item #%1 was created but could not be published:\n%2").arg(id).arg(publishError)); return; }
            appendOutput(QString("ATML model #%1 uploaded and published.").arg(id));
            QMessageBox::information(this, "Model Published", QString("Model published to the AltoriaPlay catalog. Item ID: %1").arg(id));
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
    if (auto* workspace = find_service(document_, "Workspace")) selectedId_ = qstr(workspace->id);
    platform_.reset();
    dirty_ = false;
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
