#pragma once

#include <QString>
#include <QStringList>
#include <QByteArray>
#include <QMap>
#include "metadataextractor.h"

class TagLibBackend {
public:
    static QStringList supportedExtensions();
    static bool isSupportedAudioFile(const QString& filePath);
    static QStringList honeycombAlbumTypes();
    static QString normalizeAlbumType(const QString& raw);

    // Reads tags, audio properties, and embedded artwork using TagLib 2.x
    static bool readMetadata(const QString& filePath, FileMetadata& meta,
                             QByteArray* coverData = nullptr,
                             QString* coverMimeType = nullptr);

    // Extracts just the embedded front cover artwork in-process (fast, no subprocess)
    static bool extractArtwork(const QString& filePath, QByteArray& coverData, QString& mimeType);

    // Writes tags and optionally cover artwork using TagLib 2.x (supports MP3, FLAC, M4A, MP4, OGG, Opus, WAV, AIFF, WMA, APE, WV)
    static bool writeTags(const QString& filePath,
                          const FileMetadata& meta,
                          bool coverChanged,
                          const QByteArray& coverData,
                          const QString& coverMimeType);
};
