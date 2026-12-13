#pragma once

#include "formats/atpf.hpp"
#include "tools/editor.hpp"
#include "physics/physics.hpp"

#include <QMainWindow>
#include <QString>
#include <memory>
#include <vector>
#include <utility>
#include <set>
#include <map>

class QJsonObject;
class QDockWidget;
class QPlainTextEdit;
class QTableWidget;
class QTreeWidget;
class QWidget;
class QTimer;

namespace altoria::qt { class PlatformClient; }

namespace altoria::gui {

class SceneViewport;

class StudioWindow final : public QMainWindow {
public:
    explicit StudioWindow(QWidget* parent = nullptr);
    ~StudioWindow() override;

private:
    void buildUi();
    void buildActions();
    void createNewProject();
    void openProject();
    bool openProjectFile(const QString& path);
    bool saveProject();
    bool saveProjectAs();
    bool writeDocumentFile(const QString& path, const ATDocument& document, QString& error);
    bool readDocumentFile(const QString& path, ATDocument& document, QString& error);
    void importModel();
    void exportSelectedModel();
    void addPart();
    void addFolder();
    void addScript(bool localScript = false);
    void insertBasicAvatar();
    void fetchMyAvatar(bool runtimeSpawn = false);
    void insertAvatarFromAppearance(const QJsonObject& appearance, bool runtimeSpawn);
    void deleteSelected();
    void rotateSelected();
    void scaleSelected();
    void refreshExplorer();
    void refreshProperties();
    void refreshViewport();
    void selectionChanged();
    void propertyChanged(int row, int column);
    void runSelectedScript();
    void appendOutput(const QString& text);
    bool ensurePlatformClient();
    void loginToPlatform();
    void createOnlineGame();
    void publishCurrentGame();
    void saveGameDraft();
    void browseOnlineGames();
    void manageOnlineGames();
    void manageGameAssets();
    void browseModels();
    void manageMyModels();
    void manageDevelopmentAssets();
    void uploadSelectedModelAsset();
    void publishSelectedModel();
    void createTerrain();
    void chooseMaterial();
    void pushUndoState();
    void undo();
    void redo();
    void startPlay();
    void stopPlay();
    void stepPlay();
    void saveLocalVersion();
    void updateOnlineGameDetails();
    void setDocument(ATDocument document, const QString& path = {});
    void updateWindowTitle();
    const Instance* selectedInstance() const;
    Instance* selectedInstance();
    QString selectedInstanceId() const;
    QString apiBaseUrl() const;

    ATDocument document_;
    Editor editor_;
    QString filePath_;
    QString selectedId_;
    QString scriptEditUndoId_;
    QString apiBase_;
    std::unique_ptr<altoria::qt::PlatformClient> platform_;
    bool dirty_ = false;
    std::vector<ATDocument> undoStack_;
    std::vector<ATDocument> redoStack_;
    bool applyingHistory_ = false;
    bool playing_ = false;
    bool playWasDirty_ = false;
    ATDocument playSnapshot_;
    std::unique_ptr<PhysicsWorld> physicsWorld_;
    std::vector<std::pair<std::string, BodyID>> playBodies_;
    std::set<int> pressedPlayKeys_;
    std::map<std::string, float> playVerticalVelocity_;
    QTimer* playTimer_ = nullptr;

    SceneViewport* viewport_ = nullptr;
    QTreeWidget* explorer_ = nullptr;
    QTableWidget* properties_ = nullptr;
    QPlainTextEdit* scriptEditor_ = nullptr;
    QPlainTextEdit* output_ = nullptr;
    QWidget* scriptDockContent_ = nullptr;
    QDockWidget* explorerDock_ = nullptr;
    QDockWidget* propertiesDock_ = nullptr;
    QDockWidget* scriptDock_ = nullptr;
    QDockWidget* outputDock_ = nullptr;
};

} // namespace altoria::gui
