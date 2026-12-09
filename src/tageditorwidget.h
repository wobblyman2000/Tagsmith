#pragma once

#include <QWidget>
#include <QTreeWidget>
#include <QTableWidget>
#include <QTabWidget>
#include <QLineEdit>
#include <QCheckBox>
#include <QLabel>
#include <QPushButton>
#include <QList>
#include <QMap>
#include <QSet>
#include <QPlainTextEdit>
#include <QComboBox>
#include <QToolButton>
#include <QProgressBar>
#include <QThread>
#include <atomic>
#include "metadataextractor.h"

enum class AuditFilter {
    None = 0,
    AnyIssue,
    MissingArtwork,
    OversizedArtwork,
    MissingAlbumArtist,
    MissingYear,
    MissingAlbumType,
    InconsistentFolder,
    DuplicateTrackNum,
    ModifiedOnly
};

struct ActionChain {
    QString name;
    QStringList steps;
};

struct TrackEditInfo {
    QString originalPath;
    QString currentPath;
    FileMetadata metadata;
    bool isModified = false;
    QByteArray coverData;
    QString coverMimeType;
    bool coverChanged = false;
    QSet<QString> lockedFields;
};

class TagEditorWidget : public QWidget {
    Q_OBJECT
public:
    explicit TagEditorWidget(const QStringList& filePaths = {}, QWidget* parent = nullptr);
    ~TagEditorWidget() override;

    // Standalone app integration API
    void loadPaths(const QStringList& paths, bool append = false);
    void clearTracks();
    bool hasUnsavedChanges() const;
    bool isBusy() const { return m_isBusy; }
    void cancelCurrentOperation();
    int trackCount() const { return m_tracks.size(); }
    int modifiedCount() const;
    const QList<TrackEditInfo>& tracks() const { return m_tracks; }
    QString currentSelectedFilePath() const;
    int currentSelectedTrackIndex() const;
    void selectTrackIndex(int trackIdx);
    void selectAllTracks();
    void filterTracks(const QString& query);
    void setAuditFilter(AuditFilter filter);
    AuditFilter auditFilter() const { return m_auditFilter; }
    void setRecursiveScan(bool recursive) { m_recursiveScan = recursive; }
    bool recursiveScan() const { return m_recursiveScan; }
    void setGroupByFolder(bool grouped);
    bool groupByFolder() const { return m_groupByFolder; }
    void expandAllFolders();
    void collapseAllFolders();
    void setActiveTab(int index);

    // Used by inline edit delegate to check field locks
    bool isTrackColumnLocked(int trackIdx, int column) const;

signals:
    void trackDoubleClicked(const QString& filePath, const QString& displayLabel);
    void statusChanged(const QString& message);
    void modifiedCountChanged(int modified, int total);
    void aboutToSaveFiles();
    void busyStateChanged(bool busy);

public slots:
    void onAutoTagFromFilename();
    void onRenameFromTags();
    void onTrackNumberWizard();
    void onCaseConversion();
    void onBatchCasingDialog();
    void onOnlineScrape();
    void onQuickActionTriggered();
    void onFetchLyricsClicked();
    void onApplyClicked();
    void onSaveClicked();
    void onUndo();
    void onRedo();
    void onCopyTags();
    void onPasteTags();
    void onOptimizeArtwork();
    void onScanReplayGain();
    void onAcoustIdScan();
    void onAutoSetDiscFromFolder();
    void onAutoNumberPerFolder();
    void onEmbedFolderArtwork();
    void onExportFolderArtwork();
    void onImportTracklist();
    void onShowAuditSummary();

private slots:
    void onTableSelectionChanged();
    void onTreeItemClicked(QTreeWidgetItem* item, int column);
    void onTreeItemDoubleClicked(QTreeWidgetItem* item, int column);
    void onTreeItemChanged(QTreeWidgetItem* item, int column);
    void onFieldEdited();
    void onBrowseArtwork();
    void onPasteArtwork();
    void onDeleteArtwork();
    void onExtractArtwork();
    void onAddCustomTag();
    void onRemoveCustomTag();
    void onCustomTagCellChanged();
    void onTableContextMenuRequested(const QPoint& pos);
    void updateRenamePreview();
    void onApplyLiveRename();
    void updateGeneratePreview();
    void onApplyLiveGenerate();
    void onApplyFindReplace();
    void onSaveRenamePreset();
    void onDeleteRenamePreset();
    void onSaveGeneratePreset();
    void onDeleteGeneratePreset();
    void onRunActionChain();
    void onEditActionChain();
    void onDeleteActionChain();

private:
    void setupUI();
    void setupRenameTab(QWidget* parent);
    void setupGenerateTab(QWidget* parent);
    void setupTransformTab(QWidget* parent);
    void loadFiles();
    void appendPathsInternal(const QStringList& paths);
    void startAsyncLoad(const QStringList& paths, bool append);
    void startAsyncSave();
    void setBusyUi(bool busy, const QString& label = QString(), int maxVal = 0);
    void populateTable();
    void applyFiltersToTree();
    void updateFormFromSelection();
    void applyFieldsToSelection();
    void saveTagsToDisk();
    void updateStatusLabel();
    QSet<int> selectedTrackIndices() const;
    QList<int> selectedTrackIndicesSorted() const;
    QString computeCommonBaseDir() const;
    QString formatPatternForTrack(const TrackEditInfo& track, const QString& pattern, bool padTrack) const;
    void applyBatchTransform(const QString& actionId, bool pushUndo = true);
    void applyAlbumTypeToSelection(const QString& albumType);
    int runEmbedFolderArtworkInternal(const QSet<int>& target, bool overwriteExisting);
    void loadActionChains();
    void saveActionChains();
    void refreshActionChainCombo();

    // Helpers
    QPixmap loadArtworkPixmap(const QByteArray& data, const QString& mimeType);
    void populateCustomTagsTable(const QSet<int>& selectedRows);

    QStringList m_initialPaths;
    QList<TrackEditInfo> m_tracks;
    bool m_blockFormUpdates = false;
    bool m_blockTreeUpdates = false;
    bool m_recursiveScan = true;
    bool m_groupByFolder = true;
    QString m_currentFilter;
    AuditFilter m_auditFilter = AuditFilter::None;
    QSet<QString> m_collapsedFolders;

    // Async I/O worker state
    bool m_isBusy = false;
    std::atomic<bool> m_cancelRequested{false};
    QThread* m_workerThread = nullptr;
    QWidget* m_progressWidget = nullptr;
    QLabel* m_lblProgress = nullptr;
    QProgressBar* m_progressBar = nullptr;
    QPushButton* m_btnCancelTask = nullptr;
    QPushButton* m_btnApply = nullptr;
    QPushButton* m_btnSave = nullptr;

    // UI elements - Left Panel (TagScanner-style Grouped Tree)
    QTreeWidget* m_treeFiles = nullptr;
    QLabel* m_lblStatus = nullptr;

    // UI elements - Right Panel Tabs
    QTabWidget* m_rightTabs = nullptr;

    // Tab 1: Tag Editor Fields
    QLineEdit* m_editTitle = nullptr;
    QLineEdit* m_editArtist = nullptr;
    QLineEdit* m_editAlbum = nullptr;
    QComboBox* m_editAlbumType = nullptr;
    QToolButton* m_btnMultiAlbumType = nullptr;
    QComboBox* m_editGenre = nullptr;
    QLineEdit* m_editYear = nullptr;
    QLineEdit* m_editTrack = nullptr;
    QLineEdit* m_editTrackTotal = nullptr;
    QLineEdit* m_editAlbumArtist = nullptr;
    QLineEdit* m_editDisc = nullptr;
    QLineEdit* m_editDiscTotal = nullptr;
    QLineEdit* m_editComposer = nullptr;
    QLineEdit* m_editBpm = nullptr;
    QLineEdit* m_editComment = nullptr;
    QTableWidget* m_tableCustomTags = nullptr;
    QPushButton* m_btnAddCustomTag = nullptr;
    QPushButton* m_btnRemoveCustomTag = nullptr;
    QPlainTextEdit* m_editLyrics = nullptr;
    QCheckBox* m_chkCompilation = nullptr;

    // Lock buttons
    QToolButton* m_lockTitle = nullptr;
    QToolButton* m_lockArtist = nullptr;
    QToolButton* m_lockAlbum = nullptr;
    QToolButton* m_lockAlbumType = nullptr;
    QToolButton* m_lockGenre = nullptr;
    QToolButton* m_lockYear = nullptr;
    QToolButton* m_lockTrack = nullptr;
    QToolButton* m_lockTrackTotal = nullptr;
    QToolButton* m_lockAlbumArtist = nullptr;
    QToolButton* m_lockDisc = nullptr;
    QToolButton* m_lockDiscTotal = nullptr;
    QToolButton* m_lockComposer = nullptr;
    QToolButton* m_lockBpm = nullptr;
    QToolButton* m_lockComment = nullptr;
    QToolButton* m_lockLyrics = nullptr;
    QToolButton* m_lockCompilation = nullptr;
    QToolButton* m_lockArtwork = nullptr;

    // Checkboxes for bulk edits
    QCheckBox* m_chkWTitle = nullptr;
    QCheckBox* m_chkWArtist = nullptr;
    QCheckBox* m_chkWAlbum = nullptr;
    QCheckBox* m_chkWAlbumType = nullptr;
    QCheckBox* m_chkWGenre = nullptr;
    QCheckBox* m_chkWYear = nullptr;
    QCheckBox* m_chkWTrack = nullptr;
    QCheckBox* m_chkWTrackTotal = nullptr;
    QCheckBox* m_chkWAlbumArtist = nullptr;
    QCheckBox* m_chkWDisc = nullptr;
    QCheckBox* m_chkWDiscTotal = nullptr;
    QCheckBox* m_chkWComposer = nullptr;
    QCheckBox* m_chkBpm = nullptr;
    QCheckBox* m_chkWComment = nullptr;
    QCheckBox* m_chkWLyrics = nullptr;
    QCheckBox* m_chkWCompilation = nullptr;
    QCheckBox* m_chkWArtwork = nullptr;

    // Artwork
    QLabel* m_lblArtworkPreview = nullptr;
    QPushButton* m_btnBrowseArtwork = nullptr;
    QPushButton* m_btnPasteArtwork = nullptr;
    QPushButton* m_btnDeleteArtwork = nullptr;
    QPushButton* m_btnOptimizeArtwork = nullptr;

    QByteArray m_currentArtworkData;
    QString m_currentArtworkMimeType;
    bool m_currentArtworkChanged = false;

    // Tab 2: Live Rename & Organize
    QComboBox* m_comboRenamePattern = nullptr;
    QLineEdit* m_editOrganizeBaseDir = nullptr;
    QCheckBox* m_chkPadTrackNum = nullptr;
    QCheckBox* m_chkCleanEmptyDirs = nullptr;
    QTableWidget* m_tableRenamePreview = nullptr;

    // Tab 3: Live Generate (Filename -> Tag)
    QComboBox* m_comboGenPattern = nullptr;
    QTableWidget* m_tableGenPreview = nullptr;

    // Tab 4: Transform, Find/Replace & Action Chains
    QComboBox* m_comboActionChain = nullptr;
    QList<ActionChain> m_actionChains;
    QComboBox* m_comboFindField = nullptr;
    QLineEdit* m_editFindText = nullptr;
    QLineEdit* m_editReplaceText = nullptr;
    QCheckBox* m_chkFindRegex = nullptr;
    QCheckBox* m_chkFindCase = nullptr;

    // Network manager and online lyrics helpers
    class QNetworkAccessManager* m_networkManager = nullptr;
    int m_activeLyricsQueries = 0;
    void fetchLyricsForTrack(int idx);
    void fetchLyricsOvh(int idx);
    void updateUIIfSelected(int idx);

    // Undo/Redo System
    struct UndoState {
        QList<TrackEditInfo> tracks;
    };
    QList<UndoState> m_undoStack;
    QList<UndoState> m_redoStack;
    void pushUndoState();

    // Copied Tags Clipboard
    FileMetadata m_copiedMetadata;
    QByteArray m_copiedCoverData;
    QString m_copiedCoverMime;
    QMap<QString, QString> m_copiedCustomTags;
    bool m_hasCopiedTags = false;
};
