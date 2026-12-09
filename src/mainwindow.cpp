#include "mainwindow.h"
#include "tageditorwidget.h"
#include "audioplayerbar.h"
#include "taglibbackend.h"
#include "version.h"

#include <QMenuBar>
#include <QMenu>
#include <QAction>
#include <QStatusBar>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QFileDialog>
#include <QMessageBox>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QSettings>
#include <QTextStream>
#include <QHeaderView>
#include <QApplication>

MainWindow::MainWindow(const QStringList& initialPaths, QWidget* parent)
    : QMainWindow(parent)
{
    setWindowTitle(QString("Tagsmith v%1 — Music Tag Editor").arg(TAGSMITH_VERSION_STRING));
    resize(1380, 820);
    setAcceptDrops(true);

    QSettings settings("Tagsmith", "Tagsmith");
    QString defaultMusic = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    if (defaultMusic.isEmpty()) defaultMusic = QDir::homePath();
    m_lastDir = settings.value("ui/lastDir", defaultMusic).toString();

    applyDarkTheme();
    setupUI();
    setupMenus();
    restoreWindowState();

    if (!initialPaths.isEmpty()) {
        m_editor->loadPaths(initialPaths, false);
        QFileInfo fi(initialPaths.first());
        QString dirToFocus = fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath();
        if (QDir(dirToFocus).exists()) {
            m_lastDir = dirToFocus;
            QModelIndex idx = m_dirModel->index(dirToFocus);
            if (idx.isValid()) {
                m_folderTree->setCurrentIndex(idx);
                m_folderTree->scrollTo(idx);
                m_folderTree->expand(idx);
            }
            m_pathEdit->setText(dirToFocus);
        }
    } else if (QDir(m_lastDir).exists()) {
        QModelIndex idx = m_dirModel->index(m_lastDir);
        if (idx.isValid()) {
            m_folderTree->setCurrentIndex(idx);
            m_folderTree->scrollTo(idx);
            m_folderTree->expand(idx);
        }
        m_pathEdit->setText(m_lastDir);
    }
}

void MainWindow::applyDarkTheme() {
    setStyleSheet(
        "QMainWindow { background-color: #1e1e2e; color: #cdd6f4; }"
        "QMenuBar { background-color: #181825; color: #cdd6f4; border-bottom: 1px solid #313244; padding: 2px; }"
        "QMenuBar::item { padding: 4px 10px; border-radius: 4px; }"
        "QMenuBar::item:selected { background-color: #313244; color: #89b4fa; }"
        "QMenu { background-color: #181825; color: #cdd6f4; border: 1px solid #313244; }"
        "QMenu::item { padding: 6px 24px 6px 12px; }"
        "QMenu::item:selected { background-color: #313244; color: #89b4fa; }"
        "QMenu::separator { height: 1px; background: #313244; margin: 4px 8px; }"
        "QStatusBar { background-color: #181825; color: #a6adc8; border-top: 1px solid #313244; }"
        "QTreeView { background-color: #11111b; color: #cdd6f4; border: 1px solid #313244; border-radius: 4px; outline: none; }"
        "QTreeView::item { padding: 3px; }"
        "QTreeView::item:selected { background-color: #313244; color: #89b4fa; }"
        "QTreeView::item:hover { background-color: #1e1e2e; }"
        "QLineEdit, QComboBox { background-color: #313244; color: #cdd6f4; border: 1px solid #45475a; border-radius: 4px; padding: 4px 8px; }"
        "QLineEdit:focus, QComboBox:focus { border: 1px solid #89b4fa; }"
        "QPushButton { background-color: #313244; color: #cdd6f4; border: 1px solid #45475a; border-radius: 4px; padding: 5px 10px; font-weight: bold; }"
        "QPushButton:hover { background-color: #45475a; }"
        "QCheckBox { color: #cdd6f4; }"
        "QSplitter::handle { background-color: #313244; }"
    );
}

void MainWindow::setupUI() {
    QWidget* central = new QWidget(this);
    QVBoxLayout* rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // Top quick-access bar
    QWidget* topBar = new QWidget(central);
    topBar->setStyleSheet("background-color: #181825; border-bottom: 1px solid #313244;");
    QHBoxLayout* topLay = new QHBoxLayout(topBar);
    topLay->setContentsMargins(10, 6, 10, 6);
    topLay->setSpacing(8);

    QPushButton* btnOpenFolder = new QPushButton("📂 Open Folder", topBar);
    btnOpenFolder->setStyleSheet("QPushButton { background-color: #89b4fa; color: #11111b; font-weight: bold; border: none; border-radius: 4px; padding: 5px 12px; }"
                                 "QPushButton:hover { background-color: #b4befe; }");
    QPushButton* btnAddFiles = new QPushButton("➕ Add Files", topBar);
    QPushButton* btnClear = new QPushButton("🗑 Clear", topBar);

    m_chkRecursive = new QCheckBox("Include Subfolders", topBar);
    m_chkRecursive->setChecked(true);

    m_comboAuditFilter = new QComboBox(topBar);
    m_comboAuditFilter->setToolTip("Library Audit Filter — isolate tracks with missing or inconsistent metadata");
    m_comboAuditFilter->addItem("Audit: All Tracks", static_cast<int>(AuditFilter::None));
    m_comboAuditFilter->addItem("⚠ Any Issue", static_cast<int>(AuditFilter::AnyIssue));
    m_comboAuditFilter->addItem("Missing Cover Art", static_cast<int>(AuditFilter::MissingArtwork));
    m_comboAuditFilter->addItem("Oversized Art (>1 MB)", static_cast<int>(AuditFilter::OversizedArtwork));
    m_comboAuditFilter->addItem("Missing Album Artist", static_cast<int>(AuditFilter::MissingAlbumArtist));
    m_comboAuditFilter->addItem("Missing Year", static_cast<int>(AuditFilter::MissingYear));
    m_comboAuditFilter->addItem("Missing Album Type", static_cast<int>(AuditFilter::MissingAlbumType));
    m_comboAuditFilter->addItem("Inconsistent Folder Tags", static_cast<int>(AuditFilter::InconsistentFolder));
    m_comboAuditFilter->addItem("Duplicate Track #", static_cast<int>(AuditFilter::DuplicateTrackNum));
    m_comboAuditFilter->addItem("Modified (Unsaved)", static_cast<int>(AuditFilter::ModifiedOnly));
    m_comboAuditFilter->setMinimumWidth(175);

    m_filterEdit = new QLineEdit(topBar);
    m_filterEdit->setPlaceholderText("🔍 Filter tracks (filename, title, artist, album, genre, format)...");
    m_filterEdit->setClearButtonEnabled(true);
    m_filterEdit->setMinimumWidth(240);

    topLay->addWidget(btnOpenFolder);
    topLay->addWidget(btnAddFiles);
    topLay->addWidget(btnClear);
    topLay->addWidget(m_chkRecursive);
    topLay->addStretch();
    topLay->addWidget(m_comboAuditFilter);
    topLay->addWidget(m_filterEdit, 1);

    rootLayout->addWidget(topBar);

    // Main horizontal splitter: Folder Sidebar | TagEditorWidget
    m_mainSplitter = new QSplitter(Qt::Horizontal, central);
    m_mainSplitter->setHandleWidth(5);

    // Left Sidebar: Folder Browser
    m_sidebarContainer = new QWidget(m_mainSplitter);
    m_sidebarContainer->setStyleSheet("background-color: #181825;");
    QVBoxLayout* sideLay = new QVBoxLayout(m_sidebarContainer);
    sideLay->setContentsMargins(8, 8, 4, 8);
    sideLay->setSpacing(6);

    QLabel* lblFolders = new QLabel("Music Folders", m_sidebarContainer);
    lblFolders->setStyleSheet("color: #89b4fa; font-weight: bold; font-size: 13px;");
    sideLay->addWidget(lblFolders);

    m_pathEdit = new QLineEdit(m_sidebarContainer);
    m_pathEdit->setPlaceholderText("Enter folder path & press Enter...");
    sideLay->addWidget(m_pathEdit);

    m_dirModel = new QFileSystemModel(this);
    m_dirModel->setFilter(QDir::AllDirs | QDir::NoDotAndDotDot);
    m_dirModel->setRootPath(QDir::rootPath());

    m_folderTree = new QTreeView(m_sidebarContainer);
    m_folderTree->setModel(m_dirModel);
    m_folderTree->setRootIndex(m_dirModel->index(QDir::homePath()));
    m_folderTree->setHeaderHidden(true);
    for (int col = 1; col < m_dirModel->columnCount(); ++col) {
        m_folderTree->hideColumn(col);
    }
    m_folderTree->setAnimated(true);
    m_folderTree->setIndentation(16);
    sideLay->addWidget(m_folderTree, 1);

    // Quick-jump buttons at bottom of sidebar
    QHBoxLayout* jumpLay = new QHBoxLayout();
    QPushButton* btnHome = new QPushButton("Home", m_sidebarContainer);
    QPushButton* btnMusic = new QPushButton("Music", m_sidebarContainer);
    QPushButton* btnRoot = new QPushButton("/", m_sidebarContainer);
    btnRoot->setFixedWidth(32);
    jumpLay->addWidget(btnHome);
    jumpLay->addWidget(btnMusic);
    jumpLay->addWidget(btnRoot);
    sideLay->addLayout(jumpLay);

    m_mainSplitter->addWidget(m_sidebarContainer);

    // Right: Core TagEditorWidget
    m_editor = new TagEditorWidget({}, m_mainSplitter);
    m_mainSplitter->addWidget(m_editor);

    m_mainSplitter->setStretchFactor(0, 2);
    m_mainSplitter->setStretchFactor(1, 8);
    m_mainSplitter->setSizes({240, 1140});

    rootLayout->addWidget(m_mainSplitter, 1);

    // Bottom: Built-in Audio Preview Player
    m_playerBar = new AudioPlayerBar(central);
    rootLayout->addWidget(m_playerBar);

    setCentralWidget(central);

    // Status bar
    m_lblStatusCount = new QLabel("Ready", this);
    statusBar()->addPermanentWidget(m_lblStatusCount);
    statusBar()->showMessage("Tip: Double-click any track to preview audio, or drag-and-drop folders/files anywhere.");

    // Connections
    connect(btnOpenFolder, &QPushButton::clicked, this, &MainWindow::onOpenFolder);
    connect(btnAddFiles, &QPushButton::clicked, this, &MainWindow::onAddFiles);
    connect(btnClear, &QPushButton::clicked, this, &MainWindow::onClearList);
    connect(m_chkRecursive, &QCheckBox::toggled, this, &MainWindow::onRecursiveToggled);
    connect(m_filterEdit, &QLineEdit::textChanged, m_editor, &TagEditorWidget::filterTracks);
    connect(m_comboAuditFilter, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        auto filter = static_cast<AuditFilter>(m_comboAuditFilter->itemData(index).toInt());
        m_editor->setAuditFilter(filter);
    });

    connect(m_folderTree, &QTreeView::clicked, this, &MainWindow::onFolderTreeClicked);
    connect(m_pathEdit, &QLineEdit::returnPressed, this, [this]() {
        QString p = m_pathEdit->text().trimmed();
        if (QDir(p).exists()) {
            openFolderPath(p, false);
        } else {
            statusBar()->showMessage("Folder not found: " + p, 3000);
        }
    });

    connect(btnHome, &QPushButton::clicked, this, [this]() {
        m_folderTree->setRootIndex(m_dirModel->index(QDir::homePath()));
    });
    connect(btnMusic, &QPushButton::clicked, this, [this]() {
        QString musicDir = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
        if (musicDir.isEmpty() || !QDir(musicDir).exists()) musicDir = QDir::homePath();
        m_folderTree->setRootIndex(m_dirModel->index(musicDir));
        openFolderPath(musicDir, false);
    });
    connect(btnRoot, &QPushButton::clicked, this, [this]() {
        m_folderTree->setRootIndex(m_dirModel->index(QDir::rootPath()));
    });

    connect(m_editor, &TagEditorWidget::trackDoubleClicked, m_playerBar, &AudioPlayerBar::playFile);
    connect(m_editor, &TagEditorWidget::aboutToSaveFiles, m_playerBar, &AudioPlayerBar::stop);
    connect(m_editor, &TagEditorWidget::statusChanged, this, [this](const QString& msg) {
        statusBar()->showMessage(msg, 5000);
    });
    connect(m_editor, &TagEditorWidget::modifiedCountChanged, this, [this](int modified, int total) {
        if (modified > 0) {
            m_lblStatusCount->setText(QString("%1 track(s)  |  %2 modified").arg(total).arg(modified));
            setWindowTitle(QString("* Tagsmith v%1 — %2 modified").arg(TAGSMITH_VERSION_STRING).arg(modified));
        } else {
            m_lblStatusCount->setText(QString("%1 track(s)").arg(total));
            setWindowTitle(QString("Tagsmith v%1 — Music Tag Editor").arg(TAGSMITH_VERSION_STRING));
        }
    });

    connect(m_playerBar, &AudioPlayerBar::previousRequested, this, &MainWindow::onPlayPreviousTrack);
    connect(m_playerBar, &AudioPlayerBar::nextRequested, this, &MainWindow::onPlayNextTrack);
}

void MainWindow::setupMenus() {
    // File Menu
    QMenu* fileMenu = menuBar()->addMenu("&File");
    QAction* actOpenFolder = fileMenu->addAction("Open &Folder...", QKeySequence::Open);
    QAction* actAddFolder = fileMenu->addAction("Add Folder to List...");
    QAction* actAddFiles = fileMenu->addAction("Add Audio &Files...", QKeySequence("Ctrl+Shift+O"));
    QAction* actClear = fileMenu->addAction("&Clear Track List");
    fileMenu->addSeparator();
    QAction* actSave = fileMenu->addAction("&Save All Modified", QKeySequence::Save);
    fileMenu->addSeparator();
    QAction* actExportM3u = fileMenu->addAction("Export Playlist (.m3u8)...");
    QAction* actExportCsv = fileMenu->addAction("Export Track Catalog (.csv)...");
    fileMenu->addSeparator();
    QAction* actQuit = fileMenu->addAction("&Quit", QKeySequence::Quit);

    connect(actOpenFolder, &QAction::triggered, this, &MainWindow::onOpenFolder);
    connect(actAddFolder, &QAction::triggered, this, &MainWindow::onAddFolder);
    connect(actAddFiles, &QAction::triggered, this, &MainWindow::onAddFiles);
    connect(actClear, &QAction::triggered, this, &MainWindow::onClearList);
    connect(actSave, &QAction::triggered, m_editor, &TagEditorWidget::onSaveClicked);
    connect(actExportM3u, &QAction::triggered, this, &MainWindow::onExportM3u);
    connect(actExportCsv, &QAction::triggered, this, &MainWindow::onExportCsv);
    connect(actQuit, &QAction::triggered, this, &QWidget::close);

    // Edit Menu
    QMenu* editMenu = menuBar()->addMenu("&Edit");
    QAction* actUndo = editMenu->addAction("&Undo");
    QAction* actRedo = editMenu->addAction("&Redo");
    editMenu->addSeparator();
    QAction* actSelectAll = editMenu->addAction("Select &All Tracks", QKeySequence::SelectAll);
    editMenu->addSeparator();
    QAction* actCopyTags = editMenu->addAction("&Copy Tags from Selected", QKeySequence("Ctrl+Shift+C"));
    QAction* actPasteTags = editMenu->addAction("&Paste Tags to Selected", QKeySequence("Ctrl+Shift+V"));

    connect(actUndo, &QAction::triggered, m_editor, &TagEditorWidget::onUndo);
    connect(actRedo, &QAction::triggered, m_editor, &TagEditorWidget::onRedo);
    connect(actSelectAll, &QAction::triggered, m_editor, &TagEditorWidget::selectAllTracks);
    connect(actCopyTags, &QAction::triggered, m_editor, &TagEditorWidget::onCopyTags);
    connect(actPasteTags, &QAction::triggered, m_editor, &TagEditorWidget::onPasteTags);

    // Tools Menu
    QMenu* toolsMenu = menuBar()->addMenu("&Tools");
    QAction* actTabRename = toolsMenu->addAction("📝 Live Rename & Organize Panel", QKeySequence("Ctrl+2"));
    QAction* actTabGen = toolsMenu->addAction("⚡ Live Generate (Filename → Tag) Panel", QKeySequence("Ctrl+3"));
    QAction* actTabTrans = toolsMenu->addAction("🛠️ Transform & Regex Find/Replace Panel", QKeySequence("Ctrl+4"));
    toolsMenu->addSeparator();
    QAction* actAutoDisc = toolsMenu->addAction("💿 Auto-Set Disc # from Folder (CD1/CD2)");
    QAction* actAutoNumFolder = toolsMenu->addAction("🔢 Auto-Number Tracks Per Folder");
    QAction* actAutoNum = toolsMenu->addAction("Auto-Number Tracks Wizard...");
    QAction* actCase = toolsMenu->addAction("Case Converter (In-Memory)...");
    QAction* actBatchCase = toolsMenu->addAction("Batch Case & Cleanup (Preview)...");
    toolsMenu->addSeparator();
    QAction* actImportList = toolsMenu->addAction("📋 Import Tracklist / CUE Sheet...");
    QAction* actEmbedArt = toolsMenu->addAction("🖼️ Embed Folder Artwork (cover.jpg → Tags)");
    QAction* actExportArt = toolsMenu->addAction("🖼️ Export Artwork to Folder (Tags → cover.jpg)");
    QAction* actAuditSummary = toolsMenu->addAction("🔍 Library Audit Summary...");
    toolsMenu->addSeparator();
    QAction* actOnline = toolsMenu->addAction("🌐 Fetch Online Metadata (MusicBrainz / Discogs)...");
    QAction* actLyrics = toolsMenu->addAction("Fetch Lyrics Online");
    toolsMenu->addSeparator();
    QAction* actReplayGain = toolsMenu->addAction("Scan ReplayGain");
    QAction* actAcoustId = toolsMenu->addAction("Identify via AcoustID Fingerprint");

    connect(actTabRename, &QAction::triggered, this, [this]() { m_editor->setActiveTab(1); });
    connect(actTabGen, &QAction::triggered, this, [this]() { m_editor->setActiveTab(2); });
    connect(actTabTrans, &QAction::triggered, this, [this]() { m_editor->setActiveTab(3); });
    connect(actAutoDisc, &QAction::triggered, m_editor, &TagEditorWidget::onAutoSetDiscFromFolder);
    connect(actAutoNumFolder, &QAction::triggered, m_editor, &TagEditorWidget::onAutoNumberPerFolder);
    connect(actAutoNum, &QAction::triggered, m_editor, &TagEditorWidget::onTrackNumberWizard);
    connect(actCase, &QAction::triggered, m_editor, &TagEditorWidget::onCaseConversion);
    connect(actBatchCase, &QAction::triggered, m_editor, &TagEditorWidget::onBatchCasingDialog);
    connect(actImportList, &QAction::triggered, m_editor, &TagEditorWidget::onImportTracklist);
    connect(actEmbedArt, &QAction::triggered, m_editor, &TagEditorWidget::onEmbedFolderArtwork);
    connect(actExportArt, &QAction::triggered, m_editor, &TagEditorWidget::onExportFolderArtwork);
    connect(actAuditSummary, &QAction::triggered, m_editor, &TagEditorWidget::onShowAuditSummary);
    connect(actOnline, &QAction::triggered, m_editor, &TagEditorWidget::onOnlineScrape);
    connect(actLyrics, &QAction::triggered, m_editor, &TagEditorWidget::onFetchLyricsClicked);
    connect(actReplayGain, &QAction::triggered, m_editor, &TagEditorWidget::onScanReplayGain);
    connect(actAcoustId, &QAction::triggered, m_editor, &TagEditorWidget::onAcoustIdScan);

    // View Menu
    QMenu* viewMenu = menuBar()->addMenu("&View");
    m_actToggleSidebar = viewMenu->addAction("Folder Browser Sidebar", QKeySequence("F9"));
    m_actToggleSidebar->setCheckable(true);
    m_actToggleSidebar->setChecked(true);

    m_actTogglePlayer = viewMenu->addAction("Audio Preview Player", QKeySequence("F10"));
    m_actTogglePlayer->setCheckable(true);
    m_actTogglePlayer->setChecked(true);

    viewMenu->addSeparator();
    QAction* actExpandAll = viewMenu->addAction("Expand All Folder Groups");
    QAction* actCollapseAll = viewMenu->addAction("Collapse All Folder Groups");
    connect(actExpandAll, &QAction::triggered, m_editor, &TagEditorWidget::expandAllFolders);
    connect(actCollapseAll, &QAction::triggered, m_editor, &TagEditorWidget::collapseAllFolders);

    viewMenu->addSeparator();
    m_actRecursive = viewMenu->addAction("Include Subfolders When Scanning");
    m_actRecursive->setCheckable(true);
    m_actRecursive->setChecked(true);

    connect(m_actToggleSidebar, &QAction::toggled, this, &MainWindow::onToggleSidebar);
    connect(m_actTogglePlayer, &QAction::toggled, this, &MainWindow::onTogglePlayer);
    connect(m_actRecursive, &QAction::toggled, this, [this](bool checked) {
        m_chkRecursive->setChecked(checked);
        m_editor->setRecursiveScan(checked);
    });

    // Help Menu
    QMenu* helpMenu = menuBar()->addMenu("&Help");
    QAction* actAbout = helpMenu->addAction("&About Tagsmith");
    connect(actAbout, &QAction::triggered, this, &MainWindow::onAbout);
}

void MainWindow::restoreWindowState() {
    QSettings settings("Tagsmith", "Tagsmith");
    if (settings.contains("ui/geometry")) {
        restoreGeometry(settings.value("ui/geometry").toByteArray());
    }
    if (settings.contains("ui/splitter")) {
        m_mainSplitter->restoreState(settings.value("ui/splitter").toByteArray());
    }
    bool showSidebar = settings.value("ui/showSidebar", true).toBool();
    bool showPlayer = settings.value("ui/showPlayer", true).toBool();
    bool recursive = settings.value("ui/recursive", true).toBool();

    m_actToggleSidebar->setChecked(showSidebar);
    m_actTogglePlayer->setChecked(showPlayer);
    m_chkRecursive->setChecked(recursive);
    m_actRecursive->setChecked(recursive);
    m_editor->setRecursiveScan(recursive);
}

void MainWindow::saveWindowState() {
    QSettings settings("Tagsmith", "Tagsmith");
    settings.setValue("ui/geometry", saveGeometry());
    settings.setValue("ui/splitter", m_mainSplitter->saveState());
    settings.setValue("ui/showSidebar", m_actToggleSidebar->isChecked());
    settings.setValue("ui/showPlayer", m_actTogglePlayer->isChecked());
    settings.setValue("ui/recursive", m_chkRecursive->isChecked());
    settings.setValue("ui/lastDir", m_lastDir);
}

bool MainWindow::confirmDiscardUnsaved() {
    if (!m_editor->hasUnsavedChanges()) return true;
    auto reply = QMessageBox::question(
        this,
        "Unsaved Tag Changes",
        QString("You have %1 modified track(s) with unsaved changes.\nDo you want to save them before continuing?")
            .arg(m_editor->modifiedCount()),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save
    );
    if (reply == QMessageBox::Cancel) return false;
    if (reply == QMessageBox::Save) {
        m_editor->onSaveClicked();
    }
    return true;
}

void MainWindow::openFolderPath(const QString& dirPath, bool append) {
    if (!append && !confirmDiscardUnsaved()) return;
    m_lastDir = dirPath;
    m_pathEdit->setText(dirPath);
    m_editor->loadPaths({dirPath}, append);
}

void MainWindow::onOpenFolder() {
    QString dir = QFileDialog::getExistingDirectory(this, "Open Music Folder", m_lastDir);
    if (dir.isEmpty()) return;
    openFolderPath(dir, false);
}

void MainWindow::onAddFolder() {
    QString dir = QFileDialog::getExistingDirectory(this, "Add Music Folder", m_lastDir);
    if (dir.isEmpty()) return;
    openFolderPath(dir, true);
}

void MainWindow::onAddFiles() {
    QStringList exts;
    for (const QString& e : TagLibBackend::supportedExtensions()) {
        exts << ("*." + e);
    }
    QString filter = QString("Audio Files (%1);;All Files (*)").arg(exts.join(' '));
    QStringList files = QFileDialog::getOpenFileNames(this, "Add Audio Files", m_lastDir, filter);
    if (files.isEmpty()) return;
    m_lastDir = QFileInfo(files.first()).absolutePath();
    m_editor->loadPaths(files, true);
}

void MainWindow::onClearList() {
    if (!confirmDiscardUnsaved()) return;
    m_playerBar->stop();
    m_editor->clearTracks();
}

void MainWindow::onFolderTreeClicked(const QModelIndex& index) {
    if (!index.isValid()) return;
    QString path = m_dirModel->filePath(index);
    if (QDir(path).exists()) {
        openFolderPath(path, false);
    }
}

void MainWindow::onRecursiveToggled(bool checked) {
    m_actRecursive->blockSignals(true);
    m_actRecursive->setChecked(checked);
    m_actRecursive->blockSignals(false);
    m_editor->setRecursiveScan(checked);
}

void MainWindow::onToggleSidebar(bool visible) {
    m_sidebarContainer->setVisible(visible);
}

void MainWindow::onTogglePlayer(bool visible) {
    m_playerBar->setVisible(visible);
}

void MainWindow::onPlayPreviousTrack() {
    int count = m_editor->trackCount();
    if (count == 0) return;
    int row = m_editor->currentSelectedTrackIndex();
    int prevRow = (row <= 0) ? (count - 1) : (row - 1);
    m_editor->selectTrackIndex(prevRow);
    const auto& t = m_editor->tracks().at(prevRow);
    QString label = t.metadata.title.isEmpty() ? QFileInfo(t.currentPath).fileName() : t.metadata.artist + " — " + t.metadata.title;
    m_playerBar->playFile(t.currentPath, label);
}

void MainWindow::onPlayNextTrack() {
    int count = m_editor->trackCount();
    if (count == 0) return;
    int row = m_editor->currentSelectedTrackIndex();
    int nextRow = (row < 0 || row + 1 >= count) ? 0 : (row + 1);
    m_editor->selectTrackIndex(nextRow);
    const auto& t = m_editor->tracks().at(nextRow);
    QString label = t.metadata.title.isEmpty() ? QFileInfo(t.currentPath).fileName() : t.metadata.artist + " — " + t.metadata.title;
    m_playerBar->playFile(t.currentPath, label);
}

void MainWindow::onExportM3u() {
    const auto& tracks = m_editor->tracks();
    if (tracks.isEmpty()) {
        QMessageBox::information(this, "Export Playlist", "No tracks loaded to export.");
        return;
    }
    QString outPath = QFileDialog::getSaveFileName(this, "Export M3U8 Playlist", m_lastDir + "/playlist.m3u8", "M3U8 Playlist (*.m3u8 *.m3u)");
    if (outPath.isEmpty()) return;

    QFile f(outPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, "Export Failed", "Could not write file: " + outPath);
        return;
    }
    QTextStream ts(&f);
    ts << "#EXTM3U\n";
    for (const auto& t : tracks) {
        qint64 secs = t.metadata.durationMs / 1000;
        QString display = t.metadata.artist.isEmpty()
            ? (t.metadata.title.isEmpty() ? QFileInfo(t.currentPath).completeBaseName() : t.metadata.title)
            : (t.metadata.artist + " - " + t.metadata.title);
        ts << "#EXTINF:" << secs << "," << display << "\n";
        ts << t.currentPath << "\n";
    }
    statusBar()->showMessage("Exported playlist to " + outPath, 5000);
}

void MainWindow::onExportCsv() {
    const auto& tracks = m_editor->tracks();
    if (tracks.isEmpty()) {
        QMessageBox::information(this, "Export CSV", "No tracks loaded to export.");
        return;
    }
    QString outPath = QFileDialog::getSaveFileName(this, "Export Track Catalog", m_lastDir + "/catalog.csv", "CSV Files (*.csv)");
    if (outPath.isEmpty()) return;

    QFile f(outPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, "Export Failed", "Could not write file: " + outPath);
        return;
    }
    auto esc = [](QString s) {
        s.replace("\"", "\"\"");
        return "\"" + s + "\"";
    };
    QTextStream ts(&f);
    ts << "Path,FileName,Title,Artist,Album,AlbumType,AlbumArtist,Track,Disc,Year,Genre,Duration,Format\n";
    for (const auto& t : tracks) {
        QFileInfo fi(t.currentPath);
        ts << esc(t.currentPath) << ","
           << esc(fi.fileName()) << ","
           << esc(t.metadata.title) << ","
           << esc(t.metadata.artist) << ","
           << esc(t.metadata.album) << ","
           << esc(t.metadata.albumType) << ","
           << esc(t.metadata.albumArtist) << ","
           << esc(t.metadata.track) << ","
           << esc(t.metadata.discNumber) << ","
           << esc(t.metadata.year) << ","
           << esc(t.metadata.genre) << ","
           << esc(t.metadata.durationStr) << ","
           << esc(fi.suffix().toUpper()) << "\n";
    }
    statusBar()->showMessage("Exported CSV catalog to " + outPath, 5000);
}

void MainWindow::onAbout() {
    QMessageBox::about(
        this,
        "About Tagsmith",
        QString("<h3>Tagsmith v%1</h3>"
                "<p>Standalone Linux music tag editor, organizer, and metadata workstation.</p>"
                "<p><b>Supported Formats:</b> MP3, FLAC, M4A/MP4, OGG, Opus, WAV, AIFF, WMA, APE, WavPack</p>"
                "<p><b>Features:</b> Batch tagging, field locks, MusicBrainz &amp; Discogs lookup, "
                "online lyrics, cover art optimization, Filename ↔ Tag conversion, ReplayGain, AcoustID, "
                "built-in audio preview, and M3U8/CSV export.</p>")
            .arg(TAGSMITH_VERSION_STRING)
    );
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (m_editor->isBusy()) {
        QMessageBox::warning(this, "Operation In Progress",
            "A background load or save operation is currently running.\n"
            "Please wait for it to finish or click Cancel before closing.");
        event->ignore();
        return;
    }
    if (!confirmDiscardUnsaved()) {
        event->ignore();
        return;
    }
    m_playerBar->stop();
    saveWindowState();
    event->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    QStringList droppedPaths;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile()) {
            droppedPaths.append(url.toLocalFile());
        }
    }
    if (!droppedPaths.isEmpty()) {
        bool append = (event->modifiers() & Qt::ControlModifier) != 0;
        if (!append && !confirmDiscardUnsaved()) return;
        m_editor->loadPaths(droppedPaths, append);
    }
}
