#include "tracklistimportdialog.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QFileDialog>
#include <QFile>
#include <QTextStream>
#include <QHeaderView>
#include <QRegularExpression>
#include <QMessageBox>

TracklistImportDialog::TracklistImportDialog(const QStringList& targetFileNames,
                                             const QString& startDir,
                                             QWidget* parent)
    : QDialog(parent)
    , m_targetFileNames(targetFileNames)
    , m_startDir(startDir)
{
    setWindowTitle("Import Tracklist / CUE Sheet");
    resize(860, 620);
    setStyleSheet(
        "QDialog { background-color: #1e1e2e; color: #cdd6f4; }"
        "QPlainTextEdit, QTableWidget { background-color: #11111b; color: #cdd6f4; border: 1px solid #313244; border-radius: 4px; gridline-color: #313244; }"
        "QHeaderView::section { background-color: #181825; color: #cdd6f4; border: 1px solid #313244; padding: 4px; font-weight: bold; }"
        "QPushButton { background-color: #313244; color: #cdd6f4; border: 1px solid #45475a; border-radius: 4px; padding: 6px 12px; font-weight: bold; }"
        "QPushButton:hover { background-color: #45475a; }"
        "QCheckBox { color: #cdd6f4; }"
    );

    QVBoxLayout* mainLay = new QVBoxLayout(this);
    mainLay->setSpacing(8);

    QHBoxLayout* topLay = new QHBoxLayout();
    QLabel* lblIntro = new QLabel(
        QString("Paste a plain-text tracklist or load a .cue sheet to map onto %1 track(s).")
            .arg(m_targetFileNames.size()),
        this);
    lblIntro->setStyleSheet("color: #89b4fa; font-weight: bold;");
    QPushButton* btnLoadCue = new QPushButton("📂 Load .cue / .txt File...", this);
    topLay->addWidget(lblIntro, 1);
    topLay->addWidget(btnLoadCue);
    mainLay->addLayout(topLay);

    m_editInput = new QPlainTextEdit(this);
    m_editInput->setPlaceholderText(
        "Paste tracklist lines (e.g.:\n"
        "01. Artist - Track Title (3:45)\n"
        "02 - Another Track\n"
        "or paste/load a standard .cue sheet)...");
    m_editInput->setMaximumHeight(160);
    mainLay->addWidget(m_editInput);

    QHBoxLayout* parseOpts = new QHBoxLayout();
    m_chkStripDuration = new QCheckBox("Strip trailing durations like (3:45) or [04:12]", this);
    m_chkStripDuration->setChecked(true);
    m_chkSplitArtistTitle = new QCheckBox("Split 'Artist - Title' in plain text", this);
    m_chkSplitArtistTitle->setChecked(true);
    parseOpts->addWidget(m_chkStripDuration);
    parseOpts->addWidget(m_chkSplitArtistTitle);
    parseOpts->addStretch();
    mainLay->addLayout(parseOpts);

    m_lblHeaderSummary = new QLabel("CUE Header: (none detected)", this);
    m_lblHeaderSummary->setStyleSheet("color: #a6adc8; font-size: 11px;");
    mainLay->addWidget(m_lblHeaderSummary);

    m_tablePreview = new QTableWidget(this);
    m_tablePreview->setColumnCount(4);
    m_tablePreview->setHorizontalHeaderLabels({"Target File", "Track #", "Parsed Artist", "Parsed Title"});
    m_tablePreview->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tablePreview->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tablePreview->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_tablePreview->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    m_tablePreview->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tablePreview->verticalHeader()->setVisible(false);
    mainLay->addWidget(m_tablePreview, 1);

    QHBoxLayout* applyOpts = new QHBoxLayout();
    applyOpts->addWidget(new QLabel("Apply fields:", this));
    m_chkApplyTitle = new QCheckBox("Title", this);
    m_chkApplyTitle->setChecked(true);
    m_chkApplyArtist = new QCheckBox("Artist", this);
    m_chkApplyArtist->setChecked(true);
    m_chkApplyTrack = new QCheckBox("Track #", this);
    m_chkApplyTrack->setChecked(true);
    m_chkApplyAlbumHeader = new QCheckBox("Album / Album Artist / Year / Genre (from CUE)", this);
    m_chkApplyAlbumHeader->setChecked(true);
    applyOpts->addWidget(m_chkApplyTitle);
    applyOpts->addWidget(m_chkApplyArtist);
    applyOpts->addWidget(m_chkApplyTrack);
    applyOpts->addWidget(m_chkApplyAlbumHeader);
    applyOpts->addStretch();
    mainLay->addLayout(applyOpts);

    QHBoxLayout* btns = new QHBoxLayout();
    btns->addStretch();
    QPushButton* btnCancel = new QPushButton("Cancel", this);
    QPushButton* btnApply = new QPushButton("Apply Tracklist to Selected", this);
    btnApply->setStyleSheet("QPushButton { background-color: #a6e3a1; color: #11111b; font-weight: bold; }"
                            "QPushButton:hover { background-color: #94e2d5; }");
    btns->addWidget(btnCancel);
    btns->addWidget(btnApply);
    mainLay->addLayout(btns);

    connect(btnLoadCue, &QPushButton::clicked, this, &TracklistImportDialog::onLoadCueFile);
    connect(m_editInput, &QPlainTextEdit::textChanged, this, &TracklistImportDialog::onParseInput);
    connect(m_chkStripDuration, &QCheckBox::toggled, this, &TracklistImportDialog::onParseInput);
    connect(m_chkSplitArtistTitle, &QCheckBox::toggled, this, &TracklistImportDialog::onParseInput);
    connect(btnCancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(btnApply, &QPushButton::clicked, this, &TracklistImportDialog::onAccept);

    refreshPreview();
}

void TracklistImportDialog::onLoadCueFile() {
    QString path = QFileDialog::getOpenFileName(
        this,
        "Open CUE Sheet or Tracklist",
        m_startDir,
        "CUE Sheets & Text (*.cue *.txt);;All Files (*)"
    );
    if (path.isEmpty()) return;

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QMessageBox::warning(this, "Read Error", "Could not open file: " + path);
        return;
    }
    QString content = QString::fromUtf8(f.readAll());
    m_editInput->setPlainText(content);
}

static QString unquoteCueValue(QString s) {
    s = s.trimmed();
    if (s.size() >= 2 && s.startsWith('"') && s.endsWith('"')) {
        s = s.mid(1, s.size() - 2);
    }
    return s.trimmed();
}

void TracklistImportDialog::onParseInput() {
    m_result = TracklistImportResult{};
    QString text = m_editInput->toPlainText();
    if (text.trimmed().isEmpty()) {
        refreshPreview();
        return;
    }

    // Heuristic: CUE sheet if it contains "TRACK NN AUDIO"
    static const QRegularExpression cueDetectRe("^\\s*TRACK\\s+\\d+\\s+AUDIO\\b",
                                                QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption);
    if (cueDetectRe.match(text).hasMatch()) {
        parseCueText(text);
    } else {
        parsePlainText(text);
    }
    refreshPreview();
}

void TracklistImportDialog::parseCueText(const QString& text) {
    static const QRegularExpression reTrack("^\\s*TRACK\\s+(\\d+)\\s+AUDIO", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression reTitle("^\\s*TITLE\\s+(.+)$", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression rePerformer("^\\s*PERFORMER\\s+(.+)$", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression reRemDate("^\\s*REM\\s+DATE\\s+(.+)$", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression reRemGenre("^\\s*REM\\s+GENRE\\s+(.+)$", QRegularExpression::CaseInsensitiveOption);

    bool inTrack = false;
    ImportedTrackEntry current;

    const QStringList lines = text.split('\n');
    for (const QString& rawLine : lines) {
        QString line = rawLine.trimmed();
        if (line.isEmpty()) continue;

        auto mTrack = reTrack.match(line);
        if (mTrack.hasMatch()) {
            if (inTrack) {
                m_result.tracks.append(current);
            }
            inTrack = true;
            current = ImportedTrackEntry{};
            current.trackNumber = mTrack.captured(1).trimmed();
            continue;
        }

        auto mTitle = reTitle.match(line);
        if (mTitle.hasMatch()) {
            QString val = unquoteCueValue(mTitle.captured(1));
            if (inTrack) current.title = val;
            else if (m_result.albumTitle.isEmpty()) m_result.albumTitle = val;
            continue;
        }

        auto mPerf = rePerformer.match(line);
        if (mPerf.hasMatch()) {
            QString val = unquoteCueValue(mPerf.captured(1));
            if (inTrack) current.artist = val;
            else if (m_result.albumArtist.isEmpty()) m_result.albumArtist = val;
            continue;
        }

        if (!inTrack) {
            auto mDate = reRemDate.match(line);
            if (mDate.hasMatch()) {
                m_result.year = unquoteCueValue(mDate.captured(1));
                continue;
            }
            auto mGenre = reRemGenre.match(line);
            if (mGenre.hasMatch()) {
                m_result.genre = unquoteCueValue(mGenre.captured(1));
                continue;
            }
        }
    }

    if (inTrack) {
        m_result.tracks.append(current);
    }

    // Inherit album performer for tracks without an explicit PERFORMER
    for (auto& t : m_result.tracks) {
        if (t.artist.isEmpty() && !m_result.albumArtist.isEmpty()) {
            t.artist = m_result.albumArtist;
        }
    }
}

void TracklistImportDialog::parsePlainText(const QString& text) {
    bool stripDur = m_chkStripDuration->isChecked();
    bool splitArtist = m_chkSplitArtistTitle->isChecked();

    static const QRegularExpression reDurEnd("\\s*(?:[\\(\\[]\\s*\\d{1,2}:\\d{2}(?::\\d{2})?\\s*[\\)\\]]|\\s+\\d{1,2}:\\d{2}(?::\\d{2})?)\\s*$");
    static const QRegularExpression reLeadingNum("^\\s*(?:[A-Za-z])?(\\d{1,3})\\s*(?:[\\.\\)\\-:]\\s*|\\s+)");

    int seq = 1;
    const QStringList lines = text.split('\n');
    for (const QString& rawLine : lines) {
        QString line = rawLine.trimmed();
        if (line.isEmpty()) continue;

        if (stripDur) {
            line.remove(reDurEnd);
            line = line.trimmed();
        }
        if (line.isEmpty()) continue;

        ImportedTrackEntry entry;
        auto mNum = reLeadingNum.match(line);
        if (mNum.hasMatch()) {
            entry.trackNumber = mNum.captured(1);
            line = line.mid(mNum.capturedLength()).trimmed();
        } else {
            entry.trackNumber = QString("%1").arg(seq, 2, 10, QChar('0'));
        }

        if (splitArtist) {
            int sep = line.indexOf(" - ");
            if (sep == -1) sep = line.indexOf(QString::fromUtf8(" \u2014 "));
            if (sep == -1) sep = line.indexOf(QString::fromUtf8(" \u2013 "));
            if (sep > 0) {
                entry.artist = line.left(sep).trimmed();
                entry.title = line.mid(sep + 3).trimmed();
            } else {
                entry.title = line;
            }
        } else {
            entry.title = line;
        }

        m_result.tracks.append(entry);
        seq++;
    }
}

void TracklistImportDialog::refreshPreview() {
    QStringList headerParts;
    if (!m_result.albumArtist.isEmpty()) headerParts << ("Album Artist: " + m_result.albumArtist);
    if (!m_result.albumTitle.isEmpty()) headerParts << ("Album: " + m_result.albumTitle);
    if (!m_result.year.isEmpty()) headerParts << ("Year: " + m_result.year);
    if (!m_result.genre.isEmpty()) headerParts << ("Genre: " + m_result.genre);

    if (headerParts.isEmpty()) {
        m_lblHeaderSummary->setText(
            QString("Parsed %1 track(s) for %2 target file(s).")
                .arg(m_result.tracks.size()).arg(m_targetFileNames.size()));
    } else {
        m_lblHeaderSummary->setText(
            QString("CUE Header — %1  |  Parsed %2 track(s)")
                .arg(headerParts.join("  •  ")).arg(m_result.tracks.size()));
    }

    int rows = qMax(m_targetFileNames.size(), m_result.tracks.size());
    m_tablePreview->setRowCount(rows);
    for (int r = 0; r < rows; ++r) {
        QString fileName = (r < m_targetFileNames.size()) ? m_targetFileNames[r] : "(unmatched extra entry)";
        QTableWidgetItem* fItem = new QTableWidgetItem(fileName);
        if (r >= m_targetFileNames.size()) fItem->setForeground(QBrush(QColor(243, 139, 168)));
        m_tablePreview->setItem(r, 0, fItem);

        if (r < m_result.tracks.size()) {
            const auto& e = m_result.tracks[r];
            m_tablePreview->setItem(r, 1, new QTableWidgetItem(e.trackNumber));
            m_tablePreview->setItem(r, 2, new QTableWidgetItem(e.artist));
            QTableWidgetItem* tItem = new QTableWidgetItem(e.title);
            tItem->setForeground(QBrush(QColor(166, 227, 161)));
            m_tablePreview->setItem(r, 3, tItem);
        } else {
            m_tablePreview->setItem(r, 1, new QTableWidgetItem(""));
            m_tablePreview->setItem(r, 2, new QTableWidgetItem(""));
            m_tablePreview->setItem(r, 3, new QTableWidgetItem(""));
        }
    }
}

void TracklistImportDialog::onAccept() {
    if (m_result.tracks.isEmpty()) {
        QMessageBox::warning(this, "No Tracks Parsed", "Please paste a tracklist or load a valid .cue file first.");
        return;
    }
    m_result.applyTitle = m_chkApplyTitle->isChecked();
    m_result.applyArtist = m_chkApplyArtist->isChecked();
    m_result.applyTrackNumber = m_chkApplyTrack->isChecked();
    m_result.applyAlbumHeader = m_chkApplyAlbumHeader->isChecked();
    accept();
}
