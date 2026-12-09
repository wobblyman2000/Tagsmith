#pragma once

#include <QMainWindow>
#include <QSplitter>
#include <QTreeView>
#include <QFileSystemModel>
#include <QLineEdit>
#include <QComboBox>
#include <QCheckBox>
#include <QLabel>
#include <QStringList>

class TagEditorWidget;
class AudioPlayerBar;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const QStringList& initialPaths = {}, QWidget* parent = nullptr);
    ~MainWindow() override = default;

protected:
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private slots:
    void onOpenFolder();
    void onAddFolder();
    void onAddFiles();
    void onClearList();
    void onExportM3u();
    void onExportCsv();
    void onFolderTreeClicked(const QModelIndex& index);
    void onRecursiveToggled(bool checked);
    void onToggleSidebar(bool visible);
    void onTogglePlayer(bool visible);
    void onPlayPreviousTrack();
    void onPlayNextTrack();
    void onAbout();

private:
    void setupMenus();
    void setupUI();
    void applyDarkTheme();
    void restoreWindowState();
    void saveWindowState();
    bool confirmDiscardUnsaved();
    void openFolderPath(const QString& dirPath, bool append = false);

    QSplitter* m_mainSplitter = nullptr;
    QWidget* m_sidebarContainer = nullptr;
    QTreeView* m_folderTree = nullptr;
    QFileSystemModel* m_dirModel = nullptr;
    QLineEdit* m_pathEdit = nullptr;

    QLineEdit* m_filterEdit = nullptr;
    QComboBox* m_comboAuditFilter = nullptr;
    QCheckBox* m_chkRecursive = nullptr;

    TagEditorWidget* m_editor = nullptr;
    AudioPlayerBar* m_playerBar = nullptr;

    QAction* m_actToggleSidebar = nullptr;
    QAction* m_actTogglePlayer = nullptr;
    QAction* m_actRecursive = nullptr;
    QLabel* m_lblStatusCount = nullptr;

    QString m_lastDir;
};
