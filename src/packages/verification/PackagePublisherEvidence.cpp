#include "Horo/Packages/PackagePublisherEvidence.h"

#include "Horo/Packages/PackagePublisherVerificationErrors.h"
#include "PackagePublisherIdentityRules.h"

#include <algorithm>
#include <utility>

namespace Horo::Packages {
    namespace {
        /** @brief Checks whether one byte belongs to the publisher identity grammar. */
        [[nodiscard]] bool IsCanonicalIdentityCharacter(const unsigned char value) noexcept {
            return (value >= 'a' && value <= 'z') || (value >= '0' && value <= '9') || value == '.' || value == '-' || value == '_';
        }
    }  // namespace

    /** @copydoc Detail::IsCanonicalPublisherIdentity */
    [[nodiscard]] bool Detail::IsCanonicalPublisherIdentity(const std::string_view text, const std::size_t maximum) noexcept {
        if (text.empty())
            return false;
        if (text.size() > maximum)
            return false;
        if (text.front() == '.' || text.back() == '.')
            return false;
        if (text.find("..") != std::string_view::npos)
            return false;
        return std::ranges::all_of(text, IsCanonicalIdentityCharacter);
    }

    /** @copydoc PackagePublisherId::Parse */
    Result<PackagePublisherId> PackagePublisherId::Parse(const std::string_view text) {
        if (!Detail::IsCanonicalPublisherIdentity(text, Detail::MaximumPublisherIdBytes))
            return Result<PackagePublisherId>::Failure(MakeError(PublisherVerificationErrors::InvalidInput));
        return Result<PackagePublisherId>::Success(PackagePublisherId{std::string{text}});
    }

    /** @copydoc PackagePublisherId::PackagePublisherId */
    PackagePublisherId::PackagePublisherId(std::string value) : value_(std::move(value)) {}

    /** @copydoc PackagePublisherId::Value */
    const std::string &PackagePublisherId::Value() const noexcept {
        return value_;
    }
}  // namespace Horo::Packages
