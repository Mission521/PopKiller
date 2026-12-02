#include "../winui/UpdateMetadata.h"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>

using namespace AppUpdate;
using nlohmann::json;

void Require(bool condition, char const* message)
{
    if (condition) return;
    std::cerr << message << '\n';
    std::exit(1);
}

json Published(std::string const& version, bool prerelease = false)
{
    auto name = "PopKiller-" + version + "-x64-setup.exe";
    return {
        { "draft", false }, { "prerelease", prerelease }, { "tag_name", "v" + version },
        { "assets", json::array({ {
            { "name", name }, { "state", "uploaded" }, { "size", 32000000u },
            { "digest", "sha256:" + std::string(64, 'a') },
            { "browser_download_url", "https://github.com/Mission521/PopKiller/releases/download/v" + version + "/" + name }
        } }) }
    };
}

int main(int argc, char** argv)
{
    auto current = *ParseVersion("0.12.0");
    Require(ParseVersion("0.12") == current, "missing parts must compare as zero");
    Require(ParseVersion("0.12.65535.1") > current, "version comparison must be numeric");
    for (auto value : { "1", "1.02", "1.2.3.4.5", "1.65536", "1.2.", "1.-1", "1.2-beta" })
        Require(!ParseVersion(value), "invalid version was accepted");

    auto draft = Published("8.1");
    draft["draft"] = true;
    auto missing = Published("7.1");
    missing["assets"] = json::array();
    auto foreign = Published("6.1");
    foreign["assets"][0]["browser_download_url"] = "https://example.com/setup.exe";
    auto pending = Published("5.1");
    pending["assets"][0]["state"] = "new";
    auto page = json::array({ Published("0.12.2"), draft, Published("0.11.9"), missing, foreign, pending });
    std::optional<Release> best;
    Require(ReadReleasePage(page.dump(), current, best), "valid release list was rejected");
    Require(best && best->version == "0.12.2" && best->CanVerify(), "invalid release won selection");
    Require(ReadReleasePage(json::array({ Published("0.12.10", true) }).dump(), current, best) &&
        best->version == "0.12.10", "newer prerelease on a later page was skipped");
    Require(best->DownloadUrl() == L"https://github.com/Mission521/PopKiller/releases/download/v0.12.10/PopKiller-0.12.10-x64-setup.exe",
        "download URL is incorrect");

    auto noDigest = Published("0.13");
    noDigest["assets"][0]["digest"] = nullptr;
    Require(ReadReleasePage(json::array({ noDigest }).dump(), current, best) &&
        best->version == "0.13" && !best->CanVerify(), "newest release without digest must not auto-install");
    auto oversized = Published("0.14");
    oversized["assets"][0]["size"] = MaxInstallerSize + 1;
    Require(ReadReleasePage(json::array({ oversized }).dump(), current, best) &&
        best->version == "0.14" && !best->CanVerify(), "oversized download must not auto-install");
    best.reset();
    Require(!ReadReleasePage("{", current, best), "malformed JSON was accepted");
    Require(ReadReleasePage(json::array({ Published("0.11.2"), Published("0.12") }).dump(), current, best) &&
        !best, "older or equivalent release was offered");

    if (argc == 2)
    {
        std::ifstream file(argv[1]);
        std::string body{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
        Require(ReadReleasePage(body, *ParseVersion("0.11"), best) && best && best->CanVerify(),
            "GitHub response has no verifiable newer release");
        std::cout << "Verified GitHub metadata for " << best->version << '\n';
    }
    std::cout << "Update metadata tests passed\n";
}
