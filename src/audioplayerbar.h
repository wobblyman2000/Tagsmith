#pragma once

#include <QWidget>
#include <QMediaPlayer>
#include <QAudioOutput>
#include <QPushButton>
#include <QSlider>
#include <QLabel>

class AudioPlayerBar : public QWidget {
    Q_OBJECT
public:
    explicit AudioPlayerBar(QWidget* parent = nullptr);
    ~AudioPlayerBar() override = default;

    void playFile(const QString& filePath, const QString& displayLabel = QString());
    void stop();
    QString currentFilePath() const { return m_currentFilePath; }
    bool isPlaying() const;

signals:
    void previousRequested();
    void nextRequested();

private slots:
    void onPlayPauseClicked();
    void onStopClicked();
    void onPositionChanged(qint64 pos);
    void onDurationChanged(qint64 dur);
    void onSeekMoved(int value);
    void onVolumeChanged(int value);
    void onPlaybackStateChanged(QMediaPlayer::PlaybackState state);

private:
    static QString formatTime(qint64 ms);

    QMediaPlayer* m_player = nullptr;
    QAudioOutput* m_audioOutput = nullptr;

    QPushButton* m_btnPrev = nullptr;
    QPushButton* m_btnPlayPause = nullptr;
    QPushButton* m_btnStop = nullptr;
    QPushButton* m_btnNext = nullptr;

    QLabel* m_lblTrack = nullptr;
    QLabel* m_lblTime = nullptr;
    QSlider* m_seekSlider = nullptr;
    QSlider* m_volSlider = nullptr;

    QString m_currentFilePath;
    bool m_userSeeking = false;
};
