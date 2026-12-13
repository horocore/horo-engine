#include "Horo/Foundation/Logging/LogContext.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Runtime/Save/SaveArchiveAuthenticity.h"
#include "Horo/Runtime/Save/SaveArchiveProtection.h"
#include "Horo/Runtime/Save/SaveErrors.h"
#include "SaveArchiveReaderTestHelpers.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
    using namespace Horo;
    using namespace Horo::Runtime;

    SaveProtectionIdentity Identity() {
        SaveProtectionIdentity identity;
        identity.providerId.back() = 1;
        identity.keyReference.back() = 2;
        return identity;
    }

    SaveProtectedArchive Protected() {
        return {.identity = Identity(), .nonce = std::vector<std::byte>(12, std::byte{3}), .sealedBytes = {std::byte{4}}};
    }

    constexpr std::array AssociatedData{std::byte{1}, std::byte{2}};

    /** @brief Exercises the actual emergency sink admission from an unclassified callback. */
    void CheckProviderDiagnosticScope() {
        CHECK(Log::DiagnosticsSuppressed());
        const auto before = Log::Logger::Statistics().emergencyRecords;
        Log::Logger::WriteEmergency("save.test.protection", Log::Level::Error, "private-token-must-not-escape");
        CHECK(Log::Logger::Statistics().emergencyRecords == before);
    }

    class MockProvider final : public SaveArchiveProtectionProvider {
    public:
        std::array<std::uint8_t, 16> Id() const noexcept override {
            callbacksSuppressed &= Log::DiagnosticsSuppressed();
            return Identity().providerId;
        }

        SaveProtectionCapabilities Capabilities() const noexcept override {
            callbacksSuppressed &= Log::DiagnosticsSuppressed();
            return capabilities;
        }

        Result<SaveProtectedArchive> Seal(std::array<std::uint8_t, 16>, std::span<const std::byte>, std::span<const std::byte>) override {
            ++sealCalls;
            CheckProviderDiagnosticScope();
            if (throwFailure)
                throw std::runtime_error("private-token-must-not-escape");
            if (failure != nullptr)
                return Result<SaveProtectedArchive>::Failure(MakeError(*failure, "private-token-must-not-escape"));
            return Result<SaveProtectedArchive>::Success(Protected());
        }

        Result<std::vector<std::byte>> Open(const SaveProtectedArchive &, std::span<const std::byte>) override {
            ++openCalls;
            CheckProviderDiagnosticScope();
            if (throwFailure)
                throw std::runtime_error("private-token-must-not-escape");
            if (failure != nullptr)
                return Result<std::vector<std::byte>>::Failure(MakeError(*failure, "private-token-must-not-escape"));
            return Result<std::vector<std::byte>>::Success(plaintext);
        }

        const ErrorCodeDescriptor *failure{&SaveErrors::ProtectionAuthenticationFailed};
        SaveProtectionCapabilities capabilities{true, 12, 12, 1024};
        std::vector<std::byte> plaintext{std::byte{7}};
        mutable bool callbacksSuppressed{true};
        bool throwFailure{};
        int openCalls{};
        int sealCalls{};
    };

    void CheckCode(const Error &error, const ErrorCodeDescriptor &expected) {
        CHECK_FALSE(Log::DiagnosticsSuppressed());
        CHECK(error.code.Value() == expected.code.Value());
        CHECK(error.message.find("private-token-must-not-escape") == std::string::npos);
    }

    void PutLe(std::vector<std::byte> &bytes, const std::size_t offset, const std::uint32_t value) {
        for (std::size_t index = 0; index < sizeof(value); ++index)
            bytes[offset + index] = static_cast<std::byte>(value >> (index * 8U));
    }

    std::vector<std::byte> SignedFixture(const bool signedArchive) {
        std::vector<std::byte> bytes(SaveArchivePreambleByteLength +
                                     (signedArchive ? SaveArchiveSignedTrailerByteLength : SaveArchiveUnsignedTrailerByteLength));
        constexpr std::array magic{std::byte{'H'}, std::byte{'O'}, std::byte{'R'}, std::byte{'O'},
                                   std::byte{'S'}, std::byte{'A'}, std::byte{'V'}, std::byte{'E'}};
        std::copy(magic.begin(), magic.end(), bytes.begin());
        PutLe(bytes, 8, 1);
        PutLe(bytes, 24, signedArchive ? SaveArchiveSignedTrailerByteLength : SaveArchiveUnsignedTrailerByteLength);
        if (signedArchive) {
            const auto trailer = SaveArchivePreambleByteLength;
            bytes[trailer + 32] = std::byte{1};
            bytes[trailer + 34] = std::byte{7};
            bytes[trailer + 50] = std::byte{64};
        }
        return bytes;
    }

    class MockSignatureProvider final : public SaveArchiveSignatureProvider {
    public:
        bool SupportsEd25519() const noexcept override {
            callbacksSuppressed &= Log::DiagnosticsSuppressed();
            return supported;
        }

        Result<void> Verify(const std::array<std::uint8_t, 16> keyId, std::span<const std::byte> scope, std::span<const std::byte> message,
                            std::span<const std::byte> signature) override {
            ++verifyCalls;
            CheckProviderDiagnosticScope();
            if (throwFailure)
                throw std::runtime_error("private-token-must-not-escape");
            CHECK(keyId.front() == 7);
            CHECK(scope.size() == AssociatedData.size());
            CHECK(std::equal(scope.begin(), scope.end(), AssociatedData.begin(), AssociatedData.end()));
            CHECK(signature.size() == 64);
            CHECK(message.size() == std::string_view("HoroSave.Signature.v1").size() + 1 + 2 + 16 + 2 + 32);
            if (failure != nullptr)
                return Result<void>::Failure(MakeError(*failure, "private-token-must-not-escape"));
            return Result<void>::Success();
        }

        mutable bool callbacksSuppressed{true};
        bool throwFailure{};
        bool supported{true};
        const ErrorCodeDescriptor *failure{&SaveErrors::ProtectionAuthenticationFailed};
        int verifyCalls{};
    };
}  // namespace

TEST_CASE("Save protection rejects plaintext unless local policy explicitly permits it") {
    SaveArchiveReader reader;
    auto required = AdmitUnencryptedLocalSaveArchive({std::byte{1}}, SaveProtectionPolicy::RequireAuthenticatedEncryption, reader);
    REQUIRE(required.HasError());
    CheckCode(required.ErrorValue(), SaveErrors::ProtectionRequired);

    auto local = AdmitUnencryptedLocalSaveArchive({std::byte{1}}, SaveProtectionPolicy::UnencryptedLocal, reader);
    REQUIRE(local.HasError());
    CHECK(local.ErrorValue().code.Value() != SaveErrors::ProtectionRequired.code.Value());
}

TEST_CASE("Save protection authenticates before archive parsing and strips provider diagnostic text") {
    SaveArchiveReader reader;
    MockProvider provider;
    auto result = AdmitProtectedSaveArchive(Protected(), Identity(), AssociatedData, &provider, reader);
    REQUIRE(result.HasError());
    CheckCode(result.ErrorValue(), SaveErrors::ProtectionAuthenticationFailed);
    CHECK(provider.openCalls == 1);

    provider.failure = nullptr;
    result = AdmitProtectedSaveArchive(Protected(), Identity(), AssociatedData, &provider, reader);
    REQUIRE(result.HasError());
    CHECK(result.ErrorValue().code.Value() == SaveErrors::ArchiveEnvelopeInvalid.code.Value());
    CHECK(provider.openCalls == 2);
}

TEST_CASE("Save protection fails closed on unavailable, mismatched, revoked and rotated providers") {
    SaveArchiveReader reader;
    MockProvider provider;
    const auto archive = Protected();
    auto unavailable = AdmitProtectedSaveArchive(archive, Identity(), AssociatedData, nullptr, reader);
    REQUIRE(unavailable.HasError());
    CheckCode(unavailable.ErrorValue(), SaveErrors::ProtectionUnavailable);

    auto wrong = Identity();
    wrong.providerId.back() = 9;
    auto mismatch = AdmitProtectedSaveArchive(archive, wrong, AssociatedData, &provider, reader);
    REQUIRE(mismatch.HasError());
    CheckCode(mismatch.ErrorValue(), SaveErrors::ProtectionUnsupported);
    CHECK(provider.openCalls == 0);

    provider.capabilities.authenticatedEncryption = false;
    auto unsupported = AdmitProtectedSaveArchive(archive, Identity(), AssociatedData, &provider, reader);
    REQUIRE(unsupported.HasError());
    CheckCode(unsupported.ErrorValue(), SaveErrors::ProtectionUnsupported);
    CHECK(provider.openCalls == 0);
    provider.capabilities.authenticatedEncryption = true;

    for (const auto *failure : {&SaveErrors::ProtectionKeyRotated, &SaveErrors::ProtectionKeyRevoked}) {
        provider.failure = failure;
        auto result = AdmitProtectedSaveArchive(archive, Identity(), AssociatedData, &provider, reader);
        REQUIRE(result.HasError());
        CheckCode(result.ErrorValue(), *failure);
    }
}

TEST_CASE("Save protection rejects hostile lengths and absent host AAD before provider invocation") {
    SaveArchiveReader reader;
    MockProvider provider;
    auto archive = Protected();
    archive.nonce.resize(65);
    auto oversized = AdmitProtectedSaveArchive(archive, Identity(), AssociatedData, &provider, reader);
    REQUIRE(oversized.HasError());
    CheckCode(oversized.ErrorValue(), SaveErrors::ProtectionInvalid);
    CHECK(provider.openCalls == 0);

    archive = Protected();
    auto noAad = AdmitProtectedSaveArchive(archive, Identity(), {}, &provider, reader);
    REQUIRE(noAad.HasError());
    CheckCode(noAad.ErrorValue(), SaveErrors::ProtectionInvalid);
    CHECK(provider.openCalls == 0);

    SaveProtectionLimits limits;
    limits.maximumArchiveBytes = 0;
    auto invalidLimits = AdmitProtectedSaveArchive(archive, Identity(), AssociatedData, &provider, reader, limits);
    REQUIRE(invalidLimits.HasError());
    CheckCode(invalidLimits.ErrorValue(), SaveErrors::ProtectionInvalid);
    CHECK(provider.openCalls == 0);
}

TEST_CASE("Save protection validates provider output before protected publication") {
    MockProvider provider;
    const std::array plaintext{std::byte{1}};
    auto failed = ProtectSaveArchive(plaintext, Identity(), AssociatedData, &provider);
    REQUIRE(failed.HasError());
    CheckCode(failed.ErrorValue(), SaveErrors::ProtectionAuthenticationFailed);
    CHECK(provider.sealCalls == 1);

    provider.failure = nullptr;
    auto sealed = ProtectSaveArchive(plaintext, Identity(), AssociatedData, &provider);
    REQUIRE(sealed.HasValue());
    CHECK(sealed.Value().nonce.size() == 12);
    CHECK(sealed.Value().identity.keyReference == Identity().keyReference);

    SaveProtectionLimits limits;
    limits.maximumArchiveBytes = 0;
    auto invalid = ProtectSaveArchive(plaintext, Identity(), AssociatedData, &provider, limits);
    REQUIRE(invalid.HasError());
    CheckCode(invalid.ErrorValue(), SaveErrors::ProtectionInvalid);
    CHECK(provider.sealCalls == 2);
}

TEST_CASE("Save signature policy rejects unsigned downgrade and ignores no present signature") {
    SaveArchiveReader reader;
    auto required = AdmitSignedSaveArchive(SignedFixture(false), SaveSignaturePolicy::Required, AssociatedData, nullptr, reader);
    REQUIRE(required.HasError());
    CheckCode(required.ErrorValue(), SaveErrors::SignatureRequired);

    auto disabled = AdmitSignedSaveArchive(SignedFixture(true), SaveSignaturePolicy::Disabled, AssociatedData, nullptr, reader);
    REQUIRE(disabled.HasError());
    CheckCode(disabled.ErrorValue(), SaveErrors::SignatureDisallowed);
}

TEST_CASE("Save signature verification precedes archive metadata decode and sanitizes provider diagnostics") {
    SaveArchiveReader reader;
    MockSignatureProvider provider;
    auto failed = AdmitSignedSaveArchive(SignedFixture(true), SaveSignaturePolicy::Required, AssociatedData, &provider, reader);
    REQUIRE(failed.HasError());
    CheckCode(failed.ErrorValue(), SaveErrors::ProtectionAuthenticationFailed);
    CHECK(provider.verifyCalls == 1);

    provider.failure = nullptr;
    auto admitted = AdmitSignedSaveArchive(SignedFixture(true), SaveSignaturePolicy::Required, AssociatedData, &provider, reader);
    REQUIRE(admitted.HasError());
    CHECK(admitted.ErrorValue().code.Value() == SaveErrors::ArchiveContentHashMismatch.code.Value());
    CHECK(provider.verifyCalls == 2);
}

TEST_CASE("Save signature admission rejects missing verifier and unsupported capability") {
    SaveArchiveReader reader;
    auto missing = AdmitSignedSaveArchive(SignedFixture(true), SaveSignaturePolicy::Optional, AssociatedData, nullptr, reader);
    REQUIRE(missing.HasError());
    CheckCode(missing.ErrorValue(), SaveErrors::ProtectionUnavailable);

    MockSignatureProvider provider;
    provider.supported = false;
    auto unsupported = AdmitSignedSaveArchive(SignedFixture(true), SaveSignaturePolicy::Optional, AssociatedData, &provider, reader);
    REQUIRE(unsupported.HasError());
    CheckCode(unsupported.ErrorValue(), SaveErrors::ProtectionUnsupported);
    CHECK(provider.verifyCalls == 0);
}

TEST_CASE("Save protection never treats an unverified signature as unsigned local data", "[runtime][save]") {
    const auto bytes = ArchiveReaderTest::MakeArchive().bytes;
    const auto signedBytes = ArchiveReaderTest::Signed(bytes);
    SaveArchiveReader reader;
    const auto noAuthority = SaveSignatureAdmission{}.Admit(bytes, reader, bytes.size());
    REQUIRE(noAuthority.HasError());
    CheckCode(noAuthority.ErrorValue(), SaveErrors::ProtectionInvalid);
    REQUIRE(AdmitUnencryptedLocalSaveArchive(bytes, SaveProtectionPolicy::UnencryptedLocal, reader).HasValue());
    auto local = AdmitUnencryptedLocalSaveArchive(signedBytes, SaveProtectionPolicy::UnencryptedLocal, reader);
    CHECK(local.HasError());
    if (local.HasError())
        CheckCode(local.ErrorValue(), SaveErrors::SignatureDisallowed);

    MockProvider provider;
    provider.failure = nullptr;
    provider.plaintext = bytes;
    REQUIRE(AdmitProtectedSaveArchive(Protected(), Identity(), AssociatedData, &provider, reader).HasValue());
    provider.plaintext = signedBytes;
    auto opened = AdmitProtectedSaveArchive(Protected(), Identity(), AssociatedData, &provider, reader);
    REQUIRE(opened.HasError());
    CheckCode(opened.ErrorValue(), SaveErrors::SignatureDisallowed);
}

TEST_CASE("Save protection suppresses provider discovery diagnostics and contains provider exceptions", "[runtime][save]") {
    SaveArchiveReader reader;
    MockProvider provider;
    MockSignatureProvider verifier;
    SECTION("Seal") {
        provider.throwFailure = true;
        const auto result = ProtectSaveArchive(AssociatedData, Identity(), AssociatedData, &provider);
        REQUIRE(result.HasError());
        CheckCode(result.ErrorValue(), SaveErrors::ProtectionUnavailable);
    }
    SECTION("Open") {
        provider.throwFailure = true;
        const auto result = AdmitProtectedSaveArchive(Protected(), Identity(), AssociatedData, &provider, reader);
        REQUIRE(result.HasError());
        CheckCode(result.ErrorValue(), SaveErrors::ProtectionUnavailable);
    }
    SECTION("Verify") {
        verifier.throwFailure = true;
        const auto result = AdmitSignedSaveArchive(SignedFixture(true), SaveSignaturePolicy::Optional, AssociatedData, &verifier, reader);
        REQUIRE(result.HasError());
        CheckCode(result.ErrorValue(), SaveErrors::ProtectionUnavailable);
    }
    SECTION("Unavailable capabilities") {
        verifier.supported = false;
        provider.capabilities.authenticatedEncryption = false;
        REQUIRE(AdmitProtectedSaveArchive(Protected(), Identity(), AssociatedData, &provider, reader).HasError());
        REQUIRE(AdmitSignedSaveArchive(SignedFixture(true), SaveSignaturePolicy::Optional, AssociatedData, &verifier, reader).HasError());
    }
    CHECK(provider.callbacksSuppressed);
    CHECK(verifier.callbacksSuppressed);
    CHECK_FALSE(Log::DiagnosticsSuppressed());
}

TEST_CASE("Save protection composes outer authentication and independent host signature policy", "[runtime][save]") {
    const auto bytes = ArchiveReaderTest::MakeArchive().bytes;
    const auto signedBytes = ArchiveReaderTest::Signed(bytes);
    SaveArchiveReader reader;
    MockProvider provider;
    MockSignatureProvider verifier;
    SaveSignatureAdmission admission{SaveSignaturePolicy::Required, AssociatedData, &verifier};
    const auto open = [&] {
        return AdmitProtectedSaveArchive(Protected(), Identity(), AssociatedData, &provider, reader, {}, admission);
    };
    provider.plaintext = signedBytes;
    auto denied = open();
    REQUIRE(denied.HasError());
    CheckCode(denied.ErrorValue(), SaveErrors::ProtectionAuthenticationFailed);
    CHECK(verifier.verifyCalls == 0);

    provider.failure = nullptr;
    provider.plaintext = bytes;
    auto unsignedInput = open();
    REQUIRE(unsignedInput.HasError());
    CheckCode(unsignedInput.ErrorValue(), SaveErrors::SignatureRequired);
    CHECK(verifier.verifyCalls == 0);
    admission.policy = SaveSignaturePolicy::Optional;
    REQUIRE(open().HasValue());
    provider.plaintext = signedBytes;
    for (const auto *failure :
         {&SaveErrors::ProtectionKeyRevoked, &SaveErrors::ProtectionKeyRotated, &SaveErrors::ProtectionAuthenticationFailed}) {
        verifier.failure = failure;
        const auto rejected = open();
        REQUIRE(rejected.HasError());
        CheckCode(rejected.ErrorValue(), *failure);
    }
    verifier.failure = nullptr;
    admission.policy = SaveSignaturePolicy::Required;
    REQUIRE(open().HasValue());
    REQUIRE(AdmitUnencryptedLocalSaveArchive(signedBytes, SaveProtectionPolicy::UnencryptedLocal, reader, admission).HasValue());
    CHECK(verifier.verifyCalls == 5);
    provider.plaintext.at(SaveArchivePreambleByteLength) ^= std::byte{1};
    const auto modified = open();
    REQUIRE(modified.HasError());
    CheckCode(modified.ErrorValue(), SaveErrors::ArchiveContentHashMismatch);
    CHECK(verifier.verifyCalls == 6);
    admission.trustedScope = {};
    auto missingScope = open();
    REQUIRE(missingScope.HasError());
    CheckCode(missingScope.ErrorValue(), SaveErrors::ProtectionInvalid);
    CHECK(verifier.verifyCalls == 6);
}
