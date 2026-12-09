#include "tageditorwidget.h"
#include "taglibbackend.h"
#include "metadatacasingdialog.h"
#include "tageditordialog.h"
#include "metadataextractor.h"
#include "metadatafetcherdialog.h"
#include "tracklistimportdialog.h"
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QFileDialog>
#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QDir>
#include <QRegularExpression>
#include <QInputDialog>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QScrollArea>
#include <QSplitter>
#include <QToolBar>
#include <QProcess>
#include <QMimeData>
#include <QBuffer>
#include <QUrl>
#include <QToolButton>
#include <QMenu>
#include <QDirIterator>
#include <QSettings>
#include <QShortcut>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QUrlQuery>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QProgressDialog>
#include <QEventLoop>
#include <QGridLayout>
#include <QStyledItemDelegate>
#include <QListWidget>
#include <QKeyEvent>
#include <QPointer>
#include <algorithm>
#include <functional>
#include <cmath>

namespace {

class TrackTreeEditDelegate : public QStyledItemDelegate {
public:
    explicit TrackTreeEditDelegate(TagEditorWidget* owner, QObject* parent = nullptr)
        : QStyledItemDelegate(parent), m_owner(owner) {}

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option,
                          const QModelIndex& index) const override {
        // Editable columns: 1=Title, 2=Artist, 3=Album, 4=AlbumType, 5=Track, 6=Disc, 7=Year, 8=Genre
        int col = index.column();
        if (col < 1 || col > 8) return nullptr;

        QModelIndex col0 = index.sibling(index.row(), 0);
        int trackIdx = col0.data(Qt::UserRole).toInt();
        if (trackIdx < 0) return nullptr; // Folder header row
        if (m_owner && m_owner->isTrackColumnLocked(trackIdx, col)) return nullptr;

        QWidget* editor = QStyledItemDelegate::createEditor(parent, option, index);
        if (auto* le = qobject_cast<QLineEdit*>(editor)) {
            le->setStyleSheet("QLineEdit { background-color: #313244; color: #cdd6f4; border: 1px solid #89b4fa; padding: 1px 4px; }");
        }
        return editor;
    }

private:
    TagEditorWidget* m_owner = nullptr;
};

} // namespace

TagEditorWidget::TagEditorWidget(const QStringList& filePaths, QWidget* parent)
    : QWidget(parent)
    , m_initialPaths(filePaths)
{
    setStyleSheet(
        "TagEditorWidget { background-color: #1e1e2e; color: #cdd6f4; }"
        "QTreeWidget, QTableWidget { background-color: #11111b; alternate-background-color: #151521; color: #cdd6f4; border: 1px solid #313244; gridline-color: #313244; border-radius: 4px; selection-background-color: #313244; selection-color: #89b4fa; }"
        "QTreeWidget::item { padding: 3px 2px; }"
        "QTreeWidget::item:selected, QTableWidget::item:selected { background-color: #313244; color: #89b4fa; }"
        "QHeaderView::section { background-color: #181825; color: #cdd6f4; border: 1px solid #313244; padding: 4px; font-weight: bold; }"
        "QLineEdit, QComboBox { background-color: #313244; color: #cdd6f4; border: 1px solid #45475a; border-radius: 4px; padding: 4px 8px; }"
        "QLineEdit:focus, QComboBox:focus { border: 1px solid #89b4fa; }"
        "QPushButton { background-color: #313244; color: #cdd6f4; border: 1px solid #45475a; border-radius: 4px; padding: 6px 12px; font-weight: bold; }"
        "QPushButton:hover { background-color: #45475a; }"
        "QGroupBox { border: 1px solid #313244; border-radius: 6px; margin-top: 8px; padding-top: 10px; font-weight: bold; color: #89b4fa; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 3px; }"
        "QTabWidget::pane { border: 1px solid #313244; border-radius: 6px; background-color: #181825; }"
        "QTabBar::tab { background-color: #181825; color: #a6adc8; border: 1px solid #313244; border-bottom: none; padding: 6px 12px; margin-right: 2px; border-top-left-radius: 5px; border-top-right-radius: 5px; font-weight: bold; }"
        "QTabBar::tab:selected { background-color: #313244; color: #89b4fa; }"
        "QTabBar::tab:hover { background-color: #252538; color: #cdd6f4; }"
    );

    m_networkManager = new QNetworkAccessManager(this);

    setupUI();
    if (!m_initialPaths.isEmpty()) {
        loadPaths(m_initialPaths, false);
    }
}

TagEditorWidget::~TagEditorWidget() {
    cancelCurrentOperation();
    if (m_workerThread) {
        m_workerThread->wait(3000);
    }
}

void TagEditorWidget::setupUI() {
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(10, 10, 10, 10);
    mainLayout->setSpacing(8);

    // 1. Toolbar
    QToolBar* toolbar = new QToolBar(this);
    toolbar->setIconSize(QSize(20, 20));
    toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar->setStyleSheet("QToolBar { background-color: #181825; border: 1px solid #313244; border-radius: 4px; spacing: 8px; padding: 4px; }");

    QAction* actAutoTag = toolbar->addAction("⚡ Filename → Tag");
    QAction* actRename = toolbar->addAction("📝 Tag → Filename");
    QAction* actTrackWizard = toolbar->addAction("🔢 Auto-Number");
    QAction* actAutoDisc = toolbar->addAction("💿 Auto-Disc #");
    QAction* actCase = toolbar->addAction("🔤 Case");
    QAction* actScrape = toolbar->addAction("🌐 Fetch Online");

    toolbar->addSeparator();
    QAction* actUndo = toolbar->addAction("↩️ Undo");
    QAction* actRedo = toolbar->addAction("↪️ Redo");

    connect(actAutoDisc, &QAction::triggered, this, &TagEditorWidget::onAutoSetDiscFromFolder);
    connect(actUndo, &QAction::triggered, this, &TagEditorWidget::onUndo);
    connect(actRedo, &QAction::triggered, this, &TagEditorWidget::onRedo);

    QShortcut* shortcutUndo = new QShortcut(QKeySequence::Undo, this);
    QShortcut* shortcutRedo = new QShortcut(QKeySequence::Redo, this);
    connect(shortcutUndo, &QShortcut::activated, this, &TagEditorWidget::onUndo);
    connect(shortcutRedo, &QShortcut::activated, this, &TagEditorWidget::onRedo);

    QToolButton* btnQuickActions = new QToolButton(this);
    btnQuickActions->setText("Quick Actions");
    btnQuickActions->setPopupMode(QToolButton::InstantPopup);
    btnQuickActions->setStyleSheet("QToolButton { background-color: #313244; color: #cdd6f4; border: 1px solid #45475a; border-radius: 4px; padding: 4px 8px; font-weight: bold; }"
                                   "QToolButton:hover { background-color: #45475a; }");
    QMenu* menuQuick = new QMenu(btnQuickActions);
    menuQuick->setStyleSheet("QMenu { background-color: #1e1e2e; color: #cdd6f4; border: 1px solid #313244; }"
                             "QMenu::item:selected { background-color: #313244; color: #89b4fa; }");

    QAction* actVarious = menuQuick->addAction("Set Album Artist to 'Various Artists'");
    actVarious->setData("various_artists");
    QAction* actSwap = menuQuick->addAction("Swap Artist <-> Title");
    actSwap->setData("swap_artist_title");
    QAction* actStripNum = menuQuick->addAction("Remove track number prefixes from Title");
    actStripNum->setData("strip_track_numbers");
    QAction* actCopyAA = menuQuick->addAction("Copy Artist to Album Artist");
    actCopyAA->setData("copy_artist_albumartist");
    QAction* actTrim = menuQuick->addAction("Trim whitespaces from all tags");
    actTrim->setData("trim_whitespaces");
    menuQuick->addSeparator();
    QAction* actPerFolderNum = menuQuick->addAction("Auto-Number Tracks Per Folder (CD1: 1..N, CD2: 1..N)");
    QAction* actDiscFromDir = menuQuick->addAction("Auto-Set Disc # from Folder Name (CD1/CD2)");
    menuQuick->addSeparator();
    QAction* actEmbedArt = menuQuick->addAction("🖼️ Embed Folder Artwork (cover.jpg → Tags)");
    QAction* actExportArt = menuQuick->addAction("🖼️ Export Artwork to Folder (Tags → cover.jpg)");
    QAction* actImportList = menuQuick->addAction("📋 Import Tracklist / CUE Sheet...");
    QAction* actAuditSummary = menuQuick->addAction("🔍 Library Audit Summary...");

    btnQuickActions->setMenu(menuQuick);
    toolbar->addWidget(btnQuickActions);

    connect(actVarious, &QAction::triggered, this, &TagEditorWidget::onQuickActionTriggered);
    connect(actSwap, &QAction::triggered, this, &TagEditorWidget::onQuickActionTriggered);
    connect(actStripNum, &QAction::triggered, this, &TagEditorWidget::onQuickActionTriggered);
    connect(actCopyAA, &QAction::triggered, this, &TagEditorWidget::onQuickActionTriggered);
    connect(actTrim, &QAction::triggered, this, &TagEditorWidget::onQuickActionTriggered);
    connect(actPerFolderNum, &QAction::triggered, this, &TagEditorWidget::onAutoNumberPerFolder);
    connect(actDiscFromDir, &QAction::triggered, this, &TagEditorWidget::onAutoSetDiscFromFolder);
    connect(actEmbedArt, &QAction::triggered, this, &TagEditorWidget::onEmbedFolderArtwork);
    connect(actExportArt, &QAction::triggered, this, &TagEditorWidget::onExportFolderArtwork);
    connect(actImportList, &QAction::triggered, this, &TagEditorWidget::onImportTracklist);
    connect(actAuditSummary, &QAction::triggered, this, &TagEditorWidget::onShowAuditSummary);

    mainLayout->addWidget(toolbar);

    // 2. Splitter (Left: Grouped Track Tree, Right: Tabbed Workstation)
    QSplitter* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setHandleWidth(6);
    splitter->setStyleSheet("QSplitter::handle { background-color: #313244; }");

    // Left widget
    QWidget* leftContainer = new QWidget(this);
    QVBoxLayout* leftLayout = new QVBoxLayout(leftContainer);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(6);

    // Mini controls bar above tree (Expand All / Collapse All / Group toggle)
    QHBoxLayout* treeBar = new QHBoxLayout();
    treeBar->setContentsMargins(0, 0, 0, 0);
    treeBar->setSpacing(6);
    QPushButton* btnExpandAll = new QPushButton("▸ Expand All", leftContainer);
    btnExpandAll->setStyleSheet("QPushButton { padding: 3px 8px; font-size: 11px; }");
    QPushButton* btnCollapseAll = new QPushButton("▾ Collapse All", leftContainer);
    btnCollapseAll->setStyleSheet("QPushButton { padding: 3px 8px; font-size: 11px; }");
    QCheckBox* chkGroupFolders = new QCheckBox("Group by Folder (CD1/CD2)", leftContainer);
    chkGroupFolders->setChecked(m_groupByFolder);
    QLabel* lblInlineHint = new QLabel("F2 / click selected cell to edit inline • Double-click to play", leftContainer);
    lblInlineHint->setStyleSheet("color: #6c7086; font-size: 11px;");
    treeBar->addWidget(chkGroupFolders);
    treeBar->addWidget(btnExpandAll);
    treeBar->addWidget(btnCollapseAll);
    treeBar->addStretch();
    treeBar->addWidget(lblInlineHint);
    leftLayout->addLayout(treeBar);

    connect(btnExpandAll, &QPushButton::clicked, this, &TagEditorWidget::expandAllFolders);
    connect(btnCollapseAll, &QPushButton::clicked, this, &TagEditorWidget::collapseAllFolders);
    connect(chkGroupFolders, &QCheckBox::toggled, this, &TagEditorWidget::setGroupByFolder);

    m_treeFiles = new QTreeWidget(this);
    m_treeFiles->setColumnCount(11);
    m_treeFiles->setHeaderLabels({"File Name", "Title", "Artist", "Album", "Album Type", "Track", "Disc #", "Year", "Genre", "Format", "Duration"});
    m_treeFiles->header()->setSectionResizeMode(QHeaderView::Interactive);
    m_treeFiles->header()->setStretchLastSection(true);
    m_treeFiles->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_treeFiles->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_treeFiles->setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);
    m_treeFiles->setItemDelegate(new TrackTreeEditDelegate(this, m_treeFiles));
    m_treeFiles->setAlternatingRowColors(true);
    m_treeFiles->setUniformRowHeights(true);
    m_treeFiles->setIndentation(18);
    m_treeFiles->setColumnWidth(0, 210);
    m_treeFiles->setColumnWidth(1, 170);
    m_treeFiles->setColumnWidth(2, 130);
    m_treeFiles->setColumnWidth(3, 140);
    m_treeFiles->setColumnWidth(4, 95);
    m_treeFiles->setColumnWidth(5, 50);
    m_treeFiles->setColumnWidth(6, 52);
    m_treeFiles->setColumnWidth(7, 52);
    m_treeFiles->setColumnWidth(8, 95);
    m_treeFiles->setColumnWidth(9, 58);
    leftLayout->addWidget(m_treeFiles);

    m_lblStatus = new QLabel("Drop audio files or open a folder to begin", this);
    m_lblStatus->setStyleSheet("color: #a6adc8; font-weight: bold;");
    leftLayout->addWidget(m_lblStatus);

    splitter->addWidget(leftContainer);

    // Right widget (Scrollable form)
    QScrollArea* scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setStyleSheet("QScrollArea { border: none; background-color: transparent; }");

    QWidget* rightContainer = new QWidget(this);
    rightContainer->setStyleSheet("background-color: #181825; border-radius: 6px;");
    QVBoxLayout* rightLayout = new QVBoxLayout(rightContainer);
    rightLayout->setContentsMargins(10, 10, 10, 10);
    rightLayout->setSpacing(10);

    QFormLayout* form = new QFormLayout();
    form->setSpacing(8);
    form->setLabelAlignment(Qt::AlignRight);

    // Helper lambda to add form row with checkbox (for bulk write support) and lock button
    auto addFieldRow = [&](const QString& labelText, QLineEdit*& edit, QCheckBox*& chk, QToolButton*& lockBtn, const QString& fieldName) {
        QHBoxLayout* hLay = new QHBoxLayout();
        hLay->setSpacing(6);
        
        edit = new QLineEdit(rightContainer);
        chk = new QCheckBox(rightContainer);
        chk->setToolTip("Write in bulk to all selected files");
        
        lockBtn = new QToolButton(rightContainer);
        lockBtn->setText("🔓");
        lockBtn->setCheckable(true);
        lockBtn->setToolTip("Lock this field to prevent accidental changes or scraping overwrites");
        lockBtn->setStyleSheet("QToolButton { border: none; background: transparent; font-size: 16px; }");
        
        hLay->addWidget(edit, 1);
        hLay->addWidget(lockBtn);
        hLay->addWidget(chk);
        
        form->addRow(labelText, hLay);
        
        connect(edit, &QLineEdit::textEdited, this, [=]() {
            chk->setChecked(true);
            onFieldEdited();
        });
        connect(lockBtn, &QToolButton::clicked, this, [=](bool checked) {
            lockBtn->setText(checked ? "🔒" : "🔓");
            edit->setReadOnly(checked);
            for (int row : selectedTrackIndices()) {
                if (checked) {
                    m_tracks[row].lockedFields.insert(fieldName);
                } else {
                    m_tracks[row].lockedFields.remove(fieldName);
                }
            }
        });
    };

    addFieldRow("Title:", m_editTitle, m_chkWTitle, m_lockTitle, "title");
    addFieldRow("Artist:", m_editArtist, m_chkWArtist, m_lockArtist, "artist");
    addFieldRow("Album:", m_editAlbum, m_chkWAlbum, m_lockAlbum, "album");

    // Album Type (Honeycomb-compatible RELEASETYPE)
    m_editAlbumType = new QComboBox(rightContainer);
    m_editAlbumType->setEditable(true);
    m_editAlbumType->addItem("");
    m_editAlbumType->addItems(TagLibBackend::honeycombAlbumTypes());
    m_editAlbumType->setToolTip("Honeycomb Album Type (writes RELEASETYPE tag; supports semicolon-separated values like 'Live; Bootleg')");

    m_btnMultiAlbumType = new QToolButton(rightContainer);
    m_btnMultiAlbumType->setText("+");
    m_btnMultiAlbumType->setToolTip("Toggle multiple Honeycomb Album Types");
    m_btnMultiAlbumType->setStyleSheet("QToolButton { background-color: #313244; color: #89b4fa; border: 1px solid #45475a; border-radius: 4px; padding: 2px 6px; font-weight: bold; }"
                                       "QToolButton:hover { background-color: #45475a; }");

    m_lockAlbumType = new QToolButton(rightContainer);
    m_lockAlbumType->setText("🔓");
    m_lockAlbumType->setCheckable(true);
    m_lockAlbumType->setToolTip("Lock Album Type to prevent accidental changes");
    m_lockAlbumType->setStyleSheet("QToolButton { border: none; background: transparent; font-size: 16px; }");

    m_chkWAlbumType = new QCheckBox(rightContainer);
    m_chkWAlbumType->setToolTip("Write Album Type in bulk to all selected files");

    QHBoxLayout* albTypeLay = new QHBoxLayout();
    albTypeLay->setSpacing(6);
    albTypeLay->addWidget(m_editAlbumType, 1);
    albTypeLay->addWidget(m_btnMultiAlbumType);
    albTypeLay->addWidget(m_lockAlbumType);
    albTypeLay->addWidget(m_chkWAlbumType);
    form->addRow("Album Type:", albTypeLay);

    connect(m_editAlbumType->lineEdit(), &QLineEdit::textEdited, this, [=]() {
        m_chkWAlbumType->setChecked(true);
        onFieldEdited();
    });
    connect(m_editAlbumType, &QComboBox::activated, this, [=]() {
        m_chkWAlbumType->setChecked(true);
        onFieldEdited();
    });
    connect(m_btnMultiAlbumType, &QToolButton::clicked, this, [=]() {
        QMenu typeMenu(this);
        typeMenu.setStyleSheet("QMenu { background-color: #1e1e2e; color: #cdd6f4; border: 1px solid #313244; }"
                               "QMenu::item:selected { background-color: #313244; color: #89b4fa; }");
        QStringList current;
        for (const QString& part : m_editAlbumType->currentText().split(';', Qt::SkipEmptyParts)) {
            QString c = part.trimmed();
            if (!c.isEmpty()) current.append(c);
        }
        for (const QString& preset : TagLibBackend::honeycombAlbumTypes()) {
            QAction* act = typeMenu.addAction(preset);
            act->setCheckable(true);
            act->setChecked(current.contains(preset, Qt::CaseInsensitive));
            connect(act, &QAction::triggered, this, [=](bool checked) {
                QStringList updated = current;
                if (checked) {
                    if (!updated.contains(preset, Qt::CaseInsensitive)) updated.append(preset);
                } else {
                    for (int i = updated.size() - 1; i >= 0; --i) {
                        if (updated[i].compare(preset, Qt::CaseInsensitive) == 0) updated.removeAt(i);
                    }
                }
                m_editAlbumType->setCurrentText(updated.join("; "));
                m_chkWAlbumType->setChecked(true);
                onFieldEdited();
            });
        }
        typeMenu.addSeparator();
        QAction* actClear = typeMenu.addAction("Clear Album Type");
        connect(actClear, &QAction::triggered, this, [=]() {
            m_editAlbumType->setCurrentText("");
            m_chkWAlbumType->setChecked(true);
            onFieldEdited();
        });
        typeMenu.exec(m_btnMultiAlbumType->mapToGlobal(QPoint(0, m_btnMultiAlbumType->height())));
    });
    connect(m_lockAlbumType, &QToolButton::clicked, this, [=](bool checked) {
        m_lockAlbumType->setText(checked ? "🔒" : "🔓");
        m_editAlbumType->setEnabled(!checked);
        m_btnMultiAlbumType->setEnabled(!checked);
        for (int row : selectedTrackIndices()) {
            if (checked) m_tracks[row].lockedFields.insert("albumType");
            else m_tracks[row].lockedFields.remove("albumType");
        }
    });

    // Genre combobox layout
    m_editGenre = new QComboBox(rightContainer);
    m_editGenre->setEditable(true);
    m_editGenre->addItems({"Alternative", "Ambient", "Blues", "Classical", "Comedy", "Country", "Dance", "Disco", "Electronic", "Folk", "Hip-Hop", "House", "Indie", "Industrial", "Jazz", "Metal", "New Age", "Other", "Pop", "Punk", "R&B", "Rap", "Reggae", "Rock", "Soul", "Soundtrack", "Spoken Word", "Techno", "Trance", "Vocal"});
    
    m_lockGenre = new QToolButton(rightContainer);
    m_lockGenre->setText("🔓");
    m_lockGenre->setCheckable(true);
    m_lockGenre->setToolTip("Lock this field to prevent accidental changes or scraping overwrites");
    m_lockGenre->setStyleSheet("QToolButton { border: none; background: transparent; font-size: 16px; }");
    
    m_chkWGenre = new QCheckBox(rightContainer);
    m_chkWGenre->setToolTip("Write in bulk to all selected files");
    QHBoxLayout* genreLay = new QHBoxLayout();
    genreLay->setSpacing(6);
    genreLay->addWidget(m_editGenre, 1);
    genreLay->addWidget(m_lockGenre);
    genreLay->addWidget(m_chkWGenre);
    form->addRow("Genre:", genreLay);
    connect(m_editGenre->lineEdit(), &QLineEdit::textEdited, this, [=]() {
        m_chkWGenre->setChecked(true);
        onFieldEdited();
    });
    connect(m_editGenre, &QComboBox::activated, this, [=]() {
        m_chkWGenre->setChecked(true);
        onFieldEdited();
    });
    connect(m_lockGenre, &QToolButton::clicked, this, [=](bool checked) {
        m_lockGenre->setText(checked ? "🔒" : "🔓");
        m_editGenre->setEnabled(!checked);
        for (int row : selectedTrackIndices()) {
            if (checked) {
                m_tracks[row].lockedFields.insert("genre");
            } else {
                m_tracks[row].lockedFields.remove("genre");
            }
        }
    });

    addFieldRow("Year:", m_editYear, m_chkWYear, m_lockYear, "year");

    // Track layout
    QHBoxLayout* trackLay = new QHBoxLayout();
    m_editTrack = new QLineEdit(rightContainer);
    m_editTrackTotal = new QLineEdit(rightContainer);
    m_editTrackTotal->setPlaceholderText("Total");
    
    m_lockTrack = new QToolButton(rightContainer);
    m_lockTrack->setText("🔓");
    m_lockTrack->setCheckable(true);
    m_lockTrack->setToolTip("Lock this field to prevent accidental changes or scraping overwrites");
    m_lockTrack->setStyleSheet("QToolButton { border: none; background: transparent; font-size: 16px; }");

    m_lockTrackTotal = new QToolButton(rightContainer);
    m_lockTrackTotal->setText("🔓");
    m_lockTrackTotal->setCheckable(true);
    m_lockTrackTotal->setToolTip("Lock this field to prevent accidental changes or scraping overwrites");
    m_lockTrackTotal->setStyleSheet("QToolButton { border: none; background: transparent; font-size: 16px; }");

    m_chkWTrack = new QCheckBox(rightContainer);
    m_chkWTrackTotal = new QCheckBox(rightContainer);
    trackLay->addWidget(m_editTrack, 2);
    trackLay->addWidget(m_lockTrack);
    trackLay->addWidget(m_chkWTrack);
    trackLay->addWidget(m_editTrackTotal, 1);
    trackLay->addWidget(m_lockTrackTotal);
    trackLay->addWidget(m_chkWTrackTotal);
    form->addRow("Track # / Total:", trackLay);

    connect(m_editTrack, &QLineEdit::textEdited, this, [=]() { m_chkWTrack->setChecked(true); onFieldEdited(); });
    connect(m_editTrackTotal, &QLineEdit::textEdited, this, [=]() { m_chkWTrackTotal->setChecked(true); onFieldEdited(); });
    
    connect(m_lockTrack, &QToolButton::clicked, this, [=](bool checked) {
        m_lockTrack->setText(checked ? "🔒" : "🔓");
        m_editTrack->setReadOnly(checked);
        for (int row : selectedTrackIndices()) { if (checked) m_tracks[row].lockedFields.insert("track"); else m_tracks[row].lockedFields.remove("track"); }
    });
    connect(m_lockTrackTotal, &QToolButton::clicked, this, [=](bool checked) {
        m_lockTrackTotal->setText(checked ? "🔒" : "🔓");
        m_editTrackTotal->setReadOnly(checked);
        for (int row : selectedTrackIndices()) { if (checked) m_tracks[row].lockedFields.insert("trackTotal"); else m_tracks[row].lockedFields.remove("trackTotal"); }
    });

    addFieldRow("Album Artist:", m_editAlbumArtist, m_chkWAlbumArtist, m_lockAlbumArtist, "albumArtist");

    // Disc layout
    QHBoxLayout* discLay = new QHBoxLayout();
    m_editDisc = new QLineEdit(rightContainer);
    m_editDiscTotal = new QLineEdit(rightContainer);
    m_editDiscTotal->setPlaceholderText("Total");

    m_lockDisc = new QToolButton(rightContainer);
    m_lockDisc->setText("🔓");
    m_lockDisc->setCheckable(true);
    m_lockDisc->setToolTip("Lock this field to prevent accidental changes or scraping overwrites");
    m_lockDisc->setStyleSheet("QToolButton { border: none; background: transparent; font-size: 16px; }");

    m_lockDiscTotal = new QToolButton(rightContainer);
    m_lockDiscTotal->setText("🔓");
    m_lockDiscTotal->setCheckable(true);
    m_lockDiscTotal->setToolTip("Lock this field to prevent accidental changes or scraping overwrites");
    m_lockDiscTotal->setStyleSheet("QToolButton { border: none; background: transparent; font-size: 16px; }");

    m_chkWDisc = new QCheckBox(rightContainer);
    m_chkWDiscTotal = new QCheckBox(rightContainer);
    discLay->addWidget(m_editDisc, 2);
    discLay->addWidget(m_lockDisc);
    discLay->addWidget(m_chkWDisc);
    discLay->addWidget(m_editDiscTotal, 1);
    discLay->addWidget(m_lockDiscTotal);
    discLay->addWidget(m_chkWDiscTotal);
    form->addRow("Disc # / Total:", discLay);

    connect(m_editDisc, &QLineEdit::textEdited, this, [=]() { m_chkWDisc->setChecked(true); onFieldEdited(); });
    connect(m_editDiscTotal, &QLineEdit::textEdited, this, [=]() { m_chkWDiscTotal->setChecked(true); onFieldEdited(); });

    connect(m_lockDisc, &QToolButton::clicked, this, [=](bool checked) {
        m_lockDisc->setText(checked ? "🔒" : "🔓");
        m_editDisc->setReadOnly(checked);
        for (int row : selectedTrackIndices()) { if (checked) m_tracks[row].lockedFields.insert("disc"); else m_tracks[row].lockedFields.remove("disc"); }
    });
    connect(m_lockDiscTotal, &QToolButton::clicked, this, [=](bool checked) {
        m_lockDiscTotal->setText(checked ? "🔒" : "🔓");
        m_editDiscTotal->setReadOnly(checked);
        for (int row : selectedTrackIndices()) { if (checked) m_tracks[row].lockedFields.insert("discTotal"); else m_tracks[row].lockedFields.remove("discTotal"); }
    });

    addFieldRow("Composer:", m_editComposer, m_chkWComposer, m_lockComposer, "composer");
    addFieldRow("BPM:", m_editBpm, m_chkBpm, m_lockBpm, "bpm");
    addFieldRow("Comment:", m_editComment, m_chkWComment, m_lockComment, "comment");

    // Lyrics row
    QWidget* labelWidget = new QWidget(rightContainer);
    QHBoxLayout* lyricsLabelLay = new QHBoxLayout(labelWidget);
    lyricsLabelLay->setContentsMargins(0, 0, 0, 0);
    lyricsLabelLay->setSpacing(4);
    lyricsLabelLay->addWidget(new QLabel("Lyrics:", labelWidget));
    QPushButton* btnFetchLyrics = new QPushButton("Fetch", labelWidget);
    btnFetchLyrics->setStyleSheet("background-color: #89b4fa; color: #11111b; font-weight: bold; border-radius: 3px; padding: 2px 4px; font-size: 10px;");
    btnFetchLyrics->setToolTip("Fetch lyrics from online databases");
    lyricsLabelLay->addWidget(btnFetchLyrics);
    lyricsLabelLay->addStretch();

    QHBoxLayout* lyricsLay = new QHBoxLayout();
    m_editLyrics = new QPlainTextEdit(rightContainer);
    m_editLyrics->setMaximumHeight(80);
    m_editLyrics->setStyleSheet("QPlainTextEdit { background-color: #1e1e2e; color: #cdd6f4; border: 1px solid #313244; border-radius: 4px; }");
    
    m_lockLyrics = new QToolButton(rightContainer);
    m_lockLyrics->setText("🔓");
    m_lockLyrics->setCheckable(true);
    m_lockLyrics->setToolTip("Lock this field to prevent accidental changes or scraping overwrites");
    m_lockLyrics->setStyleSheet("QToolButton { border: none; background: transparent; font-size: 16px; }");

    m_chkWLyrics = new QCheckBox(rightContainer);
    m_chkWLyrics->setToolTip("Write in bulk to all selected files");
    lyricsLay->addWidget(m_editLyrics, 1);
    lyricsLay->addWidget(m_lockLyrics);
    lyricsLay->addWidget(m_chkWLyrics);
    form->addRow(labelWidget, lyricsLay);

    connect(m_editLyrics, &QPlainTextEdit::textChanged, this, [=]() {
        m_chkWLyrics->setChecked(true);
        onFieldEdited();
    });
    connect(btnFetchLyrics, &QPushButton::clicked, this, &TagEditorWidget::onFetchLyricsClicked);
    connect(m_lockLyrics, &QToolButton::clicked, this, [=](bool checked) {
        m_lockLyrics->setText(checked ? "🔒" : "🔓");
        m_editLyrics->setReadOnly(checked);
        btnFetchLyrics->setEnabled(!checked);
        for (int row : selectedTrackIndices()) { if (checked) m_tracks[row].lockedFields.insert("lyrics"); else m_tracks[row].lockedFields.remove("lyrics"); }
    });

    // Compilation checkbox
    QHBoxLayout* compLay = new QHBoxLayout();
    m_chkCompilation = new QCheckBox(rightContainer);
    
    m_lockCompilation = new QToolButton(rightContainer);
    m_lockCompilation->setText("🔓");
    m_lockCompilation->setCheckable(true);
    m_lockCompilation->setToolTip("Lock this field to prevent accidental changes or scraping overwrites");
    m_lockCompilation->setStyleSheet("QToolButton { border: none; background: transparent; font-size: 16px; }");

    m_chkWCompilation = new QCheckBox(rightContainer);
    compLay->addWidget(m_chkCompilation);
    compLay->addWidget(m_lockCompilation);
    compLay->addStretch();
    compLay->addWidget(m_chkWCompilation);
    form->addRow("Compilation:", compLay);
    connect(m_chkCompilation, &QCheckBox::checkStateChanged, this, [=]() { m_chkWCompilation->setChecked(true); onFieldEdited(); });
    connect(m_lockCompilation, &QToolButton::clicked, this, [=](bool checked) {
        m_lockCompilation->setText(checked ? "🔒" : "🔓");
        m_chkCompilation->setEnabled(!checked);
        for (int row : selectedTrackIndices()) { if (checked) m_tracks[row].lockedFields.insert("compilation"); else m_tracks[row].lockedFields.remove("compilation"); }
    });

    rightLayout->addLayout(form);

    // Group 3: Cover Art Box
    QGroupBox* artGroup = new QGroupBox("Cover Artwork", rightContainer);
    QVBoxLayout* artLayout = new QVBoxLayout(artGroup);
    artLayout->setSpacing(6);

    m_lblArtworkPreview = new QLabel("No Artwork", artGroup);
    m_lblArtworkPreview->setAlignment(Qt::AlignCenter);
    m_lblArtworkPreview->setStyleSheet("background-color: #11111b; border: 1px solid #313244; border-radius: 4px; min-height: 120px; color: #6c7086;");
    artLayout->addWidget(m_lblArtworkPreview);

    QHBoxLayout* artBtns = new QHBoxLayout();
    m_btnBrowseArtwork = new QPushButton("Browse...", artGroup);
    m_btnPasteArtwork = new QPushButton("Paste", artGroup);
    QPushButton* btnExtractArtwork = new QPushButton("Extract", artGroup);
    btnExtractArtwork->setToolTip("Extract embedded artwork to file");
    connect(btnExtractArtwork, &QPushButton::clicked, this, &TagEditorWidget::onExtractArtwork);
    
    m_btnOptimizeArtwork = new QPushButton("Optimize", artGroup);
    m_btnOptimizeArtwork->setToolTip("Optimize cover artwork size & format");
    connect(m_btnOptimizeArtwork, &QPushButton::clicked, this, &TagEditorWidget::onOptimizeArtwork);
    
    m_btnDeleteArtwork = new QPushButton("Clear", artGroup);
    
    m_lockArtwork = new QToolButton(artGroup);
    m_lockArtwork->setText("🔓");
    m_lockArtwork->setCheckable(true);
    m_lockArtwork->setToolTip("Lock cover artwork to prevent accidental changes or scraping overwrites");
    m_lockArtwork->setStyleSheet("QToolButton { border: none; background: transparent; font-size: 16px; }");

    m_chkWArtwork = new QCheckBox(artGroup);
    m_chkWArtwork->setToolTip("Apply artwork to all selected tracks");

    artBtns->addWidget(m_btnBrowseArtwork);
    artBtns->addWidget(m_btnPasteArtwork);
    artBtns->addWidget(btnExtractArtwork);
    artBtns->addWidget(m_btnOptimizeArtwork);
    artBtns->addWidget(m_btnDeleteArtwork);
    artBtns->addWidget(m_lockArtwork);
    artBtns->addWidget(m_chkWArtwork);
    artLayout->addLayout(artBtns);

    connect(m_lockArtwork, &QToolButton::clicked, this, [=](bool checked) {
        m_lockArtwork->setText(checked ? "🔒" : "🔓");
        m_btnBrowseArtwork->setEnabled(!checked);
        m_btnPasteArtwork->setEnabled(!checked);
        m_btnOptimizeArtwork->setEnabled(!checked);
        m_btnDeleteArtwork->setEnabled(!checked);
        for (int row : selectedTrackIndices()) { if (checked) m_tracks[row].lockedFields.insert("artwork"); else m_tracks[row].lockedFields.remove("artwork"); }
    });

    rightLayout->addWidget(artGroup);

    // Group 4: Custom Tags Box
    QGroupBox* customGroup = new QGroupBox("Custom Tags", rightContainer);
    QVBoxLayout* customLayout = new QVBoxLayout(customGroup);
    customLayout->setSpacing(6);

    m_tableCustomTags = new QTableWidget(customGroup);
    m_tableCustomTags->setColumnCount(2);
    m_tableCustomTags->setHorizontalHeaderLabels({"Tag Name", "Value"});
    m_tableCustomTags->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_tableCustomTags->setStyleSheet("QTableWidget { background-color: #11111b; border: 1px solid #313244; color: #cdd6f4; gridline-color: #313244; }"
                                     "QHeaderView::section { background-color: #181825; color: #cdd6f4; border: 1px solid #313244; }");
    m_tableCustomTags->setFixedHeight(150);
    customLayout->addWidget(m_tableCustomTags);

    QHBoxLayout* customBtns = new QHBoxLayout();
    m_btnAddCustomTag = new QPushButton("+ Add Tag", customGroup);
    m_btnRemoveCustomTag = new QPushButton("- Remove Tag", customGroup);
    customBtns->addWidget(m_btnAddCustomTag);
    customBtns->addWidget(m_btnRemoveCustomTag);
    customLayout->addLayout(customBtns);

    rightLayout->addWidget(customGroup);
    rightLayout->addStretch();

    scrollArea->setWidget(rightContainer);

    m_rightTabs = new QTabWidget(this);
    m_rightTabs->addTab(scrollArea, "🏷️ Tags");

    QWidget* renameTab = new QWidget(m_rightTabs);
    setupRenameTab(renameTab);
    m_rightTabs->addTab(renameTab, "📝 Rename");

    QWidget* genTab = new QWidget(m_rightTabs);
    setupGenerateTab(genTab);
    m_rightTabs->addTab(genTab, "⚡ Generate");

    QWidget* transformTab = new QWidget(m_rightTabs);
    setupTransformTab(transformTab);
    m_rightTabs->addTab(transformTab, "🛠️ Transform");

    splitter->addWidget(m_rightTabs);

    splitter->setStretchFactor(0, 6);
    splitter->setStretchFactor(1, 4);
    mainLayout->addWidget(splitter);

    // 3. Action buttons + Async Progress Bar
    QHBoxLayout* bottomLayout = new QHBoxLayout();
    m_btnApply = new QPushButton("Apply to Selection", this);
    m_btnApply->setStyleSheet("QPushButton { background-color: #89b4fa; color: #11111b; font-weight: bold; }"
                              "QPushButton:hover { background-color: #b4befe; }");
    m_btnSave = new QPushButton("Save All Modified (Ctrl+S)", this);
    m_btnSave->setStyleSheet("QPushButton { background-color: #a6e3a1; color: #11111b; font-weight: bold; }"
                             "QPushButton:hover { background-color: #94e2d5; }");

    m_progressWidget = new QWidget(this);
    QHBoxLayout* progLay = new QHBoxLayout(m_progressWidget);
    progLay->setContentsMargins(8, 0, 0, 0);
    progLay->setSpacing(6);
    m_lblProgress = new QLabel("", m_progressWidget);
    m_lblProgress->setStyleSheet("color: #89b4fa; font-size: 12px;");
    m_progressBar = new QProgressBar(m_progressWidget);
    m_progressBar->setFixedWidth(200);
    m_progressBar->setFixedHeight(18);
    m_progressBar->setTextVisible(true);
    m_progressBar->setStyleSheet(
        "QProgressBar { background-color: #11111b; color: #cdd6f4; border: 1px solid #313244; border-radius: 4px; text-align: center; font-size: 11px; }"
        "QProgressBar::chunk { background-color: #89b4fa; border-radius: 3px; }");
    m_btnCancelTask = new QPushButton("Cancel", m_progressWidget);
    m_btnCancelTask->setStyleSheet("QPushButton { background-color: #f38ba8; color: #11111b; font-weight: bold; padding: 3px 10px; }"
                                   "QPushButton:hover { background-color: #eba0ac; }");
    progLay->addWidget(m_lblProgress);
    progLay->addWidget(m_progressBar);
    progLay->addWidget(m_btnCancelTask);
    m_progressWidget->setVisible(false);

    bottomLayout->addWidget(m_btnApply);
    bottomLayout->addWidget(m_btnSave);
    bottomLayout->addStretch();
    bottomLayout->addWidget(m_progressWidget);
    mainLayout->addLayout(bottomLayout);

    connect(m_btnCancelTask, &QPushButton::clicked, this, &TagEditorWidget::cancelCurrentOperation);

    // Connections
    m_treeFiles->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_treeFiles, &QTreeWidget::customContextMenuRequested, this, &TagEditorWidget::onTableContextMenuRequested);
    connect(m_treeFiles, &QTreeWidget::itemSelectionChanged, this, &TagEditorWidget::onTableSelectionChanged);
    connect(m_treeFiles, &QTreeWidget::itemClicked, this, &TagEditorWidget::onTreeItemClicked);
    connect(m_treeFiles, &QTreeWidget::itemDoubleClicked, this, &TagEditorWidget::onTreeItemDoubleClicked);
    connect(m_treeFiles, &QTreeWidget::itemChanged, this, &TagEditorWidget::onTreeItemChanged);
    connect(m_treeFiles, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem* item) {
        QString folderPath = item->data(0, Qt::UserRole + 1).toString();
        if (!folderPath.isEmpty()) m_collapsedFolders.insert(folderPath);
    });
    connect(m_treeFiles, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* item) {
        QString folderPath = item->data(0, Qt::UserRole + 1).toString();
        if (!folderPath.isEmpty()) m_collapsedFolders.remove(folderPath);
    });

    connect(m_rightTabs, &QTabWidget::currentChanged, this, [this](int idx) {
        if (idx == 1) updateRenamePreview();
        else if (idx == 2) updateGeneratePreview();
    });

    connect(m_btnBrowseArtwork, &QPushButton::clicked, this, &TagEditorWidget::onBrowseArtwork);
    connect(m_btnPasteArtwork, &QPushButton::clicked, this, &TagEditorWidget::onPasteArtwork);
    connect(m_btnDeleteArtwork, &QPushButton::clicked, this, &TagEditorWidget::onDeleteArtwork);
    connect(m_btnAddCustomTag, &QPushButton::clicked, this, &TagEditorWidget::onAddCustomTag);
    connect(m_btnRemoveCustomTag, &QPushButton::clicked, this, &TagEditorWidget::onRemoveCustomTag);
    connect(m_tableCustomTags, &QTableWidget::itemChanged, this, &TagEditorWidget::onCustomTagCellChanged);

    connect(actAutoTag, &QAction::triggered, this, &TagEditorWidget::onAutoTagFromFilename);
    connect(actRename, &QAction::triggered, this, &TagEditorWidget::onRenameFromTags);
    connect(actTrackWizard, &QAction::triggered, this, &TagEditorWidget::onTrackNumberWizard);
    connect(actCase, &QAction::triggered, this, &TagEditorWidget::onCaseConversion);
    connect(actScrape, &QAction::triggered, this, &TagEditorWidget::onOnlineScrape);

    connect(m_btnApply, &QPushButton::clicked, this, &TagEditorWidget::onApplyClicked);
    connect(m_btnSave, &QPushButton::clicked, this, &TagEditorWidget::onSaveClicked);
}

void TagEditorWidget::cancelCurrentOperation() {
    m_cancelRequested.store(true);
    if (m_lblProgress && m_isBusy) {
        m_lblProgress->setText("Cancelling...");
    }
}

void TagEditorWidget::setBusyUi(bool busy, const QString& label, int maxVal) {
    m_isBusy = busy;
    if (m_progressWidget) m_progressWidget->setVisible(busy);
    if (m_lblProgress) m_lblProgress->setText(label);
    if (m_progressBar) {
        m_progressBar->setRange(0, maxVal);
        m_progressBar->setValue(0);
    }
    if (m_btnApply) m_btnApply->setEnabled(!busy);
    if (m_btnSave) m_btnSave->setEnabled(!busy);
    emit busyStateChanged(busy);
}

void TagEditorWidget::loadPaths(const QStringList& paths, bool append) {
    if (m_isBusy) {
        emit statusChanged("Please wait for the current operation to finish (or click Cancel).");
        return;
    }
    if (paths.isEmpty()) return;
    startAsyncLoad(paths, append);
}

void TagEditorWidget::startAsyncLoad(const QStringList& paths, bool append) {
    if (!append) {
        m_tracks.clear();
        m_undoStack.clear();
        m_redoStack.clear();
        m_collapsedFolders.clear();
        populateTable();
        updateFormFromSelection();
    }

    QSet<QString> existingPaths;
    for (const auto& t : m_tracks) existingPaths.insert(t.currentPath);
    bool recursive = m_recursiveScan;

    m_cancelRequested.store(false);
    setBusyUi(true, "Scanning folders...", 0);

    QPointer<TagEditorWidget> guard(this);
    m_workerThread = QThread::create([this, guard, paths, existingPaths, recursive]() {
        QStringList nameFilters;
        for (const QString& ext : TagLibBackend::supportedExtensions()) {
            nameFilters << ("*." + ext);
        }

        QStringList finalFiles;
        for (const QString& path : paths) {
            if (m_cancelRequested.load()) break;
            QFileInfo info(path);
            if (!info.exists()) continue;
            if (info.isDir()) {
                QDirIterator::IteratorFlags flags = recursive
                    ? QDirIterator::Subdirectories
                    : QDirIterator::NoIteratorFlags;
                QDirIterator it(path, nameFilters, QDir::Files, flags);
                while (it.hasNext()) {
                    if (m_cancelRequested.load()) break;
                    finalFiles.append(it.next());
                }
            } else if (TagLibBackend::isSupportedAudioFile(path)) {
                finalFiles.append(info.absoluteFilePath());
            }
        }

        finalFiles.removeDuplicates();
        finalFiles.sort();

        QStringList toRead;
        for (const QString& p : finalFiles) {
            if (!existingPaths.contains(p)) toRead.append(p);
        }

        const int total = toRead.size();
        if (guard) {
            QMetaObject::invokeMethod(guard, [this, total]() {
                if (m_progressBar) m_progressBar->setRange(0, qMax(1, total));
                if (m_lblProgress) m_lblProgress->setText(QString("Loading 0 / %1...").arg(total));
            }, Qt::QueuedConnection);
        }

        QList<TrackEditInfo> loaded;
        loaded.reserve(total);
        int count = 0;
        for (const QString& path : toRead) {
            if (m_cancelRequested.load()) break;
            TrackEditInfo info;
            info.originalPath = path;
            info.currentPath = path;
            if (!TagLibBackend::readMetadata(path, info.metadata, &info.coverData, &info.coverMimeType)) {
                info.metadata = MetadataExtractor::extract(path);
            }
            loaded.append(std::move(info));
            count++;

            if (guard && (count % 5 == 0 || count == total)) {
                QString fname = QFileInfo(path).fileName();
                QMetaObject::invokeMethod(guard, [this, count, total, fname]() {
                    if (m_progressBar) m_progressBar->setValue(count);
                    if (m_lblProgress) m_lblProgress->setText(QString("Loading %1/%2: %3").arg(count).arg(total).arg(fname));
                }, Qt::QueuedConnection);
            }
        }

        bool cancelled = m_cancelRequested.load();
        if (guard) {
            QMetaObject::invokeMethod(guard, [this, loaded = std::move(loaded), cancelled]() mutable {
                for (auto& t : loaded) {
                    m_tracks.append(std::move(t));
                }
                setBusyUi(false);
                populateTable();
                updateFormFromSelection();
                if (cancelled) {
                    emit statusChanged(QString("Loading cancelled (%1 tracks loaded).").arg(m_tracks.size()));
                }
            }, Qt::QueuedConnection);
        }
    });

    connect(m_workerThread, &QThread::finished, this, [this]() {
        if (m_workerThread) {
            m_workerThread->deleteLater();
            m_workerThread = nullptr;
        }
    });
    m_workerThread->start();
}

void TagEditorWidget::clearTracks() {
    m_tracks.clear();
    m_undoStack.clear();
    m_redoStack.clear();
    m_collapsedFolders.clear();
    populateTable();
    updateFormFromSelection();
}

bool TagEditorWidget::hasUnsavedChanges() const {
    return modifiedCount() > 0;
}

int TagEditorWidget::modifiedCount() const {
    int count = 0;
    for (const auto& t : m_tracks) {
        if (t.isModified) count++;
    }
    return count;
}

QSet<int> TagEditorWidget::selectedTrackIndices() const {
    QSet<int> indices;
    if (!m_treeFiles) return indices;
    for (QTreeWidgetItem* item : m_treeFiles->selectedItems()) {
        int idx = item->data(0, Qt::UserRole).toInt();
        if (idx >= 0 && idx < m_tracks.size()) {
            indices.insert(idx);
        } else {
            // Folder header item: include all visible child tracks
            for (int c = 0; c < item->childCount(); ++c) {
                QTreeWidgetItem* child = item->child(c);
                if (!child->isHidden()) {
                    int cIdx = child->data(0, Qt::UserRole).toInt();
                    if (cIdx >= 0 && cIdx < m_tracks.size()) indices.insert(cIdx);
                }
            }
        }
    }
    return indices;
}

QList<int> TagEditorWidget::selectedTrackIndicesSorted() const {
    QList<int> list = selectedTrackIndices().values();
    std::sort(list.begin(), list.end());
    return list;
}

QString TagEditorWidget::currentSelectedFilePath() const {
    int idx = currentSelectedTrackIndex();
    if (idx >= 0 && idx < m_tracks.size()) {
        return m_tracks[idx].currentPath;
    }
    return QString();
}

int TagEditorWidget::currentSelectedTrackIndex() const {
    QList<int> sorted = selectedTrackIndicesSorted();
    return sorted.isEmpty() ? -1 : sorted.first();
}

void TagEditorWidget::selectTrackIndex(int trackIdx) {
    if (!m_treeFiles || trackIdx < 0 || trackIdx >= m_tracks.size()) return;
    m_treeFiles->clearSelection();
    QTreeWidgetItemIterator it(m_treeFiles);
    while (*it) {
        if ((*it)->data(0, Qt::UserRole).toInt() == trackIdx) {
            if ((*it)->parent()) (*it)->parent()->setExpanded(true);
            (*it)->setSelected(true);
            m_treeFiles->setCurrentItem(*it);
            m_treeFiles->scrollToItem(*it);
            break;
        }
        ++it;
    }
}

void TagEditorWidget::selectAllTracks() {
    if (!m_treeFiles) return;
    m_treeFiles->blockSignals(true);
    QTreeWidgetItemIterator it(m_treeFiles);
    while (*it) {
        if (!(*it)->isHidden() && (*it)->data(0, Qt::UserRole).toInt() >= 0) {
            (*it)->setSelected(true);
        }
        ++it;
    }
    m_treeFiles->blockSignals(false);
    updateFormFromSelection();
}

void TagEditorWidget::setGroupByFolder(bool grouped) {
    if (m_groupByFolder == grouped) return;
    m_groupByFolder = grouped;
    populateTable();
    updateFormFromSelection();
}

void TagEditorWidget::expandAllFolders() {
    m_collapsedFolders.clear();
    if (m_treeFiles) m_treeFiles->expandAll();
}

void TagEditorWidget::collapseAllFolders() {
    if (!m_treeFiles) return;
    for (int i = 0; i < m_treeFiles->topLevelItemCount(); ++i) {
        QTreeWidgetItem* top = m_treeFiles->topLevelItem(i);
        QString folderPath = top->data(0, Qt::UserRole + 1).toString();
        if (!folderPath.isEmpty()) m_collapsedFolders.insert(folderPath);
    }
    m_treeFiles->collapseAll();
}

void TagEditorWidget::setActiveTab(int index) {
    if (m_rightTabs && index >= 0 && index < m_rightTabs->count()) {
        m_rightTabs->setCurrentIndex(index);
    }
}

void TagEditorWidget::filterTracks(const QString& query) {
    m_currentFilter = query.trimmed().toLower();
    applyFiltersToTree();
}

void TagEditorWidget::setAuditFilter(AuditFilter filter) {
    m_auditFilter = filter;
    applyFiltersToTree();
}

void TagEditorWidget::applyFiltersToTree() {
    if (!m_treeFiles) return;

    // Precompute folder-level audit sets if needed
    QSet<QString> inconsistentDirs;
    QSet<int> duplicateTrackIndices;

    bool needFolderAudit = (m_auditFilter == AuditFilter::AnyIssue ||
                            m_auditFilter == AuditFilter::InconsistentFolder ||
                            m_auditFilter == AuditFilter::DuplicateTrackNum);

    if (needFolderAudit) {
        QMap<QString, QSet<QString>> dirAlbums;
        QMap<QString, QSet<QString>> dirYears;
        QMap<QString, QSet<QString>> dirAlbumArtists;
        QMap<QString, QMap<QString, QList<int>>> dirTrackNums;

        for (int i = 0; i < m_tracks.size(); ++i) {
            const TrackEditInfo& t = m_tracks[i];
            QString dir = QFileInfo(t.currentPath).absolutePath();
            if (!t.metadata.album.trimmed().isEmpty()) dirAlbums[dir].insert(t.metadata.album.trimmed().toLower());
            if (!t.metadata.year.trimmed().isEmpty()) dirYears[dir].insert(t.metadata.year.trimmed());
            if (!t.metadata.albumArtist.trimmed().isEmpty()) dirAlbumArtists[dir].insert(t.metadata.albumArtist.trimmed().toLower());

            QString trk = t.metadata.track.trimmed();
            if (!trk.isEmpty()) {
                bool ok = false;
                int tn = trk.toInt(&ok);
                QString normTrack = ok ? QString::number(tn) : trk;
                QString normDisc = t.metadata.discNumber.trimmed();
                dirTrackNums[dir][normDisc + "#" + normTrack].append(i);
            }
        }

        for (auto it = dirAlbums.constBegin(); it != dirAlbums.constEnd(); ++it) {
            if (it.value().size() > 1) inconsistentDirs.insert(it.key());
        }
        for (auto it = dirYears.constBegin(); it != dirYears.constEnd(); ++it) {
            if (it.value().size() > 1) inconsistentDirs.insert(it.key());
        }
        for (auto it = dirAlbumArtists.constBegin(); it != dirAlbumArtists.constEnd(); ++it) {
            if (it.value().size() > 1) inconsistentDirs.insert(it.key());
        }
        for (auto dit = dirTrackNums.constBegin(); dit != dirTrackNums.constEnd(); ++dit) {
            for (auto tit = dit.value().constBegin(); tit != dit.value().constEnd(); ++tit) {
                if (tit.value().size() > 1) {
                    for (int idx : tit.value()) duplicateTrackIndices.insert(idx);
                }
            }
        }
    }

    auto matchesAudit = [&](int idx) -> bool {
        if (m_auditFilter == AuditFilter::None) return true;
        const TrackEditInfo& t = m_tracks[idx];
        bool missingArt = t.coverData.isEmpty();
        bool oversizedArt = t.coverData.size() > (1024 * 1024);
        bool missingAA = t.metadata.albumArtist.trimmed().isEmpty();
        bool missingYear = t.metadata.year.trimmed().isEmpty();
        bool missingType = t.metadata.albumType.trimmed().isEmpty();
        bool inconsistent = inconsistentDirs.contains(QFileInfo(t.currentPath).absolutePath());
        bool dupTrack = duplicateTrackIndices.contains(idx);

        switch (m_auditFilter) {
            case AuditFilter::None: return true;
            case AuditFilter::AnyIssue:
                return missingArt || oversizedArt || missingAA || missingYear || missingType || inconsistent || dupTrack;
            case AuditFilter::MissingArtwork: return missingArt;
            case AuditFilter::OversizedArtwork: return oversizedArt;
            case AuditFilter::MissingAlbumArtist: return missingAA;
            case AuditFilter::MissingYear: return missingYear;
            case AuditFilter::MissingAlbumType: return missingType;
            case AuditFilter::InconsistentFolder: return inconsistent;
            case AuditFilter::DuplicateTrackNum: return dupTrack;
            case AuditFilter::ModifiedOnly: return t.isModified;
        }
        return true;
    };

    auto matchesText = [&](int idx) -> bool {
        if (m_currentFilter.isEmpty()) return true;
        const TrackEditInfo& t = m_tracks[idx];
        QFileInfo fi(t.currentPath);
        QString haystack = (fi.fileName() + " " +
                            fi.dir().dirName() + " " +
                            t.metadata.title + " " +
                            t.metadata.artist + " " +
                            t.metadata.album + " " +
                            t.metadata.albumArtist + " " +
                            t.metadata.albumType + " " +
                            t.metadata.genre + " " +
                            t.metadata.year + " " +
                            t.metadata.extension).toLower();
        return haystack.contains(m_currentFilter);
    };

    int visibleTracks = 0;
    for (int i = 0; i < m_treeFiles->topLevelItemCount(); ++i) {
        QTreeWidgetItem* top = m_treeFiles->topLevelItem(i);
        int idx = top->data(0, Qt::UserRole).toInt();
        if (idx >= 0) {
            bool vis = matchesText(idx) && matchesAudit(idx);
            top->setHidden(!vis);
            if (vis) visibleTracks++;
        } else {
            int visibleChildren = 0;
            for (int c = 0; c < top->childCount(); ++c) {
                QTreeWidgetItem* child = top->child(c);
                int cIdx = child->data(0, Qt::UserRole).toInt();
                bool vis = (cIdx >= 0 && matchesText(cIdx) && matchesAudit(cIdx));
                child->setHidden(!vis);
                if (vis) {
                    visibleChildren++;
                    visibleTracks++;
                }
            }
            top->setHidden(visibleChildren == 0);
        }
    }

    if (m_auditFilter != AuditFilter::None || !m_currentFilter.isEmpty()) {
        emit statusChanged(QString("Showing %1 of %2 track(s) matching current filter.").arg(visibleTracks).arg(m_tracks.size()));
    }
}

void TagEditorWidget::onShowAuditSummary() {
    if (m_tracks.isEmpty()) {
        QMessageBox::information(this, "Library Audit", "No tracks are currently loaded.");
        return;
    }

    int missingArt = 0, oversizedArt = 0, missingAA = 0, missingYear = 0, missingType = 0;
    QMap<QString, QSet<QString>> dirAlbums, dirYears, dirAlbumArtists;
    QMap<QString, QMap<QString, int>> dirTrackCounts;

    for (const auto& t : m_tracks) {
        if (t.coverData.isEmpty()) missingArt++;
        if (t.coverData.size() > 1024 * 1024) oversizedArt++;
        if (t.metadata.albumArtist.trimmed().isEmpty()) missingAA++;
        if (t.metadata.year.trimmed().isEmpty()) missingYear++;
        if (t.metadata.albumType.trimmed().isEmpty()) missingType++;

        QString dir = QFileInfo(t.currentPath).absolutePath();
        if (!t.metadata.album.trimmed().isEmpty()) dirAlbums[dir].insert(t.metadata.album.trimmed().toLower());
        if (!t.metadata.year.trimmed().isEmpty()) dirYears[dir].insert(t.metadata.year.trimmed());
        if (!t.metadata.albumArtist.trimmed().isEmpty()) dirAlbumArtists[dir].insert(t.metadata.albumArtist.trimmed().toLower());

        QString trk = t.metadata.track.trimmed();
        if (!trk.isEmpty()) {
            bool ok = false;
            int tn = trk.toInt(&ok);
            QString key = t.metadata.discNumber.trimmed() + "#" + (ok ? QString::number(tn) : trk);
            dirTrackCounts[dir][key]++;
        }
    }

    QSet<QString> inconsistentDirs;
    for (auto it = dirAlbums.constBegin(); it != dirAlbums.constEnd(); ++it) if (it.value().size() > 1) inconsistentDirs.insert(it.key());
    for (auto it = dirYears.constBegin(); it != dirYears.constEnd(); ++it) if (it.value().size() > 1) inconsistentDirs.insert(it.key());
    for (auto it = dirAlbumArtists.constBegin(); it != dirAlbumArtists.constEnd(); ++it) if (it.value().size() > 1) inconsistentDirs.insert(it.key());

    int dupTrackCount = 0;
    for (auto dit = dirTrackCounts.constBegin(); dit != dirTrackCounts.constEnd(); ++dit) {
        for (auto tit = dit.value().constBegin(); tit != dit.value().constEnd(); ++tit) {
            if (tit.value() > 1) dupTrackCount += tit.value();
        }
    }

    QString summary = QString(
        "<b>Library Audit Summary (%1 tracks loaded)</b><br><br>"
        "• Missing Cover Art: <b>%2</b><br>"
        "• Oversized Artwork (&gt;1 MB): <b>%3</b><br>"
        "• Missing Album Artist: <b>%4</b><br>"
        "• Missing Year: <b>%5</b><br>"
        "• Missing Album Type (Honeycomb): <b>%6</b><br>"
        "• Folders with Inconsistent Album/Year/Album Artist: <b>%7</b><br>"
        "• Tracks with Duplicate Track # in Same Disc: <b>%8</b><br><br>"
        "<i>Tip: Use the Audit Filter dropdown in the top bar to isolate any of these issues.</i>"
    ).arg(m_tracks.size()).arg(missingArt).arg(oversizedArt).arg(missingAA)
     .arg(missingYear).arg(missingType).arg(inconsistentDirs.size()).arg(dupTrackCount);

    QMessageBox::information(this, "Library Audit Summary", summary);
}

bool TagEditorWidget::isTrackColumnLocked(int trackIdx, int column) const {
    if (trackIdx < 0 || trackIdx >= m_tracks.size()) return true;
    const auto& locked = m_tracks[trackIdx].lockedFields;
    switch (column) {
        case 1: return locked.contains("title");
        case 2: return locked.contains("artist");
        case 3: return locked.contains("album");
        case 4: return locked.contains("albumType");
        case 5: return locked.contains("track");
        case 6: return locked.contains("disc");
        case 7: return locked.contains("year");
        case 8: return locked.contains("genre");
        default: return true;
    }
}

void TagEditorWidget::onTreeItemChanged(QTreeWidgetItem* item, int column) {
    if (m_blockTreeUpdates || !item) return;
    int idx = item->data(0, Qt::UserRole).toInt();
    if (idx < 0 || idx >= m_tracks.size()) return;
    if (column < 1 || column > 8) return;

    QString newVal = item->text(column);
    TrackEditInfo& track = m_tracks[idx];

    auto getCurrentField = [&]() -> QString* {
        switch (column) {
            case 1: return &track.metadata.title;
            case 2: return &track.metadata.artist;
            case 3: return &track.metadata.album;
            case 4: return &track.metadata.albumType;
            case 5: return &track.metadata.track;
            case 6: return &track.metadata.discNumber;
            case 7: return &track.metadata.year;
            case 8: return &track.metadata.genre;
            default: return nullptr;
        }
    };

    QString* fieldPtr = getCurrentField();
    if (!fieldPtr || *fieldPtr == newVal) return;

    if (isTrackColumnLocked(idx, column)) {
        m_blockTreeUpdates = true;
        item->setText(column, *fieldPtr);
        m_blockTreeUpdates = false;
        emit statusChanged("Field is locked — unlock it in the Tags panel to edit.");
        return;
    }

    pushUndoState();
    *fieldPtr = newVal;
    track.isModified = true;

    m_blockTreeUpdates = true;
    for (int col = 0; col < 11; ++col) {
        QFont f = item->font(col);
        f.setItalic(true);
        item->setFont(col, f);
        item->setForeground(col, QBrush(QColor(166, 227, 161)));
    }
    m_blockTreeUpdates = false;

    updateStatusLabel();
    updateFormFromSelection();
    if (m_rightTabs && m_rightTabs->currentIndex() == 1) updateRenamePreview();
}

void TagEditorWidget::onTreeItemClicked(QTreeWidgetItem* item, int /*column*/) {
    if (!item) return;
    int idx = item->data(0, Qt::UserRole).toInt();
    if (idx == -1) {
        // Clicked a folder header (e.g., CD1 / CD2): highlight all its tracks!
        m_treeFiles->blockSignals(true);
        bool ctrlHeld = (QApplication::keyboardModifiers() & Qt::ControlModifier) != 0;
        if (!ctrlHeld) {
            m_treeFiles->clearSelection();
            item->setSelected(true);
        }
        for (int c = 0; c < item->childCount(); ++c) {
            QTreeWidgetItem* child = item->child(c);
            if (!child->isHidden()) {
                child->setSelected(item->isSelected());
            }
        }
        m_treeFiles->blockSignals(false);
        updateFormFromSelection();
    }
}

void TagEditorWidget::onTreeItemDoubleClicked(QTreeWidgetItem* item, int /*column*/) {
    if (!item) return;
    int idx = item->data(0, Qt::UserRole).toInt();
    if (idx < 0 || idx >= m_tracks.size()) return;
    const TrackEditInfo& t = m_tracks[idx];
    QString label = t.metadata.title.isEmpty()
        ? QFileInfo(t.currentPath).fileName()
        : (t.metadata.artist.isEmpty() ? t.metadata.title : t.metadata.artist + " — " + t.metadata.title);
    emit trackDoubleClicked(t.currentPath, label);
}

void TagEditorWidget::onBatchCasingDialog() {
    QStringList paths;
    QSet<int> selectedRows = selectedTrackIndices();

    if (selectedRows.isEmpty()) {
        for (const auto& t : m_tracks) paths.append(t.currentPath);
    } else {
        for (int r : selectedRows) paths.append(m_tracks[r].currentPath);
    }
    if (paths.isEmpty()) return;

    MetadataCasingDialog dlg(paths, this);
    if (dlg.exec() == QDialog::Accepted) {
        QStringList reloadList;
        for (const auto& t : m_tracks) reloadList.append(t.currentPath);
        loadPaths(reloadList, false);
    }
}

void TagEditorWidget::loadFiles() {
    m_tracks.clear();
    appendPathsInternal(m_initialPaths);
}

void TagEditorWidget::appendPathsInternal(const QStringList& paths) {
    QStringList nameFilters;
    for (const QString& ext : TagLibBackend::supportedExtensions()) {
        nameFilters << ("*." + ext);
    }

    QSet<QString> existingPaths;
    for (const auto& t : m_tracks) existingPaths.insert(t.currentPath);

    QStringList finalFiles;
    for (const QString& path : paths) {
        QFileInfo info(path);
        if (!info.exists()) continue;
        if (info.isDir()) {
            QDirIterator::IteratorFlags flags = m_recursiveScan
                ? QDirIterator::Subdirectories
                : QDirIterator::NoIteratorFlags;
            QDirIterator it(path, nameFilters, QDir::Files, flags);
            while (it.hasNext()) {
                finalFiles.append(it.next());
            }
        } else if (TagLibBackend::isSupportedAudioFile(path)) {
            finalFiles.append(info.absoluteFilePath());
        }
    }

    finalFiles.removeDuplicates();
    finalFiles.sort();

    for (const QString& path : finalFiles) {
        if (existingPaths.contains(path)) continue;

        TrackEditInfo info;
        info.originalPath = path;
        info.currentPath = path;

        // Fast in-process reading of metadata + artwork via TagLib 2.x
        if (!TagLibBackend::readMetadata(path, info.metadata, &info.coverData, &info.coverMimeType)) {
            info.metadata = MetadataExtractor::extract(path);
        }

        m_tracks.append(info);
        existingPaths.insert(path);
    }

    updateStatusLabel();
}

void TagEditorWidget::updateStatusLabel() {
    int total = m_tracks.size();
    int mod = modifiedCount();
    QSet<QString> dirs;
    for (const auto& t : m_tracks) dirs.insert(QFileInfo(t.currentPath).absolutePath());

    QString msg;
    if (total == 0) {
        msg = "Drop audio files or open a folder to begin";
    } else if (mod > 0) {
        msg = QString("Loaded %1 track(s) in %2 folder(s)  •  %3 modified (unsaved)").arg(total).arg(dirs.size()).arg(mod);
    } else {
        msg = QString("Loaded %1 audio track(s) in %2 folder(s)").arg(total).arg(dirs.size());
    }
    if (m_lblStatus) m_lblStatus->setText(msg);
    emit statusChanged(msg);
    emit modifiedCountChanged(mod, total);
}

QString TagEditorWidget::computeCommonBaseDir() const {
    if (m_tracks.isEmpty()) return QString();
    QStringList commonParts = QFileInfo(m_tracks.first().currentPath).absolutePath().split('/', Qt::SkipEmptyParts);
    for (int i = 1; i < m_tracks.size(); ++i) {
        QStringList parts = QFileInfo(m_tracks[i].currentPath).absolutePath().split('/', Qt::SkipEmptyParts);
        int k = 0;
        while (k < commonParts.size() && k < parts.size() && commonParts[k] == parts[k]) ++k;
        commonParts = commonParts.mid(0, k);
    }
    if (commonParts.isEmpty()) return "/";
    return "/" + commonParts.join('/');
}

void TagEditorWidget::populateTable() {
    QSet<int> prevSelected = selectedTrackIndices();

    m_blockTreeUpdates = true;
    m_treeFiles->blockSignals(true);
    m_treeFiles->clear();

    auto populateTrackRow = [](QTreeWidgetItem* item, int trackIdx, const TrackEditInfo& track) {
        QFileInfo info(track.currentPath);
        item->setFlags(item->flags() | Qt::ItemIsEditable);
        item->setData(0, Qt::UserRole, trackIdx);
        item->setText(0, info.fileName());
        item->setToolTip(0, track.currentPath);
        item->setText(1, track.metadata.title);
        item->setText(2, track.metadata.artist);
        item->setText(3, track.metadata.album);
        item->setText(4, track.metadata.albumType);
        item->setText(5, track.metadata.track);
        item->setText(6, track.metadata.discNumber);
        item->setText(7, track.metadata.year);
        item->setText(8, track.metadata.genre);
        item->setText(9, info.suffix().toUpper());
        item->setText(10, track.metadata.durationStr);

        if (track.isModified) {
            for (int col = 0; col < 11; ++col) {
                QFont f = item->font(col);
                f.setItalic(true);
                item->setFont(col, f);
                item->setForeground(col, QBrush(QColor(166, 227, 161))); // Mocha green
            }
        }
    };

    if (!m_groupByFolder) {
        for (int i = 0; i < m_tracks.size(); ++i) {
            QTreeWidgetItem* item = new QTreeWidgetItem(m_treeFiles);
            populateTrackRow(item, i, m_tracks[i]);
            if (prevSelected.contains(i)) item->setSelected(true);
        }
    } else {
        // Preserve insertion order of folders while grouping tracks by directory
        QStringList folderOrder;
        QMap<QString, QList<int>> grouped;
        for (int i = 0; i < m_tracks.size(); ++i) {
            QString dirPath = QFileInfo(m_tracks[i].currentPath).absolutePath();
            if (!grouped.contains(dirPath)) folderOrder.append(dirPath);
            grouped[dirPath].append(i);
        }

        QString commonBase = computeCommonBaseDir();
        QDir baseDir(commonBase);

        for (const QString& dirPath : folderOrder) {
            const QList<int>& indices = grouped[dirPath];
            QTreeWidgetItem* groupItem = new QTreeWidgetItem(m_treeFiles);
            groupItem->setData(0, Qt::UserRole, -1); // Folder header sentinel
            groupItem->setData(0, Qt::UserRole + 1, dirPath);

            QString displayDir;
            if (folderOrder.size() == 1) {
                displayDir = QFileInfo(dirPath).fileName();
                if (displayDir.isEmpty()) displayDir = dirPath;
            } else {
                QString rel = baseDir.relativeFilePath(dirPath);
                if (rel == "." || rel.isEmpty()) {
                    displayDir = QFileInfo(dirPath).fileName();
                } else {
                    displayDir = rel;
                }
            }

            // Compute folder total duration & modified count
            qint64 totalMs = 0;
            int modInFolder = 0;
            for (int idx : indices) {
                totalMs += m_tracks[idx].metadata.durationMs;
                if (m_tracks[idx].isModified) modInFolder++;
            }
            int totalSecs = static_cast<int>(totalMs / 1000);
            QString durSummary = QString("%1:%2").arg(totalSecs / 60).arg(totalSecs % 60, 2, 10, QChar('0'));

            QString headerText = QString("📁 %1  (%2 track%3)")
                .arg(displayDir)
                .arg(indices.size())
                .arg(indices.size() == 1 ? "" : "s");
            if (modInFolder > 0) {
                headerText += QString("  •  %1 modified").arg(modInFolder);
            }

            groupItem->setText(0, headerText);
            groupItem->setToolTip(0, dirPath);
            groupItem->setText(10, durSummary);
            groupItem->setFirstColumnSpanned(false);

            QFont headerFont = groupItem->font(0);
            headerFont.setBold(true);
            for (int col = 0; col < 11; ++col) {
                groupItem->setFont(col, headerFont);
                groupItem->setBackground(col, QBrush(QColor(30, 30, 46))); // Subtle Catppuccin header band
                groupItem->setForeground(col, QBrush(QColor(137, 180, 250))); // Accent blue
            }

            for (int idx : indices) {
                QTreeWidgetItem* child = new QTreeWidgetItem(groupItem);
                populateTrackRow(child, idx, m_tracks[idx]);
                if (prevSelected.contains(idx)) child->setSelected(true);
            }

            groupItem->setExpanded(!m_collapsedFolders.contains(dirPath));
        }
    }

    m_treeFiles->blockSignals(false);
    m_blockTreeUpdates = false;
    if (!m_currentFilter.isEmpty() || m_auditFilter != AuditFilter::None) {
        applyFiltersToTree();
    }
    updateStatusLabel();

    if (m_rightTabs) {
        if (m_rightTabs->currentIndex() == 1) updateRenamePreview();
        else if (m_rightTabs->currentIndex() == 2) updateGeneratePreview();
    }
}

void TagEditorWidget::onTableSelectionChanged() {
    if (m_blockFormUpdates) return;
    updateFormFromSelection();
    if (m_rightTabs) {
        if (m_rightTabs->currentIndex() == 1) updateRenamePreview();
        else if (m_rightTabs->currentIndex() == 2) updateGeneratePreview();
    }
}

void TagEditorWidget::updateFormFromSelection() {
    QSet<int> selectedRows = selectedTrackIndices();

    m_blockFormUpdates = true;

    // Reset lock states of all UI lock buttons
    auto updateLockState = [&](QToolButton* lockBtn, QWidget* editWidget, const QString& fieldName) {
        if (!lockBtn || !editWidget) return;
        bool allLocked = !selectedRows.isEmpty();
        for (int row : selectedRows) {
            if (!m_tracks[row].lockedFields.contains(fieldName)) {
                allLocked = false;
                break;
            }
        }
        lockBtn->blockSignals(true);
        lockBtn->setChecked(allLocked);
        lockBtn->setText(allLocked ? "🔒" : "🔓");
        lockBtn->blockSignals(false);
        
        if (QLineEdit* le = qobject_cast<QLineEdit*>(editWidget)) {
            le->setReadOnly(allLocked);
        } else if (QComboBox* cb = qobject_cast<QComboBox*>(editWidget)) {
            cb->setEnabled(!allLocked);
        } else if (QPlainTextEdit* te = qobject_cast<QPlainTextEdit*>(editWidget)) {
            te->setReadOnly(allLocked);
        } else if (QCheckBox* ck = qobject_cast<QCheckBox*>(editWidget)) {
            ck->setEnabled(!allLocked);
        }
    };

    updateLockState(m_lockTitle, m_editTitle, "title");
    updateLockState(m_lockArtist, m_editArtist, "artist");
    updateLockState(m_lockAlbum, m_editAlbum, "album");
    updateLockState(m_lockAlbumType, m_editAlbumType, "albumType");
    if (m_btnMultiAlbumType && m_lockAlbumType) m_btnMultiAlbumType->setEnabled(!m_lockAlbumType->isChecked());
    updateLockState(m_lockGenre, m_editGenre, "genre");
    updateLockState(m_lockYear, m_editYear, "year");
    updateLockState(m_lockTrack, m_editTrack, "track");
    updateLockState(m_lockTrackTotal, m_editTrackTotal, "trackTotal");
    updateLockState(m_lockAlbumArtist, m_editAlbumArtist, "albumArtist");
    updateLockState(m_lockDisc, m_editDisc, "disc");
    updateLockState(m_lockDiscTotal, m_editDiscTotal, "discTotal");
    updateLockState(m_lockComposer, m_editComposer, "composer");
    updateLockState(m_lockBpm, m_editBpm, "bpm");
    updateLockState(m_lockComment, m_editComment, "comment");
    updateLockState(m_lockLyrics, m_editLyrics, "lyrics");
    updateLockState(m_lockCompilation, m_chkCompilation, "compilation");

    // For Artwork lock state
    {
        bool artworkLocked = !selectedRows.isEmpty();
        for (int row : selectedRows) {
            if (!m_tracks[row].lockedFields.contains("artwork")) {
                artworkLocked = false;
                break;
            }
        }
        if (m_lockArtwork) {
            m_lockArtwork->blockSignals(true);
            m_lockArtwork->setChecked(artworkLocked);
            m_lockArtwork->setText(artworkLocked ? "🔒" : "🔓");
            m_lockArtwork->blockSignals(false);
        }
        if (m_btnBrowseArtwork) m_btnBrowseArtwork->setEnabled(!artworkLocked);
        if (m_btnPasteArtwork) m_btnPasteArtwork->setEnabled(!artworkLocked);
        if (m_btnOptimizeArtwork) m_btnOptimizeArtwork->setEnabled(!artworkLocked);
        if (m_btnDeleteArtwork) m_btnDeleteArtwork->setEnabled(!artworkLocked);
    }

    // Reset checkboxes
    m_chkWTitle->setChecked(false);
    m_chkWArtist->setChecked(false);
    m_chkWAlbum->setChecked(false);
    m_chkWAlbumType->setChecked(false);
    m_chkWGenre->setChecked(false);
    m_chkWYear->setChecked(false);
    m_chkWTrack->setChecked(false);
    m_chkWTrackTotal->setChecked(false);
    m_chkWAlbumArtist->setChecked(false);
    m_chkWDisc->setChecked(false);
    m_chkWDiscTotal->setChecked(false);
    m_chkWComposer->setChecked(false);
    m_chkBpm->setChecked(false);
    m_chkWComment->setChecked(false);
    m_chkWLyrics->setChecked(false);
    m_chkWCompilation->setChecked(false);
    m_chkWArtwork->setChecked(false);

    if (selectedRows.isEmpty()) {
        // Clear all
        m_editTitle->clear();
        m_editArtist->clear();
        m_editAlbum->clear();
        m_editAlbumType->setCurrentText("");
        m_editGenre->setCurrentText("");
        m_editYear->clear();
        m_editTrack->clear();
        m_editTrackTotal->clear();
        m_editAlbumArtist->clear();
        m_editDisc->clear();
        m_editDiscTotal->clear();
        m_editComposer->clear();
        m_editBpm->clear();
        m_editComment->clear();
        m_editLyrics->clear();
        m_chkCompilation->setChecked(false);
        m_lblArtworkPreview->setText("No selection");
        m_lblArtworkPreview->setPixmap(QPixmap());
        
        m_blockFormUpdates = false;
        return;
    }

    if (selectedRows.size() == 1) {
        int idx = *selectedRows.begin();
        const TrackEditInfo& track = m_tracks[idx];

        m_editTitle->setText(track.metadata.title);
        m_editArtist->setText(track.metadata.artist);
        m_editAlbum->setText(track.metadata.album);
        m_editAlbumType->setCurrentText(track.metadata.albumType);
        m_editGenre->setCurrentText(track.metadata.genre);
        m_editYear->setText(track.metadata.year);
        m_editTrack->setText(track.metadata.track);
        m_editTrackTotal->setText(track.metadata.trackTotal);
        m_editAlbumArtist->setText(track.metadata.albumArtist);
        m_editDisc->setText(track.metadata.discNumber);
        m_editDiscTotal->setText(track.metadata.discTotal);
        m_editComposer->setText(track.metadata.composer);
        m_editBpm->setText(track.metadata.bpm);
        m_editComment->setText(track.metadata.comment);
        m_editLyrics->setPlainText(track.metadata.lyrics);
        m_chkCompilation->setChecked(track.metadata.compilation);

        m_currentArtworkData = track.coverData;
        m_currentArtworkMimeType = track.coverMimeType;
        m_currentArtworkChanged = false;

        QPixmap pix = loadArtworkPixmap(m_currentArtworkData, m_currentArtworkMimeType);
        if (!pix.isNull()) {
            m_lblArtworkPreview->setPixmap(pix.scaled(m_lblArtworkPreview->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        } else {
            m_lblArtworkPreview->setText("No Artwork");
            m_lblArtworkPreview->setPixmap(QPixmap());
        }

        // Hide checkboxes for single edit
        m_chkWTitle->setVisible(false);
        m_chkWArtist->setVisible(false);
        m_chkWAlbum->setVisible(false);
        m_chkWAlbumType->setVisible(false);
        m_chkWGenre->setVisible(false);
        m_chkWYear->setVisible(false);
        m_chkWTrack->setVisible(false);
        m_chkWTrackTotal->setVisible(false);
        m_chkWAlbumArtist->setVisible(false);
        m_chkWDisc->setVisible(false);
        m_chkWDiscTotal->setVisible(false);
        m_chkWComposer->setVisible(false);
        m_chkBpm->setVisible(false);
        m_chkWComment->setVisible(false);
        m_chkWLyrics->setVisible(false);
        m_chkWCompilation->setVisible(false);
        m_chkWArtwork->setVisible(false);

    } else {
        // Multi-select bulk edit mode: display common values
        m_chkWTitle->setVisible(true);
        m_chkWArtist->setVisible(true);
        m_chkWAlbum->setVisible(true);
        m_chkWAlbumType->setVisible(true);
        m_chkWGenre->setVisible(true);
        m_chkWYear->setVisible(true);
        m_chkWTrack->setVisible(true);
        m_chkWTrackTotal->setVisible(true);
        m_chkWAlbumArtist->setVisible(true);
        m_chkWDisc->setVisible(true);
        m_chkWDiscTotal->setVisible(true);
        m_chkWComposer->setVisible(true);
        m_chkBpm->setVisible(true);
        m_chkWComment->setVisible(true);
        m_chkWLyrics->setVisible(true);
        m_chkWCompilation->setVisible(true);
        m_chkWArtwork->setVisible(true);

        auto list = selectedRows.values();
        const TrackEditInfo& first = m_tracks[list.first()];
        
        QString title = first.metadata.title;
        QString artist = first.metadata.artist;
        QString album = first.metadata.album;
        QString albumType = first.metadata.albumType;
        QString genre = first.metadata.genre;
        QString year = first.metadata.year;
        QString trackNum = first.metadata.track;
        QString trackTotal = first.metadata.trackTotal;
        QString albumArtist = first.metadata.albumArtist;
        QString discNum = first.metadata.discNumber;
        QString discTotal = first.metadata.discTotal;
        QString composer = first.metadata.composer;
        QString bpm = first.metadata.bpm;
        QString comment = first.metadata.comment;
        QString lyrics = first.metadata.lyrics;
        bool compilation = first.metadata.compilation;
        QByteArray artwork = first.coverData;
        QString mime = first.coverMimeType;

        for (int i = 1; i < list.size(); ++i) {
            const TrackEditInfo& t = m_tracks[list[i]];
            if (t.metadata.title != title) title = "";
            if (t.metadata.artist != artist) artist = "";
            if (t.metadata.album != album) album = "";
            if (t.metadata.albumType != albumType) albumType = "";
            if (t.metadata.genre != genre) genre = "";
            if (t.metadata.year != year) year = "";
            if (t.metadata.track != trackNum) trackNum = "";
            if (t.metadata.trackTotal != trackTotal) trackTotal = "";
            if (t.metadata.albumArtist != albumArtist) albumArtist = "";
            if (t.metadata.discNumber != discNum) discNum = "";
            if (t.metadata.discTotal != discTotal) discTotal = "";
            if (t.metadata.composer != composer) composer = "";
            if (t.metadata.bpm != bpm) bpm = "";
            if (t.metadata.comment != comment) comment = "";
            if (t.metadata.lyrics != lyrics) lyrics = "";
            if (t.metadata.compilation != compilation) compilation = false;
            if (t.coverData != artwork) artwork = QByteArray();
        }

        m_editTitle->setText(title);
        m_editArtist->setText(artist);
        m_editAlbum->setText(album);
        m_editAlbumType->setCurrentText(albumType);
        m_editGenre->setCurrentText(genre);
        m_editYear->setText(year);
        m_editTrack->setText(trackNum);
        m_editTrackTotal->setText(trackTotal);
        m_editAlbumArtist->setText(albumArtist);
        m_editDisc->setText(discNum);
        m_editDiscTotal->setText(discTotal);
        m_editComposer->setText(composer);
        m_editBpm->setText(bpm);
        m_editComment->setText(comment);
        m_editLyrics->setPlainText(lyrics);
        m_chkCompilation->setChecked(compilation);

        m_editTitle->setPlaceholderText(title.isEmpty() ? "<Multiple Values>" : "");
        m_editArtist->setPlaceholderText(artist.isEmpty() ? "<Multiple Values>" : "");
        m_editAlbum->setPlaceholderText(album.isEmpty() ? "<Multiple Values>" : "");
        m_editAlbumType->lineEdit()->setPlaceholderText(albumType.isEmpty() ? "<Multiple Values>" : "");
        m_editGenre->lineEdit()->setPlaceholderText(genre.isEmpty() ? "<Multiple Values>" : "");
        m_editYear->setPlaceholderText(year.isEmpty() ? "<Multiple Values>" : "");
        m_editTrack->setPlaceholderText(trackNum.isEmpty() ? "<Multiple Values>" : "");
        m_editTrackTotal->setPlaceholderText(trackTotal.isEmpty() ? "<Multiple Values>" : "");
        m_editAlbumArtist->setPlaceholderText(albumArtist.isEmpty() ? "<Multiple Values>" : "");
        m_editDisc->setPlaceholderText(discNum.isEmpty() ? "<Multiple Values>" : "");
        m_editDiscTotal->setPlaceholderText(discTotal.isEmpty() ? "<Multiple Values>" : "");
        m_editComposer->setPlaceholderText(composer.isEmpty() ? "<Multiple Values>" : "");
        m_editBpm->setPlaceholderText(bpm.isEmpty() ? "<Multiple Values>" : "");
        m_editComment->setPlaceholderText(comment.isEmpty() ? "<Multiple Values>" : "");
        m_editLyrics->setPlaceholderText(lyrics.isEmpty() ? "<Multiple Values>" : "");

        m_currentArtworkData = artwork;
        m_currentArtworkMimeType = mime;
        m_currentArtworkChanged = false;

        QPixmap pix = loadArtworkPixmap(artwork, mime);
        if (!pix.isNull()) {
            m_lblArtworkPreview->setPixmap(pix.scaled(m_lblArtworkPreview->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        } else {
            m_lblArtworkPreview->setText("<Multiple Artwork / Empty>");
            m_lblArtworkPreview->setPixmap(QPixmap());
        }
    }

    populateCustomTagsTable(selectedRows);
    m_blockFormUpdates = false;
}

void TagEditorWidget::onFieldEdited() {
    // Auto-check bulk edit checkboxes when values change
}

QPixmap TagEditorWidget::loadArtworkPixmap(const QByteArray& data, const QString& mimeType) {
    Q_UNUSED(mimeType);
    if (data.isEmpty()) return QPixmap();
    QPixmap pix;
    if (pix.loadFromData(data)) {
        return pix;
    }
    return QPixmap();
}

void TagEditorWidget::onBrowseArtwork() {
    QString startDir = QDir::homePath();
    int idx = currentSelectedTrackIndex();
    if (idx >= 0 && idx < m_tracks.size()) {
        startDir = QFileInfo(m_tracks[idx].currentPath).absolutePath();
    }
    QString fileName = QFileDialog::getOpenFileName(this, "Select Cover Image File", startDir, "Images (*.png *.jpg *.jpeg *.bmp)");
    if (!fileName.isEmpty()) {
        QFile file(fileName);
        if (file.open(QIODevice::ReadOnly)) {
            pushUndoState();
            m_currentArtworkData = file.readAll();
            m_currentArtworkMimeType = fileName.endsWith(".png", Qt::CaseInsensitive) ? "image/png" : "image/jpeg";
            m_currentArtworkChanged = true;
            m_chkWArtwork->setChecked(true);
            
            QPixmap pix = loadArtworkPixmap(m_currentArtworkData, m_currentArtworkMimeType);
            m_lblArtworkPreview->setPixmap(pix.scaled(m_lblArtworkPreview->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        }
    }
}

void TagEditorWidget::onPasteArtwork() {
    const QClipboard* clipboard = QApplication::clipboard();
    const QMimeData* mimeData = clipboard->mimeData();
    if (mimeData->hasImage()) {
        QImage img = qvariant_cast<QImage>(mimeData->imageData());
        if (!img.isNull()) {
            pushUndoState();
            QBuffer buffer(&m_currentArtworkData);
            buffer.open(QIODevice::WriteOnly);
            img.save(&buffer, "JPG");
            m_currentArtworkMimeType = "image/jpeg";
            m_currentArtworkChanged = true;
            m_chkWArtwork->setChecked(true);
            
            QPixmap pix = QPixmap::fromImage(img);
            m_lblArtworkPreview->setPixmap(pix.scaled(m_lblArtworkPreview->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        }
    } else if (mimeData->hasUrls()) {
        QList<QUrl> urls = mimeData->urls();
        if (!urls.isEmpty()) {
            QString path = urls.first().toLocalFile();
            QFile file(path);
            if (file.open(QIODevice::ReadOnly)) {
                pushUndoState();
                m_currentArtworkData = file.readAll();
                m_currentArtworkMimeType = path.endsWith(".png", Qt::CaseInsensitive) ? "image/png" : "image/jpeg";
                m_currentArtworkChanged = true;
                m_chkWArtwork->setChecked(true);
                
                QPixmap pix = loadArtworkPixmap(m_currentArtworkData, m_currentArtworkMimeType);
                m_lblArtworkPreview->setPixmap(pix.scaled(m_lblArtworkPreview->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
            }
        }
    }
}

void TagEditorWidget::onDeleteArtwork() {
    pushUndoState();
    m_currentArtworkData.clear();
    m_currentArtworkMimeType.clear();
    m_currentArtworkChanged = true;
    m_chkWArtwork->setChecked(true);
    m_lblArtworkPreview->setText("No Artwork / Stripped");
    m_lblArtworkPreview->setPixmap(QPixmap());
}

void TagEditorWidget::onAutoTagFromFilename() {
    QSet<int> selectedRows = selectedTrackIndices();

    if (selectedRows.isEmpty()) {
        QMessageBox::warning(this, "No Selection", "Please select one or more tracks in the list to apply filename parsing.");
        return;
    }

    QDialog dlgPattern(this);
    dlgPattern.setWindowTitle("Parse Tags from Filename");
    QVBoxLayout* lay = new QVBoxLayout(&dlgPattern);
    
    lay->addWidget(new QLabel("Select or enter a filename parsing format pattern:", &dlgPattern));
    
    QHBoxLayout* comboLayout = new QHBoxLayout();
    
    QComboBox* combo = new QComboBox(&dlgPattern);
    combo->setEditable(true);
    
    QSettings settings("Amifiles", "Amifiles");
    QStringList presets = settings.value("autotag_presets").toStringList();
    if (presets.isEmpty()) {
        presets = {
            "%track% - %artist% - %title%",
            "%track% - %title%",
            "%artist% - %title%",
            "%artist% - %album% - %track% - %title%",
            "Disc %disc%/%track% - %title%",
            "%artist% - %album% - Disc %disc% - %track% - %title%"
        };
    }
    combo->addItems(presets);
    comboLayout->addWidget(combo, 1);
    
    QPushButton* btnAddPreset = new QPushButton("+", &dlgPattern);
    btnAddPreset->setToolTip("Save current pattern as preset");
    btnAddPreset->setFixedWidth(30);
    comboLayout->addWidget(btnAddPreset);
    
    QPushButton* btnDelPreset = new QPushButton("-", &dlgPattern);
    btnDelPreset->setToolTip("Delete selected preset");
    btnDelPreset->setFixedWidth(30);
    comboLayout->addWidget(btnDelPreset);
    
    lay->addLayout(comboLayout);
    
    connect(btnAddPreset, &QPushButton::clicked, [&]() {
        QString text = combo->currentText().trimmed();
        if (text.isEmpty()) return;
        
        int idx = combo->findText(text);
        if (idx == -1) {
            combo->addItem(text);
            combo->setCurrentText(text);
        }
        
        QStringList updated;
        for (int i = 0; i < combo->count(); ++i) {
            updated.append(combo->itemText(i));
        }
        QSettings s("Amifiles", "Amifiles");
        s.setValue("autotag_presets", updated);
        QMessageBox::information(&dlgPattern, "Preset Saved", "Pattern saved to your auto-tag presets!");
    });

    connect(btnDelPreset, &QPushButton::clicked, [&]() {
        int idx = combo->currentIndex();
        if (idx != -1) {
            combo->removeItem(idx);
            
            QStringList updated;
            for (int i = 0; i < combo->count(); ++i) {
                updated.append(combo->itemText(i));
            }
            QSettings s("Amifiles", "Amifiles");
            s.setValue("autotag_presets", updated);
        }
    });

    QHBoxLayout* btns = new QHBoxLayout();
    QPushButton* btnOk = new QPushButton("Parse", &dlgPattern);
    QPushButton* btnCan = new QPushButton("Cancel", &dlgPattern);
    btns->addWidget(btnOk);
    btns->addWidget(btnCan);
    lay->addLayout(btns);
    
    connect(btnOk, &QPushButton::clicked, &dlgPattern, &QDialog::accept);
    connect(btnCan, &QPushButton::clicked, &dlgPattern, &QDialog::reject);
    
    if (dlgPattern.exec() != QDialog::Accepted) return;
    
    pushUndoState();
    
    QString pattern = combo->currentText();
    if (pattern.isEmpty()) return;

    // Convert pattern to regular expression
    QString regexStr = pattern;
    regexStr = QRegularExpression::escape(regexStr);
    
    // Unescape the custom tokens
    regexStr.replace(QRegularExpression::escape("%title%"), "(?<title>.+?)");
    regexStr.replace(QRegularExpression::escape("%artist%"), "(?<artist>.+?)");
    regexStr.replace(QRegularExpression::escape("%album%"), "(?<album>.+?)");
    regexStr.replace(QRegularExpression::escape("%track%"), "(?<track>\\d+)");
    regexStr.replace(QRegularExpression::escape("%year%"), "(?<year>\\d{4})");
    regexStr.replace(QRegularExpression::escape("%genre%"), "(?<genre>.+?)");
    regexStr.replace(QRegularExpression::escape("%disc%"), "(?<disc>\\d+)");
    
    // Match whole string or support extensions
    regexStr = "^" + regexStr + "(?:\\.[a-zA-Z0-9]+)?$";
    
    QRegularExpression re(regexStr);
    
    int matchedCount = 0;
    
    for (int row : selectedRows) {
        TrackEditInfo& track = m_tracks[row];
        QFileInfo info(track.currentPath);
        
        QString matchStr;
        if (pattern.contains("/")) {
            // Match against parent folder name + file name (e.g. "Disc 2/01 - Time.mp3")
            matchStr = info.dir().dirName() + "/" + info.fileName();
        } else {
            matchStr = info.fileName();
        }
        
        QRegularExpressionMatch match = re.match(matchStr);
        if (match.hasMatch()) {
            matchedCount++;
            track.isModified = true;
            
            if (match.capturedTexts().contains("title") && !track.lockedFields.contains("title")) track.metadata.title = match.captured("title").trimmed();
            if (match.capturedTexts().contains("artist") && !track.lockedFields.contains("artist")) track.metadata.artist = match.captured("artist").trimmed();
            if (match.capturedTexts().contains("album") && !track.lockedFields.contains("album")) track.metadata.album = match.captured("album").trimmed();
            if (match.capturedTexts().contains("track") && !track.lockedFields.contains("track")) track.metadata.track = match.captured("track").trimmed();
            if (match.capturedTexts().contains("year") && !track.lockedFields.contains("year")) track.metadata.year = match.captured("year").trimmed();
            if (match.capturedTexts().contains("genre") && !track.lockedFields.contains("genre")) track.metadata.genre = match.captured("genre").trimmed();
            if (match.capturedTexts().contains("disc") && !track.lockedFields.contains("disc")) track.metadata.discNumber = match.captured("disc").trimmed();
        }
    }
    
    if (matchedCount > 0) {
        populateTable();
        updateFormFromSelection();
        QMessageBox::information(this, "Auto-Tag Complete", QString("Successfully parsed tags for %1 track(s).").arg(matchedCount));
    } else {
        QMessageBox::warning(this, "Match Failed", "No filenames matched the selected parsing format pattern.");
    }
}

void TagEditorWidget::onRenameFromTags() {
    QSet<int> selectedRows = selectedTrackIndices();

    if (selectedRows.isEmpty()) {
        QMessageBox::warning(this, "No Selection", "Please select one or more tracks in the list to apply renaming.");
        return;
    }

    QDialog dlgPattern(this);
    dlgPattern.setWindowTitle("Rename Files from Tags");
    QVBoxLayout* lay = new QVBoxLayout(&dlgPattern);
    
    lay->addWidget(new QLabel("Enter the renaming format pattern:", &dlgPattern));
    
    QHBoxLayout* comboLayout = new QHBoxLayout();
    
    QComboBox* combo = new QComboBox(&dlgPattern);
    combo->setEditable(true);
    
    QSettings settings("Amifiles", "Amifiles");
    QStringList presets = settings.value("rename_presets").toStringList();
    if (presets.isEmpty()) {
        presets = {
            "%track% - %title%",
            "%artist% - %title%",
            "%artist% - %album% - %track% - %title%",
            "%artist%/%album%/%track% - %title%",
            "%artist%/%album% (CD %disc%)/%track% - %title%"
        };
    }
    combo->addItems(presets);
    comboLayout->addWidget(combo, 1);
    
    QPushButton* btnAddPreset = new QPushButton("+", &dlgPattern);
    btnAddPreset->setToolTip("Save current pattern as preset");
    btnAddPreset->setFixedWidth(30);
    comboLayout->addWidget(btnAddPreset);
    
    QPushButton* btnDelPreset = new QPushButton("-", &dlgPattern);
    btnDelPreset->setToolTip("Delete selected preset");
    btnDelPreset->setFixedWidth(30);
    comboLayout->addWidget(btnDelPreset);
    
    lay->addLayout(comboLayout);
    
    connect(btnAddPreset, &QPushButton::clicked, [&]() {
        QString text = combo->currentText().trimmed();
        if (text.isEmpty()) return;
        
        int idx = combo->findText(text);
        if (idx == -1) {
            combo->addItem(text);
            combo->setCurrentText(text);
        }
        
        QStringList updated;
        for (int i = 0; i < combo->count(); ++i) {
            updated.append(combo->itemText(i));
        }
        QSettings s("Amifiles", "Amifiles");
        s.setValue("rename_presets", updated);
        QMessageBox::information(&dlgPattern, "Preset Saved", "Pattern saved to your renaming presets!");
    });

    connect(btnDelPreset, &QPushButton::clicked, [&]() {
        int idx = combo->currentIndex();
        if (idx != -1) {
            combo->removeItem(idx);
            
            QStringList updated;
            for (int i = 0; i < combo->count(); ++i) {
                updated.append(combo->itemText(i));
            }
            QSettings s("Amifiles", "Amifiles");
            s.setValue("rename_presets", updated);
        }
    });

    QHBoxLayout* btns = new QHBoxLayout();
    QPushButton* btnOk = new QPushButton("Preview & Rename", &dlgPattern);
    QPushButton* btnCan = new QPushButton("Cancel", &dlgPattern);
    btns->addWidget(btnOk);
    btns->addWidget(btnCan);
    lay->addLayout(btns);
    
    connect(btnOk, &QPushButton::clicked, &dlgPattern, &QDialog::accept);
    connect(btnCan, &QPushButton::clicked, &dlgPattern, &QDialog::reject);
    
    if (dlgPattern.exec() != QDialog::Accepted) return;
    
    QString pattern = combo->currentText();
    if (pattern.isEmpty()) return;

    // Show Preview Dialog before applying
    QDialog dlgPreview(this);
    dlgPreview.setWindowTitle("Renaming Preview");
    dlgPreview.resize(600, 400);
    QVBoxLayout* previewLay = new QVBoxLayout(&dlgPreview);
    
    QTableWidget* previewTable = new QTableWidget(&dlgPreview);
    previewTable->setColumnCount(2);
    previewTable->setHorizontalHeaderLabels({"Original Name", "Proposed New Name"});
    previewTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    previewLay->addWidget(previewTable);

    struct RenameMap {
        int index;
        QString oldPath;
        QString newPath;
    };
    QList<RenameMap> renames;
    
    previewTable->setRowCount(0);
    int rowIdx = 0;
    
    // Sort rows numerically by Disc Number first, then by Track Number (falling back to table order)
    QList<int> sortedRows = selectedRows.values();
    std::sort(sortedRows.begin(), sortedRows.end(), [this](int a, int b) {
        QString discA = m_tracks[a].metadata.discNumber;
        QString discB = m_tracks[b].metadata.discNumber;
        
        bool okDiscA = false, okDiscB = false;
        int numDiscA = discA.toInt(&okDiscA);
        int numDiscB = discB.toInt(&okDiscB);
        
        if (!okDiscA) numDiscA = 1;
        if (!okDiscB) numDiscB = 1;
        
        if (numDiscA != numDiscB) {
            return numDiscA < numDiscB;
        }
        
        QString trackA = m_tracks[a].metadata.track;
        QString trackB = m_tracks[b].metadata.track;
        bool okTrackA = false, okTrackB = false;
        int numTrackA = trackA.toInt(&okTrackA);
        int numTrackB = trackB.toInt(&okTrackB);
        if (okTrackA && okTrackB) {
            return numTrackA < numTrackB;
        } else if (okTrackA) {
            return true;
        } else if (okTrackB) {
            return false;
        }
        return a < b;
    });

    for (int row : sortedRows) {
        const TrackEditInfo& track = m_tracks[row];
        QFileInfo info(track.currentPath);
        QString ext = info.suffix();
        
        QString newName = pattern;
        newName.replace("%title%", track.metadata.title.isEmpty() ? "Unknown Title" : track.metadata.title);
        newName.replace("%artist%", track.metadata.artist.isEmpty() ? "Unknown Artist" : track.metadata.artist);
        newName.replace("%album%", track.metadata.album.isEmpty() ? "Unknown Album" : track.metadata.album);
        
        QString trackStr = track.metadata.track;
        if (trackStr.length() == 1) trackStr = "0" + trackStr; // pad
        newName.replace("%track%", trackStr.isEmpty() ? "00" : trackStr);
        newName.replace("%year%", track.metadata.year.isEmpty() ? "0000" : track.metadata.year);
        newName.replace("%genre%", track.metadata.genre.isEmpty() ? "Genre" : track.metadata.genre);
        
        if (track.metadata.discNumber.isEmpty()) {
            newName.replace("(CD %disc%)", "");
            newName.replace("(Disc %disc%)", "");
            newName.replace("CD %disc%", "");
            newName.replace("Disc %disc%", "");
            newName.replace("%disc%", "");
        } else {
            newName.replace("%disc%", track.metadata.discNumber);
        }
        
        // Remove illegal characters but preserve forward slash for directories
        newName.replace("\\", "/");
        newName.remove(QRegularExpression("[\\:*?\"<>|]"));
        
        newName.replace(QRegularExpression("/+"), "/");
        newName = newName.trimmed();
        if (newName.startsWith("/")) newName = newName.mid(1);
        if (newName.endsWith("/")) newName = newName.left(newName.length() - 1);
        
        newName = newName + "." + ext;
        
        QString newPath = QDir::cleanPath(info.absoluteDir().absoluteFilePath(newName));
        
        previewTable->insertRow(rowIdx);
        previewTable->setItem(rowIdx, 0, new QTableWidgetItem(info.fileName()));
        previewTable->setItem(rowIdx, 1, new QTableWidgetItem(newName));
        
        RenameMap rm;
        rm.index = row;
        rm.oldPath = track.currentPath;
        rm.newPath = newPath;
        renames.append(rm);
        rowIdx++;
    }

    QHBoxLayout* previewBtns = new QHBoxLayout();
    QPushButton* btnApply = new QPushButton("Apply Rename", &dlgPreview);
    QPushButton* btnCancelPreview = new QPushButton("Cancel", &dlgPreview);
    previewBtns->addWidget(btnApply);
    previewBtns->addWidget(btnCancelPreview);
    previewLay->addLayout(previewBtns);

    connect(btnApply, &QPushButton::clicked, &dlgPreview, &QDialog::accept);
    connect(btnCancelPreview, &QPushButton::clicked, &dlgPreview, &QDialog::reject);

    if (dlgPreview.exec() != QDialog::Accepted) return;

    pushUndoState();

    // Apply renames
    int renameSuccess = 0;
    for (const RenameMap& rm : renames) {
        if (rm.oldPath == rm.newPath) continue;
        
        // Recursively create directory structure for target path
        QFileInfo targetFileInfo(rm.newPath);
        QDir().mkpath(targetFileInfo.absolutePath());
        
        if (QFile::rename(rm.oldPath, rm.newPath)) {
            m_tracks[rm.index].currentPath = rm.newPath;
            m_tracks[rm.index].isModified = true;
            renameSuccess++;
        }
    }

    populateTable();
    updateFormFromSelection();
    
    QMessageBox::information(this, "Renaming Complete", QString("Successfully renamed %1 file(s) on disk.").arg(renameSuccess));
}

void TagEditorWidget::onTrackNumberWizard() {
    QSet<int> selectedRows = selectedTrackIndices();

    if (selectedRows.isEmpty()) {
        QMessageBox::warning(this, "No Selection", "Please select one or more tracks in the list to number.");
        return;
    }

    bool okStart = false;
    int startVal = QInputDialog::getInt(this, "Auto-Number Tracks", "Starting track number:", 1, 1, 100, 1, &okStart);
    if (!okStart) return;

    bool okPad = false;
    QStringList options = {"Yes (e.g. 01, 02)", "No (e.g. 1, 2)"};
    QString padOpt = QInputDialog::getItem(this, "Zero Padding", "Padding:", options, 0, false, &okPad);
    if (!okPad) return;
    
    bool zeroPad = (padOpt == options.first());

    // Sort rows so tracks are numbered in table order
    auto list = selectedRows.values();
    std::sort(list.begin(), list.end());

    int currentNum = startVal;
    int totalCount = list.size();

    for (int row : list) {
        TrackEditInfo& track = m_tracks[row];
        QString val = QString::number(currentNum);
        if (zeroPad && val.length() == 1) val = "0" + val;
        
        bool modified = false;
        if (!track.lockedFields.contains("track")) {
            track.metadata.track = val;
            modified = true;
        }
        if (!track.lockedFields.contains("trackTotal")) {
            track.metadata.trackTotal = QString::number(totalCount);
            modified = true;
        }
        if (modified) {
            track.isModified = true;
        }
        currentNum++;
    }

    populateTable();
    updateFormFromSelection();
}

void TagEditorWidget::onCaseConversion() {
    QSet<int> selectedRows = selectedTrackIndices();

    if (selectedRows.isEmpty()) {
        QMessageBox::warning(this, "No Selection", "Please select one or more tracks in the list to convert case.");
        return;
    }

    QDialog dlgCase(this);
    dlgCase.setWindowTitle("Tag Case Converter");
    QVBoxLayout* lay = new QVBoxLayout(&dlgCase);

    lay->addWidget(new QLabel("Choose casing style:", &dlgCase));
    QComboBox* comboCase = new QComboBox(&dlgCase);
    comboCase->addItems({"Title Case", "UPPER CASE", "lower case", "Sentence case"});
    lay->addWidget(comboCase);

    lay->addWidget(new QLabel("Fields to apply:", &dlgCase));
    QCheckBox* chkTitle = new QCheckBox("Title", &dlgCase);
    QCheckBox* chkArtist = new QCheckBox("Artist", &dlgCase);
    QCheckBox* chkAlbum = new QCheckBox("Album", &dlgCase);
    QCheckBox* chkGenre = new QCheckBox("Genre", &dlgCase);
    chkTitle->setChecked(true);
    chkArtist->setChecked(true);
    chkAlbum->setChecked(true);

    lay->addWidget(chkTitle);
    lay->addWidget(chkArtist);
    lay->addWidget(chkAlbum);
    lay->addWidget(chkGenre);

    QHBoxLayout* btns = new QHBoxLayout();
    QPushButton* btnOk = new QPushButton("Apply", &dlgCase);
    QPushButton* btnCan = new QPushButton("Cancel", &dlgCase);
    btns->addWidget(btnOk);
    btns->addWidget(btnCan);
    lay->addLayout(btns);

    connect(btnOk, &QPushButton::clicked, &dlgCase, &QDialog::accept);
    connect(btnCan, &QPushButton::clicked, &dlgCase, &QDialog::reject);

    if (dlgCase.exec() != QDialog::Accepted) return;

    QString casing = comboCase->currentText();
    
    auto toTitleCase = [](const QString& str) -> QString {
        QStringList words = str.split(' ', Qt::SkipEmptyParts);
        for (QString& w : words) {
            if (!w.isEmpty()) {
                w = w.left(1).toUpper() + w.mid(1).toLower();
            }
        }
        return words.join(' ');
    };

    auto toSentenceCase = [](const QString& str) -> QString {
        if (str.isEmpty()) return str;
        return str.left(1).toUpper() + str.mid(1).toLower();
    };

    auto applyCasing = [&](QString& field) {
        if (casing == "Title Case") field = toTitleCase(field);
        else if (casing == "UPPER CASE") field = field.toUpper();
        else if (casing == "lower case") field = field.toLower();
        else if (casing == "Sentence case") field = toSentenceCase(field);
    };

    for (int row : selectedRows) {
        TrackEditInfo& track = m_tracks[row];
        bool changed = false;

        if (chkTitle->isChecked() && !track.lockedFields.contains("title")) { applyCasing(track.metadata.title); changed = true; }
        if (chkArtist->isChecked() && !track.lockedFields.contains("artist")) { applyCasing(track.metadata.artist); changed = true; }
        if (chkAlbum->isChecked() && !track.lockedFields.contains("album")) { applyCasing(track.metadata.album); changed = true; }
        if (chkGenre->isChecked() && !track.lockedFields.contains("genre")) { applyCasing(track.metadata.genre); changed = true; }

        if (changed) track.isModified = true;
    }

    populateTable();
    updateFormFromSelection();
}

void TagEditorWidget::onOnlineScrape() {
    QStringList paths;
    for (const auto& t : m_tracks) {
        paths.append(t.currentPath);
    }
    if (paths.isEmpty()) return;

    MetadataFetcherDialog fetcher(paths, this);
    if (fetcher.exec() == QDialog::Accepted) {
        pushUndoState();
        auto fetchedResults = fetcher.getResults();
        QByteArray fetchedArtwork = fetcher.getArtworkData();
        QString artworkMime = fetcher.getArtworkMimeType();

        for (int i = 0; i < m_tracks.size(); ++i) {
            if (fetchedResults.contains(i)) {
                FetchedTrack ft = fetchedResults[i];
                TrackEditInfo& track = m_tracks[i];
                bool modified = false;
                if (!track.lockedFields.contains("title")) { track.metadata.title = ft.title; modified = true; }
                if (!track.lockedFields.contains("artist")) { track.metadata.artist = ft.artist.isEmpty() ? track.metadata.artist : ft.artist; modified = true; }
                if (!track.lockedFields.contains("album")) { track.metadata.album = ft.album.isEmpty() ? track.metadata.album : ft.album; modified = true; }
                if (!track.lockedFields.contains("year")) { track.metadata.year = ft.year.isEmpty() ? track.metadata.year : ft.year; modified = true; }
                if (!track.lockedFields.contains("genre")) { track.metadata.genre = ft.genre.isEmpty() ? track.metadata.genre : ft.genre; modified = true; }
                if (!track.lockedFields.contains("track")) { track.metadata.track = QString::number(ft.trackNumber); modified = true; }
                if (!track.lockedFields.contains("trackTotal")) { track.metadata.trackTotal = QString::number(ft.trackCount); modified = true; }
                if (!track.lockedFields.contains("lyrics") && !ft.lyrics.isEmpty()) { track.metadata.lyrics = ft.lyrics; modified = true; }
                
                if (!fetchedArtwork.isEmpty() && !track.lockedFields.contains("artwork")) {
                    track.coverData = fetchedArtwork;
                    track.coverMimeType = artworkMime;
                    track.coverChanged = true;
                    modified = true;
                }
                if (modified) {
                    track.isModified = true;
                }
            }
        }

        populateTable();
        updateFormFromSelection();
        QMessageBox::information(this, "Metadata Fetched", "Successfully fetched and mapped online tracks!");
    }
}

void TagEditorWidget::onApplyClicked() {
    pushUndoState();
    applyFieldsToSelection();
    populateTable();
    updateFormFromSelection();
}

void TagEditorWidget::applyFieldsToSelection() {
    if (m_tableCustomTags) {
        m_tableCustomTags->setCurrentItem(nullptr);
    }

    QSet<int> selectedRows = selectedTrackIndices();

    if (selectedRows.isEmpty()) return;

    for (int row : selectedRows) {
        TrackEditInfo& track = m_tracks[row];
        bool changed = false;

        // Apply fields only if checkbox is checked
        if (m_chkWTitle->isChecked() && !track.lockedFields.contains("title")) { track.metadata.title = m_editTitle->text(); changed = true; }
        if (m_chkWArtist->isChecked() && !track.lockedFields.contains("artist")) { track.metadata.artist = m_editArtist->text(); changed = true; }
        if (m_chkWAlbum->isChecked() && !track.lockedFields.contains("album")) { track.metadata.album = m_editAlbum->text(); changed = true; }
        if (m_chkWAlbumType->isChecked() && !track.lockedFields.contains("albumType")) { track.metadata.albumType = m_editAlbumType->currentText().trimmed(); changed = true; }
        if (m_chkWGenre->isChecked() && !track.lockedFields.contains("genre")) { track.metadata.genre = m_editGenre->currentText(); changed = true; }
        if (m_chkWYear->isChecked() && !track.lockedFields.contains("year")) { track.metadata.year = m_editYear->text(); changed = true; }
        if (m_chkWTrack->isChecked() && !track.lockedFields.contains("track")) { track.metadata.track = m_editTrack->text(); changed = true; }
        if (m_chkWTrackTotal->isChecked() && !track.lockedFields.contains("trackTotal")) { track.metadata.trackTotal = m_editTrackTotal->text(); changed = true; }
        if (m_chkWAlbumArtist->isChecked() && !track.lockedFields.contains("albumArtist")) { track.metadata.albumArtist = m_editAlbumArtist->text(); changed = true; }
        if (m_chkWDisc->isChecked() && !track.lockedFields.contains("disc")) { track.metadata.discNumber = m_editDisc->text(); changed = true; }
        if (m_chkWDiscTotal->isChecked() && !track.lockedFields.contains("discTotal")) { track.metadata.discTotal = m_editDiscTotal->text(); changed = true; }
        if (m_chkWComposer->isChecked() && !track.lockedFields.contains("composer")) { track.metadata.composer = m_editComposer->text(); changed = true; }
        if (m_chkBpm->isChecked() && !track.lockedFields.contains("bpm")) { track.metadata.bpm = m_editBpm->text(); changed = true; }
        if (m_chkWComment->isChecked() && !track.lockedFields.contains("comment")) { track.metadata.comment = m_editComment->text(); changed = true; }
        if (m_chkWLyrics->isChecked() && !track.lockedFields.contains("lyrics")) { track.metadata.lyrics = m_editLyrics->toPlainText(); changed = true; }
        if (m_chkWCompilation->isChecked() && !track.lockedFields.contains("compilation")) { track.metadata.compilation = m_chkCompilation->isChecked(); changed = true; }

        if (m_chkWArtwork->isChecked() && !track.lockedFields.contains("artwork")) {
            track.coverData = m_currentArtworkData;
            track.coverMimeType = m_currentArtworkMimeType;
            track.coverChanged = true;
            changed = true;
        }

        if (changed) track.isModified = true;
    }
}

void TagEditorWidget::onSaveClicked() {
    applyFieldsToSelection(); // Make sure current form edits are applied
    saveTagsToDisk();
}

void TagEditorWidget::saveTagsToDisk() {
    if (m_isBusy) {
        emit statusChanged("Please wait for the current operation to finish (or click Cancel).");
        return;
    }
    if (modifiedCount() == 0) {
        emit statusChanged("No modified tracks to save.");
        return;
    }
    startAsyncSave();
}

void TagEditorWidget::startAsyncSave() {
    emit aboutToSaveFiles();

    struct SaveJob {
        int index;
        QString path;
        FileMetadata metadata;
        bool coverChanged;
        QByteArray coverData;
        QString coverMimeType;
    };

    QList<SaveJob> jobs;
    for (int i = 0; i < m_tracks.size(); ++i) {
        if (!m_tracks[i].isModified) continue;
        SaveJob job;
        job.index = i;
        job.path = m_tracks[i].currentPath;
        job.metadata = m_tracks[i].metadata;
        job.coverChanged = m_tracks[i].coverChanged;
        job.coverData = m_tracks[i].coverData;
        job.coverMimeType = m_tracks[i].coverMimeType;
        jobs.append(std::move(job));
    }

    if (jobs.isEmpty()) return;

    const int total = jobs.size();
    m_cancelRequested.store(false);
    setBusyUi(true, QString("Saving 0 / %1...").arg(total), total);

    QPointer<TagEditorWidget> guard(this);
    m_workerThread = QThread::create([this, guard, jobs = std::move(jobs), total]() {
        QList<int> succeededIndices;
        int failCount = 0;
        int done = 0;

        for (const auto& job : jobs) {
            if (m_cancelRequested.load()) break;

            QString ext = QFileInfo(job.path).suffix().toLower();
            bool success = TagLibBackend::writeTags(job.path, job.metadata, job.coverChanged, job.coverData, job.coverMimeType);

            if (!success && ext == "mp3") {
                success = TagEditorDialog::writeMp3Tags(
                    job.path, job.metadata.title, job.metadata.artist, job.metadata.album,
                    job.metadata.genre, job.metadata.year, job.metadata.albumArtist,
                    job.metadata.discNumber, job.metadata.compilation,
                    job.coverChanged && job.coverData.isEmpty(), job.coverData, job.coverMimeType,
                    job.metadata.track, job.metadata.trackTotal, job.metadata.discTotal,
                    job.metadata.composer, job.metadata.bpm, job.metadata.comment,
                    job.metadata.lyrics, job.metadata.customTags
                );
            } else if (!success && ext == "flac") {
                success = TagEditorDialog::writeFlacTags(
                    job.path, job.metadata.title, job.metadata.artist, job.metadata.album,
                    job.metadata.genre, job.metadata.year, job.metadata.albumArtist,
                    job.metadata.discNumber, job.metadata.compilation,
                    job.metadata.track, job.metadata.trackTotal, job.metadata.discTotal,
                    job.metadata.composer, job.metadata.bpm, job.metadata.comment,
                    job.metadata.lyrics, job.metadata.customTags
                );
                if (success && job.coverChanged) {
                    if (job.coverData.isEmpty()) {
                        TagEditorDialog::stripFlacArtwork(job.path);
                    } else {
                        TagEditorDialog::writeFlacArtwork(job.path, job.coverData, job.coverMimeType);
                    }
                }
            }

            if (success) {
                succeededIndices.append(job.index);
            } else {
                failCount++;
            }
            done++;

            if (guard && (done % 2 == 0 || done == total)) {
                QString fname = QFileInfo(job.path).fileName();
                QMetaObject::invokeMethod(guard, [this, done, total, fname]() {
                    if (m_progressBar) m_progressBar->setValue(done);
                    if (m_lblProgress) m_lblProgress->setText(QString("Saving %1/%2: %3").arg(done).arg(total).arg(fname));
                }, Qt::QueuedConnection);
            }
        }

        bool cancelled = m_cancelRequested.load();
        if (guard) {
            QMetaObject::invokeMethod(guard, [this, succeededIndices, failCount, cancelled]() {
                for (int idx : succeededIndices) {
                    if (idx >= 0 && idx < m_tracks.size()) {
                        m_tracks[idx].isModified = false;
                        m_tracks[idx].coverChanged = false;
                    }
                }
                setBusyUi(false);
                populateTable();
                updateFormFromSelection();

                int successCount = succeededIndices.size();
                if (cancelled) {
                    emit statusChanged(QString("Save cancelled — %1 file(s) saved before cancellation.").arg(successCount));
                } else if (failCount > 0) {
                    QMessageBox::warning(this, "Save Partially Completed",
                        QString("Saved %1 file(s), failed to save %2 file(s).").arg(successCount).arg(failCount));
                } else if (successCount > 0) {
                    emit statusChanged(QString("Saved metadata for %1 file(s) to disk.").arg(successCount));
                }
            }, Qt::QueuedConnection);
        }
    });

    connect(m_workerThread, &QThread::finished, this, [this]() {
        if (m_workerThread) {
            m_workerThread->deleteLater();
            m_workerThread = nullptr;
        }
    });
    m_workerThread->start();
}

void TagEditorWidget::onQuickActionTriggered() {
    QAction* act = qobject_cast<QAction*>(sender());
    if (!act) return;
    
    QSet<int> selectedRows = selectedTrackIndices();
    
    if (selectedRows.isEmpty()) {
        QMessageBox::warning(this, "No Selection", "Please select one or more tracks in the list to apply transformations.");
        return;
    }

    pushUndoState();
    
    QString command = act->data().toString();
    
    for (int row : selectedRows) {
        TrackEditInfo& track = m_tracks[row];
        bool changed = false;
        
        if (command == "various_artists") {
            if (!track.lockedFields.contains("albumArtist")) {
                track.metadata.albumArtist = "Various Artists";
                changed = true;
            }
        } else if (command == "swap_artist_title") {
            if (!track.lockedFields.contains("artist") && !track.lockedFields.contains("title")) {
                QString temp = track.metadata.artist;
                track.metadata.artist = track.metadata.title;
                track.metadata.title = temp;
                changed = true;
            }
        } else if (command == "strip_track_numbers") {
            if (!track.lockedFields.contains("title")) {
                QRegularExpression re("^\\d+\\s*(?:-|\\.)?\\s*");
                track.metadata.title.remove(re);
                changed = true;
            }
        } else if (command == "copy_artist_albumartist") {
            if (!track.lockedFields.contains("albumArtist")) {
                track.metadata.albumArtist = track.metadata.artist;
                changed = true;
            }
        } else if (command == "trim_whitespaces") {
            if (!track.lockedFields.contains("title")) { track.metadata.title = track.metadata.title.trimmed(); changed = true; }
            if (!track.lockedFields.contains("artist")) { track.metadata.artist = track.metadata.artist.trimmed(); changed = true; }
            if (!track.lockedFields.contains("album")) { track.metadata.album = track.metadata.album.trimmed(); changed = true; }
            if (!track.lockedFields.contains("genre")) { track.metadata.genre = track.metadata.genre.trimmed(); changed = true; }
            if (!track.lockedFields.contains("year")) { track.metadata.year = track.metadata.year.trimmed(); changed = true; }
            if (!track.lockedFields.contains("albumArtist")) { track.metadata.albumArtist = track.metadata.albumArtist.trimmed(); changed = true; }
            if (!track.lockedFields.contains("composer")) { track.metadata.composer = track.metadata.composer.trimmed(); changed = true; }
            if (!track.lockedFields.contains("comment")) { track.metadata.comment = track.metadata.comment.trimmed(); changed = true; }
        }
        
        if (changed) track.isModified = true;
    }
    
    populateTable();
    updateFormFromSelection();
}

static QString cleanQueryString(const QString& input) {
    QString res = input;
    res.remove(QRegularExpression("\\s*\\([^)]*(?:feat|remaster|explicit|deluxe|version)[^)]*\\)", QRegularExpression::CaseInsensitiveOption));
    res.remove(QRegularExpression("\\s*\\[[^]]*(?:feat|remaster|explicit|deluxe|version)[^]]*\\]", QRegularExpression::CaseInsensitiveOption));
    return res.trimmed();
}

void TagEditorWidget::onFetchLyricsClicked() {
    QSet<int> selectedRows = selectedTrackIndices();
    
    if (selectedRows.isEmpty()) {
        QMessageBox::warning(this, "No Selection", "Please select one or more tracks in the list to fetch lyrics.");
        return;
    }
    
    int queryCount = 0;
    for (int row : selectedRows) {
        TrackEditInfo& track = m_tracks[row];
        if (!track.metadata.artist.trimmed().isEmpty() && !track.metadata.title.trimmed().isEmpty() && !track.lockedFields.contains("lyrics")) {
            queryCount++;
        }
    }
    
    if (queryCount == 0) {
        m_lblStatus->setText("No unlocked tracks with valid Artist and Title selected.");
        return;
    }
    
    m_activeLyricsQueries = queryCount;
    m_lblStatus->setText(QString("Fetching lyrics for %1 track(s)...").arg(queryCount));

    pushUndoState();
    
    for (int row : selectedRows) {
        TrackEditInfo& track = m_tracks[row];
        if (!track.metadata.artist.trimmed().isEmpty() && !track.metadata.title.trimmed().isEmpty() && !track.lockedFields.contains("lyrics")) {
            fetchLyricsForTrack(row);
        }
    }
}

void TagEditorWidget::fetchLyricsForTrack(int idx) {
    TrackEditInfo& track = m_tracks[idx];
    QString artist = cleanQueryString(track.metadata.artist);
    QString title = cleanQueryString(track.metadata.title);
    if (artist.isEmpty() || title.isEmpty()) {
        m_activeLyricsQueries--;
        if (m_activeLyricsQueries <= 0) {
            m_lblStatus->setText("Lyrics fetch completed.");
        }
        return;
    }
    
    QUrl url("https://lrclib.net/api/get");
    QUrlQuery query;
    query.addQueryItem("artist_name", artist);
    query.addQueryItem("track_name", title);
    int durationSec = track.metadata.durationMs / 1000;
    if (durationSec > 0) {
        query.addQueryItem("duration", QString::number(durationSec));
    }
    url.setQuery(query);
    
    QNetworkRequest req(url);
    req.setRawHeader("User-Agent", "Tagsmith/1.0 ( dave@example.com )");
    
    QNetworkReply* reply = m_networkManager->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, idx]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            fetchLyricsOvh(idx);
            return;
        }
        
        QByteArray data = reply->readAll();
        QJsonDocument doc = QJsonDocument::fromJson(data);
        QJsonObject obj = doc.object();
        QString lyrics = obj["syncedLyrics"].toString();
        if (lyrics.isEmpty()) {
            lyrics = obj["plainLyrics"].toString();
        }
        if (!lyrics.isEmpty()) {
            m_tracks[idx].metadata.lyrics = lyrics;
            m_tracks[idx].isModified = true;
            updateUIIfSelected(idx);
            
            m_activeLyricsQueries--;
            if (m_activeLyricsQueries <= 0) {
                m_lblStatus->setText("Lyrics fetch completed.");
            }
        } else {
            fetchLyricsOvh(idx);
        }
    });
}

void TagEditorWidget::fetchLyricsOvh(int idx) {
    TrackEditInfo& track = m_tracks[idx];
    QString artist = cleanQueryString(track.metadata.artist);
    QString title = cleanQueryString(track.metadata.title);
    if (artist.isEmpty() || title.isEmpty()) {
        m_activeLyricsQueries--;
        if (m_activeLyricsQueries <= 0) {
            m_lblStatus->setText("Lyrics fetch completed.");
        }
        return;
    }
    
    QUrl url(QString("https://api.lyrics.ovh/v1/%1/%2")
             .arg(QString(QUrl::toPercentEncoding(artist)))
             .arg(QString(QUrl::toPercentEncoding(title))));
             
    QNetworkRequest req(url);
    req.setRawHeader("User-Agent", "Tagsmith/1.0 ( dave@example.com )");
    
    QNetworkReply* reply = m_networkManager->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, idx]() {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError) {
            QByteArray data = reply->readAll();
            QJsonDocument doc = QJsonDocument::fromJson(data);
            QJsonObject obj = doc.object();
            QString lyrics = obj["lyrics"].toString();
            if (!lyrics.isEmpty()) {
                m_tracks[idx].metadata.lyrics = lyrics;
                m_tracks[idx].isModified = true;
                updateUIIfSelected(idx);
            }
        }
        
        m_activeLyricsQueries--;
        if (m_activeLyricsQueries <= 0) {
            m_lblStatus->setText("Lyrics fetch completed.");
        }
    });
}

void TagEditorWidget::updateUIIfSelected(int idx) {
    QSet<int> selectedRows = selectedTrackIndices();
    if (selectedRows.contains(idx)) {
        populateTable();
        updateFormFromSelection();
    }
}

void TagEditorWidget::onExtractArtwork() {
    if (m_currentArtworkData.isEmpty()) {
        QMessageBox::warning(this, "No Artwork", "There is no artwork to extract.");
        return;
    }
    
    QString startDir = QDir::homePath();
    int idx = currentSelectedTrackIndex();
    if (idx >= 0 && idx < m_tracks.size()) {
        startDir = QFileInfo(m_tracks[idx].currentPath).absolutePath();
    }
    
    QString defaultExt = (m_currentArtworkMimeType == "image/png") ? ".png" : ".jpg";
    QString defaultPath = QDir(startDir).filePath("cover" + defaultExt);
    
    QString fileName = QFileDialog::getSaveFileName(this, "Extract/Save Cover Artwork", defaultPath, "Images (*.jpg *.jpeg *.png)");
    if (!fileName.isEmpty()) {
        QFile file(fileName);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(m_currentArtworkData);
            QMessageBox::information(this, "Artwork Saved", "Successfully saved cover artwork to file.");
        } else {
            QMessageBox::warning(this, "Error", "Failed to save the artwork file.");
        }
    }
}

void TagEditorWidget::onAddCustomTag() {
    bool ok;
    QString tagName = QInputDialog::getText(this, "Add Custom Tag", "Tag Name (e.g. RECORDLABEL, MOOD, CATALOGNUMBER):", QLineEdit::Normal, "", &ok).trimmed().toUpper();
    if (!ok || tagName.isEmpty()) return;

    // Check if tag already exists in the table
    for (int r = 0; r < m_tableCustomTags->rowCount(); ++r) {
        QTableWidgetItem* item = m_tableCustomTags->item(r, 0);
        if (item && item->text() == tagName) {
            QMessageBox::warning(this, "Tag Exists", "This custom tag is already in the list.");
            return;
        }
    }

    m_tableCustomTags->blockSignals(true);
    int r = m_tableCustomTags->rowCount();
    m_tableCustomTags->insertRow(r);
    m_tableCustomTags->setItem(r, 0, new QTableWidgetItem(tagName));
    m_tableCustomTags->setItem(r, 1, new QTableWidgetItem(""));
    m_tableCustomTags->blockSignals(false);

    onCustomTagCellChanged();
}

void TagEditorWidget::onRemoveCustomTag() {
    int currRow = m_tableCustomTags->currentRow();
    if (currRow < 0) {
        QMessageBox::warning(this, "No Selection", "Please select a custom tag row in the table to remove.");
        return;
    }
    m_tableCustomTags->removeRow(currRow);
    onCustomTagCellChanged();
}

void TagEditorWidget::onCustomTagCellChanged() {
    // Flag changes to selected tracks
    QSet<int> selectedRows = selectedTrackIndices();
    if (selectedRows.isEmpty()) return;

    pushUndoState();

    // Read custom tags from table
    QMap<QString, QString> tableCustomTags;
    for (int r = 0; r < m_tableCustomTags->rowCount(); ++r) {
        QTableWidgetItem* keyItem = m_tableCustomTags->item(r, 0);
        QTableWidgetItem* valItem = m_tableCustomTags->item(r, 1);
        if (keyItem && !keyItem->text().trimmed().isEmpty()) {
            QString val = valItem ? valItem->text() : "";
            tableCustomTags[keyItem->text().trimmed().toUpper()] = val;
        }
    }

    // Apply to selected tracks
    for (int row : selectedRows) {
        TrackEditInfo& track = m_tracks[row];
        QMap<QString, QString> merged = track.metadata.customTags;
        
        // Remove tags not in table
        for (auto it = merged.begin(); it != merged.end(); ) {
            if (!tableCustomTags.contains(it.key())) {
                it = merged.erase(it);
                track.isModified = true;
            } else {
                ++it;
            }
        }
        
        // Add or update tags from table
        for (auto it = tableCustomTags.constBegin(); it != tableCustomTags.constEnd(); ++it) {
            QString key = it.key();
            QString val = it.value();
            if (!val.isEmpty() || selectedRows.size() == 1) {
                if (merged[key] != val) {
                    merged[key] = val;
                    track.isModified = true;
                }
            }
        }
        track.metadata.customTags = merged;
    }

    populateTable(); // Redraw main list to show modified state indicators
}

void TagEditorWidget::populateCustomTagsTable(const QSet<int>& selectedRows) {
    m_tableCustomTags->blockSignals(true);
    m_tableCustomTags->setRowCount(0);

    if (selectedRows.isEmpty()) {
        m_tableCustomTags->blockSignals(false);
        return;
    }

    // Map tag key -> set of values
    QMap<QString, QSet<QString>> allCustomTags;
    for (int idx : selectedRows) {
        const TrackEditInfo& track = m_tracks[idx];
        for (auto it = track.metadata.customTags.constBegin(); it != track.metadata.customTags.constEnd(); ++it) {
            allCustomTags[it.key().trimmed().toUpper()].insert(it.value().trimmed());
        }
    }

    int r = 0;
    for (auto it = allCustomTags.constBegin(); it != allCustomTags.constEnd(); ++it) {
        m_tableCustomTags->insertRow(r);
        
        QTableWidgetItem* keyItem = new QTableWidgetItem(it.key());
        m_tableCustomTags->setItem(r, 0, keyItem);
        
        QTableWidgetItem* valItem = new QTableWidgetItem();
        if (it.value().size() == 1) {
            valItem->setText(*it.value().begin());
        } else {
            valItem->setText("");
            valItem->setToolTip(QString("Multiple values: %1").arg(it.value().values().join(", ")));
        }
        m_tableCustomTags->setItem(r, 1, valItem);
        
        r++;
    }
    m_tableCustomTags->blockSignals(false);
}

void TagEditorWidget::pushUndoState() {
    UndoState state;
    state.tracks = m_tracks;
    m_undoStack.append(state);
    
    if (m_undoStack.size() > 50) {
        m_undoStack.removeFirst();
    }
    m_redoStack.clear();
}

void TagEditorWidget::onUndo() {
    if (m_undoStack.isEmpty()) {
        m_lblStatus->setText("Nothing to undo.");
        return;
    }
    
    UndoState nextRedo;
    nextRedo.tracks = m_tracks;
    m_redoStack.append(nextRedo);
    
    UndoState prev = m_undoStack.takeLast();
    m_tracks = prev.tracks;
    
    populateTable();
    updateFormFromSelection();
    m_lblStatus->setText("Undone last operation.");
}

void TagEditorWidget::onRedo() {
    if (m_redoStack.isEmpty()) {
        m_lblStatus->setText("Nothing to redo.");
        return;
    }
    
    UndoState nextUndo;
    nextUndo.tracks = m_tracks;
    m_undoStack.append(nextUndo);
    
    UndoState next = m_redoStack.takeLast();
    m_tracks = next.tracks;
    
    populateTable();
    updateFormFromSelection();
    m_lblStatus->setText("Redone last operation.");
}

void TagEditorWidget::onCopyTags() {
    QSet<int> selectedRows = selectedTrackIndices();
    if (selectedRows.size() != 1) {
        QMessageBox::warning(this, "Copy Tags", "Please select exactly one track to copy tags from.");
        return;
    }
    int idx = *selectedRows.begin();
    const TrackEditInfo& track = m_tracks[idx];
    m_copiedMetadata = track.metadata;
    m_copiedCoverData = track.coverData;
    m_copiedCoverMime = track.coverMimeType;
    m_copiedCustomTags = track.metadata.customTags;
    m_hasCopiedTags = true;
    m_lblStatus->setText("Tags copied to clipboard.");
}

void TagEditorWidget::onPasteTags() {
    if (!m_hasCopiedTags) {
        QMessageBox::warning(this, "Paste Tags", "No tags have been copied yet.");
        return;
    }
    QSet<int> selectedRows = selectedTrackIndices();
    if (selectedRows.isEmpty()) {
        QMessageBox::warning(this, "Paste Tags", "Please select one or more tracks to paste tags to.");
        return;
    }
    
    pushUndoState();
    
    for (int idx : selectedRows) {
        TrackEditInfo& track = m_tracks[idx];
        bool changed = false;
        
        if (!track.lockedFields.contains("title")) { track.metadata.title = m_copiedMetadata.title; changed = true; }
        if (!track.lockedFields.contains("artist")) { track.metadata.artist = m_copiedMetadata.artist; changed = true; }
        if (!track.lockedFields.contains("album")) { track.metadata.album = m_copiedMetadata.album; changed = true; }
        if (!track.lockedFields.contains("genre")) { track.metadata.genre = m_copiedMetadata.genre; changed = true; }
        if (!track.lockedFields.contains("year")) { track.metadata.year = m_copiedMetadata.year; changed = true; }
        if (!track.lockedFields.contains("track")) { track.metadata.track = m_copiedMetadata.track; changed = true; }
        if (!track.lockedFields.contains("trackTotal")) { track.metadata.trackTotal = m_copiedMetadata.trackTotal; changed = true; }
        if (!track.lockedFields.contains("albumArtist")) { track.metadata.albumArtist = m_copiedMetadata.albumArtist; changed = true; }
        if (!track.lockedFields.contains("disc")) { track.metadata.discNumber = m_copiedMetadata.discNumber; changed = true; }
        if (!track.lockedFields.contains("discTotal")) { track.metadata.discTotal = m_copiedMetadata.discTotal; changed = true; }
        if (!track.lockedFields.contains("composer")) { track.metadata.composer = m_copiedMetadata.composer; changed = true; }
        if (!track.lockedFields.contains("bpm")) { track.metadata.bpm = m_copiedMetadata.bpm; changed = true; }
        if (!track.lockedFields.contains("comment")) { track.metadata.comment = m_copiedMetadata.comment; changed = true; }
        if (!track.lockedFields.contains("lyrics")) { track.metadata.lyrics = m_copiedMetadata.lyrics; changed = true; }
        if (!track.lockedFields.contains("compilation")) { track.metadata.compilation = m_copiedMetadata.compilation; changed = true; }
        
        if (!track.lockedFields.contains("artwork")) {
            track.coverData = m_copiedCoverData;
            track.coverMimeType = m_copiedCoverMime;
            track.coverChanged = true;
            changed = true;
        }
        
        // Custom tags paste
        for (auto it = m_copiedCustomTags.constBegin(); it != m_copiedCustomTags.constEnd(); ++it) {
            if (track.metadata.customTags[it.key()] != it.value()) {
                track.metadata.customTags[it.key()] = it.value();
                changed = true;
            }
        }
        
        if (changed) {
            track.isModified = true;
        }
    }
    
    populateTable();
    updateFormFromSelection();
    m_lblStatus->setText("Tags pasted successfully.");
}

void TagEditorWidget::onOptimizeArtwork() {
    if (m_currentArtworkData.isEmpty()) {
        QMessageBox::warning(this, "Optimize Artwork", "There is no artwork currently loaded to optimize.");
        return;
    }
    
    QImage img;
    if (!img.loadFromData(m_currentArtworkData)) {
        QMessageBox::warning(this, "Optimize Artwork", "Failed to load artwork data as an image.");
        return;
    }
    
    QDialog dlg(this);
    dlg.setWindowTitle("Optimize Cover Artwork");
    QVBoxLayout* lay = new QVBoxLayout(&dlg);
    
    lay->addWidget(new QLabel(QString("Current size: %1 x %2 pixels (%3 KB)")
        .arg(img.width()).arg(img.height()).arg(m_currentArtworkData.size() / 1024), &dlg));
        
    lay->addWidget(new QLabel("Select target resolution (max boundary):", &dlg));
    QComboBox* comboRes = new QComboBox(&dlg);
    comboRes->addItems({"500 x 500", "600 x 600", "800 x 800", "1000 x 1000"});
    comboRes->setCurrentIndex(1); // 600 x 600 default
    lay->addWidget(comboRes);
    
    lay->addWidget(new QLabel("Select compression quality (JPEG):", &dlg));
    QComboBox* comboQual = new QComboBox(&dlg);
    comboQual->addItems({"70% (Highly compressed)", "80% (Recommended)", "85% (Balanced)", "90% (High Quality)", "95% (Near Lossless)"});
    comboQual->setCurrentIndex(2); // 85% default
    lay->addWidget(comboQual);
    
    lay->addWidget(new QLabel("Format:", &dlg));
    QComboBox* comboFmt = new QComboBox(&dlg);
    comboFmt->addItems({"JPEG", "PNG (Lossless but larger)"});
    comboFmt->setCurrentIndex(0); // JPEG default
    lay->addWidget(comboFmt);
    
    QHBoxLayout* btns = new QHBoxLayout();
    QPushButton* btnOk = new QPushButton("Optimize", &dlg);
    QPushButton* btnCan = new QPushButton("Cancel", &dlg);
    btns->addWidget(btnOk);
    btns->addWidget(btnCan);
    lay->addLayout(btns);
    
    connect(btnOk, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(btnCan, &QPushButton::clicked, &dlg, &QDialog::reject);
    
    if (dlg.exec() != QDialog::Accepted) return;
    
    pushUndoState();
    
    int maxDim = 600;
    QString resText = comboRes->currentText();
    if (resText.startsWith("500")) maxDim = 500;
    else if (resText.startsWith("600")) maxDim = 600;
    else if (resText.startsWith("800")) maxDim = 800;
    else if (resText.startsWith("1000")) maxDim = 1000;
    
    int quality = 85;
    QString qualText = comboQual->currentText();
    if (qualText.startsWith("70")) quality = 70;
    else if (qualText.startsWith("80")) quality = 80;
    else if (qualText.startsWith("85")) quality = 85;
    else if (qualText.startsWith("90")) quality = 90;
    else if (qualText.startsWith("95")) quality = 95;
    
    QString format = "JPG";
    QString mime = "image/jpeg";
    if (comboFmt->currentText().startsWith("PNG")) {
        format = "PNG";
        mime = "image/png";
    }
    
    QImage scaledImg = img;
    if (img.width() > maxDim || img.height() > maxDim) {
        scaledImg = img.scaled(maxDim, maxDim, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    
    QByteArray optData;
    QBuffer buffer(&optData);
    buffer.open(QIODevice::WriteOnly);
    scaledImg.save(&buffer, format.toLatin1().constData(), format == "JPG" ? quality : -1);
    
    m_currentArtworkData = optData;
    m_currentArtworkMimeType = mime;
    m_currentArtworkChanged = true;
    m_chkWArtwork->setChecked(true);
    
    QPixmap pix = loadArtworkPixmap(m_currentArtworkData, m_currentArtworkMimeType);
    m_lblArtworkPreview->setPixmap(pix.scaled(m_lblArtworkPreview->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    
    m_lblStatus->setText(QString("Cover optimized: resized to %1x%2, size reduced to %3 KB")
        .arg(scaledImg.width()).arg(scaledImg.height()).arg(m_currentArtworkData.size() / 1024));
}

void TagEditorWidget::onScanReplayGain() {
    QSet<int> selectedRows = selectedTrackIndices();
    if (selectedRows.isEmpty()) {
        QMessageBox::warning(this, "ReplayGain Scanner", "Please select one or more tracks to scan.");
        return;
    }
    
    QProgressDialog progress("Scanning tracks loudness (EBU R128)...", "Cancel", 0, selectedRows.size(), this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setValue(0);
    
    pushUndoState();
    
    int scannedCount = 0;
    
    for (int row : selectedRows) {
        if (progress.wasCanceled()) break;
        
        TrackEditInfo& track = m_tracks[row];
        progress.setLabelText(QString("Scanning (%1/%2): %3")
            .arg(scannedCount + 1).arg(selectedRows.size()).arg(QFileInfo(track.currentPath).fileName()));
        
        QProcess proc;
        QStringList args = {"-nostats", "-i", track.currentPath, "-filter_complex", "ebur128=peak=true", "-f", "null", "-"};
        proc.start("ffmpeg", args);
        if (proc.waitForFinished(30000)) { 
            QString out = QString::fromUtf8(proc.readAllStandardError());
            
            double integratedLoudness = -99.0;
            double truePeakDb = 0.0;
            
            QRegularExpression reI("I:\\s*([+-]?\\d+\\.\\d+)\\s*LUFS");
            QRegularExpression rePeak("Peak:\\s*([+-]?\\d+\\.\\d+)\\s*dBFS");
            
            QRegularExpressionMatch matchI = reI.match(out);
            if (matchI.hasMatch()) {
                integratedLoudness = matchI.captured(1).toDouble();
            }
            QRegularExpressionMatch matchPeak = rePeak.match(out);
            if (matchPeak.hasMatch()) {
                truePeakDb = matchPeak.captured(1).toDouble();
            }
            
            if (integratedLoudness > -90.0) {
                double gain = -18.0 - integratedLoudness;
                double peak = std::pow(10.0, truePeakDb / 20.0);
                
                QString gainStr = QString("%1 dB").arg(gain, 0, 'f', 2);
                if (gain > 0) gainStr = "+" + gainStr;
                QString peakStr = QString("%1").arg(peak, 0, 'f', 6);
                
                track.metadata.customTags["REPLAYGAIN_TRACK_GAIN"] = gainStr;
                track.metadata.customTags["REPLAYGAIN_TRACK_PEAK"] = peakStr;
                track.isModified = true;
                scannedCount++;
            }
        }
        
        progress.setValue(scannedCount);
        QApplication::processEvents();
    }
    
    if (scannedCount > 0) {
        populateTable();
        updateFormFromSelection();
        QMessageBox::information(this, "ReplayGain Complete", 
            QString("Successfully scanned and calculated ReplayGain for %1 track(s).\n\n"
                    "Calculated gain & peak tags have been added to their Custom Tags. Click Save to write them to disk.")
            .arg(scannedCount));
    }
}

void TagEditorWidget::onAcoustIdScan() {
    QSet<int> selectedRows = selectedTrackIndices();
    if (selectedRows.isEmpty()) {
        QMessageBox::warning(this, "AcoustID Lookup", "Please select one or more tracks to scan.");
        return;
    }
    
    QProgressDialog progress("Fingerprinting tracks...", "Cancel", 0, selectedRows.size(), this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setValue(0);
    
    pushUndoState();
    
    int identifiedCount = 0;
    int idx = 0;
    
    for (int row : selectedRows) {
        if (progress.wasCanceled()) break;
        
        TrackEditInfo& track = m_tracks[row];
        progress.setLabelText(QString("Fingerprinting (%1/%2): %3")
            .arg(idx + 1).arg(selectedRows.size()).arg(QFileInfo(track.currentPath).fileName()));
            
        QProcess proc;
        proc.start("fpcalc", {"-json", track.currentPath});
        if (proc.waitForFinished(10000)) {
            QByteArray out = proc.readAllStandardOutput();
            QJsonDocument doc = QJsonDocument::fromJson(out);
            if (!doc.isNull() && doc.isObject()) {
                QJsonObject obj = doc.object();
                int duration = obj.value("duration").toInt();
                QString fingerprint = obj.value("fingerprint").toString();
                
                if (duration > 0 && !fingerprint.isEmpty()) {
                    progress.setLabelText(QString("Querying AcoustID (%1/%2): %3")
                        .arg(idx + 1).arg(selectedRows.size()).arg(QFileInfo(track.currentPath).fileName()));
                    
                    QUrl url("https://api.acoustid.org/v2/lookup");
                    QUrlQuery query;
                    query.addQueryItem("client", "8XaBEL6H");
                    query.addQueryItem("duration", QString::number(duration));
                    query.addQueryItem("fingerprint", fingerprint);
                    query.addQueryItem("meta", "recordings releases");
                    url.setQuery(query);
                    
                    QNetworkRequest req(url);
                    req.setRawHeader("User-Agent", "Tagsmith/1.0 ( dave@example.com )");
                    
                    QNetworkReply* reply = m_networkManager->get(req);
                    
                    QEventLoop loop;
                    connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
                    loop.exec();
                    
                    if (reply->error() == QNetworkReply::NoError) {
                        QByteArray resp = reply->readAll();
                        QJsonDocument respDoc = QJsonDocument::fromJson(resp);
                        if (!respDoc.isNull() && respDoc.isObject()) {
                            QJsonObject respObj = respDoc.object();
                            if (respObj.value("status").toString() == "ok") {
                                QJsonArray results = respObj.value("results").toArray();
                                if (!results.isEmpty()) {
                                    QJsonObject bestResult = results.at(0).toObject();
                                    QJsonArray recordings = bestResult.value("recordings").toArray();
                                    if (!recordings.isEmpty()) {
                                        QJsonObject bestRec = recordings.at(0).toObject();
                                        QString title = bestRec.value("title").toString();
                                        
                                        QString artist;
                                        QJsonArray artists = bestRec.value("artists").toArray();
                                        if (!artists.isEmpty()) {
                                            artist = artists.at(0).toObject().value("name").toString();
                                        }
                                        
                                        QString album;
                                        QString year;
                                        QJsonArray releases = bestRec.value("releases").toArray();
                                        if (!releases.isEmpty()) {
                                            QJsonObject bestRel = releases.at(0).toObject();
                                            album = bestRel.value("title").toString();
                                            
                                            QJsonValue dateVal = bestRel.value("date");
                                            if (dateVal.isObject()) {
                                                year = QString::number(dateVal.toObject().value("year").toInt());
                                            } else if (dateVal.isString()) {
                                                QString dateStr = dateVal.toString();
                                                if (dateStr.length() >= 4) year = dateStr.left(4);
                                            }
                                        }
                                        
                                        bool modified = false;
                                        if (!title.isEmpty() && !track.lockedFields.contains("title")) {
                                            track.metadata.title = title;
                                            modified = true;
                                        }
                                        if (!artist.isEmpty() && !track.lockedFields.contains("artist")) {
                                            track.metadata.artist = artist;
                                            modified = true;
                                        }
                                        if (!album.isEmpty() && !track.lockedFields.contains("album")) {
                                            track.metadata.album = album;
                                            modified = true;
                                        }
                                        if (!year.isEmpty() && !track.lockedFields.contains("year")) {
                                            track.metadata.year = year;
                                            modified = true;
                                        }
                                        
                                        if (modified) {
                                            track.isModified = true;
                                            identifiedCount++;
                                        }
                                    }
                                }
                            }
                        }
                    }
                    reply->deleteLater();
                }
            }
        }
        
        idx++;
        progress.setValue(idx);
        QApplication::processEvents();
    }
    
    if (identifiedCount > 0) {
        populateTable();
        updateFormFromSelection();
        QMessageBox::information(this, "AcoustID Complete", 
            QString("Successfully identified and populated tags for %1 track(s) using audio fingerprinting.")
            .arg(identifiedCount));
    } else {
        QMessageBox::warning(this, "AcoustID Result", "No matching track information found in AcoustID database.");
    }
}

void TagEditorWidget::onTableContextMenuRequested(const QPoint& pos) {
    QMenu menu(this);
    menu.setStyleSheet("QMenu { background-color: #1e1e2e; color: #cdd6f4; border: 1px solid #313244; }"
                       "QMenu::item:selected { background-color: #313244; color: #89b4fa; }");

    QTreeWidgetItem* clickedItem = m_treeFiles->itemAt(pos);
    bool isFolderHeader = (clickedItem && clickedItem->data(0, Qt::UserRole).toInt() == -1);

    if (isFolderHeader) {
        QAction* actSelectFolder = menu.addAction("📂 Select All Tracks in This Folder");
        connect(actSelectFolder, &QAction::triggered, this, [this, clickedItem]() {
            onTreeItemClicked(clickedItem, 0);
        });
        menu.addSeparator();
    }

    QMenu* albumTypeMenu = menu.addMenu("💿 Set Album Type (Honeycomb)");
    albumTypeMenu->setStyleSheet("QMenu { background-color: #1e1e2e; color: #cdd6f4; border: 1px solid #313244; }"
                                 "QMenu::item:selected { background-color: #313244; color: #89b4fa; }");
    for (const QString& preset : TagLibBackend::honeycombAlbumTypes()) {
        QAction* act = albumTypeMenu->addAction(preset);
        connect(act, &QAction::triggered, this, [this, preset]() {
            applyAlbumTypeToSelection(preset);
        });
    }
    albumTypeMenu->addSeparator();
    QAction* actClearType = albumTypeMenu->addAction("Clear Album Type");
    connect(actClearType, &QAction::triggered, this, [this]() {
        applyAlbumTypeToSelection("");
    });

    menu.addSeparator();

    QAction* actCopy = menu.addAction("📋 Copy Tags");
    QAction* actPaste = menu.addAction("📋 Paste Tags");
    actPaste->setEnabled(m_hasCopiedTags);

    menu.addSeparator();

    QAction* actAutoDisc = menu.addAction("💿 Auto-Set Disc # from Folder Name");
    QAction* actAutoNumFolder = menu.addAction("🔢 Auto-Number Tracks Per Folder");
    QAction* actImportList = menu.addAction("📋 Import Tracklist / CUE Sheet...");
    QAction* actEmbedArt = menu.addAction("🖼️ Embed Folder Artwork (cover.jpg → Tags)");
    QAction* actExportArt = menu.addAction("🖼️ Export Artwork to Folder (Tags → cover.jpg)");
    QAction* actOnline = menu.addAction("🌐 Fetch Online Metadata");
    QAction* actReplayGain = menu.addAction("🔊 Scan ReplayGain (ffmpeg)");
    QAction* actAcoustID = menu.addAction("🎧 Scan AcoustID Fingerprint");

    menu.addSeparator();
    QAction* actExpandAll = menu.addAction("▸ Expand All Folders");
    QAction* actCollapseAll = menu.addAction("▾ Collapse All Folders");

    connect(actCopy, &QAction::triggered, this, &TagEditorWidget::onCopyTags);
    connect(actPaste, &QAction::triggered, this, &TagEditorWidget::onPasteTags);
    connect(actAutoDisc, &QAction::triggered, this, &TagEditorWidget::onAutoSetDiscFromFolder);
    connect(actAutoNumFolder, &QAction::triggered, this, &TagEditorWidget::onAutoNumberPerFolder);
    connect(actImportList, &QAction::triggered, this, &TagEditorWidget::onImportTracklist);
    connect(actEmbedArt, &QAction::triggered, this, &TagEditorWidget::onEmbedFolderArtwork);
    connect(actExportArt, &QAction::triggered, this, &TagEditorWidget::onExportFolderArtwork);
    connect(actOnline, &QAction::triggered, this, &TagEditorWidget::onOnlineScrape);
    connect(actReplayGain, &QAction::triggered, this, &TagEditorWidget::onScanReplayGain);
    connect(actAcoustID, &QAction::triggered, this, &TagEditorWidget::onAcoustIdScan);
    connect(actExpandAll, &QAction::triggered, this, &TagEditorWidget::expandAllFolders);
    connect(actCollapseAll, &QAction::triggered, this, &TagEditorWidget::collapseAllFolders);

    menu.exec(m_treeFiles->viewport()->mapToGlobal(pos));
}

void TagEditorWidget::applyAlbumTypeToSelection(const QString& albumType) {
    QSet<int> selectedRows = selectedTrackIndices();
    if (selectedRows.isEmpty()) {
        QMessageBox::information(this, "No Selection", "Please select one or more tracks or a folder first.");
        return;
    }
    pushUndoState();
    for (int row : selectedRows) {
        if (!m_tracks[row].lockedFields.contains("albumType")) {
            m_tracks[row].metadata.albumType = albumType;
            m_tracks[row].isModified = true;
        }
    }
    populateTable();
    updateFormFromSelection();
    emit statusChanged(albumType.isEmpty()
        ? QString("Cleared Album Type for %1 track(s)").arg(selectedRows.size())
        : QString("Set Album Type to '%1' for %2 track(s)").arg(albumType).arg(selectedRows.size()));
}

void TagEditorWidget::onAutoSetDiscFromFolder() {
    if (m_tracks.isEmpty()) return;

    QSet<int> target = selectedTrackIndices();
    if (target.isEmpty()) {
        for (int i = 0; i < m_tracks.size(); ++i) target.insert(i);
    }

    QRegularExpression discRe("(?:^|[\\s_\\-\\(\\[])(?:cd|disc|disk)[\\s_\\-\\.]*0*(\\d+)(?:$|[\\s_\\-\\)\\]])",
                              QRegularExpression::CaseInsensitiveOption);

    // First pass: detect disc numbers and max disc per parent album directory
    QMap<QString, int> maxDiscPerParent;
    QMap<int, int> detectedDisc;
    for (int idx : target) {
        QFileInfo fi(m_tracks[idx].currentPath);
        QString folderName = fi.dir().dirName();
        QRegularExpressionMatch m = discRe.match(folderName);
        if (m.hasMatch()) {
            int discNum = m.captured(1).toInt();
            if (discNum > 0) {
                detectedDisc[idx] = discNum;
                QDir parentDir = fi.dir();
                parentDir.cdUp();
                QString parentKey = parentDir.absolutePath();
                if (discNum > maxDiscPerParent.value(parentKey, 0)) {
                    maxDiscPerParent[parentKey] = discNum;
                }
            }
        }
    }

    if (detectedDisc.isEmpty()) {
        QMessageBox::information(this, "Auto-Set Disc #",
            "No CD/Disc folder names (like CD1, CD2, Disc 1, Disc 2) were detected in the selected tracks.");
        return;
    }

    pushUndoState();
    int updated = 0;
    for (auto it = detectedDisc.constBegin(); it != detectedDisc.constEnd(); ++it) {
        int idx = it.key();
        int discNum = it.value();
        TrackEditInfo& t = m_tracks[idx];
        QFileInfo fi(t.currentPath);
        QDir parentDir = fi.dir();
        parentDir.cdUp();
        int totalDiscs = maxDiscPerParent.value(parentDir.absolutePath(), discNum);

        bool changed = false;
        if (!t.lockedFields.contains("disc")) {
            t.metadata.discNumber = QString::number(discNum);
            changed = true;
        }
        if (!t.lockedFields.contains("discTotal") && totalDiscs > 1) {
            t.metadata.discTotal = QString::number(totalDiscs);
            changed = true;
        }
        if (changed) {
            t.isModified = true;
            updated++;
        }
    }

    populateTable();
    updateFormFromSelection();
    emit statusChanged(QString("Auto-set Disc # from folder names for %1 track(s).").arg(updated));
}

void TagEditorWidget::onAutoNumberPerFolder() {
    if (m_tracks.isEmpty()) return;
    QList<int> target = selectedTrackIndicesSorted();
    if (target.isEmpty()) {
        for (int i = 0; i < m_tracks.size(); ++i) target.append(i);
    }

    // Group target indices by directory preserving order
    QMap<QString, QList<int>> byDir;
    QStringList dirOrder;
    for (int idx : target) {
        QString d = QFileInfo(m_tracks[idx].currentPath).absolutePath();
        if (!byDir.contains(d)) dirOrder.append(d);
        byDir[d].append(idx);
    }

    pushUndoState();
    int updated = 0;
    for (const QString& d : dirOrder) {
        const QList<int>& list = byDir[d];
        int total = list.size();
        for (int i = 0; i < total; ++i) {
            TrackEditInfo& t = m_tracks[list[i]];
            bool changed = false;
            if (!t.lockedFields.contains("track")) {
                t.metadata.track = QString("%1").arg(i + 1, 2, 10, QChar('0'));
                changed = true;
            }
            if (!t.lockedFields.contains("trackTotal")) {
                t.metadata.trackTotal = QString("%1").arg(total, 2, 10, QChar('0'));
                changed = true;
            }
            if (changed) {
                t.isModified = true;
                updated++;
            }
        }
    }

    populateTable();
    updateFormFromSelection();
    emit statusChanged(QString("Auto-numbered %1 track(s) independently across %2 folder(s).")
        .arg(updated).arg(dirOrder.size()));
}

// ============================================================================
// Phase 2 Tab 2: Live Rename & Organize (TagScanner-style)
// ============================================================================

void TagEditorWidget::setupRenameTab(QWidget* parent) {
    QVBoxLayout* lay = new QVBoxLayout(parent);
    lay->setContentsMargins(10, 10, 10, 10);
    lay->setSpacing(8);

    QLabel* title = new QLabel("Rename & Organize Files from Tags", parent);
    title->setStyleSheet("color: #89b4fa; font-weight: bold; font-size: 13px;");
    lay->addWidget(title);

    QLabel* hint = new QLabel(
        "Placeholders: %track%, %disc%, %title%, %artist%, %albumartist%, %album%, %albumtype%, %year%, %genre%\n"
        "Use '/' in the pattern to organize into folders (e.g. %albumartist%/%year% - %album%/%track% - %title%).",
        parent);
    hint->setWordWrap(true);
    hint->setStyleSheet("color: #a6adc8; font-size: 11px;");
    lay->addWidget(hint);

    QFormLayout* form = new QFormLayout();
    QHBoxLayout* renamePatLay = new QHBoxLayout();
    m_comboRenamePattern = new QComboBox(parent);
    m_comboRenamePattern->setEditable(true);
    {
        QSettings settings("Tagsmith", "Tagsmith");
        QStringList presets = settings.value("presets/renamePatterns").toStringList();
        if (presets.isEmpty()) {
            presets = {
                "%track% - %title%",
                "%track% - %artist% - %title%",
                "%disc%-%track% %title%",
                "%albumartist%/%year% - %album%/%track% - %title%",
                "%albumartist%/%album%/CD%disc%/%track% - %title%",
                "%albumartist%/[%albumtype%] %year% - %album%/%track% - %title%"
            };
        }
        m_comboRenamePattern->addItems(presets);
    }
    QPushButton* btnSaveRenamePreset = new QPushButton("+", parent);
    btnSaveRenamePreset->setFixedWidth(30);
    btnSaveRenamePreset->setToolTip("Save current pattern as a preset");
    QPushButton* btnDelRenamePreset = new QPushButton("-", parent);
    btnDelRenamePreset->setFixedWidth(30);
    btnDelRenamePreset->setToolTip("Remove selected pattern preset");
    renamePatLay->addWidget(m_comboRenamePattern, 1);
    renamePatLay->addWidget(btnSaveRenamePreset);
    renamePatLay->addWidget(btnDelRenamePreset);
    form->addRow("Pattern:", renamePatLay);

    connect(btnSaveRenamePreset, &QPushButton::clicked, this, &TagEditorWidget::onSaveRenamePreset);
    connect(btnDelRenamePreset, &QPushButton::clicked, this, &TagEditorWidget::onDeleteRenamePreset);

    QHBoxLayout* baseDirLay = new QHBoxLayout();
    m_editOrganizeBaseDir = new QLineEdit(parent);
    m_editOrganizeBaseDir->setPlaceholderText("(Optional) Base output folder — leave blank to rename in place");
    QPushButton* btnBrowseBase = new QPushButton("...", parent);
    btnBrowseBase->setFixedWidth(34);
    baseDirLay->addWidget(m_editOrganizeBaseDir, 1);
    baseDirLay->addWidget(btnBrowseBase);
    form->addRow("Base Folder:", baseDirLay);

    lay->addLayout(form);

    QHBoxLayout* optsLay = new QHBoxLayout();
    m_chkPadTrackNum = new QCheckBox("Pad Track # (01, 02...)", parent);
    m_chkPadTrackNum->setChecked(true);
    m_chkCleanEmptyDirs = new QCheckBox("Remove empty source folders", parent);
    m_chkCleanEmptyDirs->setChecked(true);
    optsLay->addWidget(m_chkPadTrackNum);
    optsLay->addWidget(m_chkCleanEmptyDirs);
    optsLay->addStretch();
    lay->addLayout(optsLay);

    m_tableRenamePreview = new QTableWidget(parent);
    m_tableRenamePreview->setColumnCount(2);
    m_tableRenamePreview->setHorizontalHeaderLabels({"Current File", "New Path Preview"});
    m_tableRenamePreview->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_tableRenamePreview->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tableRenamePreview->verticalHeader()->setVisible(false);
    lay->addWidget(m_tableRenamePreview, 1);

    QPushButton* btnApplyRename = new QPushButton("📝 Apply Rename / Organize to Selected", parent);
    btnApplyRename->setStyleSheet("QPushButton { background-color: #89b4fa; color: #11111b; font-weight: bold; padding: 8px; }"
                                  "QPushButton:hover { background-color: #b4befe; }");
    lay->addWidget(btnApplyRename);

    connect(btnBrowseBase, &QPushButton::clicked, this, [this]() {
        QString dir = QFileDialog::getExistingDirectory(this, "Select Base Output Folder", m_editOrganizeBaseDir->text());
        if (!dir.isEmpty()) m_editOrganizeBaseDir->setText(dir);
    });
    connect(m_comboRenamePattern, &QComboBox::currentTextChanged, this, &TagEditorWidget::updateRenamePreview);
    connect(m_editOrganizeBaseDir, &QLineEdit::textChanged, this, &TagEditorWidget::updateRenamePreview);
    connect(m_chkPadTrackNum, &QCheckBox::toggled, this, &TagEditorWidget::updateRenamePreview);
    connect(btnApplyRename, &QPushButton::clicked, this, &TagEditorWidget::onApplyLiveRename);
}

QString TagEditorWidget::formatPatternForTrack(const TrackEditInfo& track, const QString& pattern, bool padTrack) const {
    auto sanitize = [](QString s) -> QString {
        s.replace(QRegularExpression("[<>:\"|?*\\\\]"), "_");
        s.replace("/", "_");
        return s.trimmed();
    };

    QString trackNum = track.metadata.track.trimmed();
    if (padTrack && !trackNum.isEmpty()) {
        bool ok = false;
        int n = trackNum.toInt(&ok);
        if (ok && n > 0 && n < 10) trackNum = QString("0%1").arg(n);
    }

    QString albumArtist = track.metadata.albumArtist.trimmed().isEmpty()
        ? track.metadata.artist.trimmed()
        : track.metadata.albumArtist.trimmed();
    QString albumType = track.metadata.albumType.trimmed().isEmpty()
        ? QString("Studio")
        : track.metadata.albumType.trimmed();

    QString out = pattern;
    out.replace("%track%", sanitize(trackNum), Qt::CaseInsensitive);
    out.replace("%disc%", sanitize(track.metadata.discNumber), Qt::CaseInsensitive);
    out.replace("%title%", sanitize(track.metadata.title), Qt::CaseInsensitive);
    out.replace("%artist%", sanitize(track.metadata.artist), Qt::CaseInsensitive);
    out.replace("%albumartist%", sanitize(albumArtist), Qt::CaseInsensitive);
    out.replace("%album%", sanitize(track.metadata.album), Qt::CaseInsensitive);
    out.replace("%albumtype%", sanitize(albumType), Qt::CaseInsensitive);
    out.replace("%year%", sanitize(track.metadata.year), Qt::CaseInsensitive);
    out.replace("%genre%", sanitize(track.metadata.genre), Qt::CaseInsensitive);

    // Clean empty segments like "CD/" when disc is blank
    QStringList parts = out.split('/', Qt::SkipEmptyParts);
    for (QString& part : parts) {
        part = part.trimmed();
        part.remove(QRegularExpression("^[\\s\\-]+$"));
    }
    parts.removeAll("");
    return parts.join('/');
}

void TagEditorWidget::updateRenamePreview() {
    if (!m_tableRenamePreview) return;
    m_tableRenamePreview->setRowCount(0);

    QList<int> rows = selectedTrackIndicesSorted();
    if (rows.isEmpty()) {
        for (int i = 0; i < m_tracks.size(); ++i) rows.append(i);
    }

    QString pattern = m_comboRenamePattern->currentText().trimmed();
    QString baseDir = m_editOrganizeBaseDir->text().trimmed();
    bool pad = m_chkPadTrackNum->isChecked();

    for (int idx : rows) {
        const TrackEditInfo& t = m_tracks[idx];
        QFileInfo fi(t.currentPath);
        QString formatted = formatPatternForTrack(t, pattern, pad);
        QString ext = fi.suffix();
        QString targetDisplay = formatted.isEmpty() ? fi.fileName() : (formatted + "." + ext);
        if (!baseDir.isEmpty()) {
            targetDisplay = QDir(baseDir).filePath(targetDisplay);
        }

        int r = m_tableRenamePreview->rowCount();
        m_tableRenamePreview->insertRow(r);
        m_tableRenamePreview->setItem(r, 0, new QTableWidgetItem(fi.fileName()));
        QTableWidgetItem* newItem = new QTableWidgetItem(targetDisplay);
        newItem->setForeground(QBrush(QColor(166, 227, 161)));
        m_tableRenamePreview->setItem(r, 1, newItem);
    }
}

void TagEditorWidget::onApplyLiveRename() {
    QList<int> rows = selectedTrackIndicesSorted();
    if (rows.isEmpty()) {
        QMessageBox::warning(this, "No Selection", "Please select tracks or a folder to rename/organize.");
        return;
    }

    QString pattern = m_comboRenamePattern->currentText().trimmed();
    if (pattern.isEmpty()) return;

    QString baseDir = m_editOrganizeBaseDir->text().trimmed();
    bool pad = m_chkPadTrackNum->isChecked();
    bool cleanEmpty = m_chkCleanEmptyDirs->isChecked();

    emit aboutToSaveFiles();
    pushUndoState();

    int renamedCount = 0;
    int failCount = 0;
    QSet<QString> oldDirs;

    for (int idx : rows) {
        TrackEditInfo& t = m_tracks[idx];
        QFileInfo fi(t.currentPath);
        QString formatted = formatPatternForTrack(t, pattern, pad);
        if (formatted.isEmpty()) continue;

        QString relTarget = formatted + "." + fi.suffix();
        QString destPath = baseDir.isEmpty()
            ? QDir(fi.absolutePath()).filePath(relTarget)
            : QDir(baseDir).filePath(relTarget);
        destPath = QDir::cleanPath(destPath);

        if (destPath == t.currentPath) continue;

        QFileInfo destFi(destPath);
        QDir().mkpath(destFi.absolutePath());

        if (QFile::exists(destPath)) {
            failCount++;
            continue;
        }

        if (QFile::rename(t.currentPath, destPath)) {
            oldDirs.insert(fi.absolutePath());
            t.currentPath = destPath;
            renamedCount++;
        } else {
            failCount++;
        }
    }

    if (cleanEmpty) {
        for (const QString& d : oldDirs) {
            QDir dir(d);
            if (dir.entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty()) {
                dir.rmdir(d);
            }
        }
    }

    populateTable();
    updateFormFromSelection();
    updateRenamePreview();

    if (failCount > 0) {
        QMessageBox::warning(this, "Rename / Organize Completed",
            QString("Renamed/moved %1 file(s). Skipped %2 file(s) due to conflicts or errors.").arg(renamedCount).arg(failCount));
    } else if (renamedCount > 0) {
        emit statusChanged(QString("Renamed/organized %1 file(s).").arg(renamedCount));
        QMessageBox::information(this, "Rename / Organize Complete",
            QString("Successfully renamed/organized %1 file(s).").arg(renamedCount));
    }
}

// ============================================================================
// Phase 2 Tab 3: Live Generate (Filename -> Tag)
// ============================================================================

void TagEditorWidget::setupGenerateTab(QWidget* parent) {
    QVBoxLayout* lay = new QVBoxLayout(parent);
    lay->setContentsMargins(10, 10, 10, 10);
    lay->setSpacing(8);

    QLabel* title = new QLabel("Generate Tags from Filename / Folder Path", parent);
    title->setStyleSheet("color: #89b4fa; font-weight: bold; font-size: 13px;");
    lay->addWidget(title);

    QLabel* hint = new QLabel(
        "Placeholders: %track%, %disc%, %title%, %artist%, %albumartist%, %album%, %year%, %genre%, %dummy%\n"
        "Include '/' to parse parent folders too (e.g. %artist%/%year% - %album%/%track% - %title%).",
        parent);
    hint->setWordWrap(true);
    hint->setStyleSheet("color: #a6adc8; font-size: 11px;");
    lay->addWidget(hint);

    QHBoxLayout* patLay = new QHBoxLayout();
    patLay->addWidget(new QLabel("Pattern:", parent));
    m_comboGenPattern = new QComboBox(parent);
    m_comboGenPattern->setEditable(true);
    {
        QSettings settings("Tagsmith", "Tagsmith");
        QStringList presets = settings.value("presets/generatePatterns").toStringList();
        if (presets.isEmpty()) {
            presets = {
                "%track% - %title%",
                "%track% - %artist% - %title%",
                "%artist% - %title%",
                "%track%. %title%",
                "%disc%-%track% %title%",
                "%artist%/%album%/%track% - %title%",
                "%artist%/%year% - %album%/%track% - %title%"
            };
        }
        m_comboGenPattern->addItems(presets);
    }
    QPushButton* btnSaveGenPreset = new QPushButton("+", parent);
    btnSaveGenPreset->setFixedWidth(30);
    btnSaveGenPreset->setToolTip("Save current pattern as a preset");
    QPushButton* btnDelGenPreset = new QPushButton("-", parent);
    btnDelGenPreset->setFixedWidth(30);
    btnDelGenPreset->setToolTip("Remove selected pattern preset");
    patLay->addWidget(m_comboGenPattern, 1);
    patLay->addWidget(btnSaveGenPreset);
    patLay->addWidget(btnDelGenPreset);
    lay->addLayout(patLay);

    connect(btnSaveGenPreset, &QPushButton::clicked, this, &TagEditorWidget::onSaveGeneratePreset);
    connect(btnDelGenPreset, &QPushButton::clicked, this, &TagEditorWidget::onDeleteGeneratePreset);

    m_tableGenPreview = new QTableWidget(parent);
    m_tableGenPreview->setColumnCount(6);
    m_tableGenPreview->setHorizontalHeaderLabels({"File", "Track", "Artist", "Album", "Year", "Title"});
    m_tableGenPreview->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_tableGenPreview->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tableGenPreview->verticalHeader()->setVisible(false);
    lay->addWidget(m_tableGenPreview, 1);

    QPushButton* btnApplyGen = new QPushButton("⚡ Apply Parsed Tags to Selected", parent);
    btnApplyGen->setStyleSheet("QPushButton { background-color: #a6e3a1; color: #11111b; font-weight: bold; padding: 8px; }"
                               "QPushButton:hover { background-color: #94e2d5; }");
    lay->addWidget(btnApplyGen);

    connect(m_comboGenPattern, &QComboBox::currentTextChanged, this, &TagEditorWidget::updateGeneratePreview);
    connect(btnApplyGen, &QPushButton::clicked, this, &TagEditorWidget::onApplyLiveGenerate);
}

static QRegularExpression buildPatternRegex(const QString& pattern, QStringList& fieldOrder) {
    fieldOrder.clear();
    QString regexStr;
    QRegularExpression tokenRe("%([a-zA-Z]+)%");
    int lastPos = 0;
    auto it = tokenRe.globalMatch(pattern);
    while (it.hasNext()) {
        auto m = it.next();
        regexStr += QRegularExpression::escape(pattern.mid(lastPos, m.capturedStart() - lastPos));
        QString field = m.captured(1).toLower();
        fieldOrder.append(field);
        if (field == "track" || field == "disc" || field == "year") {
            regexStr += "(\\d+)";
        } else {
            regexStr += "([^/]+?)";
        }
        lastPos = m.capturedEnd();
    }
    regexStr += QRegularExpression::escape(pattern.mid(lastPos));
    return QRegularExpression("^" + regexStr + "$", QRegularExpression::CaseInsensitiveOption);
}

static QString extractTargetStringForPattern(const QString& filePath, const QString& pattern) {
    QFileInfo fi(filePath);
    int slashes = pattern.count('/');
    if (slashes == 0) return fi.completeBaseName();

    QStringList parts;
    parts.prepend(fi.completeBaseName());
    QDir d = fi.dir();
    for (int i = 0; i < slashes; ++i) {
        parts.prepend(d.dirName());
        if (!d.cdUp()) break;
    }
    return parts.join('/');
}

void TagEditorWidget::updateGeneratePreview() {
    if (!m_tableGenPreview) return;
    m_tableGenPreview->setRowCount(0);

    QList<int> rows = selectedTrackIndicesSorted();
    if (rows.isEmpty()) {
        for (int i = 0; i < m_tracks.size(); ++i) rows.append(i);
    }

    QString pattern = m_comboGenPattern->currentText().trimmed();
    QStringList fields;
    QRegularExpression re = buildPatternRegex(pattern, fields);

    for (int idx : rows) {
        const TrackEditInfo& t = m_tracks[idx];
        QString input = extractTargetStringForPattern(t.currentPath, pattern);
        QRegularExpressionMatch m = re.match(input);

        QMap<QString, QString> parsed;
        if (m.hasMatch()) {
            for (int f = 0; f < fields.size(); ++f) {
                parsed[fields[f]] = m.captured(f + 1).trimmed();
            }
        }

        int r = m_tableGenPreview->rowCount();
        m_tableGenPreview->insertRow(r);
        m_tableGenPreview->setItem(r, 0, new QTableWidgetItem(QFileInfo(t.currentPath).fileName()));
        m_tableGenPreview->setItem(r, 1, new QTableWidgetItem(parsed.value("track")));
        m_tableGenPreview->setItem(r, 2, new QTableWidgetItem(parsed.value("artist", parsed.value("albumartist"))));
        m_tableGenPreview->setItem(r, 3, new QTableWidgetItem(parsed.value("album")));
        m_tableGenPreview->setItem(r, 4, new QTableWidgetItem(parsed.value("year")));
        m_tableGenPreview->setItem(r, 5, new QTableWidgetItem(parsed.value("title")));
    }
}

void TagEditorWidget::onApplyLiveGenerate() {
    QList<int> rows = selectedTrackIndicesSorted();
    if (rows.isEmpty()) {
        QMessageBox::warning(this, "No Selection", "Please select tracks or a folder first.");
        return;
    }

    QString pattern = m_comboGenPattern->currentText().trimmed();
    QStringList fields;
    QRegularExpression re = buildPatternRegex(pattern, fields);

    pushUndoState();
    int matched = 0;
    for (int idx : rows) {
        TrackEditInfo& t = m_tracks[idx];
        QString input = extractTargetStringForPattern(t.currentPath, pattern);
        QRegularExpressionMatch m = re.match(input);
        if (!m.hasMatch()) continue;

        bool changed = false;
        for (int f = 0; f < fields.size(); ++f) {
            QString key = fields[f];
            QString val = m.captured(f + 1).trimmed();
            if (key == "title" && !t.lockedFields.contains("title")) { t.metadata.title = val; changed = true; }
            else if (key == "artist" && !t.lockedFields.contains("artist")) { t.metadata.artist = val; changed = true; }
            else if (key == "albumartist" && !t.lockedFields.contains("albumArtist")) { t.metadata.albumArtist = val; changed = true; }
            else if (key == "album" && !t.lockedFields.contains("album")) { t.metadata.album = val; changed = true; }
            else if (key == "year" && !t.lockedFields.contains("year")) { t.metadata.year = val; changed = true; }
            else if (key == "genre" && !t.lockedFields.contains("genre")) { t.metadata.genre = val; changed = true; }
            else if (key == "track" && !t.lockedFields.contains("track")) { t.metadata.track = val; changed = true; }
            else if (key == "disc" && !t.lockedFields.contains("disc")) { t.metadata.discNumber = val; changed = true; }
        }
        if (changed) {
            t.isModified = true;
            matched++;
        }
    }

    populateTable();
    updateFormFromSelection();
    emit statusChanged(QString("Generated tags from filenames for %1 of %2 selected track(s).").arg(matched).arg(rows.size()));
}

// ============================================================================
// Phase 2 Tab 4: Transform & Regex Find/Replace
// ============================================================================

void TagEditorWidget::setupTransformTab(QWidget* parent) {
    QScrollArea* scroll = new QScrollArea(parent);
    scroll->setWidgetResizable(true);
    scroll->setStyleSheet("QScrollArea { border: none; background: transparent; }");

    QWidget* inner = new QWidget(scroll);
    QVBoxLayout* lay = new QVBoxLayout(inner);
    lay->setContentsMargins(10, 10, 10, 10);
    lay->setSpacing(10);

    // Group 0: Saved Action Chains (Batch Recipes)
    QGroupBox* chainGroup = new QGroupBox("Saved Action Chains (Batch Recipes)", inner);
    QVBoxLayout* chainLay = new QVBoxLayout(chainGroup);
    QHBoxLayout* chainRow = new QHBoxLayout();
    m_comboActionChain = new QComboBox(chainGroup);
    loadActionChains();
    refreshActionChainCombo();

    QPushButton* btnRunChain = new QPushButton("▶ Run", chainGroup);
    btnRunChain->setStyleSheet("QPushButton { background-color: #a6e3a1; color: #11111b; font-weight: bold; }"
                               "QPushButton:hover { background-color: #94e2d5; }");
    QPushButton* btnEditChain = new QPushButton("Edit / New...", chainGroup);
    QPushButton* btnDelChain = new QPushButton("🗑", chainGroup);
    btnDelChain->setFixedWidth(32);
    btnDelChain->setToolTip("Delete selected action chain");

    chainRow->addWidget(m_comboActionChain, 1);
    chainRow->addWidget(btnRunChain);
    chainRow->addWidget(btnEditChain);
    chainRow->addWidget(btnDelChain);
    chainLay->addLayout(chainRow);
    lay->addWidget(chainGroup);

    connect(btnRunChain, &QPushButton::clicked, this, &TagEditorWidget::onRunActionChain);
    connect(btnEditChain, &QPushButton::clicked, this, &TagEditorWidget::onEditActionChain);
    connect(btnDelChain, &QPushButton::clicked, this, &TagEditorWidget::onDeleteActionChain);

    // Group 1: Find & Replace
    QGroupBox* frGroup = new QGroupBox("Find & Replace (with Regex)", inner);
    QFormLayout* frForm = new QFormLayout(frGroup);

    m_comboFindField = new QComboBox(frGroup);
    m_comboFindField->addItems({"All Text Fields", "Title", "Artist", "Album", "Album Artist", "Album Type", "Genre", "Comment"});
    m_editFindText = new QLineEdit(frGroup);
    m_editFindText->setPlaceholderText("Text or regex to find...");
    m_editReplaceText = new QLineEdit(frGroup);
    m_editReplaceText->setPlaceholderText("Replacement text...");

    QHBoxLayout* frOpts = new QHBoxLayout();
    m_chkFindRegex = new QCheckBox("Regular Expression", frGroup);
    m_chkFindCase = new QCheckBox("Case Sensitive", frGroup);
    frOpts->addWidget(m_chkFindRegex);
    frOpts->addWidget(m_chkFindCase);
    frOpts->addStretch();

    QPushButton* btnReplace = new QPushButton("Replace in Selected Tracks", frGroup);
    btnReplace->setStyleSheet("QPushButton { background-color: #89b4fa; color: #11111b; font-weight: bold; }");

    frForm->addRow("Field:", m_comboFindField);
    frForm->addRow("Find:", m_editFindText);
    frForm->addRow("Replace:", m_editReplaceText);
    frForm->addRow("", frOpts);
    frForm->addRow("", btnReplace);
    lay->addWidget(frGroup);

    connect(btnReplace, &QPushButton::clicked, this, &TagEditorWidget::onApplyFindReplace);

    // Group 2: Multi-Disc, Folder & Artwork Automation
    QGroupBox* discGroup = new QGroupBox("Multi-Disc, Folder & Artwork Automation", inner);
    QVBoxLayout* discLay = new QVBoxLayout(discGroup);
    QPushButton* btnAutoDisc = new QPushButton("💿 Auto-Set Disc # from Folder (CD1/CD2)", discGroup);
    QPushButton* btnAutoNumFolder = new QPushButton("🔢 Auto-Number Tracks Per Folder (1..N each)", discGroup);
    QPushButton* btnEmbedArt = new QPushButton("🖼️ Embed Folder Artwork (cover.jpg → Tags)", discGroup);
    QPushButton* btnExportArt = new QPushButton("🖼️ Export Artwork to Folder (Tags → cover.jpg)", discGroup);
    QPushButton* btnImportList = new QPushButton("📋 Import Tracklist / CUE Sheet...", discGroup);
    discLay->addWidget(btnAutoDisc);
    discLay->addWidget(btnAutoNumFolder);
    discLay->addWidget(btnEmbedArt);
    discLay->addWidget(btnExportArt);
    discLay->addWidget(btnImportList);
    lay->addWidget(discGroup);

    connect(btnAutoDisc, &QPushButton::clicked, this, &TagEditorWidget::onAutoSetDiscFromFolder);
    connect(btnAutoNumFolder, &QPushButton::clicked, this, &TagEditorWidget::onAutoNumberPerFolder);
    connect(btnEmbedArt, &QPushButton::clicked, this, &TagEditorWidget::onEmbedFolderArtwork);
    connect(btnExportArt, &QPushButton::clicked, this, &TagEditorWidget::onExportFolderArtwork);
    connect(btnImportList, &QPushButton::clicked, this, &TagEditorWidget::onImportTracklist);

    // Group 3: Quick Casing & Cleanup
    QGroupBox* cleanGroup = new QGroupBox("One-Click Tag Transformations", inner);
    QGridLayout* grid = new QGridLayout(cleanGroup);

    auto addTransformBtn = [&](const QString& label, const QString& id, int r, int c) {
        QPushButton* b = new QPushButton(label, cleanGroup);
        grid->addWidget(b, r, c);
        connect(b, &QPushButton::clicked, this, [this, id]() { applyBatchTransform(id, true); });
    };

    addTransformBtn("Title Case", "title_case", 0, 0);
    addTransformBtn("Sentence case", "sentence_case", 0, 1);
    addTransformBtn("UPPERCASE", "upper_case", 1, 0);
    addTransformBtn("lowercase", "lower_case", 1, 1);
    addTransformBtn("Swap Artist ↔ Title", "swap_artist_title", 2, 0);
    addTransformBtn("Artist → Album Artist", "copy_artist_albumartist", 2, 1);
    addTransformBtn("Set Various Artists", "various_artists", 3, 0);
    addTransformBtn("Strip Track # Prefix", "strip_track_numbers", 3, 1);
    addTransformBtn("Clean _ and %20", "clean_underscores", 4, 0);
    addTransformBtn("Trim Whitespace", "trim_whitespaces", 4, 1);

    lay->addWidget(cleanGroup);
    lay->addStretch();

    scroll->setWidget(inner);
    QVBoxLayout* outer = new QVBoxLayout(parent);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(scroll);
}

void TagEditorWidget::onApplyFindReplace() {
    QSet<int> selectedRows = selectedTrackIndices();
    if (selectedRows.isEmpty()) {
        QMessageBox::warning(this, "No Selection", "Please select one or more tracks or a folder first.");
        return;
    }

    QString findStr = m_editFindText->text();
    if (findStr.isEmpty()) return;
    QString repStr = m_editReplaceText->text();
    bool useRegex = m_chkFindRegex->isChecked();
    Qt::CaseSensitivity cs = m_chkFindCase->isChecked() ? Qt::CaseSensitive : Qt::CaseInsensitive;
    QString targetField = m_comboFindField->currentText();

    QRegularExpression re;
    if (useRegex) {
        re = QRegularExpression(findStr, cs == Qt::CaseSensitive ? QRegularExpression::NoPatternOption : QRegularExpression::CaseInsensitiveOption);
        if (!re.isValid()) {
            QMessageBox::warning(this, "Invalid Regex", "Regular expression error: " + re.errorString());
            return;
        }
    }

    auto replaceIn = [&](QString& s) -> bool {
        QString before = s;
        if (useRegex) s.replace(re, repStr);
        else s.replace(findStr, repStr, cs);
        return s != before;
    };

    pushUndoState();
    int modifiedTracks = 0;
    for (int row : selectedRows) {
        TrackEditInfo& t = m_tracks[row];
        bool changed = false;
        bool all = (targetField == "All Text Fields");

        if ((all || targetField == "Title") && !t.lockedFields.contains("title")) changed |= replaceIn(t.metadata.title);
        if ((all || targetField == "Artist") && !t.lockedFields.contains("artist")) changed |= replaceIn(t.metadata.artist);
        if ((all || targetField == "Album") && !t.lockedFields.contains("album")) changed |= replaceIn(t.metadata.album);
        if ((all || targetField == "Album Artist") && !t.lockedFields.contains("albumArtist")) changed |= replaceIn(t.metadata.albumArtist);
        if ((all || targetField == "Album Type") && !t.lockedFields.contains("albumType")) changed |= replaceIn(t.metadata.albumType);
        if ((all || targetField == "Genre") && !t.lockedFields.contains("genre")) changed |= replaceIn(t.metadata.genre);
        if ((all || targetField == "Comment") && !t.lockedFields.contains("comment")) changed |= replaceIn(t.metadata.comment);

        if (changed) {
            t.isModified = true;
            modifiedTracks++;
        }
    }

    populateTable();
    updateFormFromSelection();
    emit statusChanged(QString("Find & Replace updated %1 track(s).").arg(modifiedTracks));
}

void TagEditorWidget::applyBatchTransform(const QString& actionId, bool pushUndo) {
    QSet<int> selectedRows = selectedTrackIndices();
    if (selectedRows.isEmpty()) {
        if (pushUndo) {
            QMessageBox::warning(this, "No Selection", "Please select one or more tracks or a folder first.");
        }
        return;
    }

    auto toTitleCase = [](const QString& in) -> QString {
        QStringList words = in.split(' ');
        for (QString& w : words) {
            if (!w.isEmpty()) w = w[0].toUpper() + w.mid(1).toLower();
        }
        return words.join(' ');
    };

    auto toSentenceCase = [](const QString& in) -> QString {
        QString s = in.trimmed().toLower();
        if (!s.isEmpty()) s[0] = s[0].toUpper();
        return s;
    };

    if (pushUndo) pushUndoState();
    int updated = 0;
    for (int row : selectedRows) {
        TrackEditInfo& t = m_tracks[row];
        bool changed = false;

        auto transformTextFields = [&](std::function<QString(const QString&)> fn) {
            auto applyOne = [&](QString& field, const QString& lockKey) {
                if (!t.lockedFields.contains(lockKey)) {
                    QString nv = fn(field);
                    if (nv != field) { field = nv; changed = true; }
                }
            };
            applyOne(t.metadata.title, "title");
            applyOne(t.metadata.artist, "artist");
            applyOne(t.metadata.album, "album");
            applyOne(t.metadata.albumArtist, "albumArtist");
        };

        if (actionId == "title_case") {
            transformTextFields(toTitleCase);
        } else if (actionId == "sentence_case") {
            transformTextFields(toSentenceCase);
        } else if (actionId == "upper_case") {
            transformTextFields([](const QString& s) { return s.toUpper(); });
        } else if (actionId == "lower_case") {
            transformTextFields([](const QString& s) { return s.toLower(); });
        } else if (actionId == "clean_underscores") {
            transformTextFields([](QString s) {
                s.replace('_', ' ');
                s.replace("%20", " ");
                s.replace(QRegularExpression("\\s{2,}"), " ");
                return s.trimmed();
            });
        } else if (actionId == "various_artists") {
            if (!t.lockedFields.contains("albumArtist")) { t.metadata.albumArtist = "Various Artists"; changed = true; }
        } else if (actionId == "swap_artist_title") {
            if (!t.lockedFields.contains("artist") && !t.lockedFields.contains("title")) {
                std::swap(t.metadata.artist, t.metadata.title);
                changed = true;
            }
        } else if (actionId == "strip_track_numbers") {
            if (!t.lockedFields.contains("title")) {
                QString before = t.metadata.title;
                t.metadata.title.remove(QRegularExpression("^\\d+\\s*(?:-|\\.)?\\s*"));
                if (t.metadata.title != before) changed = true;
            }
        } else if (actionId == "copy_artist_albumartist") {
            if (!t.lockedFields.contains("albumArtist")) { t.metadata.albumArtist = t.metadata.artist; changed = true; }
        } else if (actionId == "trim_whitespaces") {
            transformTextFields([](const QString& s) { return s.trimmed(); });
        } else if (actionId == "optimize_artwork_600") {
            if (!t.lockedFields.contains("artwork") && !t.coverData.isEmpty()) {
                QImage img;
                if (img.loadFromData(t.coverData) && (img.width() > 600 || img.height() > 600 || t.coverData.size() > 300 * 1024)) {
                    QImage scaled = (img.width() > 600 || img.height() > 600)
                        ? img.scaled(600, 600, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                        : img;
                    QByteArray optData;
                    QBuffer buf(&optData);
                    buf.open(QIODevice::WriteOnly);
                    if (scaled.save(&buf, "JPG", 85) && optData.size() < t.coverData.size()) {
                        t.coverData = optData;
                        t.coverMimeType = "image/jpeg";
                        t.coverChanged = true;
                        changed = true;
                    }
                }
            }
        }

        if (changed) {
            t.isModified = true;
            updated++;
        }
    }

    if (pushUndo) {
        populateTable();
        updateFormFromSelection();
        emit statusChanged(QString("Applied transform to %1 track(s).").arg(updated));
    }
}

// ============================================================================
// Saved Presets (Rename & Generate) + Action Chains (Batch Recipes)
// ============================================================================

void TagEditorWidget::onSaveRenamePreset() {
    QString text = m_comboRenamePattern->currentText().trimmed();
    if (text.isEmpty()) return;
    if (m_comboRenamePattern->findText(text) == -1) {
        m_comboRenamePattern->addItem(text);
    }
    QStringList all;
    for (int i = 0; i < m_comboRenamePattern->count(); ++i) all.append(m_comboRenamePattern->itemText(i));
    QSettings settings("Tagsmith", "Tagsmith");
    settings.setValue("presets/renamePatterns", all);
    emit statusChanged("Saved Rename/Organize pattern preset: " + text);
}

void TagEditorWidget::onDeleteRenamePreset() {
    int idx = m_comboRenamePattern->currentIndex();
    if (idx < 0 || m_comboRenamePattern->count() <= 1) return;
    m_comboRenamePattern->removeItem(idx);
    QStringList all;
    for (int i = 0; i < m_comboRenamePattern->count(); ++i) all.append(m_comboRenamePattern->itemText(i));
    QSettings settings("Tagsmith", "Tagsmith");
    settings.setValue("presets/renamePatterns", all);
    emit statusChanged("Removed Rename/Organize pattern preset.");
}

void TagEditorWidget::onSaveGeneratePreset() {
    QString text = m_comboGenPattern->currentText().trimmed();
    if (text.isEmpty()) return;
    if (m_comboGenPattern->findText(text) == -1) {
        m_comboGenPattern->addItem(text);
    }
    QStringList all;
    for (int i = 0; i < m_comboGenPattern->count(); ++i) all.append(m_comboGenPattern->itemText(i));
    QSettings settings("Tagsmith", "Tagsmith");
    settings.setValue("presets/generatePatterns", all);
    emit statusChanged("Saved Generate pattern preset: " + text);
}

void TagEditorWidget::onDeleteGeneratePreset() {
    int idx = m_comboGenPattern->currentIndex();
    if (idx < 0 || m_comboGenPattern->count() <= 1) return;
    m_comboGenPattern->removeItem(idx);
    QStringList all;
    for (int i = 0; i < m_comboGenPattern->count(); ++i) all.append(m_comboGenPattern->itemText(i));
    QSettings settings("Tagsmith", "Tagsmith");
    settings.setValue("presets/generatePatterns", all);
    emit statusChanged("Removed Generate pattern preset.");
}

static QList<QPair<QString, QString>> availableChainSteps() {
    return {
        {"trim_whitespaces", "Trim Whitespace"},
        {"clean_underscores", "Clean '_' and '%20'"},
        {"strip_track_numbers", "Strip Track # Prefix from Title"},
        {"title_case", "Title Case"},
        {"sentence_case", "Sentence case"},
        {"upper_case", "UPPERCASE"},
        {"lower_case", "lowercase"},
        {"swap_artist_title", "Swap Artist ↔ Title"},
        {"copy_artist_albumartist", "Copy Artist → Album Artist"},
        {"various_artists", "Set Album Artist = Various Artists"},
        {"auto_disc_from_folder", "Auto-Set Disc # from Folder (CD1/CD2)"},
        {"auto_number_per_folder", "Auto-Number Tracks Per Folder (1..N)"},
        {"embed_folder_artwork", "Embed Folder Artwork (cover.jpg, missing only)"},
        {"optimize_artwork_600", "Optimize Artwork (max 600px JPEG 85%)"}
    };
}

static QString stepLabelForId(const QString& id) {
    for (const auto& p : availableChainSteps()) {
        if (p.first == id) return p.second;
    }
    return id;
}

void TagEditorWidget::loadActionChains() {
    m_actionChains.clear();
    QSettings settings("Tagsmith", "Tagsmith");
    QByteArray raw = settings.value("presets/actionChainsJson").toByteArray();
    if (!raw.isEmpty()) {
        QJsonDocument doc = QJsonDocument::fromJson(raw);
        if (doc.isArray()) {
            for (const QJsonValue& v : doc.array()) {
                QJsonObject obj = v.toObject();
                ActionChain ch;
                ch.name = obj["name"].toString();
                for (const QJsonValue& s : obj["steps"].toArray()) {
                    ch.steps.append(s.toString());
                }
                if (!ch.name.isEmpty() && !ch.steps.isEmpty()) {
                    m_actionChains.append(ch);
                }
            }
        }
    }

    if (m_actionChains.isEmpty()) {
        m_actionChains.append({"Standard Album Cleanup", {
            "trim_whitespaces", "clean_underscores", "title_case",
            "auto_disc_from_folder", "auto_number_per_folder"
        }});
        m_actionChains.append({"Compilation Prep", {
            "trim_whitespaces", "various_artists", "strip_track_numbers", "auto_number_per_folder"
        }});
        m_actionChains.append({"Quick Title & Art Polish", {
            "trim_whitespaces", "clean_underscores", "strip_track_numbers",
            "embed_folder_artwork", "optimize_artwork_600"
        }});
    }
}

void TagEditorWidget::saveActionChains() {
    QJsonArray arr;
    for (const auto& ch : m_actionChains) {
        QJsonObject obj;
        obj["name"] = ch.name;
        QJsonArray steps;
        for (const QString& s : ch.steps) steps.append(s);
        obj["steps"] = steps;
        arr.append(obj);
    }
    QSettings settings("Tagsmith", "Tagsmith");
    settings.setValue("presets/actionChainsJson", QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

void TagEditorWidget::refreshActionChainCombo() {
    if (!m_comboActionChain) return;
    QString current = m_comboActionChain->currentText();
    m_comboActionChain->clear();
    for (const auto& ch : m_actionChains) {
        m_comboActionChain->addItem(ch.name);
    }
    int idx = m_comboActionChain->findText(current);
    if (idx >= 0) m_comboActionChain->setCurrentIndex(idx);
}

void TagEditorWidget::onRunActionChain() {
    int chainIdx = m_comboActionChain ? m_comboActionChain->currentIndex() : -1;
    if (chainIdx < 0 || chainIdx >= m_actionChains.size()) return;

    QSet<int> selectedRows = selectedTrackIndices();
    if (selectedRows.isEmpty()) {
        QMessageBox::warning(this, "No Selection", "Please select one or more tracks or a folder before running an action chain.");
        return;
    }

    const ActionChain& chain = m_actionChains[chainIdx];
    pushUndoState();

    for (const QString& step : chain.steps) {
        if (step == "auto_disc_from_folder") {
            QRegularExpression discRe("(?:^|[\\s_\\-\\(\\[])(?:cd|disc|disk)[\\s_\\-\\.]*0*(\\d+)(?:$|[\\s_\\-\\)\\]])",
                                      QRegularExpression::CaseInsensitiveOption);
            QMap<QString, int> maxDiscPerParent;
            QMap<int, int> detectedDisc;
            for (int idx : selectedRows) {
                QFileInfo fi(m_tracks[idx].currentPath);
                QRegularExpressionMatch m = discRe.match(fi.dir().dirName());
                if (m.hasMatch()) {
                    int dn = m.captured(1).toInt();
                    if (dn > 0) {
                        detectedDisc[idx] = dn;
                        QDir p = fi.dir(); p.cdUp();
                        if (dn > maxDiscPerParent.value(p.absolutePath(), 0)) maxDiscPerParent[p.absolutePath()] = dn;
                    }
                }
            }
            for (auto it = detectedDisc.constBegin(); it != detectedDisc.constEnd(); ++it) {
                TrackEditInfo& t = m_tracks[it.key()];
                QDir p = QFileInfo(t.currentPath).dir(); p.cdUp();
                int totalDiscs = maxDiscPerParent.value(p.absolutePath(), it.value());
                bool changed = false;
                if (!t.lockedFields.contains("disc")) { t.metadata.discNumber = QString::number(it.value()); changed = true; }
                if (!t.lockedFields.contains("discTotal") && totalDiscs > 1) { t.metadata.discTotal = QString::number(totalDiscs); changed = true; }
                if (changed) t.isModified = true;
            }
        } else if (step == "auto_number_per_folder") {
            QList<int> sorted = selectedTrackIndicesSorted();
            QMap<QString, QList<int>> byDir;
            QStringList dirOrder;
            for (int idx : sorted) {
                QString d = QFileInfo(m_tracks[idx].currentPath).absolutePath();
                if (!byDir.contains(d)) dirOrder.append(d);
                byDir[d].append(idx);
            }
            for (const QString& d : dirOrder) {
                const QList<int>& list = byDir[d];
                int total = list.size();
                for (int i = 0; i < total; ++i) {
                    TrackEditInfo& t = m_tracks[list[i]];
                    bool changed = false;
                    if (!t.lockedFields.contains("track")) { t.metadata.track = QString("%1").arg(i + 1, 2, 10, QChar('0')); changed = true; }
                    if (!t.lockedFields.contains("trackTotal")) { t.metadata.trackTotal = QString("%1").arg(total, 2, 10, QChar('0')); changed = true; }
                    if (changed) t.isModified = true;
                }
            }
        } else if (step == "embed_folder_artwork") {
            runEmbedFolderArtworkInternal(selectedRows, false);
        } else {
            applyBatchTransform(step, false);
        }
    }

    populateTable();
    updateFormFromSelection();
    emit statusChanged(QString("Ran action chain '%1' (%2 steps) on %3 track(s).")
        .arg(chain.name).arg(chain.steps.size()).arg(selectedRows.size()));
}

void TagEditorWidget::onEditActionChain() {
    int currentIdx = m_comboActionChain ? m_comboActionChain->currentIndex() : -1;
    QDialog dlg(this);
    dlg.setWindowTitle("Action Chain Editor");
    dlg.resize(640, 440);
    dlg.setStyleSheet(
        "QDialog { background-color: #1e1e2e; color: #cdd6f4; }"
        "QListWidget { background-color: #11111b; color: #cdd6f4; border: 1px solid #313244; border-radius: 4px; }"
        "QLineEdit { background-color: #313244; color: #cdd6f4; border: 1px solid #45475a; border-radius: 4px; padding: 4px 8px; }"
        "QPushButton { background-color: #313244; color: #cdd6f4; border: 1px solid #45475a; border-radius: 4px; padding: 5px 10px; font-weight: bold; }"
        "QPushButton:hover { background-color: #45475a; }"
    );

    QVBoxLayout* mainLay = new QVBoxLayout(&dlg);
    QHBoxLayout* nameLay = new QHBoxLayout();
    nameLay->addWidget(new QLabel("Chain Name:", &dlg));
    QLineEdit* editName = new QLineEdit(&dlg);
    if (currentIdx >= 0 && currentIdx < m_actionChains.size()) {
        editName->setText(m_actionChains[currentIdx].name);
    } else {
        editName->setPlaceholderText("e.g. Vinyl Rip Cleanup");
    }
    nameLay->addWidget(editName, 1);
    mainLay->addLayout(nameLay);

    QHBoxLayout* listsLay = new QHBoxLayout();
    QVBoxLayout* leftCol = new QVBoxLayout();
    leftCol->addWidget(new QLabel("Available Steps:", &dlg));
    QListWidget* listAvail = new QListWidget(&dlg);
    for (const auto& p : availableChainSteps()) {
        QListWidgetItem* it = new QListWidgetItem(p.second, listAvail);
        it->setData(Qt::UserRole, p.first);
    }
    leftCol->addWidget(listAvail);

    QVBoxLayout* midBtns = new QVBoxLayout();
    midBtns->addStretch();
    QPushButton* btnAdd = new QPushButton("Add →", &dlg);
    QPushButton* btnRem = new QPushButton("← Remove", &dlg);
    QPushButton* btnUp = new QPushButton("↑ Up", &dlg);
    QPushButton* btnDown = new QPushButton("↓ Down", &dlg);
    midBtns->addWidget(btnAdd);
    midBtns->addWidget(btnRem);
    midBtns->addSpacing(12);
    midBtns->addWidget(btnUp);
    midBtns->addWidget(btnDown);
    midBtns->addStretch();

    QVBoxLayout* rightCol = new QVBoxLayout();
    rightCol->addWidget(new QLabel("Steps in Chain (executed in order):", &dlg));
    QListWidget* listChosen = new QListWidget(&dlg);
    if (currentIdx >= 0 && currentIdx < m_actionChains.size()) {
        for (const QString& stepId : m_actionChains[currentIdx].steps) {
            QListWidgetItem* it = new QListWidgetItem(stepLabelForId(stepId), listChosen);
            it->setData(Qt::UserRole, stepId);
        }
    }
    rightCol->addWidget(listChosen);

    listsLay->addLayout(leftCol, 1);
    listsLay->addLayout(midBtns);
    listsLay->addLayout(rightCol, 1);
    mainLay->addLayout(listsLay, 1);

    QHBoxLayout* botBtns = new QHBoxLayout();
    botBtns->addStretch();
    QPushButton* btnCancel = new QPushButton("Cancel", &dlg);
    QPushButton* btnSave = new QPushButton("Save Chain", &dlg);
    btnSave->setStyleSheet("QPushButton { background-color: #a6e3a1; color: #11111b; font-weight: bold; }");
    botBtns->addWidget(btnCancel);
    botBtns->addWidget(btnSave);
    mainLay->addLayout(botBtns);

    connect(btnAdd, &QPushButton::clicked, &dlg, [&]() {
        QListWidgetItem* cur = listAvail->currentItem();
        if (!cur) return;
        QListWidgetItem* copy = new QListWidgetItem(cur->text(), listChosen);
        copy->setData(Qt::UserRole, cur->data(Qt::UserRole));
    });
    connect(listAvail, &QListWidget::itemDoubleClicked, &dlg, [&](QListWidgetItem* cur) {
        if (!cur) return;
        QListWidgetItem* copy = new QListWidgetItem(cur->text(), listChosen);
        copy->setData(Qt::UserRole, cur->data(Qt::UserRole));
    });
    connect(btnRem, &QPushButton::clicked, &dlg, [&]() {
        int r = listChosen->currentRow();
        if (r >= 0) delete listChosen->takeItem(r);
    });
    connect(btnUp, &QPushButton::clicked, &dlg, [&]() {
        int r = listChosen->currentRow();
        if (r > 0) {
            QListWidgetItem* it = listChosen->takeItem(r);
            listChosen->insertItem(r - 1, it);
            listChosen->setCurrentRow(r - 1);
        }
    });
    connect(btnDown, &QPushButton::clicked, &dlg, [&]() {
        int r = listChosen->currentRow();
        if (r >= 0 && r + 1 < listChosen->count()) {
            QListWidgetItem* it = listChosen->takeItem(r);
            listChosen->insertItem(r + 1, it);
            listChosen->setCurrentRow(r + 1);
        }
    });
    connect(btnCancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(btnSave, &QPushButton::clicked, &dlg, [&]() {
        if (editName->text().trimmed().isEmpty() || listChosen->count() == 0) {
            QMessageBox::warning(&dlg, "Invalid Chain", "Please enter a name and add at least one step.");
            return;
        }
        dlg.accept();
    });

    if (dlg.exec() != QDialog::Accepted) return;

    ActionChain updated;
    updated.name = editName->text().trimmed();
    for (int i = 0; i < listChosen->count(); ++i) {
        updated.steps.append(listChosen->item(i)->data(Qt::UserRole).toString());
    }

    int existing = -1;
    for (int i = 0; i < m_actionChains.size(); ++i) {
        if (m_actionChains[i].name.compare(updated.name, Qt::CaseInsensitive) == 0) {
            existing = i;
            break;
        }
    }
    if (existing >= 0) {
        m_actionChains[existing] = updated;
    } else {
        m_actionChains.append(updated);
    }

    saveActionChains();
    refreshActionChainCombo();
    m_comboActionChain->setCurrentText(updated.name);
    emit statusChanged("Saved action chain: " + updated.name);
}

void TagEditorWidget::onDeleteActionChain() {
    int idx = m_comboActionChain ? m_comboActionChain->currentIndex() : -1;
    if (idx < 0 || idx >= m_actionChains.size()) return;
    QString name = m_actionChains[idx].name;
    m_actionChains.removeAt(idx);
    saveActionChains();
    refreshActionChainCombo();
    emit statusChanged("Deleted action chain: " + name);
}

// ============================================================================
// Folder Artwork Batch Sync (cover.jpg / folder.jpg)
// ============================================================================

static QString findCoverFileInDir(const QString& dirPath) {
    static const QStringList preferred = {
        "cover.jpg", "cover.jpeg", "cover.png",
        "folder.jpg", "folder.jpeg", "folder.png",
        "front.jpg", "front.jpeg", "front.png"
    };
    QDir dir(dirPath);
    QStringList files = dir.entryList(QStringList() << "*.jpg" << "*.jpeg" << "*.png", QDir::Files);
    for (const QString& want : preferred) {
        for (const QString& f : files) {
            if (f.compare(want, Qt::CaseInsensitive) == 0) {
                return dir.filePath(f);
            }
        }
    }
    return QString();
}

int TagEditorWidget::runEmbedFolderArtworkInternal(const QSet<int>& target, bool overwriteExisting) {
    QMap<QString, QPair<QByteArray, QString>> dirCoverCache;
    int updated = 0;

    for (int idx : target) {
        TrackEditInfo& t = m_tracks[idx];
        if (t.lockedFields.contains("artwork")) continue;
        if (!overwriteExisting && !t.coverData.isEmpty()) continue;

        QString dir = QFileInfo(t.currentPath).absolutePath();
        if (!dirCoverCache.contains(dir)) {
            QString coverPath = findCoverFileInDir(dir);
            if (!coverPath.isEmpty()) {
                QFile f(coverPath);
                if (f.open(QIODevice::ReadOnly)) {
                    QByteArray data = f.readAll();
                    QString mime = coverPath.endsWith(".png", Qt::CaseInsensitive) ? "image/png" : "image/jpeg";
                    dirCoverCache[dir] = {data, mime};
                } else {
                    dirCoverCache[dir] = {QByteArray(), QString()};
                }
            } else {
                dirCoverCache[dir] = {QByteArray(), QString()};
            }
        }

        const auto& cached = dirCoverCache[dir];
        if (!cached.first.isEmpty()) {
            t.coverData = cached.first;
            t.coverMimeType = cached.second;
            t.coverChanged = true;
            t.isModified = true;
            updated++;
        }
    }
    return updated;
}

void TagEditorWidget::onEmbedFolderArtwork() {
    if (m_tracks.isEmpty()) return;
    QSet<int> target = selectedTrackIndices();
    if (target.isEmpty()) {
        for (int i = 0; i < m_tracks.size(); ++i) target.insert(i);
    }

    auto reply = QMessageBox::question(
        this,
        "Embed Folder Artwork",
        QString("Search album folders for cover.jpg / folder.jpg / front.jpg across %1 track(s).\n\n"
                "Overwrite tracks that already have embedded artwork?\n"
                "(Click 'No' to only fill tracks missing cover art.)").arg(target.size()),
        QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel,
        QMessageBox::No
    );
    if (reply == QMessageBox::Cancel) return;
    bool overwrite = (reply == QMessageBox::Yes);

    pushUndoState();
    int updated = runEmbedFolderArtworkInternal(target, overwrite);
    populateTable();
    updateFormFromSelection();

    if (updated > 0) {
        emit statusChanged(QString("Embedded folder cover art into %1 track(s). Click Save to write to disk.").arg(updated));
    } else {
        QMessageBox::information(this, "Embed Folder Artwork",
            "No tracks were updated (no cover.jpg/folder.jpg/front.jpg found, or tracks already had artwork).");
    }
}

void TagEditorWidget::onExportFolderArtwork() {
    if (m_tracks.isEmpty()) return;
    QSet<int> target = selectedTrackIndices();
    if (target.isEmpty()) {
        for (int i = 0; i < m_tracks.size(); ++i) target.insert(i);
    }

    // Collect first artwork per directory
    QMap<QString, QPair<QByteArray, QString>> artByDir;
    for (int idx : target) {
        const TrackEditInfo& t = m_tracks[idx];
        if (t.coverData.isEmpty()) continue;
        QString dir = QFileInfo(t.currentPath).absolutePath();
        if (!artByDir.contains(dir)) {
            artByDir[dir] = {t.coverData, t.coverMimeType};
        }
    }

    if (artByDir.isEmpty()) {
        QMessageBox::information(this, "Export Folder Artwork", "None of the selected tracks contain embedded artwork.");
        return;
    }

    auto reply = QMessageBox::question(
        this,
        "Export Artwork to Folders",
        QString("Export embedded artwork to cover.jpg / cover.png in %1 album folder(s).\n\n"
                "Overwrite existing cover files if already present?").arg(artByDir.size()),
        QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel,
        QMessageBox::No
    );
    if (reply == QMessageBox::Cancel) return;
    bool overwrite = (reply == QMessageBox::Yes);

    int exported = 0;
    int skipped = 0;
    for (auto it = artByDir.constBegin(); it != artByDir.constEnd(); ++it) {
        QString ext = (it.value().second == "image/png") ? ".png" : ".jpg";
        QString outPath = QDir(it.key()).filePath("cover" + ext);
        if (!overwrite && QFile::exists(outPath)) {
            skipped++;
            continue;
        }
        QFile f(outPath);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(it.value().first);
            exported++;
        } else {
            skipped++;
        }
    }

    emit statusChanged(QString("Exported cover art to %1 folder(s) (%2 skipped).").arg(exported).arg(skipped));
    QMessageBox::information(this, "Export Complete",
        QString("Exported cover artwork to %1 folder(s).\nSkipped: %2").arg(exported).arg(skipped));
}

// ============================================================================
// Tracklist / CUE Sheet Import
// ============================================================================

void TagEditorWidget::onImportTracklist() {
    if (m_tracks.isEmpty()) {
        QMessageBox::information(this, "Import Tracklist / CUE", "Load audio tracks first before importing a tracklist or CUE sheet.");
        return;
    }

    QList<int> rows = selectedTrackIndicesSorted();
    if (rows.isEmpty()) {
        for (int i = 0; i < m_tracks.size(); ++i) rows.append(i);
    }

    QStringList fileNames;
    for (int idx : rows) {
        fileNames.append(QFileInfo(m_tracks[idx].currentPath).fileName());
    }
    QString startDir = QFileInfo(m_tracks[rows.first()].currentPath).absolutePath();

    TracklistImportDialog dlg(fileNames, startDir, this);
    if (dlg.exec() != QDialog::Accepted) return;

    TracklistImportResult res = dlg.result();
    int count = qMin(rows.size(), res.tracks.size());
    if (count == 0) return;

    pushUndoState();
    int updated = 0;
    for (int i = 0; i < count; ++i) {
        TrackEditInfo& t = m_tracks[rows[i]];
        const ImportedTrackEntry& entry = res.tracks[i];
        bool changed = false;

        if (res.applyTitle && !entry.title.isEmpty() && !t.lockedFields.contains("title")) {
            t.metadata.title = entry.title;
            changed = true;
        }
        if (res.applyArtist && !entry.artist.isEmpty() && !t.lockedFields.contains("artist")) {
            t.metadata.artist = entry.artist;
            changed = true;
        }
        if (res.applyTrackNumber && !entry.trackNumber.isEmpty() && !t.lockedFields.contains("track")) {
            t.metadata.track = entry.trackNumber;
            changed = true;
        }
        if (res.applyTrackNumber && !t.lockedFields.contains("trackTotal")) {
            t.metadata.trackTotal = QString("%1").arg(count, 2, 10, QChar('0'));
            changed = true;
        }
        if (res.applyAlbumHeader) {
            if (!res.albumTitle.isEmpty() && !t.lockedFields.contains("album")) {
                t.metadata.album = res.albumTitle;
                changed = true;
            }
            if (!res.albumArtist.isEmpty() && !t.lockedFields.contains("albumArtist")) {
                t.metadata.albumArtist = res.albumArtist;
                changed = true;
            }
            if (!res.year.isEmpty() && !t.lockedFields.contains("year")) {
                t.metadata.year = res.year;
                changed = true;
            }
            if (!res.genre.isEmpty() && !t.lockedFields.contains("genre")) {
                t.metadata.genre = res.genre;
                changed = true;
            }
        }

        if (changed) {
            t.isModified = true;
            updated++;
        }
    }

    populateTable();
    updateFormFromSelection();
    emit statusChanged(QString("Imported tracklist/CUE metadata onto %1 track(s).").arg(updated));
}


