#include "taglibbackend.h"

#include <QFileInfo>
#include <QDateTime>
#include <QSet>

#include <taglib/fileref.h>
#include <taglib/tag.h>
#include <taglib/tpropertymap.h>
#include <taglib/tvariant.h>
#include <taglib/audioproperties.h>

static QString toQString(const TagLib::String& s) {
    return QString::fromStdString(s.to8Bit(true));
}

static TagLib::String toTagLibString(const QString& s) {
    return TagLib::String(s.toUtf8().constData(), TagLib::String::UTF8);
}

QStringList TagLibBackend::supportedExtensions() {
    return {
        "mp3", "flac", "m4a", "mp4", "aac",
        "ogg", "oga", "opus", "wav", "aiff", "aif",
        "wma", "ape", "wv", "mpc"
    };
}

bool TagLibBackend::isSupportedAudioFile(const QString& filePath) {
    QString ext = QFileInfo(filePath).suffix().toLower();
    return supportedExtensions().contains(ext);
}

QStringList TagLibBackend::honeycombAlbumTypes() {
    return {
        "Studio", "Live", "EP", "Single", "Compilation", "Box Set", "Bootleg",
        "Soundtrack", "Singles Chart", "Greatest Hits", "Remix", "Mixtape",
        "DJ-Mix", "Demo", "Broadcast", "Spoken Word", "Audiobook"
    };
}

QString TagLibBackend::normalizeAlbumType(const QString& raw) {
    const QString low = raw.trimmed().toLower();
    if (low == "album" || low == "studio") return "Studio";
    if (low == "live" || low == "live album") return "Live";
    if (low == "ep") return "EP";
    if (low == "single") return "Single";
    if (low == "compilation") return "Compilation";
    if (low == "box set" || low == "boxset") return "Box Set";
    if (low == "bootleg") return "Bootleg";
    if (low == "soundtrack") return "Soundtrack";
    if (low == "singles chart") return "Singles Chart";
    if (low == "greatest hits") return "Greatest Hits";
    if (low == "remix") return "Remix";
    if (low == "mixtape" || low == "mixtape/street") return "Mixtape";
    if (low == "dj-mix" || low == "dj mix") return "DJ-Mix";
    if (low == "demo") return "Demo";
    if (low == "broadcast") return "Broadcast";
    if (low == "spokenword" || low == "spoken word") return "Spoken Word";
    if (low == "audiobook") return "Audiobook";
    return raw.trimmed();
}

bool TagLibBackend::extractArtwork(const QString& filePath, QByteArray& coverData, QString& mimeType) {
    coverData.clear();
    mimeType.clear();

    TagLib::FileRef f(filePath.toUtf8().constData(), false);
    if (f.isNull() || !f.file()) return false;

    TagLib::List<TagLib::VariantMap> pictures = f.complexProperties("PICTURE");
    if (pictures.isEmpty()) return false;

    const TagLib::VariantMap& pic = pictures.front();
    if (pic.contains("data")) {
        TagLib::ByteVector bv = pic["data"].toByteVector();
        if (!bv.isEmpty()) {
            coverData = QByteArray(bv.data(), static_cast<int>(bv.size()));
        }
    }
    if (pic.contains("mimeType")) {
        mimeType = toQString(pic["mimeType"].toString()).trimmed();
    }
    if (mimeType.isEmpty() && !coverData.isEmpty()) {
        if (coverData.startsWith("\x89PNG")) {
            mimeType = "image/png";
        } else {
            mimeType = "image/jpeg";
        }
    }
    return !coverData.isEmpty();
}

bool TagLibBackend::readMetadata(const QString& filePath, FileMetadata& meta,
                                 QByteArray* coverData, QString* coverMimeType) {
    QFileInfo fi(filePath);
    if (!fi.exists()) return false;

    meta.path = fi.absoluteFilePath();
    meta.name = fi.fileName();
    meta.extension = fi.suffix().toLower();
    meta.size = fi.size();
    meta.modified = fi.lastModified().toString("yyyy-MM-dd HH:mm");
    meta.created = fi.birthTime().isValid() ? fi.birthTime().toString("yyyy-MM-dd HH:mm") : meta.modified;
    meta.codec = meta.extension.toUpper();

    TagLib::FileRef f(filePath.toUtf8().constData(), true, TagLib::AudioProperties::Fast);
    if (f.isNull() || !f.file()) return false;

    if (TagLib::AudioProperties* props = f.audioProperties()) {
        meta.durationMs = static_cast<qint64>(props->lengthInMilliseconds());
        meta.bitrate = props->bitrate();
        int totalSecs = props->lengthInSeconds();
        int mins = totalSecs / 60;
        int secs = totalSecs % 60;
        meta.durationStr = QString("%1:%2").arg(mins).arg(secs, 2, 10, QChar('0'));
    }

    if (TagLib::Tag* tag = f.tag()) {
        meta.title = toQString(tag->title());
        meta.artist = toQString(tag->artist());
        meta.album = toQString(tag->album());
        meta.genre = toQString(tag->genre());
        meta.comment = toQString(tag->comment());
        if (tag->year() > 0) meta.year = QString::number(tag->year());
        if (tag->track() > 0) meta.track = QString::number(tag->track());
    }

    TagLib::PropertyMap props = f.properties();

    auto getProp = [&](const char* key) -> QString {
        if (props.contains(key) && !props[key].isEmpty()) {
            return toQString(props[key].front());
        }
        return QString();
    };

    if (meta.title.isEmpty()) meta.title = getProp("TITLE");
    if (meta.artist.isEmpty()) meta.artist = getProp("ARTIST");
    if (meta.album.isEmpty()) meta.album = getProp("ALBUM");
    if (meta.genre.isEmpty()) meta.genre = getProp("GENRE");
    if (meta.comment.isEmpty()) meta.comment = getProp("COMMENT");

    QString dateStr = getProp("DATE");
    if (!dateStr.isEmpty()) meta.year = dateStr;

    QString trackStr = getProp("TRACKNUMBER");
    if (!trackStr.isEmpty()) {
        if (trackStr.contains('/')) {
            QStringList parts = trackStr.split('/');
            meta.track = parts.value(0).trimmed();
            meta.trackTotal = parts.value(1).trimmed();
        } else {
            meta.track = trackStr.trimmed();
        }
    }
    if (meta.trackTotal.isEmpty()) {
        QString tt = getProp("TRACKTOTAL");
        if (tt.isEmpty()) tt = getProp("TOTALTRACKS");
        meta.trackTotal = tt;
    }

    QString discStr = getProp("DISCNUMBER");
    if (!discStr.isEmpty()) {
        if (discStr.contains('/')) {
            QStringList parts = discStr.split('/');
            meta.discNumber = parts.value(0).trimmed();
            meta.discTotal = parts.value(1).trimmed();
        } else {
            meta.discNumber = discStr.trimmed();
        }
    }
    if (meta.discTotal.isEmpty()) {
        QString dt = getProp("DISCTOTAL");
        if (dt.isEmpty()) dt = getProp("TOTALDISCS");
        meta.discTotal = dt;
    }

    meta.albumArtist = getProp("ALBUMARTIST");
    meta.composer = getProp("COMPOSER");
    meta.bpm = getProp("BPM");
    meta.lyrics = getProp("LYRICS");

    // Honeycomb-compatible Album Type parsing (RELEASETYPE / ALBUMTYPE / MUSICBRAINZ_ALBUMTYPE)
    for (const char* key : {"RELEASETYPE", "ALBUMTYPE", "MUSICBRAINZ_ALBUMTYPE"}) {
        if (props.contains(key) && !props[key].isEmpty()) {
            QStringList types;
            QSet<QString> seenTypes;
            for (const TagLib::String& v : props[key]) {
                QString raw = toQString(v);
                raw.replace("\\\\", ";");
                for (const QString& part : raw.split(';', Qt::SkipEmptyParts)) {
                    const QString norm = normalizeAlbumType(part);
                    const QString low = norm.toLower();
                    if (!norm.isEmpty() && !seenTypes.contains(low)) {
                        seenTypes.insert(low);
                        types.append(norm);
                    }
                }
            }
            if (!types.isEmpty()) {
                meta.albumType = types.join("; ");
                break;
            }
        }
    }

    QString compStr = getProp("COMPILATION").toLower();
    meta.compilation = (compStr == "1" || compStr == "true" || compStr == "yes");

    static const QSet<QString> standardKeys = {
        "TITLE", "ARTIST", "ALBUM", "GENRE", "DATE", "YEAR",
        "TRACKNUMBER", "TRACKTOTAL", "TOTALTRACKS",
        "DISCNUMBER", "DISCTOTAL", "TOTALDISCS",
        "ALBUMARTIST", "COMPOSER", "BPM", "COMMENT", "LYRICS", "COMPILATION",
        "RELEASETYPE", "ALBUMTYPE", "MUSICBRAINZ_ALBUMTYPE"
    };

    for (auto it = props.begin(); it != props.end(); ++it) {
        QString key = toQString(it->first).toUpper();
        if (!standardKeys.contains(key) && !it->second.isEmpty()) {
            meta.customTags.insert(key, toQString(it->second.toString("; ")));
        }
    }

    // Check / extract embedded artwork
    TagLib::List<TagLib::VariantMap> pictures = f.complexProperties("PICTURE");
    meta.hasEmbeddedArtwork = !pictures.isEmpty();
    if (meta.hasEmbeddedArtwork && coverData) {
        const TagLib::VariantMap& pic = pictures.front();
        if (pic.contains("data")) {
            TagLib::ByteVector bv = pic["data"].toByteVector();
            if (!bv.isEmpty()) {
                *coverData = QByteArray(bv.data(), static_cast<int>(bv.size()));
            }
        }
        if (coverMimeType) {
            if (pic.contains("mimeType")) {
                *coverMimeType = toQString(pic["mimeType"].toString()).trimmed();
            }
            if (coverMimeType->isEmpty() && !coverData->isEmpty()) {
                *coverMimeType = coverData->startsWith("\x89PNG") ? "image/png" : "image/jpeg";
            }
        }
    }

    return true;
}

bool TagLibBackend::writeTags(const QString& filePath,
                              const FileMetadata& meta,
                              bool coverChanged,
                              const QByteArray& coverData,
                              const QString& coverMimeType) {
    TagLib::FileRef f(filePath.toUtf8().constData(), false);
    if (f.isNull() || !f.file()) return false;

    TagLib::PropertyMap props = f.properties();

    auto setOrErase = [&](const char* key, const QString& val) {
        if (val.trimmed().isEmpty()) {
            props.erase(key);
        } else {
            props.replace(key, TagLib::StringList(toTagLibString(val)));
        }
    };

    auto setMultiValue = [&](const char* key, const QString& raw) {
        TagLib::StringList list;
        for (const QString& part : raw.split(';', Qt::SkipEmptyParts)) {
            const QString clean = part.trimmed();
            if (!clean.isEmpty()) list.append(toTagLibString(clean));
        }
        if (list.isEmpty()) props.erase(key);
        else props.replace(key, list);
    };

    setOrErase("TITLE", meta.title);
    setOrErase("ARTIST", meta.artist);
    setOrErase("ALBUM", meta.album);
    setOrErase("GENRE", meta.genre);
    setOrErase("DATE", meta.year);
    setOrErase("ALBUMARTIST", meta.albumArtist);
    props.erase("ALBUM ARTIST");
    setOrErase("COMPOSER", meta.composer);
    setOrErase("BPM", meta.bpm);
    setOrErase("COMMENT", meta.comment);
    setOrErase("LYRICS", meta.lyrics);

    // Honeycomb-compatible RELEASETYPE multi-value tag
    setMultiValue("RELEASETYPE", meta.albumType);
    if (meta.albumType.trimmed().isEmpty()) {
        props.erase("ALBUMTYPE");
        props.erase("MUSICBRAINZ_ALBUMTYPE");
    }

    if (!meta.track.trimmed().isEmpty()) {
        QString trackVal = meta.track.trimmed();
        if (!meta.trackTotal.trimmed().isEmpty()) {
            trackVal += "/" + meta.trackTotal.trimmed();
        }
        props.replace("TRACKNUMBER", TagLib::StringList(toTagLibString(trackVal)));
    } else {
        props.erase("TRACKNUMBER");
    }

    if (!meta.discNumber.trimmed().isEmpty()) {
        QString discVal = meta.discNumber.trimmed();
        if (!meta.discTotal.trimmed().isEmpty()) {
            discVal += "/" + meta.discTotal.trimmed();
        }
        props.replace("DISCNUMBER", TagLib::StringList(toTagLibString(discVal)));
    } else {
        props.erase("DISCNUMBER");
    }

    if (meta.compilation) {
        props.replace("COMPILATION", TagLib::StringList("1"));
    } else {
        props.erase("COMPILATION");
    }

    for (auto it = meta.customTags.constBegin(); it != meta.customTags.constEnd(); ++it) {
        QString key = it.key().trimmed().toUpper();
        if (!key.isEmpty()) {
            setOrErase(key.toUtf8().constData(), it.value());
        }
    }

    f.setProperties(props);

    // Sync basic TagUnion fields for maximum player compatibility
    if (TagLib::Tag* tag = f.tag()) {
        tag->setTitle(toTagLibString(meta.title));
        tag->setArtist(toTagLibString(meta.artist));
        tag->setAlbum(toTagLibString(meta.album));
        tag->setGenre(toTagLibString(meta.genre));
        tag->setComment(toTagLibString(meta.comment));
        bool okYear = false;
        int yr = meta.year.left(4).toInt(&okYear);
        if (okYear && yr > 0) tag->setYear(static_cast<unsigned int>(yr));
        bool okTrk = false;
        int trk = meta.track.toInt(&okTrk);
        if (okTrk && trk > 0) tag->setTrack(static_cast<unsigned int>(trk));
    }

    if (coverChanged) {
        if (coverData.isEmpty()) {
            f.setComplexProperties("PICTURE", {});
        } else {
            TagLib::VariantMap pic;
            pic.insert("data", TagLib::ByteVector(coverData.constData(), static_cast<unsigned int>(coverData.size())));
            QString mime = coverMimeType.isEmpty()
                ? (coverData.startsWith("\x89PNG") ? "image/png" : "image/jpeg")
                : coverMimeType;
            pic.insert("mimeType", toTagLibString(mime));
            pic.insert("pictureType", TagLib::String("Front Cover"));
            f.setComplexProperties("PICTURE", { pic });
        }
    }

    return f.save();
}
