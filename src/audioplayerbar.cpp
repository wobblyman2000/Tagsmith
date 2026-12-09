#include "audioplayerbar.h"

#include <QHBoxLayout>
#include <QUrl>
#include <QFileInfo>
#include <QSettings>

AudioPlayerBar::AudioPlayerBar(QWidget* parent)
    : QWidget(parent)
{
    m_player = new QMediaPlayer(this);
    m_audioOutput = new QAudioOutput(this);
    m_player->setAudioOutput(m_audioOutput);

    QSettings settings("Tagsmith", "Tagsmith");
    int savedVol = settings.value("player/volume", 80).toInt();
    m_audioOutput->setVolume(savedVol / 100.0f);

    setFixedHeight(44);
    setStyleSheet(
        "AudioPlayerBar { background-color: #181825; border-top: 1px solid #313244; }"
        "QPushButton { background-color: #313244; color: #cdd6f4; border: 1px solid #45475a; border-radius: 4px; padding: 4px 10px; font-weight: bold; }"
        "QPushButton:hover { background-color: #45475a; }"
        "QLabel { color: #cdd6f4; background: transparent; }"
        "QSlider::groove:horizontal { height: 5px; background: #313244; border-radius: 2px; }"
        "QSlider::handle:horizontal { background: #89b4fa; width: 12px; height: 12px; margin: -4px 0; border-radius: 6px; }"
        "QSlider::sub-page:horizontal { background: #89b4fa; border-radius: 2px; }"
    );

    QHBoxLayout* lay = new QHBoxLayout(this);
    lay->setContentsMargins(10, 4, 10, 4);
    lay->setSpacing(8);

    m_btnPrev = new QPushButton("⏮", this);
    m_btnPrev->setFixedWidth(34);
    m_btnPrev->setToolTip("Previous Track");

    m_btnPlayPause = new QPushButton("▶", this);
    m_btnPlayPause->setFixedWidth(38);
    m_btnPlayPause->setToolTip("Play / Pause");

    m_btnStop = new QPushButton("⏹", this);
    m_btnStop->setFixedWidth(34);
    m_btnStop->setToolTip("Stop");

    m_btnNext = new QPushButton("⏭", this);
    m_btnNext->setFixedWidth(34);
    m_btnNext->setToolTip("Next Track");

    m_lblTrack = new QLabel("No track playing", this);
    m_lblTrack->setMinimumWidth(160);
    m_lblTrack->setMaximumWidth(280);
    m_lblTrack->setStyleSheet("color: #89b4fa; font-weight: bold;");

    m_seekSlider = new QSlider(Qt::Horizontal, this);
    m_seekSlider->setRange(0, 0);

    m_lblTime = new QLabel("0:00 / 0:00", this);
    m_lblTime->setMinimumWidth(85);
    m_lblTime->setAlignment(Qt::AlignCenter);
    m_lblTime->setStyleSheet("color: #a6adc8; font-family: monospace;");

    QLabel* lblVol = new QLabel("🔊", this);
    m_volSlider = new QSlider(Qt::Horizontal, this);
    m_volSlider->setRange(0, 100);
    m_volSlider->setValue(savedVol);
    m_volSlider->setFixedWidth(85);
    m_volSlider->setToolTip("Volume");

    lay->addWidget(m_btnPrev);
    lay->addWidget(m_btnPlayPause);
    lay->addWidget(m_btnStop);
    lay->addWidget(m_btnNext);
    lay->addWidget(m_lblTrack);
    lay->addWidget(m_seekSlider, 1);
    lay->addWidget(m_lblTime);
    lay->addWidget(lblVol);
    lay->addWidget(m_volSlider);

    connect(m_btnPrev, &QPushButton::clicked, this, &AudioPlayerBar::previousRequested);
    connect(m_btnNext, &QPushButton::clicked, this, &AudioPlayerBar::nextRequested);
    connect(m_btnPlayPause, &QPushButton::clicked, this, &AudioPlayerBar::onPlayPauseClicked);
    connect(m_btnStop, &QPushButton::clicked, this, &AudioPlayerBar::onStopClicked);

    connect(m_player, &QMediaPlayer::positionChanged, this, &AudioPlayerBar::onPositionChanged);
    connect(m_player, &QMediaPlayer::durationChanged, this, &AudioPlayerBar::onDurationChanged);
    connect(m_player, &QMediaPlayer::playbackStateChanged, this, &AudioPlayerBar::onPlaybackStateChanged);

    connect(m_seekSlider, &QSlider::sliderPressed, this, [this]() { m_userSeeking = true; });
    connect(m_seekSlider, &QSlider::sliderReleased, this, [this]() {
        m_userSeeking = false;
        m_player->setPosition(m_seekSlider->value());
    });
    connect(m_seekSlider, &QSlider::sliderMoved, this, &AudioPlayerBar::onSeekMoved);
    connect(m_volSlider, &QSlider::valueChanged, this, &AudioPlayerBar::onVolumeChanged);
}

void AudioPlayerBar::playFile(const QString& filePath, const QString& displayLabel) {
    if (filePath.isEmpty()) return;
    m_currentFilePath = filePath;
    QString label = displayLabel.isEmpty() ? QFileInfo(filePath).fileName() : displayLabel;
    m_lblTrack->setText(label);
    m_lblTrack->setToolTip(filePath);
    m_player->setSource(QUrl::fromLocalFile(filePath));
    m_player->play();
}

void AudioPlayerBar::stop() {
    m_player->stop();
    m_player->setSource(QUrl());
    m_currentFilePath.clear();
    m_lblTrack->setText("No track playing");
    m_lblTime->setText("0:00 / 0:00");
    m_seekSlider->setRange(0, 0);
}

bool AudioPlayerBar::isPlaying() const {
    return m_player->playbackState() == QMediaPlayer::PlayingState;
}

void AudioPlayerBar::onPlayPauseClicked() {
    if (m_player->playbackState() == QMediaPlayer::PlayingState) {
        m_player->pause();
    } else if (!m_currentFilePath.isEmpty()) {
        m_player->play();
    }
}

void AudioPlayerBar::onStopClicked() {
    m_player->stop();
}

void AudioPlayerBar::onPositionChanged(qint64 pos) {
    if (!m_userSeeking) {
        m_seekSlider->setValue(static_cast<int>(pos));
    }
    m_lblTime->setText(QString("%1 / %2").arg(formatTime(pos), formatTime(m_player->duration())));
}

void AudioPlayerBar::onDurationChanged(qint64 dur) {
    m_seekSlider->setRange(0, static_cast<int>(dur));
    m_lblTime->setText(QString("%1 / %2").arg(formatTime(m_player->position()), formatTime(dur)));
}

void AudioPlayerBar::onSeekMoved(int value) {
    m_lblTime->setText(QString("%1 / %2").arg(formatTime(value), formatTime(m_player->duration())));
}

void AudioPlayerBar::onVolumeChanged(int value) {
    m_audioOutput->setVolume(value / 100.0f);
    QSettings settings("Tagsmith", "Tagsmith");
    settings.setValue("player/volume", value);
}

void AudioPlayerBar::onPlaybackStateChanged(QMediaPlayer::PlaybackState state) {
    m_btnPlayPause->setText(state == QMediaPlayer::PlayingState ? "⏸" : "▶");
}

QString AudioPlayerBar::formatTime(qint64 ms) {
    if (ms < 0) ms = 0;
    qint64 totalSecs = ms / 1000;
    qint64 mins = totalSecs / 60;
    qint64 secs = totalSecs % 60;
    return QString("%1:%2").arg(mins).arg(secs, 2, 10, QChar('0'));
}
