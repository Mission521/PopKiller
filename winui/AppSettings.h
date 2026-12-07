#pragma once
#include "UserData.h"
#include <string>
#include <mutex>
#include <unordered_map>

// 应用设置持久化：读写当前数据目录中的 winui.ini。
namespace AppSettings
{
    // 读操作优先走内存缓存，避免每次 GetPrivateProfileIntW 读盘
    inline std::mutex& CacheMutex()
    {
        static std::mutex m;
        return m;
    }
    inline std::unordered_map<std::wstring, int>& IntCache()
    {
        static std::unordered_map<std::wstring, int> c;
        return c;
    }
    inline std::wstring CacheKey(const wchar_t* section, const wchar_t* key)
    {
        return std::wstring(section) + L'|' + key;
    }
    inline constexpr size_t kIntCacheMax = 256;

    // 返回 winui.ini 的完整路径。
    inline std::wstring IniPath()
    {
        return UserData::Path(L"winui.ini");
    }

    // Protect profile APIs from dereferencing a pre-created link.
    inline bool Flush()
    {
        auto path = IniPath();
        auto pin = UserData::PinFile(path, OPEN_EXISTING);
        return pin && ::WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());
    }

    // 读取 [section] key 的整数，缺失或非法时返回 def（内存缓存）。
    inline int ReadInt(const wchar_t* section, const wchar_t* key, int def)
    {
        std::wstring k = CacheKey(section, key);
        {
            std::lock_guard<std::mutex> l(CacheMutex());
            auto it = IntCache().find(k);
            if (it != IntCache().end()) return it->second;
        }
        auto path = IniPath();
        auto pin = UserData::PinFile(path, OPEN_EXISTING);
        int v = pin ? ::GetPrivateProfileIntW(section, key, def, path.c_str()) : def;
        {
            std::lock_guard<std::mutex> l(CacheMutex());
            auto& c = IntCache();
            if (c.size() > kIntCacheMax) c.clear();
            c[k] = v;
        }
        return v;
    }

    // 写入 [section] key=value 并立即 Flush（同步更新缓存）。
    inline void WriteInt(const wchar_t* section, const wchar_t* key, int value)
    {
        auto path = IniPath();
        auto pin = UserData::PinFile(path, OPEN_ALWAYS);
        if (!pin || !::WritePrivateProfileStringW(section, key, std::to_wstring(value).c_str(), path.c_str())) return;
        ::WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());
        std::lock_guard<std::mutex> l(CacheMutex());
        IntCache()[CacheKey(section, key)] = value;
    }
}