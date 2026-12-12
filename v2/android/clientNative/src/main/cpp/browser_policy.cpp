#include "browser_policy.hpp"

#include <stdexcept>
#include <string>

#if defined(__ANDROID__)
#include <android/log.h>
#endif

namespace gg {
namespace {

std::string asciiLower(std::string_view source) {
    std::string result;
    result.reserve(source.size());
    for (unsigned char ch : source) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<unsigned char>(ch - 'A' + 'a');
        result.push_back(static_cast<char>(ch));
    }
    return result;
}

bool contains(std::string_view source, std::string_view value) {
    return source.find(value) != std::string_view::npos;
}

void append(std::vector<std::uint8_t>& out, std::string_view data) {
    out.insert(out.end(), data.begin(), data.end());
}

void logRoute(ResourceRoute route, bool directEngine, std::string_view url) {
#if defined(__ANDROID__)
    std::size_t safeLength = url.find_first_of("?#");
    if (safeLength == std::string_view::npos) safeLength = url.size();
    if (safeLength > 512) safeLength = 512;
    const char* safeUrl = safeLength == 0 ? "" : url.data();
    __android_log_print(ANDROID_LOG_INFO, "GGROUTE",
            "route=%d direct=%d url=%.*s",
            static_cast<int>(route), directEngine ? 1 : 0,
            static_cast<int>(safeLength), safeUrl);
#else
    (void) route;
    (void) directEngine;
    (void) url;
#endif
}

}  // namespace

bool isEdgeOneDirectEngine(bool candidate, std::string_view runtimeVersion) {
    // The caller supplies a RuntimePayload only after authorization and the
    // bundle, noname.js and game.js integrity checks have succeeded. Compatibility
    // is therefore tied to a verified runtime, not a hard-coded JS version list.
    return candidate &&
           runtimeVersion.find_first_not_of(" \t\r\n") != std::string_view::npos;
}

bool shouldReloadBrowser(bool browserVisible, std::int64_t backgroundAtMs,
                         std::int64_t nowMs, std::int64_t reloadDelayMs) {
    if (!browserVisible || backgroundAtMs <= 0) return false;
    // Java long subtraction wraps modulo 2^64; compute its signed comparison
    // without triggering undefined C++ signed overflow at extreme values.
    constexpr std::uint64_t signBit = std::uint64_t{1} << 63;
    const auto elapsed = static_cast<std::uint64_t>(nowMs) -
                         static_cast<std::uint64_t>(backgroundAtMs);
    const auto delay = static_cast<std::uint64_t>(reloadDelayMs);
    if ((elapsed ^ delay) & signBit) return (elapsed & signBit) == 0;
    return elapsed >= delay;
}

bool shouldOpenExternalScheme(std::string_view scheme) {
    const std::string normalized = asciiLower(scheme);
    return normalized != "http" && normalized != "https";
}

bool isTargetSiteHost(std::string_view host) {
    const std::string normalized = asciiLower(host);
    return normalized == "m.66rpg.com" || normalized == "www.66rpg.com";
}

bool isSuppressedReadyAlert(std::u16string_view message) {
    // Matches Java String.trim(): only UTF-16 code units <= U+0020 disappear.
    std::size_t first = 0;
    std::size_t last = message.size();
    while (first < last && message[first] <= u' ') ++first;
    while (last > first && message[last - 1] <= u' ') --last;
    constexpr std::u16string_view expected = u"脚本加载完成~";
    if (last - first != expected.size()) return false;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const char16_t normalized = message[first + i] == u'～'
            ? u'~' : message[first + i];
        if (normalized != expected[i]) return false;
    }
    return true;
}

ResourceRoute routeWebResource(bool directEngine, std::string_view url,
                               std::string_view virtualGameUrl, bool mainFrame,
                               std::string_view method, std::string_view scheme,
                               std::string_view host, std::string_view accept) {
    const std::string lowerUrl = asciiLower(url);
    const bool official = contains(lowerUrl, "c2.cgyouxi.com/website/hfplayer/") &&
                          contains(lowerUrl, "/bin/official/game.js");
    const bool runtimeEngine = lowerUrl == asciiLower(virtualGameUrl) ||
        contains(lowerUrl, "gams-script-edge.2320006072.workers.dev/engine/stable.js") ||
        contains(lowerUrl, "space-z.ai/game.js");
    const bool forbiddenCore =
        contains(lowerUrl, "raw.githubusercontent.com/xianyumht-cmd/gams") &&
        (contains(lowerUrl, "/remote-script/") || contains(lowerUrl, "/game-engine/"));
    const bool shouldLog = mainFrame || official || runtimeEngine || forbiddenCore;
    const auto finish = [&](ResourceRoute route) {
        if (shouldLog) logRoute(route, directEngine, url);
        return route;
    };

    // These engine URLs always map to the verified game.js in RuntimePayload.
    // This decision is independent of the HTML compatibility mode.
    if (official || runtimeEngine) return finish(ResourceRoute::runtimeEngine);

    if (directEngine) {
        if (mainFrame && asciiLower(method) == "get" && asciiLower(scheme) == "https") {
            const std::string lowerHost = asciiLower(host);
            if (isTargetSiteHost(lowerHost) &&
                contains(asciiLower(accept), "text/html")) {
                return finish(ResourceRoute::rewriteHtml);
            }
        }
        return finish(ResourceRoute::pass);
    }

    if (forbiddenCore) return finish(ResourceRoute::forbiddenCore);
    return finish(ResourceRoute::pass);
}

std::vector<std::uint8_t> wrapControlScript(
        const std::vector<std::uint8_t>& control) {
    if (control.empty() || control.size() > 2 * 1024 * 1024) {
        throw std::runtime_error("Invalid control script for WebView");
    }
    constexpr std::string_view before =
        "(function(){"
        "if(window.__GG_V2_CONTROL_LOADED__)return;"
        "window.__GG_V2_CONTROL_LOADED__=true;"
        "try{\n";
    constexpr std::string_view after =
        "\n}catch(e){"
        "window.__GG_V2_CONTROL_LOADED__=false;"
        "console.error('[GG]',e);}"
        "})();";
    std::vector<std::uint8_t> result;
    result.reserve(before.size() + control.size() + after.size());
    append(result, before);
    result.insert(result.end(), control.begin(), control.end());
    append(result, after);
    return result;
}

}  // namespace gg
