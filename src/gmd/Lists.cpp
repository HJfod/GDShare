#include "Geode/binding/GJLevelList.hpp"
#include "Shared.hpp"
#include "GMD.hpp"
#include <Geode/utils/file.hpp>
#include <Geode/binding/MusicDownloadManager.hpp>
#include <Geode/utils/JsonValidation.hpp>
#include <Geode/cocos/support/base64.h>

using namespace geode::prelude;
using namespace gmd;

struct ImportGmdList::Impl {
    asp::fs::Path path;
    GmdListFileType type = DEFAULT_GMD_LIST_TYPE;

    Impl(asp::fs::PathView path) : path(path) {}
};

ImportGmdList::ImportGmdList(asp::fs::PathView path)
  : m_impl(std::make_unique<Impl>(path)) {}

ImportGmdList ImportGmdList::from(asp::fs::PathView path) {
    return ImportGmdList(path);
}
ImportGmdList::~ImportGmdList() {}

ImportGmdList& ImportGmdList::setType(GmdListFileType type) {
    m_impl->type = type;
    return *this;
}

Result<Ref<GJLevelList>> ImportGmdList::intoList() {
    GEODE_UNWRAP_INTO(auto bytes, file::readBinary(m_impl->path)
        .mapErr([this](auto const& err) { return fmt::format("Unable to read {}: {}", m_impl->path.string(), fmt::format("{}", err)); })
    );
    if (bytes.empty()) {
        return Err("File is empty");
    }
    auto data = std::string(bytes.begin(), bytes.end());
    handlePlistDataForParsing(data);

    try {
        auto dict = std::make_unique<DS_Dictionary>();
        if (!dict.get()->loadRootSubDictFromString(data)) {
            return Err("Unable to parse list data (the file is corrupted or not a GD list)");
        }
        dict->stepIntoSubDictWithKey("root");

        auto list = GJLevelList::create();
        list->dataLoaded(dict.get());

        list->m_listType = GJLevelType::Editor;
        list->m_isEditable = true;

        return Ok(list);
    } catch (std::exception& e) {
        return Err("Unable to parse list data: " + std::string(e.what()));
    } catch (...) {
        return Err("Unable to parse list data: unknown error");
    }
}

struct ExportGmdList::Impl {
    GmdListFileType type = DEFAULT_GMD_LIST_TYPE;
    Ref<GJLevelList> list;

    Impl(GJLevelList* list) : list(list) {}
};

ExportGmdList::ExportGmdList(GJLevelList* list)
  : m_impl(std::make_unique<Impl>(list)) {}

ExportGmdList ExportGmdList::from(GJLevelList* list) {
    return ExportGmdList(list);
}
ExportGmdList::~ExportGmdList() {}

ExportGmdList& ExportGmdList::setType(GmdListFileType type) {
    m_impl->type = type;
    return *this;
}

geode::Result<geode::ByteVector> ExportGmdList::intoBytes() const {
    auto dict = std::make_unique<DS_Dictionary>();
    m_impl->list->encodeWithCoder(dict.get());
    auto data = std::string(dict->saveRootSubDictToString());
    return Ok(ByteVector(data.begin(), data.end()));
}
geode::Result<> ExportGmdList::intoFile(asp::fs::PathView path) const {
    GEODE_UNWRAP_INTO(auto data, this->intoBytes());
    GEODE_UNWRAP(file::writeBinary(path, data).mapErr([](auto const& err) { return fmt::format("{}", err); }));
    return Ok();
}

Result<> gmd::exportListAsGmd(GJLevelList* list, asp::fs::PathView to, GmdListFileType type) {
    return ExportGmdList::from(list).setType(type).intoFile(to);
}
Result<Ref<GJLevelList>> gmd::importGmdAsList(asp::fs::PathView from) {
    return ImportGmdList::from(from).setType(DEFAULT_GMD_LIST_TYPE).intoList();
}
