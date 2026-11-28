#include <Geode/Loader.hpp>
#include <Geode/utils/cocos.hpp>
#include <Geode/modify/LevelBrowserLayer.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/EditLevelLayer.hpp>
#include <Geode/modify/IDManager.hpp>
#include <Geode/modify/LevelListLayer.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/utils/async.hpp>
#include "gmd/GMD.hpp"

using namespace geode::prelude;
using namespace gmd;

static auto IMPORT_PICK_OPTIONS = file::FilePickOptions {
    std::nullopt,
    {
        {
            "GD Level Files",
            { "*.gmd", "*.gmdl", "*.gmd2", "*.lvl" } // importing gmd2 and lvl files work (also pls thank me (fijiaura) in the changelog)
        }
    }
};

static auto EXPORT_FOLDER_OPTIONS = file::FilePickOptions {
    std::nullopt,
    {
        {
            "Folders",
            { "" }
        }
    }
};

template <class L>
static arc::Future<file::PickResult> promptExportLevel(L* level) {
    auto opts = IMPORT_PICK_OPTIONS;
    if constexpr (std::is_same_v<L, GJLevelList>) {
        opts.defaultPath = asp::fs::Path(std::string(level->m_listName) + ".gmdl");
    }
    else {
        opts.defaultPath = asp::fs::Path(std::string(level->m_levelName) + ".gmd");
    }
    return file::pick(file::PickMode::SaveFile, opts);
}
template <class L>
static void onExportFilePick(L* level, file::PickResult result) {
    if (result.isOk()) {
        auto path = std::move(result).unwrap();
        if (!path) return;
        std::optional<std::string> err;
        if constexpr (std::is_same_v<L, GJLevelList>) {
            err = exportListAsGmd(level, *path).err();
        }
        else {
            err = exportLevelAsGmd(level, *path).err();
        }
        if (!err) {
            createQuickPopup(
                "Exported",
                (std::is_same_v<L, GJLevelList> ?
                    "Succesfully exported list" :
                    "Succesfully exported level"
                ),
                "OK", "Open File",
                [path](auto, bool btn2) {
                    if (btn2) file::openFolder(*path);
                }
            );
        }
        else {
            FLAlertLayer::create(
                "Error",
                "Unable to export: " + err.value(),
                "OK"
            )->show();
        }
    }
    else {
        FLAlertLayer::create("Error Exporting", result.unwrapErr(), "OK")->show();
    }
}

template <class L>
static void exportMany(std::vector<L*> levels, file::PickResult result) {
    if (result.isOk()) {
        auto optPath = std::move(result).unwrap();
        if (!optPath) return;
        auto path = std::move(*optPath);
        
        std::vector<std::string> errs;
        for (auto level : levels) {
            std::optional<std::string> err;
            if constexpr (std::is_same_v<L, GJLevelList>) {
                err = exportListAsGmd(level, path / (std::string(level->m_listName) + ".gmdl")).err();
            }
            else {
                err = exportLevelAsGmd(level, path / (std::string(level->m_levelName) + ".gmd")).err();
            }
            if (err) errs.push_back(*err);
        }

        size_t successCount = levels.size() - errs.size();
        auto successPortion = fmt::format(
            "Succesfully exported {} {}{}",
            successCount,
            (std::is_same_v<L, GJLevelList> ? "list" : "level"),
            successCount == 1 ? "" : "s"
        );
        if (errs.empty()) {
            createQuickPopup(
                "Exported",
                successPortion,
                "OK", "Open Folder",
                [path](auto, bool btn2) {
                    if (btn2) file::openFolder(path);
                }
            );
        }
        else {
            auto formattedErrsAndSuccess = fmt::format("Several errors occurred:\n- {}\n\n{}", fmt::join(errs, "\n- "), successPortion);
            createQuickPopup(
                "Exported with Errors",
                formattedErrsAndSuccess,
                "OK", "Open Folder",
                [path](auto, bool btn2) {
                    if (btn2) file::openFolder(path);
                }
            );
        }
    }
    else {
        FLAlertLayer::create("Error Exporting", result.unwrapErr(), "OK")->show();
    }
}

struct $modify(ExportMyLevelLayer, EditLevelLayer) {
    struct Fields {
        async::TaskHolder<file::PickResult> pickListener;
    };

    $override
    bool init(GJGameLevel* level) {
        if (!EditLevelLayer::init(level))
            return false;
        
        auto menu = this->getChildByID("level-actions-menu");
        if (menu) {
            auto btn = CCMenuItemSpriteExtra::create(
                CircleButtonSprite::createWithSpriteFrameName(
                    "file.png"_spr, .8f,
                    CircleBaseColor::Green,
                    CircleBaseSize::MediumAlt
                ),
                this, menu_selector(ExportMyLevelLayer::onExport)
            );
            btn->setID("export-button"_spr);
            menu->addChild(btn);
            menu->updateLayout();
        }

        return true;
    }

    void onExport(CCObject*) {
        m_fields->pickListener.spawn(
            promptExportLevel(m_level),
            [level = m_level](file::PickResult ev) {
                onExportFilePick(level, std::move(ev));
            }
        );
    }
};

struct $modify(ExportOnlineLevelLayer, LevelInfoLayer) {
    struct Fields {
        async::TaskHolder<file::PickResult> pickListener;
    };

    $override
    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge))
            return false;
        
        auto menu = this->getChildByID("left-side-menu");
        if (menu) {
            auto btn = CCMenuItemSpriteExtra::create(
                CircleButtonSprite::createWithSpriteFrameName(
                    "file.png"_spr, .8f,
                    CircleBaseColor::Green,
                    CircleBaseSize::Medium
                ),
                this, menu_selector(ExportOnlineLevelLayer::onExport)
            );
            btn->setID("export-button"_spr);
            menu->addChild(btn);
            menu->updateLayout();
        }

        return true;
    }

    void onExport(CCObject*) {
        m_fields->pickListener.spawn(
            promptExportLevel(m_level),
            [level = m_level](file::PickResult ev) {
                onExportFilePick(level, std::move(ev));
            }
        );
    }
};

struct $modify(ImportLayer, LevelBrowserLayer) {
    struct Fields {
        async::TaskHolder<file::PickManyResult> importListener;
        async::TaskHolder<file::PickResult> exportListener;
    };

    static void refreshMyLevels() {
        auto scene = CCScene::create();
        auto layer = LevelBrowserLayer::create(
            GJSearchObject::create(SearchType::MyLevels)
        );
        scene->addChild(layer);
        CCDirector::sharedDirector()->replaceScene(CCTransitionFade::create(.5f, scene));
    }

    // Tries to import a single file. The type is decided by extension, but if 
    // that's missing / unknown (or the import fails) we still try the other 
    // kinds so that as many files as possible get imported
    static std::optional<std::string> importFile(asp::fs::Path const& path) {
        auto kind = getGmdFileKind(path);

        auto tryLevel = [&]() -> std::optional<std::string> {
            auto res = gmd::importGmdAsLevel(path);
            if (res) {
                LocalLevelManager::get()->m_localLevels->insertObject(*res, 0);
                return std::nullopt;
            }
            return res.unwrapErr();
        };
        auto tryList = [&]() -> std::optional<std::string> {
            auto res = gmd::importGmdAsList(path);
            if (res) {
                LocalLevelManager::get()->m_localLists->insertObject(*res, 0);
                return std::nullopt;
            }
            return res.unwrapErr();
        };

        switch (kind) {
            case GmdFileKind::List: return tryList();
            case GmdFileKind::Level: return tryLevel();
            case GmdFileKind::None: {
                // unknown extension: try as a level first, then as a list
                auto levelErr = tryLevel();
                if (!levelErr) return std::nullopt;
                if (!tryList()) return std::nullopt;
                return levelErr;
            } break;
        }
        return "Unknown file type";
    }

    static void importFiles(std::vector<asp::fs::Path> const& paths) {
        size_t successCount = 0;
        std::vector<std::string> errs;

        // one broken file must never stop the rest from being imported
        for (auto const& path : paths) {
            std::string name = path.filename() ? std::string(path.filename()->string()) : path.string();
            try {
                if (auto err = importFile(path)) {
                    errs.push_back(fmt::format("<cp>{}</c>: {}", name, *err));
                }
                else {
                    successCount += 1;
                }
            }
            catch (std::exception const& e) {
                errs.push_back(fmt::format("<cp>{}</c>: {}", name, e.what()));
            }
            catch (...) {
                errs.push_back(fmt::format("<cp>{}</c>: unknown error", name));
            }
        }

        if (errs.empty()) {
            return refreshMyLevels();
        }

        auto msg = fmt::format(
            "Imported {} of {} file{}.\n\nCould not import:\n- {}",
            successCount, paths.size(), paths.size() == 1 ? "" : "s",
            fmt::join(errs, "\n- ")
        );
        if (successCount == 0) {
            FLAlertLayer::create("Error Importing", msg, "OK")->show();
        }
        else {
            // refresh the list once the user has read what went wrong
            createQuickPopup(
                "Imported with Errors", msg, "OK", nullptr,
                [](auto, bool) { refreshMyLevels(); }
            );
        }
    }

    void onImport(CCObject*) {
        m_fields->importListener.spawn(
            file::pickMany(IMPORT_PICK_OPTIONS),
            [](file::PickManyResult result) {
                if (result.isOk()) {
                    importFiles(std::move(result).unwrap());
                }
                else {
                    FLAlertLayer::create("Error Importing", result.unwrapErr(), "OK")->show();
                }
            }
        );
    }

    void onExport(CCObject*) {
        if (m_searchObject->m_searchType != SearchType::MyLevels) return;
        size_t count = 0;
        std::vector<GJGameLevel*> levelsForExporting = {};
        for (auto level : CCArrayExt<GJGameLevel*>(m_levels)) {
            if (!level->m_selected) continue;
            count += 1;
            levelsForExporting.push_back(level);
        }
        if (count < 1 || levelsForExporting.empty()) {
            FLAlertLayer::create("Nothing here...", "No levels selected for export.", "OK")->show();
        }
        else {
            m_fields->exportListener.spawn(
                file::pick(file::PickMode::OpenFolder, EXPORT_FOLDER_OPTIONS),
                [levelsForExporting](file::PickResult r) {
                    exportMany(levelsForExporting, std::move(r));
                }
            );
        }
    }

    $override
    bool init(GJSearchObject* search) {
        if (!LevelBrowserLayer::init(search))
            return false;

        if (search->m_searchType == SearchType::MyLevels || search->m_searchType == SearchType::MyLists) {
            auto btnMenu = this->getChildByID("new-level-menu");

            auto importBtn = CCMenuItemSpriteExtra::create(
                CircleButtonSprite::createWithSpriteFrameName(
                    "file.png"_spr, .85f,
                    CircleBaseColor::Pink,
                    CircleBaseSize::Big
                ),
                this,
                menu_selector(ImportLayer::onImport)
            );
            importBtn->setID("import-level-button"_spr);

            // This one has an ID but no layout which is CRINGE
            if (search->m_searchType == SearchType::MyLists && search->m_searchIsOverlay) {
                btnMenu->addChildAtPosition(importBtn, Anchor::BottomLeft, ccp(0, 60), false);
            }
            else {
                btnMenu->addChild(importBtn);
                btnMenu->updateLayout();
            }

            auto otherBtnMenu = this->getChildByID("my-levels-menu");

            if (otherBtnMenu && search->m_searchType == SearchType::MyLevels && !search->m_searchIsOverlay) {
                auto exportBtn = CCMenuItemSpriteExtra::create(
                    CircleButtonSprite::createWithSpriteFrameName(
                        "file.png"_spr, .85f,
                        CircleBaseColor::Cyan,
                        CircleBaseSize::Big
                    ),
                    this,
                    menu_selector(ImportLayer::onExport)
                );
                exportBtn->setID("export-level-button"_spr);
                otherBtnMenu->addChild(exportBtn);
                otherBtnMenu->updateLayout();
            }
        }

        return true;
    }
};

struct $modify(ExportListLayer, LevelListLayer) {
    struct Fields {
        async::TaskHolder<file::PickResult> pickListener;
    };

    $override
    bool init(GJLevelList* level) {
        if (!LevelListLayer::init(level))
            return false;
        
        if (auto menu = this->getChildByID("left-side-menu")) {
            auto btn = CCMenuItemSpriteExtra::create(
                CircleButtonSprite::createWithSpriteFrameName(
                    "file.png"_spr, .8f,
                    CircleBaseColor::Green,
                    CircleBaseSize::Medium
                ),
                this, menu_selector(ExportListLayer::onExport)
            );
            btn->setID("export-button"_spr);
            menu->addChild(btn);
            menu->updateLayout();
        }

        return true;
    }

    void onExport(CCObject*) {
        m_fields->pickListener.spawn(
            promptExportLevel(m_levelList),
            [list = m_levelList](file::PickResult ev) {
                onExportFilePick(list, std::move(ev));
            }
        );
    }
};

