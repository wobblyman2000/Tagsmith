#ifndef METADATAEXTRACTOR_H
#define METADATAEXTRACTOR_H

#include <QString>
#include <QSize>
#include <QMap>

struct FileMetadata {
    QString path;
    QString name;
    QString extension;
    qint64 size = 0;
    QString permissions;
    QString created;
    QString modified;

    // Image Specific
    QSize imageDimensions;
    QString imageFormat;
    QString cameraModel;
    QString dateTaken;

    // Audio / Media Specific
    QString title;
    QString artist;
    QString album;
    QString durationStr;
    qint64 durationMs = 0;
    int bitrate = 0; // kbps
    QString genre;
    QString year;
    QString track;
    QString trackTotal;
    QString albumArtist;
    QString albumType;
    QString discNumber;
    QString discTotal;
    QString composer;
    QString bpm;
    QString comment;
    QString lyrics;
    bool compilation = false;
    bool hasEmbeddedArtwork = false;
    QString codec;
    QMap<QString, QString> customTags;
};

class MetadataExtractor {
public:
    static FileMetadata extract(const QString& filePath);

private:
    static void extractBasic(const QString& filePath, FileMetadata& meta);
    static void extractImageInfo(const QString& filePath, FileMetadata& meta);
    static void extractAudioInfo(const QString& filePath, FileMetadata& meta);
};

#endif // METADATAEXTRACTOR_H
