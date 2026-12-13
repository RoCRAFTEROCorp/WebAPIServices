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
#include <QPolygonF>
#include <QSet>
#include <QDir>
#include <QNetworkReply>
#include <QNetworkAccessManager>
#include <QCoreApplication>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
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


QStringList parseVector(const QString& value) {
    return value.split(QRegularExpression("[,\\s]+"), Qt::SkipEmptyParts);
}

} // namespace

class SceneViewport final : public QWidget {
public:
    explicit SceneViewport(QWidget* parent = nullptr) : QWidget(parent) {
        setMinimumSize(420, 300);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setBackgroundRole(QPalette::Base);
    }

    void setDocument(ATDocument* document) { document_ = document; update(); }
    void setSelectedId(QString id) { selectedId_ = std::move(id); update(); }
    void setMoveMode(bool enabled) { moveMode_ = enabled; setCursor(enabled ? Qt::SizeAllCursor : Qt::ArrowCursor); }
    std::function<void(const std::string&)> onSelectionChanged;
    std::function<void()> onDocumentChanged;

protected:
    QPointF project(float x, float y, float z) const {
        const float scale = 28.0f * zoom_;
        return QPointF(width() * 0.5 + (x - z) * scale * 0.72 + pan_.x(),
                       height() * 0.52 + (-y + (x + z) * 0.34f) * scale + pan_.y());
    }

    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        QLinearGradient background(0, 0, 0, height());
        background.setColorAt(0, QColor("#202b3b"));
        background.setColorAt(1, QColor("#111923"));
        painter.fillRect(rect(), background);

        painter.setPen(QPen(QColor(102, 125, 151, 42), 1));
        for (int i = -18; i <= 18; ++i) {
            painter.drawLine(project(static_cast<float>(i), 0, -18), project(static_cast<float>(i), 0, 18));
            painter.drawLine(project(-18, 0, static_cast<float>(i)), project(18, 0, static_cast<float>(i)));
        }
        painter.setPen(QPen(QColor("#d46c63"), 2));
        painter.drawLine(project(0, 0, 0), project(8, 0, 0));
        painter.setPen(QPen(QColor("#70b78e"), 2));
        painter.drawLine(project(0, 0, 0), project(0, 0, 8));
        painter.setPen(QPen(QColor("#74a6e8"), 2));
        painter.drawLine(project(0, 0, 0), project(0, 4, 0));

        if (!document_) return;
        std::vector<const Instance*> visible;
        for (const auto& instance : document_->instances) {
            if (instance.class_name == "Part" || instance.class_name == "MeshPart" || instance.class_name == "SpawnLocation")
                visible.push_back(&instance);
        }
        std::stable_sort(visible.begin(), visible.end(), [](const Instance* a, const Instance* b) {
            return (a->transform[12] + a->transform[14]) < (b->transform[12] + b->transform[14]);
        });
        for (const Instance* instance : visible) drawPart(painter, *instance);

        painter.setPen(QColor("#aebed1"));
        painter.drawText(QRect(14, 12, width() - 28, 24), Qt::AlignLeft | Qt::AlignVCenter,
                         moveMode_ ? "SCENE VIEW  •  MOVE TOOL  •  Drag a part to move it" : "SCENE VIEW  •  SELECT TOOL  •  Click a part to select");
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::MiddleButton) {
            lastMouse_ = event->position();
            event->accept();
            return;
        }
        if (event->button() != Qt::LeftButton || !document_) { QWidget::mousePressEvent(event); return; }
        const QPointF point = event->position();
        const Instance* nearest = nullptr;
        qreal bestDistance = 36.0 * 36.0;
        for (const auto& instance : document_->instances) {
            if (instance.class_name != "Part" && instance.class_name != "MeshPart" && instance.class_name != "SpawnLocation") continue;
            const QPointF center = project(instance.transform[12], instance.transform[13] + 0.5f, instance.transform[14]);
            const qreal distance = QLineF(center, point).length();
            if (distance * distance < bestDistance) { bestDistance = distance * distance; nearest = &instance; }
        }
        if (nearest) {
            selectedId_ = qstr(nearest->id);
            dragging_ = moveMode_;
            lastMouse_ = point;
            if (onSelectionChanged) onSelectionChanged(nearest->id);
            update();
        } else {
            dragging_ = false;
        }
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (dragging_ && moveMode_ && document_) {
            const QPointF now = event->position();
            const QPointF delta = now - lastMouse_;
            lastMouse_ = now;
            for (auto& instance : document_->instances) {
                if (qstr(instance.id) == selectedId_) {
                    const float scale = 28.0f * zoom_;
                    instance.transform[12] += static_cast<float>(delta.x() / (scale * 1.44));
                    instance.transform[14] -= static_cast<float>(delta.x() / (scale * 1.44));
                    instance.transform[13] -= static_cast<float>(delta.y() / scale);
                    instance.properties_json.clear();
                    if (onDocumentChanged) onDocumentChanged();
                    update();
                    break;
                }
            }
        } else if (event->buttons() & Qt::MiddleButton) {
            const QPointF delta = event->position() - lastMouse_;
            pan_ += delta;
            lastMouse_ = event->position();
            update();
        } else {
            QWidget::mouseMoveEvent(event);
        }
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) dragging_ = false;
        QWidget::mouseReleaseEvent(event);
    }

    void wheelEvent(QWheelEvent* event) override {
        zoom_ = std::clamp(zoom_ + (event->angleDelta().y() > 0 ? 0.08f : -0.08f), 0.35f, 2.5f);
        update();
    }

private:
    void drawPart(QPainter& painter, const Instance& instance) {
        float sx = 4, sy = 1, sz = 2;
        auto size = instance.properties.find("size");
        if (size != instance.properties.end()) {
            const QStringList values = parseVector(qstr(size->second));
            if (values.size() >= 3) {
                sx = values[0].toFloat(); sy = values[1].toFloat(); sz = values[2].toFloat();
            }
        }
        sx = std::clamp(std::abs(sx), 0.1f, 100.0f);
        sy = std::clamp(std::abs(sy), 0.1f, 100.0f);
        sz = std::clamp(std::abs(sz), 0.1f, 100.0f);
        const float x = instance.transform[12], y = instance.transform[13], z = instance.transform[14];
        const float hx = sx * 0.5f, hy = sy * 0.5f, hz = sz * 0.5f;
        const QPointF a = project(x - hx, y + hy, z - hz);
        const QPointF b = project(x + hx, y + hy, z - hz);
        const QPointF c = project(x + hx, y + hy, z + hz);
        const QPointF d = project(x - hx, y + hy, z + hz);
        const QPointF ab = project(x + hx, y - hy, z - hz);
        const QPointF bc = project(x + hx, y - hy, z + hz);
        const QPointF cd = project(x - hx, y - hy, z + hz);
        const QPointF da = project(x - hx, y - hy, z - hz);
        const bool selected = qstr(instance.id) == selectedId_;
        QColor top("#5b9bd5"), left("#3674a8"), right("#28577f");
        auto color = instance.properties.find("color");
        if (color != instance.properties.end()) {
            QColor custom(QString::fromStdString(color->second));
            if (custom.isValid()) { top = custom.lighter(125); left = custom; right = custom.darker(125); }
        }
        painter.setPen(QPen(selected ? QColor("#ffe08a") : QColor("#162536"), selected ? 2.5 : 1.2));
        QPolygonF leftFace; leftFace << a << d << cd << da;
        QPolygonF rightFace; rightFace << b << c << bc << ab;
        QPolygonF topFace; topFace << a << b << c << d;
        painter.setBrush(left); painter.drawPolygon(leftFace);
        painter.setBrush(right); painter.drawPolygon(rightFace);
        painter.setBrush(top); painter.drawPolygon(topFace);
        if (selected) {
            painter.setPen(QColor("#f5e1b5"));
            painter.drawText(project(x, y + hy + 0.4f, z) + QPointF(7, -8), qstr(instance.name));
        }
    }

    ATDocument* document_ = nullptr;
    QString selectedId_;
    bool moveMode_ = false;
    bool dragging_ = false;
    float zoom_ = 1.0f;
    QPointF pan_;
    QPointF lastMouse_;
};

StudioWindow::~StudioWindow() = default;

StudioWindow::StudioWindow(QWidget* parent) : QMainWindow(parent) {
    document_ = make_default_document();
    apiBase_ = apiBaseUrl();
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
    viewport_->onDocumentChanged = [this]() { dirty_ = true; refreshProperties(); updateWindowTitle(); };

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
    file->addSeparator();
    file->addAction("Exit", this, &QWidget::close);
    connect(newAction, &QAction::triggered, this, [this]() { createNewProject(); });
    connect(openAction, &QAction::triggered, this, [this]() { openProject(); });
    connect(saveAction, &QAction::triggered, this, [this]() { saveProject(); });
    connect(saveAsAction, &QAction::triggered, this, [this]() { saveProjectAs(); });

    auto* edit = menuBar()->addMenu("&Edit");
    edit->addAction("Add Part", this, [this]() { addPart(); });
    edit->addAction("Add Folder", this, [this]() { addFolder(); });
    edit->addAction("Add Script", this, [this]() { addScript(false); });
    edit->addAction("Add LocalScript", this, [this]() { addScript(true); });
    edit->addAction("Delete Selected", this, [this]() { deleteSelected(); }, QKeySequence::Delete);

    auto* model = menuBar()->addMenu("&Model");
    model->addAction("Rotate Selected 15°", this, [this]() { rotateSelected(); });
    model->addAction("Scale Selected 10%", this, [this]() { scaleSelected(); });

    auto* test = menuBar()->addMenu("&Test");
    test->addAction("Run Selected Luau Script", this, [this]() { runSelectedScript(); }, QKeySequence("F5"));

    auto* publish = menuBar()->addMenu("&Publish");
    publish->addAction("Sign in to AltoriaPlay...", this, [this]() { loginToPlatform(); });
    publish->addAction("Create Online Game...", this, [this]() { createOnlineGame(); });
    publish->addAction("Open Published Game...", this, [this]() { browseOnlineGames(); });
    publish->addAction("Manage My Games...", this, [this]() { manageOnlineGames(); });
    publish->addAction("Update Online Game Details...", this, [this]() { updateOnlineGameDetails(); });
    publish->addSeparator();
    publish->addAction("Save Draft to Platform", this, [this]() { saveGameDraft(); });
    publish->addAction("Publish Game", this, [this]() { publishCurrentGame(); });
    publish->addSeparator();
    publish->addAction("Browse Model Catalog...", this, [this]() { browseModels(); });
    publish->addAction("Manage My Models...", this, [this]() { manageMyModels(); });
    publish->addAction("Publish Selected Model...", this, [this]() { publishSelectedModel(); });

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
    auto* moveAction = toolbar->addAction("Move Tool");
    moveAction->setCheckable(true);
    connect(moveAction, &QAction::toggled, this, [this](bool enabled) {
        viewport_->setMoveMode(enabled);
        statusBar()->showMessage(enabled ? "Move tool enabled — drag parts in the viewport." : "Select tool enabled.");
    });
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
    editor_.add_part(document_, 0.0f, 0.5f, 0.0f);
    selectedId_ = qstr(document_.instances.back().id);
    dirty_ = true; refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
}

void StudioWindow::addFolder() {
    std::string parent = selectedInstanceId().toStdString();
    if (parent.empty()) { if (auto* workspace = find_service(document_, "Workspace")) parent = workspace->id; }
    editor_.add_folder(document_, parent);
    selectedId_ = qstr(document_.instances.back().id);
    dirty_ = true; refreshExplorer(); refreshProperties(); updateWindowTitle();
}

void StudioWindow::addScript(bool localScript) {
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

void StudioWindow::deleteSelected() {
    auto* selected = selectedInstance();
    if (!selected) return;
    if (selected->parent_id.empty() && isServiceClass(selected->class_name)) {
        QMessageBox::information(this, "Delete Instance", "Core DataModel services cannot be deleted.");
        return;
    }
    const QString name = qstr(selected->name);
    if (!remove_instance_tree(document_, selectedId_.toStdString())) return;
    selectedId_.clear(); dirty_ = true;
    refreshExplorer(); refreshProperties(); refreshViewport(); updateWindowTitle();
    appendOutput("Deleted " + name + " and its descendants.");
}

void StudioWindow::rotateSelected() {
    auto* selected = selectedInstance(); if (!selected) return;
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
    QStringList size = parseVector(qstr(selected->properties["size"]));
    if (size.size() < 3) size = {"4", "1", "2"};
    for (QString& component : size) component = QString::number(std::clamp(component.toFloat() * 1.1f, 0.1f, 1000.0f), 'f', 2);
    selected->properties["size"] = size[0] + "," + size[1] + "," + size[2];
    selected->properties_json.clear(); dirty_ = true; refreshProperties(); refreshViewport(); updateWindowTitle();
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
    properties_->setRowCount(instance ? 5 : 0);
    if (!instance) return;

    QStringList size = parseVector(qstr(instance->properties.count("size") ? instance->properties.at("size") : "4,1,2"));
    if (size.size() < 3) size = {"4", "1", "2"};
    const QString position = QString("%1, %2, %3").arg(instance->transform[12], 0, 'f', 2)
        .arg(instance->transform[13], 0, 'f', 2).arg(instance->transform[14], 0, 'f', 2);
    const QString sizeText = size[0] + ", " + size[1] + ", " + size[2];
    const QString anchored = qstr(instance->properties.count("anchored") ? instance->properties.at("anchored") : "false");
    const QString values[] = {qstr(instance->name), qstr(instance->class_name), position, sizeText, anchored};
    const QString labels[] = {"Name", "ClassName", "Position", "Size", "Anchored"};
    for (int row = 0; row < 5; ++row) {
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
    instance->properties["source"] = utf8(scriptEditor_->toPlainText());
    instance->properties_json.clear();
    dirty_ = true;
    const LuauRuntime runtime;
    const ScriptResult result = runtime.execute(scriptEditor_->toPlainText().toUtf8().toStdString(), document_);
    appendOutput(QString("--- %1 (%2) ---\n%3").arg(qstr(instance->name), qstr(instance->class_name), qstr(result.output)));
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
        const QJsonDocument json = QJsonDocument::fromJson(bytes);
        const qint64 id = json.object().value("id").toVariant().toLongLong();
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
        const QJsonDocument json = QJsonDocument::fromJson(bytes);
        if (!json.isArray()) { QMessageBox::warning(this, "Games", "The platform returned an unexpected games response."); return; }
        QList<QPair<QString, qint64>> choices;
        QStringList labels;
        for (const auto value : json.array()) {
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
        const QJsonDocument json = QJsonDocument::fromJson(bytes);
        if (!json.isArray()) { QMessageBox::warning(this, "My Games", "The platform returned an unexpected response."); return; }
        struct GameEntry { qint64 id; QString name; bool published; };
        QList<GameEntry> games;
        QStringList labels;
        for (const auto value : json.array()) {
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

void StudioWindow::browseModels() {
    if (!ensurePlatformClient()) return;
    QNetworkReply* reply = platform_->listCatalog();
    statusBar()->showMessage("Loading model catalog...");
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray bytes = reply->readAll();
        const QString error = replyError(reply, bytes);
        reply->deleteLater();
        if (!error.isEmpty()) { QMessageBox::critical(this, "Catalog error", error); return; }
        const QJsonDocument json = QJsonDocument::fromJson(bytes);
        if (!json.isArray()) { QMessageBox::warning(this, "Catalog", "The platform returned an unexpected catalog response."); return; }
        struct CatalogEntry { qint64 id; QString name; QString type; };
        QList<CatalogEntry> entries;
        QStringList labels;
        for (const auto value : json.array()) {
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
        const QJsonDocument json = QJsonDocument::fromJson(bytes);
        if (!json.isArray()) { QMessageBox::warning(this, "My Models", "The platform returned an unexpected response."); return; }
        struct ModelEntry { qint64 id; QString name; QString type; bool published; };
        QList<ModelEntry> models;
        QStringList labels;
        for (const auto value : json.array()) {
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
        QStringList actions{"Download to computer"};
        if (!entry.published) actions.push_back("Publish to catalog");
        const QString action = QInputDialog::getItem(this, "Manage Model", "Action:", actions, 0, false, &ok);
        if (!ok) return;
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
        const QJsonDocument json = QJsonDocument::fromJson(body);
        const qint64 id = json.object().value("id").toVariant().toLongLong();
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
