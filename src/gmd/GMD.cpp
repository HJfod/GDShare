#include "Shared.hpp"
#include "GMD.hpp"
#include <Geode/utils/file.hpp>
#include <Geode/utils/base64.hpp>
#include <Geode/binding/MusicDownloadManager.hpp>
#include <Geode/utils/JsonValidation.hpp>
#include <Geode/cocos/support/base64.h>

using namespace geode::prelude;
using namespace gmd;

static std::string extensionWithoutDot(asp::fs::PathView path) {
    // asp's extension() already returns the extension without the leading dot
    if (auto ext = path.extension()) {
        // lowercase so that e.g. "Level.GMD" is recognized as well
        std::string res(*ext);
        for (auto& c : res) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return res;
    }
    return "";
}

// Geode's file functions return FileError; GMD API uses string errors
static std::string errorToString(auto const& err) {
    using E = std::remove_cvref_t<decltype(err)>;
    if constexpr (std::is_convertible_v<E, std::string>) {
        return std::string(err);
    }
    else if constexpr (fmt::is_formattable<E>::value) {
        return fmt::format("{}", err);
    }
    else {
        return "Unknown error";
    }
}
static bool verifySongFileName(std::string const& name) {
    // Make sure that the song name is .mp3 and the name is parseable as a number
    if (name.ends_with(".mp3")) {
        try {
            (void)std::stoi(name.substr(0, name.size() - 4));
            return true;
        }
        catch(...) {}
    }
    return false;
}

ImportGmdFile::ImportGmdFile(
    asp::fs::PathView path
) : m_path(path) {}

bool ImportGmdFile::tryInferType() {
    if (auto ext = gmdTypeFromString(extensionWithoutDot(m_path).c_str())) {
        m_type = ext.value();
        return true;
    }
    return false;
}

ImportGmdFile& ImportGmdFile::inferType() {
    if (auto ext = gmdTypeFromString(extensionWithoutDot(m_path).c_str())) {
        m_type = ext.value();
    } else {
        m_type = DEFAULT_GMD_TYPE;
    }
    return *this;
}

ImportGmdFile ImportGmdFile::from(asp::fs::PathView path) {
    return ImportGmdFile(path);
}

ImportGmdFile& ImportGmdFile::setImportSong(bool song) {
    m_importSong = song;
    return *this;
}

// Detects the actual format of a file from its contents, as the extension 
// can't be trusted (people rename files, or old exporters used the wrong one)
static GmdFileType detectType(ByteVector const& data, std::optional<GmdFileType> hint) {
    if (data.size() >= 4 && data[0] == 'P' && data[1] == 'K' && data[2] == 0x03 && data[3] == 0x04) {
        return GmdFileType::Gmd2;
    }
    // gzip magic, or a zlib header
    if (data.size() >= 2 && data[0] == 0x1f && data[1] == 0x8b) {
        return GmdFileType::Lvl;
    }
    if (data.size() >= 2 && data[0] == 0x78 && (data[1] == 0x01 || data[1] == 0x5e || data[1] == 0x9c || data[1] == 0xda)) {
        return GmdFileType::Lvl;
    }
    // everything else is treated as plain text
    (void)hint;
    return GmdFileType::Gmd;
}

geode::Result<std::string> ImportGmdFile::getLevelData() const {
    GEODE_UNWRAP_INTO(
        auto data, file::readBinary(m_path)
            .mapErr([this](auto const& err) { return fmt::format("Unable to read {}: {}", m_path.string(), errorToString(err)); })
    );
    if (data.empty()) {
        return Err("File is empty");
    }

    switch (detectType(data, m_type)) {
        case GmdFileType::Gmd: {
            return Ok(std::string(data.begin(), data.end()));
        } break;
    
        case GmdFileType::Lvl: {
            unsigned char* unzippedData = nullptr;
            auto count = ZipUtils::ccInflateMemory(
                data.data(),
                static_cast<unsigned int>(data.size()),
                &unzippedData
            );
            if (count <= 0 || !unzippedData) {
                if (unzippedData) free(unzippedData);
                return Err("Unable to decompress level data");
            }
            auto str = std::string(
                reinterpret_cast<const char*>(unzippedData),
                count
            );
            free(unzippedData);
            return Ok(str);
        } break;

        case GmdFileType::Gmd2: {
            try {
                GEODE_UNWRAP_INTO(
                    auto unzip, file::Unzip::create(ByteSpan(data.data(), data.size()))
                        .mapErr([](auto const& err) { return fmt::format("Unable to read file: {}", errorToString(err)); })
                );

                // read metadata. it's only needed for the song, so a missing 
                // or broken one must not stop the level from importing
                if (m_importSong) {
                    do {
                        auto jsonRes = unzip.extract("level.meta");
                        if (!jsonRes) break;
                        auto jsonData = std::move(jsonRes).unwrap();
                        auto jsonParsed = matjson::parse(std::string(jsonData.begin(), jsonData.end()));
                        if (!jsonParsed) break;

                        JsonExpectedValue root(std::move(jsonParsed).unwrap(), "[level.meta]");
                        std::string songFile;
                        root.has("song-file").into(songFile);
                        // make sure the song file name is legit. without this check 
                        // it's possible to do arbitary code execution with gmd2
                        if (songFile.empty() || !verifySongFileName(songFile)) break;

                        auto songRes = unzip.extract(songFile);
                        if (!songRes) break;
                        auto songData = std::move(songRes).unwrap();

                        std::filesystem::path songTargetPath;
                        if (root.has("song-is-custom").get<bool>()) {
                            songTargetPath = std::string(MusicDownloadManager::sharedState()->pathForSong(
                                std::stoi(songFile.substr(0, songFile.find_first_of(".")))
                            ));
                        } else {
                            songTargetPath = "Resources/" + songFile;
                        }

                        // if we're replacing a file, figure out a different name 
                        // for the old one
                        std::filesystem::path oldSongPath = songTargetPath;
                        while (std::filesystem::exists(oldSongPath)) {
                            // @geode-ignore(unknown-resource)
                            oldSongPath.replace_filename(oldSongPath.stem().string() + "_.mp3");
                        }
                        if (std::filesystem::exists(oldSongPath)) {
                            std::filesystem::rename(songTargetPath, oldSongPath);
                        }
                        (void)file::writeBinary(asp::fs::Path(songTargetPath.string()), songData);
                    } while (false);
                }

                // the level data itself. try the standard name first, and a 
                // couple of alternatives used by older exporters
                for (auto name : { "level.data", "level.gmd", "level" }) {
                    auto levelRes = unzip.extract(name);
                    if (!levelRes) continue;
                    auto bytes = std::move(levelRes).unwrap();
                    if (!bytes.empty()) {
                        return Ok(std::string(bytes.begin(), bytes.end()));
                    }
                }
                return Err("Unable to read level data: the file doesn't contain any");
            } catch(std::exception& e) {
                return Err("Unable to read zip: " + std::string(e.what()));
            } catch(...) {
                return Err("Unable to read zip: unknown error");
            }
        } break;

        default: {
            return Err("Unknown file type");
        } break;
    }
}

geode::Result<GJGameLevel*> ImportGmdFile::intoLevel() const {
    GEODE_UNWRAP_INTO(auto value, getLevelData());

    // some files have a layer of compression / encoding left that isn't 
    // reflected by the container; try to unwrap a gzip'd plist
    if (value.size() > 2 && static_cast<unsigned char>(value[0]) == 0x1f && static_cast<unsigned char>(value[1]) == 0x8b) {
        unsigned char* out = nullptr;
        auto count = ZipUtils::ccInflateMemory(
            reinterpret_cast<unsigned char*>(value.data()),
            static_cast<unsigned int>(value.size()),
            &out
        );
        if (count > 0 && out) {
            value = std::string(reinterpret_cast<const char*>(out), count);
        }
        if (out) free(out);
    }

    auto isOldFile = handlePlistDataForParsing(value);

    try {
        auto dict = std::make_unique<DS_Dictionary>();
        if (!dict.get()->loadRootSubDictFromString(value)) {
            return Err("Unable to parse level data (the file is corrupted or not a GD level)");
        }
        dict->stepIntoSubDictWithKey("root");

        auto level = GJGameLevel::create();
        level->dataLoaded(dict.get());

        level->m_isEditable = true;
        level->m_levelType = GJLevelType::Editor;
        level->m_stars = 0;
        level->m_demon = 0;
        level->m_dailyID = 0;
        level->m_gauntletLevel = false;
        level->m_gauntletLevel2 = false;

        // old gdshare double base64 encoded the description,
        // so we decode it again (only if the result looks like text, so that 
        // a normal description that happens to be valid base64 is left alone)
        if (isOldFile && level->m_levelDesc.size()) {
            if (auto res = base64::decodeString(level->m_levelDesc)) {
                auto const& decoded = res.unwrap();
                bool looksLikeText = !decoded.empty();
                for (auto c : decoded) {
                    auto u = static_cast<unsigned char>(c);
                    if (u < 0x20 && u != '\n' && u != '\r' && u != '\t') {
                        looksLikeText = false;
                        break;
                    }
                }
                if (looksLikeText) {
                    level->m_levelDesc = decoded;
                }
            }
        }

        // this is required for supporting pre-1.9 gmds
        if (!level->m_levelString.size()) {
            level->m_levelString = dict.get()->getStringForKey("k4");
        }

        // never leave a level without a name
        if (!level->m_levelName.size()) {
            std::string name;
            if (auto stem = m_path.stem()) {
                name = std::string(*stem);
            }
            level->m_levelName = name.empty() ? std::string("Imported Level") : name;
        }

        return Ok(level);
    } catch (std::exception& e) {
        return Err("Unable to parse level data: " + std::string(e.what()));
    } catch (...) {
        return Err("Unable to parse level data: unknown error");
    }
}

ExportGmdFile::ExportGmdFile(GJGameLevel* level) : m_level(level) {}

ExportGmdFile ExportGmdFile::from(GJGameLevel* level) {
    return ExportGmdFile(level);
}

geode::Result<std::string> ExportGmdFile::getLevelData() const {
    if (!m_level) {
        return Err("No level set");
    }
    auto dict = std::make_unique<DS_Dictionary>();
    m_level->encodeWithCoder(dict.get());
    auto data = dict->saveRootSubDictToString();
    return Ok(std::string(data));
}

ExportGmdFile& ExportGmdFile::setIncludeSong(bool song) {
    m_includeSong = song;
    return *this;
}

geode::Result<ByteVector> ExportGmdFile::intoBytes() const {
    if (!m_type) {
        return Err(
            "No file type set; seems like the developer of the mod "
            "forgot to set it"
        );
    }
    switch (m_type.value()) {
        case GmdFileType::Gmd: {
            GEODE_UNWRAP_INTO(auto data, this->getLevelData());
            return Ok(ByteVector(data.begin(), data.end()));
        } break;

        case GmdFileType::Lvl: {
            GEODE_UNWRAP_INTO(auto data, this->getLevelData());
            unsigned char* zippedData = nullptr;
            auto count = ZipUtils::ccDeflateMemory(
                reinterpret_cast<unsigned char*>(data.data()),
                data.size(),
                &zippedData,
                9 // compression level (2.2091 added this parameter)
            );
            if (!count) {
                return Err("Unable to compress level data");
            }
            auto bytes = ByteVector(
                reinterpret_cast<uint8_t*>(zippedData), 
                reinterpret_cast<uint8_t*>(zippedData + count)
            );
            if (zippedData) {
                delete[] zippedData;
            }
            return Ok(bytes);
        } break;

        case GmdFileType::Gmd2: {
            GEODE_UNWRAP_INTO(auto data, this->getLevelData());
            GEODE_UNWRAP_INTO(auto zip, file::Zip::create());

            auto json = matjson::Value();
            if (m_includeSong) {
                auto path = std::filesystem::path(std::string(m_level->getAudioFileName()));
                json["song-file"] = path.filename().string();
                json["song-is-custom"] = m_level->m_songID;
                GEODE_UNWRAP(zip.addFrom(asp::fs::Path(path.string())));
            }
            GEODE_UNWRAP(zip.add("level.meta", json.dump()));
            GEODE_UNWRAP(zip.add("level.data", data));

            return Ok(zip.getData());
        } break;

        default: {
            return Err("Unknown file type");
        } break;
    }
}

geode::Result<> ExportGmdFile::intoFile(asp::fs::PathView path) const {
    GEODE_UNWRAP_INTO(auto data, this->intoBytes());
    GEODE_UNWRAP(file::writeBinary(path, data).mapErr([](auto const& err) { return errorToString(err); }));
    return Ok();
}

geode::Result<> gmd::exportLevelAsGmd(
    GJGameLevel* level,
    asp::fs::PathView to,
    GmdFileType type
) {
    return ExportGmdFile::from(level).setType(type).intoFile(to);
}

geode::Result<GJGameLevel*> gmd::importGmdAsLevel(asp::fs::PathView from) {
    return ImportGmdFile::from(from).inferType().intoLevel();
}

GmdFileKind gmd::getGmdFileKind(asp::fs::PathView path) {
    auto ext = extensionWithoutDot(path);
    if (gmdListTypeFromString(ext.c_str())) {
        return GmdFileKind::List;
    }
    if (gmdTypeFromString(ext.c_str())) {
        return GmdFileKind::Level;
    }
    return GmdFileKind::None;
}
