#pragma once
// Scraper.h — gamelist.xml / gamelist.json metadata reader for the library.
// Reads EmulationStation-compatible gamelists next to the ROM folders and
// fills the display title and box-art path of library entries.
#include <string>
#include <vector>
#include <unordered_map>

namespace nb {

struct GameEntry;

class Scraper
{
public:
    struct Meta { std::wstring title, image, desc; };

    // Parse <root>\gamelist.xml or gamelist.json. Keys are lower-case file
    // names (from the gamelist <path> value, which may start with "./").
    std::unordered_map<std::wstring, Meta> LoadGamelist(const std::wstring& root) const;

    // Fill title and artPath on library entries from gamelists in the game's
    // own folder or in one of the scan roots.
    void Scrape(std::vector<GameEntry>& games, const std::vector<std::wstring>& roots) const;
};

} // namespace nb
