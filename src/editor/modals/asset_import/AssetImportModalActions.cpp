/** @brief Asset import UI commands and setting-state translation. */
#include "Horo/Assets/AssetImporter.h"
#include "Horo/Editor/AssetImportModal.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Runtime/Input.h"
#include "editor/menu/EditorMenuPlatform.h"

#include <charconv>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace Horo::Editor {
    namespace {
        /** @brief Resolves a choice default to the index stored by the import operation. */
        [[nodiscard]] Assets::ImportSettingValue DisplayDefault(const Assets::ImportSettingDescriptor &setting) {
            if (setting.kind != Assets::ImportSettingKind::Choice)
                return setting.defaultValue;
            if (const auto *index = std::get_if<std::size_t>(&setting.defaultValue))
                return *index;
            for (std::size_t index = 0; index < setting.choices.size(); ++index)
                if (setting.choices[index].value == setting.defaultValue)
                    return index;
            return std::size_t{0};
        }
    }  // namespace

    /** @copydoc AssetImportModal::ImporterFor */
    const Assets::AssetImporterContribution *AssetImportModal::ImporterFor(const std::size_t index) const noexcept {
        if (!m_catalog || index >= m_snapshot.items.size())
            return nullptr;
        return m_catalog->FindById(m_snapshot.items[index].importerContributionId);
    }

    /** @copydoc AssetImportModal::SettingValue */
    Assets::ImportSettingValue AssetImportModal::SettingValue(const std::size_t index,
                                                              const Assets::ImportSettingDescriptor &setting) const {
        if (index >= m_snapshot.items.size())
            return DisplayDefault(setting);
        const auto found = m_snapshot.items[index].settings.find("settings." + setting.id);
        if (found == m_snapshot.items[index].settings.end())
            return DisplayDefault(setting);
        const std::string &raw = found->second;
        using enum Assets::ImportSettingKind;
        switch (setting.kind) {
            case Boolean:
                return raw == "true";
            case Integer: {
                std::int64_t value{};
                const auto [end, error] = std::from_chars(raw.data(), raw.data() + raw.size(), value);
                return error == std::errc{} && end == raw.data() + raw.size() ? Assets::ImportSettingValue{value} : DisplayDefault(setting);
            }
            case Float: {
                try {
                    std::size_t parsed{};
                    const double value = std::stod(raw, &parsed);
                    return parsed == raw.size() ? Assets::ImportSettingValue{value} : DisplayDefault(setting);
                } catch (const std::invalid_argument &) {
                    return DisplayDefault(setting);
                } catch (const std::out_of_range &) {
                    return DisplayDefault(setting);
                }
            }
            case Text:
                return raw;
            case Choice: {
                std::size_t value{};
                const auto [end, error] = std::from_chars(raw.data(), raw.data() + raw.size(), value);
                return error == std::errc{} && end == raw.data() + raw.size() && value < setting.choices.size()
                           ? Assets::ImportSettingValue{value}
                           : DisplayDefault(setting);
            }
        }
        return DisplayDefault(setting);
    }

    /** @copydoc AssetImportModal::SetSettingValue */
    void AssetImportModal::SetSettingValue(const std::size_t index, const Assets::ImportSettingDescriptor &setting,
                                           const Assets::ImportSettingValue &value) {
        if (index >= m_snapshot.items.size() || m_snapshot.items[index].result)
            return;
        std::string encoded;
        using enum Assets::ImportSettingKind;
        switch (setting.kind) {
            case Boolean:
                if (const auto *typed = std::get_if<bool>(&value))
                    encoded = *typed ? "true" : "false";
                break;
            case Integer:
                if (const auto *typed = std::get_if<std::int64_t>(&value))
                    encoded = std::to_string(*typed);
                break;
            case Float:
                if (const auto *typed = std::get_if<double>(&value))
                    encoded = std::to_string(*typed);
                break;
            case Text:
                if (const auto *typed = std::get_if<std::string>(&value))
                    encoded = *typed;
                break;
            case Choice:
                if (const auto *typed = std::get_if<std::size_t>(&value))
                    encoded = std::to_string(*typed);
                break;
        }
        if (encoded.empty() && setting.kind != Assets::ImportSettingKind::Text)
            return;
        auto &item = m_snapshot.items[index];
        const auto key = "settings." + setting.id;
        if (const auto current = item.settings.find(key); current != item.settings.end() && current->second == encoded)
            return;
        item.settings.insert_or_assign(key, std::move(encoded));
        if (item.preparationError)
            item.ClearPreparationDiagnostics();
    }

    /** @copydoc AssetImportModal::AddSourceFiles */
    void AssetImportModal::AddSourceFiles(const std::vector<std::filesystem::path> &paths) {
        if (paths.empty())
            return;
        CancellationToken cancellation;
        static_cast<void>(BeginImport(paths, m_projectRoot, cancellation));
    }

    /** @copydoc AssetImportModal::BrowseSourceFiles */
    void AssetImportModal::BrowseSourceFiles() {
        if (m_nativeDialogs == nullptr || m_inputRouter == nullptr)
            return;
        std::vector<std::filesystem::path> selected;
        {
            auto nativeDialogContext = m_inputRouter->PushContext(Input::InputContextId{"editor.native_dialog.asset_import_source"},
                                                                  Input::InputContextKind::NativeDialog);
            selected = m_nativeDialogs->ChooseOpenFiles(Localized("browse_sources", "Choose files to import"));
        }
        AddSourceFiles(selected);
    }

    /** @copydoc AssetImportModal::BrowseDestination */
    void AssetImportModal::BrowseDestination() {
        if (m_projectRoot.empty() || m_nativeDialogs == nullptr || m_inputRouter == nullptr)
            return;
        std::optional<std::filesystem::path> selected;
        {
            auto nativeDialogContext = m_inputRouter->PushContext(Input::InputContextId{"editor.native_dialog.asset_import_destination"},
                                                                  Input::InputContextKind::NativeDialog);
            selected = m_nativeDialogs->ChooseFolder(Localized("browse_destination", "Choose destination folder"));
        }
        if (!selected)
            return;
        SetDefaultDestination(*selected);
        if (std::error_code error; !std::filesystem::equivalent(*selected, m_projectRoot / m_defaultDestinationFolder, error) || error)
            return;
        for (auto &item : m_snapshot.items)
            if (!item.result)
                item.destinationFolder = m_defaultDestinationFolder;
    }

    /** @copydoc AssetImportModal::RevealSelectedSource */
    void AssetImportModal::RevealSelectedSource() const {
        if (m_snapshot.selectedItemIndex >= m_snapshot.items.size())
            return;
        const auto &path = m_snapshot.items[m_snapshot.selectedItemIndex].absoluteSourcePath;
        if (path.is_absolute())
            static_cast<void>(RevealInNativeFileManager(path));
    }

    /** @copydoc AssetImportModal::StartIncludedImport */
    void AssetImportModal::StartIncludedImport() {
        CancellationToken cancellation;
        static_cast<void>(ImportIncludedItems(cancellation));
    }

    /** @copydoc AssetImportModal::OptionsFor */
    AssetImportModal::ItemOptions AssetImportModal::OptionsFor(const std::size_t index) const {
        if (index >= m_snapshot.items.size())
            return {};
        const auto &item = m_snapshot.items[index];
        return {.assetName = item.displayName,
                .folderStrategy = item.subfolderByType,
                .assetIdStrategy = item.assetIdStrategy,
                .createMetaSidecar = item.createMetaSidecar,
                .overwriteWithoutPrompt = item.overwriteWithoutPrompt};
    }

    /** @copydoc AssetImportModal::SetOptionsFor */
    void AssetImportModal::SetOptionsFor(const std::size_t index, ItemOptions options) {
        if (index >= m_snapshot.items.size() || m_snapshot.items[index].result)
            return;
        auto &item = m_snapshot.items[index];
        item.displayName = std::move(options.assetName);
        item.subfolderByType = options.folderStrategy;
        item.assetIdStrategy = options.assetIdStrategy;
        item.createMetaSidecar = options.createMetaSidecar;
        item.overwriteWithoutPrompt = options.overwriteWithoutPrompt;
    }

}  // namespace Horo::Editor
