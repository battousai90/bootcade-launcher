// src/FbneoUpdateCheck.cpp
#include "FbneoUpdateCheck.h"
#include "Platform.h"
#include "FbneoChannel.h"

#include "CurlInit.h"
#include <nlohmann/json.hpp>
#include <ctime>
#include <cctype>
#include <sstream>

namespace FbneoUpdateCheck {
namespace {

size_t write_to_string(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    out->append(ptr, size * nmemb);
    return size * nmemb;
}

} // namespace

namespace {

struct Answer {
    CURLcode    rc = CURLE_FAILED_INIT;
    long        status = 0;
    std::string body;
    std::string url;      // adresse finale, redirections suivies
};

// `api` : l'API de GitHub veut son en-tete Accept ; un fichier n'en a pas besoin.
Answer get(const std::string& url, bool api, bool body = true) {
    Answer a;
    CURL* curl = curl_easy_init();
    if (!curl) return a;
    struct curl_slist* headers = nullptr;
    if (api) headers = curl_slist_append(headers, "Accept: application/vnd.github+json");
    headers = curl_slist_append(headers, "User-Agent: bootcade");
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_to_string);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &a.body);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
    if (!body) curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    a.rc = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &a.status);
    const char* final_url = nullptr;
    curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &final_url);
    if (final_url) a.url = final_url;
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return a;
}

// Une reponse de l'API, ou le fichier de version : memes champs.
Result parse_release(const std::string& body) {
    Result r;
    try {
        auto j = nlohmann::json::parse(body);
        r.sha          = j.value("target_commitish", "");
        r.tag          = j.value("tag_name", "");
        r.name         = j.value("name", "");
        r.published_at = j.value("published_at", "");
        if (j.contains("assets") && j["assets"].is_array())
            for (const auto& a : j["assets"])
                if (a.is_object()) {
                    std::string digest = a.contains("digest") && a["digest"].is_string()
                                             ? a["digest"].get<std::string>() : std::string();
                    if (digest.rfind("sha256:", 0) == 0) digest.erase(0, 7);
                    else digest.clear();
                    r.assets.push_back({a.value("name", ""),
                                        a.value("browser_download_url", ""), digest});
                }
        // Le tag suffit : c'est lui qui porte la version. Le commit n'a de
        // sens que pour FBNeo, dont on compare la revision construite.
        r.ok = !r.tag.empty();
        if (!r.ok) r.error = "response had no tag_name";
    } catch (const std::exception& e) {
        r.error = std::string("JSON parse error: ") + e.what();
    }
    return r;
}

Result fetch_release(const std::string& url) {
    const Answer a = get(url, true);
    Result r;
    if (a.rc != CURLE_OK) { r.error = curl_easy_strerror(a.rc); return r; }
    if (a.status != 200) {
        r.error = "HTTP " + std::to_string(a.status);
        // 60 requetes par heure et par adresse IP, sans compte.
        r.limited = a.status == 403 || a.status == 429;
        return r;
    }
    return parse_release(a.body);
}
} // namespace

Result fetch_build(const std::string& file_url, const std::string& api_url) {
    const Answer a = get(file_url, false);
    if (a.rc == CURLE_OK && a.status == 200) {
        Result r = parse_release(a.body);
        if (r.ok && !r.sha.empty() && !r.assets.empty()) return r;
    }
    return fetch_release(api_url);
}

Result fetch_packages(const std::string& releases_url, const std::string& api_url) {
    // /releases/latest renvoie vers /releases/tag/<tag>.
    const Answer page = get(releases_url + "/latest", false, false);
    const std::string key = "/releases/tag/";
    const size_t at = page.url.find(key);
    if (page.rc == CURLE_OK && page.status == 200 && at != std::string::npos) {
        Result r;
        r.tag = page.url.substr(at + key.size());
        const std::string base = releases_url + "/download/" + r.tag + "/";
        const Answer sums = get(base + "SHA256SUMS", false);
        if (sums.rc == CURLE_OK && sums.status == 200) {
            std::istringstream lines(sums.body);
            std::string line;
            while (std::getline(lines, line)) {
                std::istringstream words(line);
                std::string hash, file;
                words >> hash >> file;
                if (!file.empty() && file[0] == '*') file.erase(0, 1);   // mode binaire
                if (hash.size() == 64 && !file.empty()) r.assets.push_back({file, base + file, hash});
            }
        }
        if (!r.tag.empty() && !r.assets.empty()) {
            r.ok = true;
            return r;
        }
    }
    return fetch_release(api_url);
}

Result fetch_latest() {
    // La version choisie dans Reglages > Emulateur : Bootcade ou officielle.
    // L'officielle ne publie pas de fichier de version : l'API seulement.
    if (FbneoChannel::official()) return fetch_release(FbneoChannel::releases_url());
    return fetch_build(version_url(), FbneoChannel::releases_url());
}

std::string asset_name() {
#ifdef _WIN32
    // L'officiel n'a pas de port SDL2 pour Windows : son zip est fbneo64.exe.
    if (FbneoChannel::official()) return "windows-x86_64.zip";
    return "windows-sdl2-x86_64.zip";
#else
    return "linux-sdl2-x86_64.zip";
#endif
}

std::string download_url() {
    return "https://github.com/battousai90/FBNeo/releases/download/latest/" + asset_name();
}

std::string version_url() {
    std::string url = download_url();
    return url.replace(url.size() - 4, 4, ".json");   // le zip de ce systeme, en .json
}

std::string executable_name() {
#ifdef _WIN32
    if (FbneoChannel::official()) return "fbneo64.exe";
    return "fbneo.exe";
#else
    return "fbneo";
#endif
}

bool has_platform_asset(const Result& release) {
    for (const auto& a : release.assets)
        if (a.name == asset_name()) return true;
    return false;
}

Result fetch_launcher_latest() {
    return fetch_packages("https://github.com/battousai90/bootcade-launcher/releases",
                          "https://api.github.com/repos/battousai90/bootcade-launcher/releases/latest");
}

std::string upstream_commit(const Result& release) {
    const std::string key = "upstream ";
    const size_t at = release.name.find(key);
    if (at != std::string::npos) {
        std::string hex;
        for (size_t i = at + key.size(); i < release.name.size() && std::isxdigit((unsigned char)release.name[i]); ++i)
            hex += release.name[i];
        if (hex.size() >= 7) return hex.substr(0, 7);
    }
    return release.sha.substr(0, 7);
}

std::time_t parse_iso8601(const std::string& s) {
    std::tm tm{};
    if (strptime(s.c_str(), "%Y-%m-%dT%H:%M:%S", &tm) == nullptr) return -1;
    return timegm(&tm); // GitHub timestamps are always UTC ("Z" suffix)
}

}
