// RetroCoreLoader.cpp — libretro frontend implementation.
#include "RetroCoreLoader.h"
#include "InputManager.h"   // PadButton bits

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace nb
{

RetroCoreLoader* RetroCoreLoader::s_active = nullptr;

static std::string ToUtf8(const std::wstring& w)
{
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

void RetroCoreLoader::SetDirectories(const std::wstring& system, const std::wstring& saves)
{
    m_systemDir = ToUtf8(system);
    m_saveDir   = ToUtf8(saves);
}

static std::string S(const char* p) { return p ? p : ""; }

bool RetroCoreLoader::Load(const wchar_t* corePath, std::wstring& error)
{
    Unload();
    m_options.clear();
    m_variableDirty = false;
    m_storedOptions.clear();
    m_optionsFile.clear();
    if (!m_optionsDir.empty())
    {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(m_optionsDir), ec);
        std::wstring stem = std::filesystem::path(corePath).stem().wstring();
        m_optionsFile = m_optionsDir + L"\\" + stem + L".cfg";
        LoadStoredOptions();
        // Cores that register options in retro_load_game (not in set_environment)
        // read the stored values in LoadRom: keep the map until then.
    }
    // UWP/Xbox: only DLLs inside the app package can be loaded and
    // LoadLibraryExW is unavailable. Cores must be built for UWP x64.
    m_module = LoadPackagedLibrary(corePath, 0);
    if (!m_module)
    {
        error = L"Could not load core " + std::wstring(corePath) +
                L" (error " + std::to_wstring(GetLastError()) + L"). Make sure it is a UWP x64 build inside the package's cores folder.";
        return false;
    }

    using set_env_t   = void (RETRO_CALLCONV*)(retro_environment_t);
    using set_video_t = void (RETRO_CALLCONV*)(retro_video_refresh_t);
    using set_as_t    = void (RETRO_CALLCONV*)(retro_audio_sample_t);
    using set_asb_t   = void (RETRO_CALLCONV*)(retro_audio_sample_batch_t);
    using set_ip_t    = void (RETRO_CALLCONV*)(retro_input_poll_t);
    using set_is_t    = void (RETRO_CALLCONV*)(retro_input_state_t);
    using void_fn_t   = void (RETRO_CALLCONV*)();
    using api_ver_t   = unsigned (RETRO_CALLCONV*)();

    auto apiVersion = Sym<api_ver_t>("retro_api_version");
    auto setEnv     = Sym<set_env_t>("retro_set_environment");
    auto setVideo   = Sym<set_video_t>("retro_set_video_refresh");
    auto setAs      = Sym<set_as_t>("retro_set_audio_sample");
    auto setAsb     = Sym<set_asb_t>("retro_set_audio_sample_batch");
    auto setIp      = Sym<set_ip_t>("retro_set_input_poll");
    auto setIs      = Sym<set_is_t>("retro_set_input_state");
    auto init       = Sym<void_fn_t>("retro_init");
    if (!apiVersion || !setEnv || !setVideo || !setAs || !setAsb || !setIp || !setIs || !init ||
        !Sym<void_fn_t>("retro_run"))
    {
        error = L"The DLL is not a libretro core (missing retro_* exports).";
        Unload();
        return false;
    }
    if (apiVersion() != RETRO_API_VERSION)
    {
        error = L"Unsupported libretro API version.";
        Unload();
        return false;
    }

    s_active = this;
    m_pixelFormat = RETRO_PIXEL_FORMAT_0RGB1555;
    setEnv(&Environment);
    setVideo(&VideoRefresh);
    setAs(&AudioSample);
    setAsb(&AudioSampleBatch);
    setIp(&InputPoll);
    setIs(&InputState);
    init();

    retro_system_info si{};
    if (auto getSI = Sym<void (RETRO_CALLCONV*)(retro_system_info*)>("retro_get_system_info"))
        getSI(&si);
    m_libName = si.library_name ? si.library_name : "core";
    return true;
}

bool RetroCoreLoader::LoadRom(const wchar_t* romPath, std::wstring& error)
{
    if (!m_module) { error = L"No core loaded."; return false; }

    retro_system_info si{};
    if (auto getSI = Sym<void (RETRO_CALLCONV*)(retro_system_info*)>("retro_get_system_info"))
        getSI(&si);

    m_romPathUtf8 = ToUtf8(romPath);
    retro_game_info gi{};
    gi.path = m_romPathUtf8.c_str();

    if (!si.need_fullpath)
    {
        std::ifstream f(romPath, std::ios::binary);
        if (!f) { error = L"Could not open ROM file: " + std::wstring(romPath); return false; }
        m_romData.assign(std::istreambuf_iterator<char>(f), {});
        gi.data = m_romData.data();
        gi.size = m_romData.size();
    }

    auto load = Sym<bool (RETRO_CALLCONV*)(const retro_game_info*)>("retro_load_game");
    s_active = this;
    if (!load || !load(&gi))
    {
        error = L"The core rejected this ROM (wrong system, or missing BIOS in the system folder).";
        return false;
    }
    m_gameLoaded = true;

    retro_system_av_info av{};
    if (auto getAV = Sym<void (RETRO_CALLCONV*)(retro_system_av_info*)>("retro_get_system_av_info"))
        getAV(&av);
    ApplyAvInfo(av);

    // Default controller: standard joypad on ports 0..3.
    if (auto setDev = Sym<void (RETRO_CALLCONV*)(unsigned, unsigned)>("retro_set_controller_port_device"))
        for (unsigned p = 0; p < 4; ++p) setDev(p, RETRO_DEVICE_JOYPAD);
    return true;
}

void RetroCoreLoader::ApplyAvInfo(const retro_system_av_info& av)
{
    if (av.timing.fps > 1.0)         m_av.fps = av.timing.fps;
    if (av.timing.sample_rate > 1.0) m_av.sampleRate = av.timing.sample_rate;
    if (av.geometry.base_width)      m_av.baseW = av.geometry.base_width;
    if (av.geometry.base_height)     m_av.baseH = av.geometry.base_height;
    m_av.aspect = av.geometry.aspect_ratio > 0.0f
                ? av.geometry.aspect_ratio
                : (double)m_av.baseW / (double)(m_av.baseH ? m_av.baseH : 1);
}

void RetroCoreLoader::Unload()
{
    if (m_module)
    {
        s_active = this;
        if (m_gameLoaded)
            if (auto f = Sym<void (RETRO_CALLCONV*)()>("retro_unload_game")) f();
        if (auto f = Sym<void (RETRO_CALLCONV*)()>("retro_deinit")) f();
        FreeLibrary(m_module);
        m_module = nullptr;
    }
    if (s_active == this) s_active = nullptr;
    m_options.clear();
    m_storedOptions.clear();
    m_variableDirty = false;
    m_gameLoaded = false;
    m_romData.clear(); m_romData.shrink_to_fit();
    m_video.clear(); m_videoW = m_videoH = 0;
    m_newFrame = false;
}

void RetroCoreLoader::RunFrame()
{
    if (!m_gameLoaded) return;
    s_active = this;
    if (auto run = Sym<void (RETRO_CALLCONV*)()>("retro_run")) run();
}

void RetroCoreLoader::Reset()
{
    if (auto r = Sym<void (RETRO_CALLCONV*)()>("retro_reset")) r();
}

MemoryMap RetroCoreLoader::GetMemoryMap() const
{
    MemoryMap m{};
    if (!m_gameLoaded) return m;
    auto data = Sym<void* (RETRO_CALLCONV*)(unsigned)>("retro_get_memory_data");
    auto size = Sym<size_t (RETRO_CALLCONV*)(unsigned)>("retro_get_memory_size");
    if (data && size)
    {
        m.sram = (uint8_t*)data(RETRO_MEMORY_SAVE_RAM);
        m.sramSize = size(RETRO_MEMORY_SAVE_RAM);
        if (!m.sram) m.sramSize = 0;
    }
    return m;
}

RetroCoreLoader::FrameView RetroCoreLoader::VideoFrame() const
{
    return { m_video.empty() ? nullptr : m_video.data(), m_videoW * 4, m_videoW, m_videoH, 32 };
}

std::vector<uint8_t> RetroCoreLoader::Serialize() const
{
    auto sz  = Sym<size_t (RETRO_CALLCONV*)()>("retro_serialize_size");
    auto ser = Sym<bool (RETRO_CALLCONV*)(void*, size_t)>("retro_serialize");
    if (!m_gameLoaded || !sz || !ser) return {};
    std::vector<uint8_t> out(sz());
    if (out.empty() || !ser(out.data(), out.size())) return {};
    return out;
}

bool RetroCoreLoader::Deserialize(const std::vector<uint8_t>& blob)
{
    auto de = Sym<bool (RETRO_CALLCONV*)(const void*, size_t)>("retro_unserialize");
    return m_gameLoaded && de && de(blob.data(), blob.size());
}

size_t RetroCoreLoader::SerializeSize() const
{
    auto sz = Sym<size_t (RETRO_CALLCONV*)()>("retro_serialize_size");
    return (m_gameLoaded && sz) ? sz() : 0;
}

// ------------------------------------------------------------------ core options

void RetroCoreLoader::AddOption(CoreOption opt)
{
    if (opt.key.empty() || opt.values.empty()) return;
    // A core may register the same option again (e.g. after SET_GEOMETRY or a
    // second load). Replace the definition but keep the player's choice.
    for (auto& existing : m_options)
    {
        if (existing.key != opt.key) continue;
        if (existing.current >= 0 && existing.current < (int)existing.values.size())
        {
            const std::string& cur = existing.values[existing.current].first;
            bool kept = false;
            for (size_t i = 0; i < opt.values.size(); ++i)
                if (opt.values[i].first == cur) { opt.current = (int)i; kept = true; break; }
            if (!kept)
            {
                auto st = m_storedOptions.find(opt.key);
                if (st != m_storedOptions.end())
                    for (size_t i = 0; i < opt.values.size(); ++i)
                        if (opt.values[i].first == st->second) { opt.current = (int)i; break; }
            }
        }
        existing = std::move(opt);
        return;
    }
    // First registration: apply the value saved from an earlier session.
    auto st = m_storedOptions.find(opt.key);
    if (st != m_storedOptions.end())
    {
        for (size_t i = 0; i < opt.values.size(); ++i)
            if (opt.values[i].first == st->second) { opt.current = (int)i; break; }
    }
    m_options.push_back(std::move(opt));
}

void RetroCoreLoader::ParseVariables(const retro_variable* vars)
{
    if (!vars) return;
    auto trim = [](std::string& s)
    {
        const size_t a = s.find_first_not_of(" \t\r\n");
        const size_t b = s.find_last_not_of(" \t\r\n");
        s = (a == std::string::npos) ? std::string() : s.substr(a, b - a + 1);
    };
    for (; vars->key; ++vars)
    {
        CoreOption opt;
        opt.key = S(vars->key);
        const std::string v = S(vars->value);
        const size_t semi = v.find(';');
        std::string desc = semi == std::string::npos ? std::string() : v.substr(0, semi);
        const std::string list = semi == std::string::npos ? v : v.substr(semi + 1);
        trim(desc);
        opt.desc = desc.empty() ? opt.key : desc;
        size_t start = 0;
        while (start <= list.size())
        {
            const size_t bar = list.find('|', start);
            std::string val = list.substr(start, bar == std::string::npos ? std::string::npos : bar - start);
            trim(val);
            if (!val.empty()) opt.values.push_back({ val, val });
            if (bar == std::string::npos) break;
            start = bar + 1;
        }
        AddOption(std::move(opt));   // default is the first value
    }
}

void RetroCoreLoader::ParseOptionsV1(const retro_core_option_definition* defs)
{
    if (!defs) return;
    for (; defs->key; ++defs)
    {
        CoreOption opt;
        opt.key  = S(defs->key);
        opt.desc = S(defs->desc);
        opt.info = S(defs->info);
        for (int i = 0; i < RETRO_NUM_CORE_OPTION_VALUES_MAX && defs->values[i].value; ++i)
        {
            const std::string val = S(defs->values[i].value);
            if (val.empty()) continue;
            opt.values.push_back({ val, defs->values[i].label ? defs->values[i].label : val });
        }
        const std::string def = S(defs->default_value);
        for (size_t i = 0; i < opt.values.size(); ++i)
            if (opt.values[i].first == def) { opt.current = (int)i; break; }
        AddOption(std::move(opt));
    }
}

void RetroCoreLoader::ParseOptionsV2(const retro_core_options_v2* opts,
                                     const retro_core_options_v2* /*local*/)
{
    if (!opts || !opts->definitions) return;
    std::map<std::string, std::string> cats;
    if (opts->categories)
    {
        for (const auto* c = opts->categories; c->key; ++c)
            cats[S(c->key)] = S(c->desc);
    }
    for (const auto* d = opts->definitions; d->key; ++d)
    {
        CoreOption opt;
        opt.key  = S(d->key);
        opt.desc = S(d->desc);
        opt.info = S(d->info);
        const std::string catKey = S(d->category_key);
        if (!catKey.empty())
        {
            auto c = cats.find(catKey);
            if (c != cats.end()) opt.category = c->second;
        }
        if (opt.desc.empty()) opt.desc = d->desc_categorized ? S(d->desc_categorized) : opt.key;
        for (int i = 0; i < RETRO_NUM_CORE_OPTION_VALUES_MAX && d->values[i].value; ++i)
        {
            const std::string val = S(d->values[i].value);
            if (val.empty()) continue;
            opt.values.push_back({ val, d->values[i].label ? d->values[i].label : val });
        }
        const std::string def = S(d->default_value);
        for (size_t i = 0; i < opt.values.size(); ++i)
            if (opt.values[i].first == def) { opt.current = (int)i; break; }
        AddOption(std::move(opt));
    }
}

void RetroCoreLoader::LoadStoredOptions()
{
    if (m_optionsFile.empty()) return;
    std::ifstream f(m_optionsFile);
    if (!f) return;
    std::string line;
    while (std::getline(f, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        m_storedOptions[line.substr(0, eq)] = line.substr(eq + 1);
    }
}

void RetroCoreLoader::SaveStoredOptions() const
{
    if (m_optionsFile.empty()) return;
    const std::wstring tmp = m_optionsFile + L".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return;
        for (const auto& opt : m_options)
        {
            if (opt.values.empty()) continue;
            const int i = std::clamp(opt.current, 0, (int)opt.values.size() - 1);
            f << opt.key << '=' << opt.values[i].first << '\n';
        }
        if (!f) return;
    }
    std::error_code ec;
    std::filesystem::rename(std::filesystem::path(tmp), std::filesystem::path(m_optionsFile), ec);
    if (ec)
    {
        std::error_code ec2;
        std::filesystem::remove(std::filesystem::path(m_optionsFile), ec2);
        ec.clear();
        std::filesystem::rename(std::filesystem::path(tmp), std::filesystem::path(m_optionsFile), ec);
    }
}

bool RetroCoreLoader::SetOption(size_t index, int valueIndex)
{
    if (index >= m_options.size()) return false;
    auto& opt = m_options[index];
    const int n = (int)opt.values.size();
    if (n <= 0) return false;
    valueIndex = ((valueIndex % n) + n) % n;
    if (valueIndex == opt.current) return true;
    opt.current = valueIndex;
    m_variableDirty = true;
    m_storedOptions[opt.key] = opt.values[valueIndex].first;
    SaveStoredOptions();
    return true;
}

// ------------------------------------------------------------------ callbacks

bool RETRO_CALLCONV RetroCoreLoader::Environment(unsigned cmd, void* data)
{
    RetroCoreLoader* self = s_active;
    switch (cmd)
    {
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        if (data) *(bool*)data = true;
        return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
    {
        if (!data || !self) return false;
        const auto fmt = *(const retro_pixel_format*)data;
        if (fmt != RETRO_PIXEL_FORMAT_0RGB1555 && fmt != RETRO_PIXEL_FORMAT_XRGB8888 &&
            fmt != RETRO_PIXEL_FORMAT_RGB565) return false;
        self->m_pixelFormat = fmt;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        if (!data || !self) return false;
        *(const char**)data = self->m_systemDir.empty() ? nullptr : self->m_systemDir.c_str();
        return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        if (!data || !self) return false;
        *(const char**)data = self->m_saveDir.empty() ? nullptr : self->m_saveDir.c_str();
        return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        if (!data) return false;
        ((retro_log_callback*)data)->log = &Log;
        return true;
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
        if (data && self) self->ApplyAvInfo(*(const retro_system_av_info*)data);
        return true;
    case RETRO_ENVIRONMENT_SET_GEOMETRY:
        if (data && self)
        {
            retro_system_av_info av{};
            av.geometry = *(const retro_game_geometry*)data;
            self->ApplyAvInfo(av);
        }
        return true;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
        return true;
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
        if (data) *(unsigned*)data = 2;    // core options v2 (+ v1 and variables)
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE:
    {
        if (!data || !self) return false;
        auto* var = (retro_variable*)data;
        var->value = nullptr;
        if (!var->key) return false;
        for (const auto& opt : self->m_options)
        {
            if (opt.key == var->key && !opt.values.empty())
            {
                const int i = std::clamp(opt.current, 0, (int)opt.values.size() - 1);
                var->value = opt.values[i].first.c_str();
                return true;
            }
        }
        return false;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        if (data) *(bool*)data = self ? self->m_variableDirty : false;
        if (self) self->m_variableDirty = false;   // report each change once
        return true;
    case RETRO_ENVIRONMENT_SET_VARIABLES:
        if (data && self) self->ParseVariables((const retro_variable*)data);
        return true;
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS:
        if (data && self) self->ParseOptionsV1((const retro_core_option_definition*)data);
        return true;
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL:
        if (data && self)
        {
            const auto* intl = (const retro_core_options_intl*)data;
            self->ParseOptionsV1(intl->us ? intl->us : intl->local);
        }
        return true;
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
        if (data && self) self->ParseOptionsV2((const retro_core_options_v2*)data, nullptr);
        return true;
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL:
        if (data && self)
        {
            const auto* intl = (const retro_core_options_v2_intl*)data;
            self->ParseOptionsV2(intl->us, intl->local);
        }
        return true;
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
    {
        if (!data || !self) return false;
        const auto* d = (const retro_core_option_display*)data;
        for (auto& opt : self->m_options)
            if (opt.key == S(d->key)) { opt.visible = d->visible; break; }
        return true;
    }
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
    case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
    case RETRO_ENVIRONMENT_SET_SUBSYSTEM_INFO:
    case RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS:
        return true;
    case RETRO_ENVIRONMENT_GET_LANGUAGE:
        if (data) *(unsigned*)data = RETRO_LANGUAGE_ENGLISH;
        return true;
    default:
        return false;   // includes SET_HW_RENDER: OpenGL/Vulkan cores are not supported
    }
}

void RETRO_CALLCONV RetroCoreLoader::VideoRefresh(const void* data, unsigned w, unsigned h, size_t pitch)
{
    RetroCoreLoader* self = s_active;
    if (!self || !data || !w || !h) return;    // data == nullptr: duplicate frame
    self->m_video.resize((size_t)w * h);
    self->m_videoW = w; self->m_videoH = h;
    uint32_t* dst = self->m_video.data();
    const uint8_t* src = (const uint8_t*)data;

    switch (self->m_pixelFormat)
    {
    case RETRO_PIXEL_FORMAT_XRGB8888:
        for (unsigned y = 0; y < h; ++y)
            std::memcpy(dst + (size_t)y * w, src + y * pitch, (size_t)w * 4);
        break;
    case RETRO_PIXEL_FORMAT_RGB565:
        for (unsigned y = 0; y < h; ++y)
        {
            const uint16_t* row = (const uint16_t*)(src + y * pitch);
            uint32_t* out = dst + (size_t)y * w;
            for (unsigned x = 0; x < w; ++x)
            {
                const uint16_t p = row[x];
                uint32_t r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
                r = (r << 3) | (r >> 2); g = (g << 2) | (g >> 4); b = (b << 3) | (b >> 2);
                out[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
        }
        break;
    default: // 0RGB1555
        for (unsigned y = 0; y < h; ++y)
        {
            const uint16_t* row = (const uint16_t*)(src + y * pitch);
            uint32_t* out = dst + (size_t)y * w;
            for (unsigned x = 0; x < w; ++x)
            {
                const uint16_t p = row[x];
                uint32_t r = (p >> 10) & 0x1F, g = (p >> 5) & 0x1F, b = p & 0x1F;
                r = (r << 3) | (r >> 2); g = (g << 3) | (g >> 2); b = (b << 3) | (b >> 2);
                out[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
        }
        break;
    }
    self->m_newFrame = true;
}

void RETRO_CALLCONV RetroCoreLoader::AudioSample(int16_t l, int16_t r)
{
    RetroCoreLoader* self = s_active;
    if (!self || !self->m_audioSink) return;
    const int16_t s[2] = { l, r };
    self->m_audioSink(s, 1);
}

size_t RETRO_CALLCONV RetroCoreLoader::AudioSampleBatch(const int16_t* data, size_t frames)
{
    RetroCoreLoader* self = s_active;
    if (self && self->m_audioSink && data) self->m_audioSink(data, frames);
    return frames;
}

void RETRO_CALLCONV RetroCoreLoader::InputPoll() {}   // CoreEngine pushes a snapshot per frame

int16_t RETRO_CALLCONV RetroCoreLoader::InputState(unsigned port, unsigned device, unsigned index, unsigned id)
{
    RetroCoreLoader* self = s_active;
    if (!self || port >= 4) return 0;
    const InputSnapshot& in = self->m_input;
    const uint16_t b = in.buttons[port];
    auto has = [&](PadButton pb) { return (b & (1u << (int)pb)) != 0; };

    if ((device & RETRO_DEVICE_MASK) == RETRO_DEVICE_JOYPAD)
    {
        // Positional mapping (SNES layout): libretro B = bottom face = Xbox A, etc.
        auto pressed = [&](unsigned rid) -> bool {
            switch (rid)
            {
            case RETRO_DEVICE_ID_JOYPAD_B:      return has(PadButton::A);
            case RETRO_DEVICE_ID_JOYPAD_A:      return has(PadButton::B);
            case RETRO_DEVICE_ID_JOYPAD_Y:      return has(PadButton::X);
            case RETRO_DEVICE_ID_JOYPAD_X:      return has(PadButton::Y);
            case RETRO_DEVICE_ID_JOYPAD_SELECT: return has(PadButton::View);
            case RETRO_DEVICE_ID_JOYPAD_START:  return has(PadButton::Menu);
            case RETRO_DEVICE_ID_JOYPAD_UP:     return has(PadButton::DPadUp)    || in.ly[port] >  0.5f;
            case RETRO_DEVICE_ID_JOYPAD_DOWN:   return has(PadButton::DPadDown)  || in.ly[port] < -0.5f;
            case RETRO_DEVICE_ID_JOYPAD_LEFT:   return has(PadButton::DPadLeft)  || in.lx[port] < -0.5f;
            case RETRO_DEVICE_ID_JOYPAD_RIGHT:  return has(PadButton::DPadRight) || in.lx[port] >  0.5f;
            case RETRO_DEVICE_ID_JOYPAD_L:      return has(PadButton::LB);
            case RETRO_DEVICE_ID_JOYPAD_R:      return has(PadButton::RB);
            case RETRO_DEVICE_ID_JOYPAD_L2:     return in.lt[port] > 0.5f;
            case RETRO_DEVICE_ID_JOYPAD_R2:     return in.rt[port] > 0.5f;
            case RETRO_DEVICE_ID_JOYPAD_L3:     return has(PadButton::LS);
            case RETRO_DEVICE_ID_JOYPAD_R3:     return has(PadButton::RS);
            }
            return false;
        };
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
        {
            int16_t mask = 0;
            for (unsigned i = 0; i <= RETRO_DEVICE_ID_JOYPAD_R3; ++i)
                if (pressed(i)) mask |= (int16_t)(1 << i);
            return mask;
        }
        return pressed(id) ? 1 : 0;
    }
    if ((device & RETRO_DEVICE_MASK) == RETRO_DEVICE_ANALOG)
    {
        auto to16 = [](float v) { return (int16_t)(std::max(-1.0f, std::min(1.0f, v)) * 32767.0f); };
        if (index == RETRO_DEVICE_INDEX_ANALOG_LEFT)
            return id == RETRO_DEVICE_ID_ANALOG_X ? to16(in.lx[port]) : to16(-in.ly[port]);
        if (index == RETRO_DEVICE_INDEX_ANALOG_RIGHT)
            return id == RETRO_DEVICE_ID_ANALOG_X ? to16(in.rx[port]) : to16(-in.ry[port]);
    }
    return 0;
}

void RETRO_CALLCONV RetroCoreLoader::Log(enum retro_log_level level, const char* fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    static const char* tags[] = { "[core DEBUG] ", "[core INFO] ", "[core WARN] ", "[core ERROR] " };
    OutputDebugStringA(tags[(level >= 0 && level <= 3) ? level : 1]);
    OutputDebugStringA(buf);
}

} // namespace nb
