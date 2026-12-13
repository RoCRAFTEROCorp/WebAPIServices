#pragma once

#include "formats/atpf.hpp"
#include "tools/editor.hpp"

#include <QMainWindow>
#include <QString>
#include <memory>

class QDockWidget;
class QPlainTextEdit;
class QTableWidget;
class QTreeWidget;
class QWidget;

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
    void browseModels();
    void manageMyModels();
    void publishSelectedModel();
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
    QString apiBase_;
    std::unique_ptr<altoria::qt::PlatformClient> platform_;
    bool dirty_ = false;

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
