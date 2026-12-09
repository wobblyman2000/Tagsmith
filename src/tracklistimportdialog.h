#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>
#include <QList>
#include <QPlainTextEdit>
#include <QTableWidget>
#include <QCheckBox>
#include <QLineEdit>
#include <QLabel>

struct ImportedTrackEntry {
    QString trackNumber;
    QString title;
    QString artist;
};

struct TracklistImportResult {
    QString albumTitle;
    QString albumArtist;
    QString year;
    QString genre;
    QList<ImportedTrackEntry> tracks;

    bool applyTitle = true;
    bool applyArtist = true;
    bool applyTrackNumber = true;
    bool applyAlbumHeader = true;
};

class TracklistImportDialog : public QDialog {
    Q_OBJECT
public:
    explicit TracklistImportDialog(const QStringList& targetFileNames,
                                   const QString& startDir = QString(),
                                   QWidget* parent = nullptr);

    TracklistImportResult result() const { return m_result; }

private slots:
    void onLoadCueFile();
    void onParseInput();
    void onAccept();

private:
    void parseCueText(const QString& text);
    void parsePlainText(const QString& text);
    void refreshPreview();

    QStringList m_targetFileNames;
    QString m_startDir;
    TracklistImportResult m_result;

    QPlainTextEdit* m_editInput = nullptr;
    QCheckBox* m_chkStripDuration = nullptr;
    QCheckBox* m_chkSplitArtistTitle = nullptr;
    QCheckBox* m_chkApplyTitle = nullptr;
    QCheckBox* m_chkApplyArtist = nullptr;
    QCheckBox* m_chkApplyTrack = nullptr;
    QCheckBox* m_chkApplyAlbumHeader = nullptr;
    QLabel* m_lblHeaderSummary = nullptr;
    QTableWidget* m_tablePreview = nullptr;
};
