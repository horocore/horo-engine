#pragma once
/** @file OpenXRQualificationInputTestSupport.h @brief Official action fixture for the Android qualification host. */
#include "support/OpenXRActionBindingTestSupport.h"

#include <array>
#include <bit>
#include <ranges>

namespace Horo::Tests::OpenXRAction {
    /** @brief Uses the existing script for dispatch and retirement with the authored qualification action shapes. */
    struct QualificationScript final {
        static inline QualificationScript *current{};
        ActionScript native;
        std::vector<XrActionType> types;
        std::vector<XrPath> profiles;

        QualificationScript() {
            current = this;
        }

        ~QualificationScript() {
            current = nullptr;
        }

        static XRAPI_ATTR XrResult XRAPI_CALL CreateSet(XrInstance, const XrActionSetCreateInfo *info, XrActionSet *set) {
            CHECK(std::string_view{info->actionSetName} == "horo_set_1");
            CHECK(std::string_view{info->localizedActionSetName} == "OpenXR qualification");
            const auto result = Script::Record("create-set");
            if (result == XR_SUCCESS)
                *set = NativeHandle<XrActionSet>(100 + ++current->native.liveSets);
            return result;
        }

        static XRAPI_ATTR XrResult XRAPI_CALL CreateAction(XrActionSet, const XrActionCreateInfo *info, XrAction *action) {
            CHECK(info->countSubactionPaths == 1);
            REQUIRE(info->subactionPaths);
            CHECK(info->subactionPaths[0] == current->native.Find("/user/hand/right"));
            current->types.push_back(info->actionType);
            const auto result = Script::Record("create-action");
            if (result == XR_SUCCESS)
                *action = NativeHandle<XrAction>(200 + ++current->native.liveActions);
            return result;
        }

        static XRAPI_ATTR XrResult XRAPI_CALL Suggest(XrInstance, const XrInteractionProfileSuggestedBinding *info) {
            const std::array expected{current->native.Find("/user/hand/right/input/a/click"),
                                      current->native.Find("/user/hand/right/input/squeeze/value"),
                                      current->native.Find("/user/hand/right/input/thumbstick"),
                                      current->native.Find("/user/hand/right/input/grip/pose")};
            const auto paths = std::span{info->suggestedBindings, info->countSuggestedBindings} |
                               std::views::transform(&XrActionSuggestedBinding::binding);
            CHECK(std::ranges::is_permutation(paths, expected));
            current->profiles.push_back(info->interactionProfile);
            return Script::Record("suggest");
        }

        static XRAPI_ATTR XrResult XRAPI_CALL Resolve(XrInstance instance, const char *name, PFN_xrVoidFunction *function) {
            const std::string_view symbol{name};
            if (symbol == "xrCreateActionSet")
                *function = std::bit_cast<PFN_xrVoidFunction>(&CreateSet);
            else if (symbol == "xrCreateAction")
                *function = std::bit_cast<PFN_xrVoidFunction>(&CreateAction);
            else if (symbol == "xrSuggestInteractionProfileBindings")
                *function = std::bit_cast<PFN_xrVoidFunction>(&Suggest);
            else
                return ActionScript::GetProc(instance, name, function);
            return XR_SUCCESS;
        }
    };

}  // namespace Horo::Tests::OpenXRAction
