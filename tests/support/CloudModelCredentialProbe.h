#pragma once

#include "Horo/Security/CredentialStore.h"
#include "Horo/Security/SecurityErrors.h"

#include <algorithm>
#include <atomic>
#include <span>
#include <string_view>
#include <vector>

namespace Horo::TestSupport {
    /** @brief Observes credential admission, then prevents network access by rejecting each lookup. */
    struct CloudCredentialProbe final : Security::CredentialBackend {
        static constexpr std::string_view Key = "fixture-model-key";
        std::atomic_uint resolutions{};
        std::atomic_bool enrolled{};
        std::vector<CredentialReference> stored;

        bool Available() const noexcept override {
            return true;
        }

        Result<void> Put(const Security::CredentialReference &reference, Security::SecureBytes secret) override {
            enrolled = std::ranges::equal(secret.View(), std::as_bytes(std::span{Key}));
            stored.push_back(reference);
            return Result<void>::Success();
        }

        Result<Security::SecureBytes> Resolve(const Security::CredentialReference &reference) override {
            if (std::ranges::find(stored, reference) == stored.end())
                return Result<Security::SecureBytes>::Failure(MakeError(SecurityErrors::CredentialNotFound));
            ++resolutions;
            return Result<Security::SecureBytes>::Failure(MakeError(SecurityErrors::CredentialRevoked));
        }

        Result<void> Remove(const Security::CredentialReference &reference) noexcept override {
            std::erase(stored, reference);
            enrolled = !stored.empty();
            return Result<void>::Success();
        }
    };
}  // namespace Horo::TestSupport
