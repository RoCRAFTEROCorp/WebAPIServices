#pragma once

#include "formats/atpf.hpp"
#include "tools/editor.hpp"
#include "physics/physics.hpp"
#include "engine/character.hpp"
#include "engine/mesh.hpp"
#include "engine/editor_features.hpp"
#include "platform/project_branches.hpp"
#include "platform/project_recovery.hpp"

#include <QMainWindow>
#include <QByteArray>
#include <QString>
#include <memory>
#include <array>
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
class QNetworkReply;
class QProcess;
class QSoundEffect;
class QProgressBar;
class QListWidget;
class QDialog;
class QLabel;

namespace altoria::qt { class PlatformClient; }
namespace altoria { class LuauPlaySession; }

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
    void importMesh();
    void exportSelectedModel();
    void exportSelectedGlb();
    bool buildSelectedGlbMesh(engine::MeshData& mesh, QString& error) const;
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
    void restoreSavedPlatformSession();
    void startStudioPresenceTracking();
    void heartbeatStudioPresence();
    void stopStudioPresenceTracking(bool waitForServer = false);
    void loginToPlatform();
    void logoutFromPlatform();
    void createOnlineGame();
    void publishCurrentGame();
    void saveGameDraft();
    void browseOnlineGames();
    void manageOnlineGames();
    void manageGameAssets();
    void browseModels();
    void manageMyModels();
    void manageDevelopmentAssets();
    void manageLocalAssetVersions(qint64 assetId);
    void uploadDevelopmentAssetBytes(const QString& name, const QString& description,
                                     const QString& assetType, const QString& format,
                                     const QString& visibility, const QByteArray& bytes,
                                     qint64 targetAssetId = 0);
    void uploadSelectedModelAsset();
    void publishSelectedModel();
    void createTerrain();
    void sculptTerrain(const QString& mode);
    void paintTerrain();
    void startTerrainBrush(const QString& mode);
    void applyTerrainBrushPoint(float localX, float localZ);
    void manageProjectBranches();
    void captureProjectThumbnail();
    void runLocalDedicatedServer();
    void importSound();
    void previewSelectedSound();
    void chooseMaterial();
    void pushUndoState();
    void undo();
    void redo();
    void startPlay();
    void stopPlay();
    void stepPlay();
    void toggleCorePlayerList();
    void toggleCoreEscapeMenu();
    void resetCoreCharacter();
    void refreshCoreHealth();
    void saveLocalVersion();
    void autoSaveNow();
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
    QString presenceSessionId_;
    QNetworkReply* presenceStartReply_ = nullptr;
    bool platformSessionReady_ = false;
    bool platformSessionValidationPending_ = false;
    bool presenceTrackingEnabled_ = false;
    bool presenceStartPending_ = false;
    bool presenceHeartbeatPending_ = false;
    std::unique_ptr<platform::ProjectRecoveryStore> recoveryStore_;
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
    std::set<std::string> selectedIds_;
    std::map<std::string, engine::CharacterController> playCharacters_;
    std::unique_ptr<altoria::LuauPlaySession> serverLuauSession_;
    std::unique_ptr<altoria::LuauPlaySession> clientLuauSession_;
    std::map<std::string, float> playAnimationClock_;
    std::map<std::string, float> playGroundHeights_;
    std::map<std::string, std::map<std::string, std::array<float, 3>>> playCharacterRestPose_;
    std::map<std::string, float> playVerticalVelocity_;
    QTimer* playTimer_ = nullptr;
    QTimer* autoSaveTimer_ = nullptr;
    QTimer* presenceHeartbeatTimer_ = nullptr;
    QProcess* localServerProcess_ = nullptr;
    QSoundEffect* previewSound_ = nullptr;
    engine::SnapSettings snapSettings_{};
    QString terrainBrushMode_;
    QString terrainBrushMaterial_ = "Grass";
    float terrainBrushRadius_ = 20.0f;
    float terrainBrushStrength_ = 1.5f;
    bool terrainStrokeChanged_ = false;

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
    QDockWidget* coreGuiDock_ = nullptr;
    QDockWidget* corePlayersDock_ = nullptr;
    QListWidget* corePlayersList_ = nullptr;
    QProgressBar* coreHealthBar_ = nullptr;
    QLabel* coreUserLabel_ = nullptr;
    QDialog* coreEscapeDialog_ = nullptr;
};

} // namespace altoria::gui
