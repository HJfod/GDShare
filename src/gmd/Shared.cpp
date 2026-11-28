#include "Shared.hpp"

auto ::handlePlistDataForParsing(std::string& value) -> bool {
    // strip UTF-8 BOM
    if (value.starts_with("\xEF\xBB\xBF")) {
        value.erase(0, 3);
    }

    // nullbytes (e.g. padding from some exporters) -> remove trailing ones,
    // turn any in the middle into spaces
    while (!value.empty() && value.back() == '\0') {
        value.pop_back();
    }
    for (auto& c : value) {
        if (!c) c = ' ';
    }

    // trim whitespace on both ends
    auto isSpace = [](char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; };
    size_t start = 0;
    while (start < value.size() && isSpace(value[start])) start++;
    size_t end = value.size();
    while (end > start && isSpace(value[end - 1])) end--;
    value = value.substr(start, end - start);

    // is this a proper plist?
    auto plistPos = value.substr(0, 400).find("<plist");
    bool isOldFile = false;
    if (plistPos == std::string::npos) {
        // headerless format: just the dict contents
        isOldFile = true;
        value = "<?xml version=\"1.0\"?><plist version=\"1.0\" gjver=\"2.0\"><dict><k>root</k>" +
            value + "</dict></plist>";
        return isOldFile;
    }

    // add gjver if it's missing as otherwise DS_Dictionary fails to load the data
    auto tagEnd = value.find('>', plistPos);
    if (tagEnd != std::string::npos) {
        auto tag = value.substr(plistPos, tagEnd - plistPos);
        if (tag.find("gjver") == std::string::npos) {
            value.insert(tagEnd, " gjver=\"2.0\"");
        }
    }

    // make sure there's an xml header
    if (!value.starts_with("<?xml")) {
        value = "<?xml version=\"1.0\"?>" + value;
    }
    return isOldFile;
}
