#pragma once

/** @file PackagePublisherEvidence.h @brief Publisher identity and immutable verification results. */

#include "Horo/Foundation/Result.h"
#include "Horo/Foundation/Sha256.h"

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace Horo::Packages {
    /** @brief Canonical publisher identity used by package signature policy. */
    class PackagePublisherId {
    public:
        /**
         * @brief Parses a bounded lowercase reverse-domain-style publisher identity.
         * @param text Candidate publisher identity.
         * @return Parsed identity or a typed invalid-input failure.
         */
        [[nodiscard]] static Result<PackagePublisherId> Parse(std::string_view text);
        /** @brief Returns the canonical publisher identity. @return Stable identity storage owned by this value. */
        [[nodiscard]] const std::string &Value() const noexcept;
        [[nodiscard]] auto operator<=>(const PackagePublisherId &) const = default;

    private:
        explicit PackagePublisherId(std::string value);
        std::string value_;
    };

    /** @brief Explicit outcome recorded for each admitted publisher verification attempt. */
    enum class PackagePublisherVerificationOutcome : std::uint8_t {
        Accepted,
        Unsigned,
        RevokedPublisher,
        ExpiredPublisher,
        MismatchedPublisher,
        UnknownPublisher,
        UnknownSigningKey,
        MalformedInput,
        UnsupportedAlgorithm,
        IntegrityMismatch,
        InvalidSignature,
        VerificationUnavailable,
    };

    /** @brief One immutable policy decision produced by publisher verification. */
    struct PackagePublisherVerificationDecision {
        PackagePublisherVerificationOutcome outcome{PackagePublisherVerificationOutcome::MalformedInput};
        bool installPermitted{false};
        std::optional<PackagePublisherId> publisher;
        std::string keyId;
        Sha256Digest artifactDigest;
    };
}  // namespace Horo::Packages
