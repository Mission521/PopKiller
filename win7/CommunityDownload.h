#pragma once
#include <bcrypt.h>
#include <winhttp.h>
#include <memory>
#include "PopupBlocker.h"

namespace CommunityDownload
{
    struct Result
    {
        std::string body;
        std::wstring error;
    };

    using HttpHandle = std::unique_ptr<void, decltype(&::WinHttpCloseHandle)>;

    inline std::wstring NetworkError(DWORD code)
    {
        switch (code)
        {
        case ERROR_WINHTTP_NAME_NOT_RESOLVED:
        case ERROR_WINHTTP_CANNOT_CONNECT:
            return L"无法连接社区规则服务器，请检查网络。";
        case ERROR_WINHTTP_TIMEOUT:
            return L"社区规则请求超时。";
        case ERROR_WINHTTP_SECURE_FAILURE:
        case ERROR_WINHTTP_SECURE_CHANNEL_ERROR:
        case ERROR_WINHTTP_SECURE_CERT_DATE_INVALID:
        case ERROR_WINHTTP_SECURE_INVALID_CA:
        case ERROR_WINHTTP_SECURE_CERT_CN_INVALID:
            return L"HTTPS 连接失败，请检查系统时间、TLS 1.2 与系统根证书。";
        default:
            return L"WinHTTP 错误 " + std::to_wstring(code);
        }
    }

    inline Result Download(HINTERNET connection, std::wstring const& path, size_t maxSize)
    {
        HttpHandle request(::WinHttpOpenRequest(connection, L"GET", path.c_str(),
            nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE),
            ::WinHttpCloseHandle);
        DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        if (!request ||
            !::WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects)) ||
            !::WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !::WinHttpReceiveResponse(request.get(), nullptr))
        {
            return { {}, NetworkError(::GetLastError()) };
        }

        DWORD status{}, size = sizeof(status);
        if (!::WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX))
        {
            return { {}, NetworkError(::GetLastError()) };
        }
        if (status != 200) return { {}, L"社区规则服务器返回 HTTP " + std::to_wstring(status) };

        std::string body;
        char chunk[8192];
        DWORD read{};
        auto deadline = ::GetTickCount64() + 15000;
        do
        {
            if (::GetTickCount64() >= deadline) return { {}, L"社区规则下载超时。" };
            if (!::WinHttpReadData(request.get(), chunk, sizeof(chunk), &read))
                return { {}, NetworkError(::GetLastError()) };
            if (body.size() + read > maxSize) return { {}, L"社区规则响应超过大小上限。" };
            body.append(chunk, read);
        } while (read != 0);
        return { std::move(body), {} };
    }

    inline std::wstring Sha256(std::string const& body)
    {
        BCRYPT_ALG_HANDLE algorithm{};
        if (::BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
            return {};
        struct CloseAlgorithm
        {
            BCRYPT_ALG_HANDLE handle;
            ~CloseAlgorithm() { ::BCryptCloseAlgorithmProvider(handle, 0); }
        } provider{ algorithm };

        std::array<UCHAR, 32> digest{};
        BCRYPT_HASH_HANDLE hash{};
        if (::BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) < 0) return {};
        auto status = ::BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(body.data())),
            static_cast<ULONG>(body.size()), 0);
        if (status >= 0) status = ::BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0);
        ::BCryptDestroyHash(hash);
        if (status < 0) return {};

        constexpr wchar_t hex[] = L"0123456789abcdef";
        std::wstring value;
        for (UCHAR byte : digest)
        {
            value.push_back(hex[byte >> 4]);
            value.push_back(hex[byte & 15]);
        }
        return value;
    }

    inline Result Run()
    {
        HttpHandle session(::WinHttpOpen(L"PopKiller", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0), ::WinHttpCloseHandle);
        if (!session || !::WinHttpSetTimeouts(session.get(), 5000, 5000, 5000, 5000))
            return { {}, NetworkError(::GetLastError()) };

        DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        if (!::WinHttpSetOption(session.get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols)))
            return { {}, L"系统 WinHTTP 无法启用 TLS 1.2，请检查 Windows 7 更新和 TLS 设置。" };

        HttpHandle connection(::WinHttpConnect(session.get(), PopupBlocker::kCommunityHost,
            INTERNET_DEFAULT_HTTPS_PORT, 0), ::WinHttpCloseHandle);
        if (!connection) return { {}, NetworkError(::GetLastError()) };

        std::wstring base = PopupBlocker::kCommunityPath;
        std::wstring revision = L"?t=" + std::to_wstring(::GetTickCount64());
        auto checksum = Download(connection.get(), base + L"community_rules_sha256" + revision, 4096);
        if (!checksum.error.empty()) return checksum;

        auto expected = PopupBlocker::ParseExpectedSha(checksum.body);
        if (expected.size() != PopupBlocker::kSha256HexLen ||
            expected.find_first_not_of(L"0123456789abcdef") != std::wstring::npos)
        {
            return { {}, L"社区规则校验文件格式错误。" };
        }

        auto rules = Download(connection.get(), base + L"community_rules.json" + revision, 8 * 1024 * 1024);
        if (!rules.error.empty()) return rules;
        auto actual = Sha256(rules.body);
        if (actual.empty()) return { {}, L"无法计算社区规则的 SHA-256。" };
        if (actual != expected) return { {}, L"社区规则 SHA-256 校验失败。" };
        return rules;
    }
}
