#pragma once

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

namespace Horo::Diagnostics::Detail {
    /** @brief Joins a recognized namespace with a field using the same spelling rules as flat log keys. */
    [[nodiscard]] inline std::string NormalizeDiagnosticKey(const std::string_view key, const std::string_view prefix = {}) {
        std::string normalized{prefix};
        normalized.append(key);
        std::erase_if(normalized, [](const char character) {
            return character == '_' || character == '-' || character == '.';
        });
        std::ranges::transform(normalized, normalized.begin(), [](const char character) {
            return character >= 'A' && character <= 'Z' ? static_cast<char>(character + ('a' - 'A')) : character;
        });
        return normalized;
    }

    /** @brief Classifies credentials, Save data and private capture fields at log admission and bundle export. */
    [[nodiscard]] inline bool IsSensitiveKey(const std::string_view key, const std::string_view prefix = {}) {
        if (key.empty())
            return false;
        const auto normalized = NormalizeDiagnosticKey(key, prefix);
        static constexpr std::array<std::string_view, 8> fragments{"apikey",   "authorization", "cookie", "credential",
                                                                   "password", "privatekey",    "secret", "token"};
        if (std::ranges::any_of(fragments, [&normalized](const std::string_view fragment) {
            return normalized.find(fragment) != std::string::npos;
        }))
            return true;
        std::string_view saveKey{normalized};
        if (saveKey.starts_with("runtimesave"))
            saveKey.remove_prefix(std::string_view{"runtime"}.size());
        static constexpr std::array<std::string_view, 10> privateSaveFields{"saveaccountid", "savedisplay",   "savedisplayname",
                                                                            "savepayload",   "saveproductid", "saveprofileid",
                                                                            "saveslot",      "saveslotid",    "saveslotlabel",
                                                                            "saveuserid"};
        if (std::ranges::find(privateSaveFields, saveKey) != privateSaveFields.end())
            return true;

        std::string_view captureKey{normalized};
        if (captureKey.starts_with("xr"))
            captureKey.remove_prefix(std::string_view{"xr"}.size());
        static constexpr std::array<std::string_view, 25> privateCaptures{"anchorpose",
                                                                          "anchorreference",
                                                                          "cameraframe",
                                                                          "cameraframes",
                                                                          "deviceserial",
                                                                          "environmentgeometry",
                                                                          "gazedirection",
                                                                          "gazehistory",
                                                                          "gazeorigin",
                                                                          "gazepose",
                                                                          "gazesamples",
                                                                          "handjoints",
                                                                          "headsetserial",
                                                                          "microphonepcm",
                                                                          "planeboundary",
                                                                          "posehistory",
                                                                          "protectedanchorreference",
                                                                          "rawaudio",
                                                                          "rawcameraframe",
                                                                          "rawcameraframes",
                                                                          "rawpose",
                                                                          "rawposes",
                                                                          "rawposesamples",
                                                                          "roomgeometry",
                                                                          "speechtranscript"};
        return std::ranges::find(privateCaptures, captureKey) != privateCaptures.end();
    }

    /** @brief Limits inherited field names to known privacy namespaces and groups. */
    [[nodiscard]] inline std::string_view NestedPrivacyPrefix(const std::string_view key, const std::string_view prefix) {
        const auto qualified = NormalizeDiagnosticKey(key, prefix);
        if (qualified == "save" || qualified == "runtimesave")
            return "save";
        static constexpr std::array<std::string_view, 6> xrGroups{"xr", "xranchor", "xrcamera", "xrenvironment", "xrgaze", "xrhand"};
        const auto group = std::ranges::find(xrGroups, qualified);
        return group == xrGroups.end() ? std::string_view{} : *group;
    }
}  // namespace Horo::Diagnostics::Detail
