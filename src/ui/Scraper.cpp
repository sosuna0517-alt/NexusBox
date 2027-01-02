// Scraper.cpp — gamelist readers for the library.
#include "Scraper.h"
#include "ui/Dashboard.h"

#include <windows.h>
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>

namespace fs = std::filesystem;

namespace nb
{

static std::wstring Utf8ToWide(const std::string& s)
{
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

static std::wstring Lower(std::wstring s)
{
    std::transform(s.begin(), s.end(), s.begin(),
        [](wchar_t c) { return (wchar_t)::towlower(c); });
    return s;
}

// Gamelist keys are ROM file names. ES paths look like "./game.nes" (or
// "~/roms/.../game.nes"), so strip everything up to the last separator.
static std::wstring KeyFromPath(std::wstring p)
{
    std::replace(p.begin(), p.end(), L'/', L'\\');
    const size_t slash = p.find_last_of(L'\\');
    if (slash != std::wstring::npos) p = p.substr(slash + 1);
    return Lower(p);
}

// ------------------------------------------------------------ gamelist.xml

static std::wstring XmlTag(const std::string& xml, const std::string& tag)
{
    // [\s\S] matches across newlines, unlike '.' in ECMAScript regexes.
    std::regex re("<" + tag + ">([\\s\\S]*?)</" + tag + ">");
    std::smatch m;
    if (!std::regex_search(xml, m, re)) return {};
    std::string s = m[1].str();
    const auto p = s.find("<![CDATA[");
    if (p != std::string::npos)
    {
        const auto e = s.find("]]>", p);
        if (e != std::string::npos) s = s.substr(p + 9, e - p - 9);
    }
    return Utf8ToWide(s);
}

std::unordered_map<std::wstring, Scraper::Meta>
Scraper::LoadGamelist(const std::wstring& root) const
{
    std::unordered_map<std::wstring, Meta> out;

    // --- XML (EmulationStation format) ---
    {
        std::ifstream f(std::wstring(root + L"\\gamelist.xml"), std::ios::binary);
        if (f)
        {
            std::stringstream ss; ss << f.rdbuf();
            const std::string xml = ss.str();
            std::regex block("<game>([\\s\\S]*?)</game>");
            for (std::sregex_iterator it(xml.begin(), xml.end(), block), end;
                 it != end; ++it)
            {
                const std::string b = it->str();
                const std::wstring key = KeyFromPath(XmlTag(b, "path"));
                if (key.empty()) continue;
                Meta m;
                m.title = XmlTag(b, "name");
                m.image = XmlTag(b, "image");
                m.desc  = XmlTag(b, "desc");
                out.emplace(key, std::move(m));
            }
            return out;
        }
    }

    // --- JSON alternative (flat map by filename) ---
    {
        std::ifstream f(std::wstring(root + L"\\gamelist.json"), std::ios::binary);
        if (f)
        {
            // Minimal hand-rolled scan (no external dependency):
            // expects a flat object: { "game.nes": {"title":"...", "image":"..."} }
            std::stringstream js; js << f.rdbuf();
            const std::wstring jw = Utf8ToWide(js.str());
            size_t pos = 0;
            while (true)
            {
                const size_t key = jw.find(L'"', pos);
                if (key == std::wstring::npos) break;
                const size_t keyEnd = jw.find(L'"', key + 1);
                if (keyEnd == std::wstring::npos) break;
                const size_t obj = jw.find(L'{', keyEnd);
                const size_t objEnd = jw.find(L'}', obj);
                if (obj == std::wstring::npos || objEnd == std::wstring::npos) break;

                auto grab = [&](const std::wstring& field) -> std::wstring
                {
                    const std::wstring pat = L'"' + field + L'"';
                    size_t f = jw.find(pat, obj);
                    if (f == std::wstring::npos || f >= objEnd) return {};
                    size_t colon = jw.find(L':', f + pat.size());
                    if (colon == std::wstring::npos || colon >= objEnd) return {};
                    size_t q1 = jw.find(L'"', colon + 1);
                    if (q1 == std::wstring::npos || q1 >= objEnd) return {};
                    size_t q2 = jw.find(L'"', q1 + 1);
                    return (q2 != std::wstring::npos && q2 < objEnd)
                           ? jw.substr(q1 + 1, q2 - q1 - 1) : std::wstring();
                };

                Meta m;
                m.title = grab(L"title");
                m.image = grab(L"image");
                m.desc  = grab(L"description");
                const std::wstring keyName = KeyFromPath(jw.substr(key + 1, keyEnd - key - 1));
                if (!keyName.empty()) out.emplace(keyName, std::move(m));
                pos = objEnd + 1;
            }
        }
    }
    return out;
}

// ------------------------------------------------------------ library pass

static std::wstring ResolveImage(const std::wstring& gamelistDir, std::wstring image)
{
    if (image.empty()) return {};
    std::replace(image.begin(), image.end(), L'/', L'\\');
    if (image.size() >= 2 && image.compare(0, 2, L".\\") == 0) image = image.substr(2);

    std::error_code ec;
    fs::path p(image);
    if (!p.is_absolute()) p = fs::path(gamelistDir) / p;
    const fs::path full = p.lexically_normal();
    if (fs::is_regular_file(full, ec)) return full.wstring();

    // Some sets use "home/.../images" plus the image name only.
    const fs::path byName = fs::path(gamelistDir) / L"images" / full.filename();
    if (fs::is_regular_file(byName, ec)) return byName.wstring();
    return {};
}

void Scraper::Scrape(std::vector<GameEntry>& games, const std::vector<std::wstring>& roots) const
{
    std::unordered_map<std::wstring, std::unordered_map<std::wstring, Meta>> cache;
    auto load = [&](const std::wstring& dir) -> const std::unordered_map<std::wstring, Meta>&
    {
        auto it = cache.find(dir);
        if (it == cache.end()) it = cache.emplace(dir, LoadGamelist(dir)).first;
        return it->second;
    };

    for (auto& g : games)
    {
        const std::wstring key = KeyFromPath(g.path);
        if (key.empty()) continue;

        std::vector<std::wstring> dirs;
        std::error_code ec;
        const fs::path parent = fs::path(g.path).parent_path();
        if (!parent.empty()) dirs.push_back(parent.wstring());
        for (const auto& r : roots)
            if (std::find(dirs.begin(), dirs.end(), r) == dirs.end()) dirs.push_back(r);

        for (const auto& dir : dirs)
        {
            const auto& meta = load(dir);
            auto it = meta.find(key);
            if (it == meta.end()) continue;
            if (!it->second.title.empty()) g.title = it->second.title;
            const std::wstring art = ResolveImage(dir, it->second.image);
            if (!art.empty()) g.artPath = art;
            break;
        }
    }
}

} // namespace nb
