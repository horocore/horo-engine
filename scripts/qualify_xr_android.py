"""Validate bounded Android deployment and OpenXR setup receipts for XR releases."""

from __future__ import annotations

from contextlib import contextmanager
import hashlib
import os
from pathlib import Path
import stat
from typing import BinaryIO, Iterator
import zipfile
import zlib

from project import (
    DEPLOY_OBSERVATION_MAX_SECONDS, DEPLOY_REPORT_BYTES, DEPLOY_TRANSITION_BYTES, DEPLOY_TRANSITION_LIMIT,
    FRAME_FIELDS, FRAME_PRESENTATION_FIELDS, OPENXR_DEVELOPMENT_PROFILES, OPENXR_IMMERSIVE_ROUTE, OPENXR_LOADER_NAME,
    PLATFORM_STATE_LINES,
    PROVENANCE_ASSET, STATE_FIELDS, STATE_FLAGS, accepted_android_presentation, android_profile, archive_limits, canonical_json,
    check_openxr_action_input, check_openxr_display_refresh_rates, check_openxr_projection_target, check_openxr_projection_target_outcome,
    check_openxr_vulkan13_admission, platform_state,
)
from qualify_xr_device import (
    ANDROID_DEPLOYMENT_FIELDS, ANDROID_RECEIPT_FIELDS, MAX_ARTIFACT_BYTES, MAX_RECORD_BYTES, decode_record, fields, in_set, is_digest,
    is_json_integer, is_standalone_android, require,
)


MAX_ANDROID_RECEIPT_BYTES = 16 * 1024
DEPLOY_HOSTS = {"linux-x64", "macos-arm64", "macos-x64", "windows-x64"}
ANDROID_PREFLIGHT_FIELDS = {"receiptSha256", "apkSha256", "deviceBuildSha256", "profile", "adbConnection"}
HOST_CHECKS = {"lifecyclePresentation", "inputPermissionStorage", "pressureRecovery", "deploymentInterruption"}
HOST_DEPLOYMENT_PROFILE = "qualification-vulkan-development"
HOST_TRANSITION_CATEGORIES = set(PLATFORM_STATE_LINES) | {"lifecycle"}
QUALIFICATION_ANDROID_APPLICATION = "org.horocore.packagequalification"
QUALIFICATION_ANDROID_LIBRARY = "horo-package-qualification"
QUALIFICATION_PRODUCT_ERROR = "Android qualification artifacts cannot identify the qualified product"


def check_android_host_qualification(data: bytes, digest: str, record: dict) -> dict:
    """Require an approved Android host result for the physical XR run's platform and render path."""
    require(hashlib.sha256(data).hexdigest() == digest, "Android host qualification digest does not match")
    receipt = fields(decode_record(data), {"schemaVersion", "evidenceLevel", "status", "sourceRevision", "headsetModel",
                     "hostVersion", "renderer", "deviceBuildSha256", "abi", "androidApi", "checks",
                     "deploymentSha256"}, "Android host qualification")
    require(is_json_integer(receipt["schemaVersion"]) and receipt["schemaVersion"] == 1, "Unsupported Android host qualification schema")
    require(receipt["evidenceLevel"] == "PhysicalDeviceQualification" and receipt["status"] == "Passed",
            "Android host qualification requires a passing physical run")
    identity, provenance = record["tuple"], record["provenance"]
    require({"androidDeviceBuildSha256", "androidAbi", "androidApi"} <= provenance.keys(),
            "Android XR smoke must identify its physical build, ABI and API level")
    expected = {"headsetModel": identity["headsetModel"], "hostVersion": identity["hostVersion"],
                "renderer": identity["renderer"], "sourceRevision": provenance["sourceRevision"],
                "deviceBuildSha256": provenance["androidDeviceBuildSha256"], "abi": provenance["androidAbi"],
                "androidApi": provenance["androidApi"]}
    require(is_json_integer(receipt["androidApi"]), "Invalid Android host qualification API level")
    for name, value in expected.items():
        require(receipt[name] == value, f"Android host qualification uses a different {name}")
    checks = fields(receipt["checks"], HOST_CHECKS, "Android host qualification checks")
    require(all(is_digest(item) for item in checks.values()), "Invalid Android host qualification observation digest")
    require(is_digest(receipt["deploymentSha256"]), "Invalid Android host deployment digest")
    return receipt


def check_host_deployment_target(report: dict, receipt: dict) -> None:
    """Bind the redacted launch report to the selected physical Android target."""
    target = fields(report["qualification"], {"host", "connection", "runtime", "physicalXrQualification"},
                    "Android host deployment target")
    connection = fields(target["connection"], {"requested", "observed"}, "Android host deployment connection")
    require(in_set(connection["requested"], {"usb", "tcpip"}) and connection["requested"] == connection["observed"],
            "Android host deployment requires a confirmed physical ADB connection")
    host = fields(target["host"], {"requested", "observed"}, "Android host deployment host")
    require(in_set(host["observed"], DEPLOY_HOSTS) and host["requested"] in (None, host["observed"]),
            "Android host deployment did not confirm its deployment host")
    require(target["runtime"] == {"requested": "none", "status": "not_requested"}
            and target["physicalXrQualification"] == "not_run", "Expected a Vulkan host deployment")
    build = receipt["deviceBuildSha256"]
    device = fields(report["device"], {"androidApi", "abi", "buildSha256", "expectedBuildSha256"},
                    "Android host deployment device")
    require(is_json_integer(device["androidApi"]) and device == {"androidApi": receipt["androidApi"], "abi": receipt["abi"],
            "buildSha256": build, "expectedBuildSha256": build}, "Android host deployment uses a different device build, ABI or API")


def check_host_deployment_artifact(value: object, receipt: dict) -> None:
    """Confirm the package provenance and independently pinned APK in the launch report."""
    artifact = fields(value, {"apkSha256", "expectedApkSha256", "sourceRevision", "profile", "provenanceSha256",
                             "applicationId", "declaredRenderer", "abis"}, "Android host deployment artifact")
    _, profile = android_profile(HOST_DEPLOYMENT_PROFILE)
    require(artifact["profile"] == HOST_DEPLOYMENT_PROFILE and artifact["applicationId"] == profile["applicationId"]
            and artifact["declaredRenderer"] == profile["renderer"], "Expected the Android Vulkan qualification package")
    require(is_digest(artifact["apkSha256"]) and artifact["expectedApkSha256"] == artifact["apkSha256"]
            and is_digest(artifact["provenanceSha256"]), "Android host deployment requires pinned APK provenance")
    require(artifact["sourceRevision"] == receipt["sourceRevision"], "Android host deployment is from another source revision")
    abis = artifact["abis"]
    require(isinstance(abis, list) and all(abi in profile["abis"] for abi in abis)
            and receipt["abi"] in abis and abis == sorted(set(abis))
            and receipt["androidApi"] >= profile["minimumApi"], "Invalid Android host deployment ABI or API")


def check_host_lifecycle(value: object) -> dict:
    """Read a typed lifecycle sample, including samples with a withdrawn surface."""
    lifecycle = fields(value, {*STATE_FIELDS, *STATE_FLAGS, "width", "height", "attempts", "presentAccepted"},
                       "Android host deployment lifecycle")
    require(all(is_uint64(item) for item in lifecycle.values())
            and all(lifecycle[name] <= 1 for name in STATE_FLAGS)
            and lifecycle["presentAccepted"] <= lifecycle["attempts"]
            and all(lifecycle[name] < 10**8 for name in ("width", "height")),
            "Invalid Android host deployment lifecycle observation")
    return lifecycle


def check_host_platform_observation(category: str, value: object) -> None:
    """Admit only the typed values that round-trip through the deployer's redacted parser."""
    pattern = PLATFORM_STATE_LINES[category]
    required = {"revision", "state"}
    observation = receipt_fields(value, required, pattern.groupindex.keys() - required,
                                 f"Android host {category} observation")
    error = f"Invalid Android host {category} observation"
    state = observation["state"]
    require(isinstance(state, str) and len(state) <= 32
            and all(is_uint64(item) for name, item in observation.items() if name != "state"), error)
    payload = dict(observation)
    if category == "battery":
        payload.setdefault("percent", -1)
    elif category == "refresh":
        payload.setdefault("milliHz", 0)
    encoded = " ".join(f"{name}={payload[name]}" for name in pattern.groupindex if name in payload)
    match = pattern.fullmatch(f"host-{category} {encoded}")
    require(match is not None and platform_state(category, match) == observation, error)


def check_host_observation_window(value: object, observed: dict) -> None:
    """Verify the timeline and the current summary for each represented platform signal."""
    window = fields(value, {"durationSeconds", "complete", "truncated", "transitions"},
                    "Android host deployment observation window")
    require(window["complete"] is True and window["truncated"] is False, "Android host deployment observation is incomplete")
    duration = window["durationSeconds"]
    require(is_json_integer(duration) and 1 <= duration <= DEPLOY_OBSERVATION_MAX_SECONDS,
            "Invalid Android host deployment observation window duration")
    transitions = window["transitions"]
    require(isinstance(transitions, list) and len(transitions) <= DEPLOY_TRANSITION_LIMIT,
            "Invalid Android host deployment transition inventory")
    previous = 0
    seen = set()
    size = 0
    latest = {}
    for transition in transitions:
        require(isinstance(transition, dict) and {"category", "elapsedNs"} <= transition.keys(),
                "Invalid Android host deployment transition")
        category, elapsed = transition["category"], transition["elapsedNs"]
        require(in_set(category, HOST_TRANSITION_CATEGORIES), "Invalid Android host deployment transition category")
        require(is_uint64(elapsed) and elapsed >= previous, "Invalid Android host deployment transition timestamp")
        previous = elapsed
        sample = {key: item for key, item in transition.items() if key not in {"category", "elapsedNs"}}
        if category == "lifecycle":
            check_host_lifecycle(sample)
            identity = (category, elapsed, tuple(sorted(sample.items())))
        else:
            check_host_platform_observation(category, sample)
            identity = (category, sample["revision"])
            if sample["revision"] > latest.get(category, {}).get("revision", 0):
                latest[category] = sample
        require(identity not in seen, "Duplicate Android host deployment transition")
        seen.add(identity)
        size += len(canonical_json(transition)) + 1
        require(size <= DEPLOY_TRANSITION_BYTES, "Android host deployment transition bytes exceed the size limit")
    for category, sample in latest.items():
        require(observed.get(category) == sample, f"Android host {category} summary does not match the observation window")


def check_host_deployment_observations(value: object) -> None:
    """Require an active native presentation and an accepted frame from the launch."""
    observed = receipt_fields(value, {"crashObserved", "lifecycle", "renderer"},
                              set(PLATFORM_STATE_LINES) | {"observationWindow"}, "Android host deployment observations")
    lifecycle = check_host_lifecycle(observed["lifecycle"])
    require(all(lifecycle[name] == 1 for name in STATE_FLAGS)
            and all(lifecycle[name] > 0 for name in ("activity", "process", "window", "presentation", "width", "height")),
            "Android host deployment did not observe active native presentation")
    renderer = receipt_fields(observed["renderer"], {*FRAME_FIELDS, "stage", "outcome"}, set(FRAME_PRESENTATION_FIELDS),
                              "Android host deployment renderer")
    numeric = renderer.keys() - {"stage", "outcome"}
    require(all(is_uint64(renderer[name]) for name in numeric)
            and in_set(renderer["stage"], {"begin", "execute", "present"})
            and in_set(renderer["outcome"], {"accepted", "backpressure", "failed"}),
            "Invalid Android host deployment frame observation")
    require(observed["crashObserved"] is False and accepted_android_presentation(lifecycle, renderer),
            "Android host deployment requires a crash-free accepted frame for the live presentation")
    for category in PLATFORM_STATE_LINES:
        if category in observed:
            check_host_platform_observation(category, observed[category])
    if "observationWindow" in observed:
        check_host_observation_window(observed["observationWindow"], observed)


def check_android_host_deployment(data: bytes, receipt: dict) -> set[str]:
    """Verify the successful Vulkan deployment and return its diagnostic package identities."""
    require(len(data) <= DEPLOY_REPORT_BYTES, "Android host deployment exceeds the size limit")
    require(hashlib.sha256(data).hexdigest() == receipt["deploymentSha256"], "Android host deployment digest does not match")
    report = fields(decode_record(data), ANDROID_DEPLOYMENT_FIELDS, "Android host deployment")
    require(is_json_integer(report["schema"]) and report["schema"] == 1
            and (report["status"], report["stage"]) == ("complete", "diagnostics"),
            "Expected a completed Android host deployment")
    check_host_deployment_target(report, receipt)
    check_host_deployment_artifact(report["artifact"], receipt)
    check_host_deployment_observations(report["observed"])
    return {report["artifact"]["apkSha256"], report["artifact"]["provenanceSha256"]}


def receipt_fields(value: object, required: set[str], optional: set[str], name: str) -> dict:
    """Allow only fields from the redacted deployment schema, including declared optional evidence."""
    require(isinstance(value, dict) and required <= value.keys() <= required | optional, f"Unexpected fields in {name}")
    return value


def is_uint64(value: object) -> bool:
    """Read nonnegative integers within the native counter range."""
    return is_json_integer(value) and 0 <= value < 2**64


def android_runtime_version(value: object) -> str:
    """Normalize the deployer's exact OpenXR version fields for comparison with a release tuple."""
    version = fields(value, {"major", "minor", "patch"}, "Android OpenXR runtime version")
    parts = (version["major"], version["minor"], version["patch"])
    require(all(is_json_integer(part) and low <= part < high for part, low, high in
                zip(parts, (1, 0, 0), (2**16, 2**16, 2**32))), "Invalid Android OpenXR runtime version")
    return ".".join(map(str, parts))


def validate_android_preflight(value: object) -> dict:
    """Read an independently selected diagnostic package and Android target."""
    expected = fields(value, ANDROID_PREFLIGHT_FIELDS, "Android preflight declaration")
    for name in ("receiptSha256", "apkSha256", "deviceBuildSha256"):
        require(is_digest(expected[name]), f"Invalid Android preflight {name}")
    name = expected["profile"]
    require(isinstance(name, str) and name in OPENXR_DEVELOPMENT_PROFILES, "Unsupported Android preflight profile")
    require(in_set(expected["adbConnection"], {"usb", "tcpip"}), "Android preflight requires a physical ADB connection")
    return expected


def check_android_artifact(artifact: object, expected: dict, profile: dict, revision: str, abi: str) -> None:
    artifact = receipt_fields(artifact, {"apkSha256", "sourceRevision", "profile", "provenanceSha256", "openxr", "openxrImages",
                                         "applicationId", "declaredRenderer", "abis"},
                              {"expectedApkSha256"}, "Android preflight artifact")
    require(artifact.get("apkSha256") == expected["apkSha256"], "Android preflight uses a different diagnostic APK")
    require(artifact.get("sourceRevision") == revision, "Android preflight is from another source revision")
    require(artifact.get("profile") == expected["profile"], "Android preflight uses a different diagnostic profile")
    route = artifact.get("openxr")
    require(route == profile["openxrProfile"] and is_json_integer(route["schema"]) and is_digest(artifact.get("provenanceSha256")),
            "Invalid Android preflight artifact provenance")
    images = fields(artifact.get("openxrImages"), {"abi", "diagnosticHostSha256", "loaderSha256"}, "Android preflight images")
    require(images["abi"] == abi, "Android preflight uses a different packaged ABI")
    require(is_digest(images["diagnosticHostSha256"]) and is_digest(images["loaderSha256"]),
            "Invalid Android preflight image digests")
    require(artifact.get("expectedApkSha256", expected["apkSha256"]) == expected["apkSha256"],
            "Android preflight expected a different diagnostic APK")
    require(artifact["applicationId"] == profile["applicationId"], "Invalid Android preflight application")
    require(artifact["declaredRenderer"] == profile["renderer"], "Invalid Android cold discovery renderer")
    abis = artifact["abis"]
    supported_abis = profile["abis"]
    require(isinstance(abis, list) and 1 <= len(abis) <= len(supported_abis)
            and all(candidate in supported_abis for candidate in abis) and abi in abis and abis == sorted(set(abis)),
            "Invalid Android preflight packaged ABI list")


def check_android_target(receipt: dict, expected: dict, profile: dict, runtime_version: str) -> str:
    target = fields(receipt.get("qualification"), {"host", "connection", "runtime", "physicalXrQualification", "profile"},
                    "Android preflight target")
    connection = expected["adbConnection"]
    require(target["connection"] == {"requested": connection, "observed": connection},
            "Android preflight uses a different ADB connection")
    require(target["profile"] == expected["profile"], "Android preflight uses a different target profile")
    require(target["physicalXrQualification"] == "not_run", "Expected cold discovery evidence")
    host = fields(target["host"], {"requested", "observed"}, "Android preflight host")
    require(in_set(host["requested"], DEPLOY_HOSTS) and host["requested"] == host["observed"],
            "Android preflight did not confirm its selected host")
    runtime = receipt_fields(target["runtime"], {"requested", "selection", "status"}, {"expectedVersion"}, "Android preflight runtime")
    require((runtime.get("requested"), runtime.get("selection"), runtime.get("status")) ==
            ("openxr", "system-default", "cold_system_discovered"), "Expected completed Android OpenXR discovery")
    if "expectedVersion" in runtime:
        require(android_runtime_version(runtime["expectedVersion"]) == runtime_version,
                "Android preflight expected a different runtime version")
    device = receipt_fields(receipt.get("device"), {"buildSha256", "abi", "androidApi"}, {"expectedBuildSha256"},
                            "Android preflight device")
    require(device["buildSha256"] == expected["deviceBuildSha256"],
            "Android preflight uses a different system build")
    require(device.get("expectedBuildSha256", expected["deviceBuildSha256"]) == expected["deviceBuildSha256"],
            "Android preflight expected a different system build")
    minimum_api = profile["minimumApi"]
    api = device["androidApi"]
    require(is_json_integer(api) and 0 < api <= 65535, "Invalid Android preflight API level")
    require(api >= minimum_api, "Android preflight API level is below the diagnostic profile minimum")
    require(device["abi"] in profile["abis"], "Android preflight ABI is not supported by the diagnostic profile")
    return device["abi"]


def check_android_openxr_runtime(value: object, expected_version: str, abi: str) -> None:
    """Validate the selected OpenXR runtime before considering session evidence."""
    openxr = receipt_fields(value, {"abi", "stage", "result", "runtimeVersion"},
                            {"primaryStereoRecommendedViewExtents"}, "Android OpenXR discovery")
    require(openxr["stage"] == "discovered" and is_json_integer(openxr["result"]) and openxr["result"] == 0,
            "Expected successful Android OpenXR discovery")
    require(openxr["abi"] == abi, "Android preflight uses a different runtime ABI")
    require(android_runtime_version(openxr["runtimeVersion"]) == expected_version,
            "Android preflight uses a different runtime version")
    if "primaryStereoRecommendedViewExtents" in openxr:
        check_recommended_stereo_extents(openxr["primaryStereoRecommendedViewExtents"])


def check_android_discovery(value: object, expected_version: str, abi: str, *, require_session: bool = False,
                            require_frame: bool = False) -> None:
    observed = receipt_fields(value, {"crashObserved", "openxr"},
                              {"openxrSession", "openxrRendererSession", "openxrProjectionTarget", "openxrActionInput", "openxrFrame"},
                              "Android preflight observations")
    action_input = "openxrActionInput" in observed
    if require_frame:
        require("openxrFrame" in observed, "Android preflight did not record an OpenXR projection frame")
    else:
        require("openxrFrame" not in observed, "Android preflight recorded an OpenXR projection frame for a cold profile")
    require(observed["crashObserved"] is False, "Android preflight recorded a crash")
    check_android_openxr_runtime(observed["openxr"], expected_version, abi)
    if "openxrSession" in observed:
        session = receipt_fields(observed["openxrSession"], {"abi", "outcome"}, {"referenceSpaces", "swapchainFormats", "vulkan13"},
                                 "Android OpenXR session test")
        if "vulkan13" in session:
            check_openxr_vulkan13_admission(session["vulkan13"])
        if action_input and not require_session and session["outcome"] == "failed":
            require(session["abi"] == abi and "referenceSpaces" not in session and "swapchainFormats" not in session,
                    "Invalid independent OpenXR session refusal")
        else:
            check_openxr_session_census(session, abi)
    elif require_session:
        raise ValueError("Android preflight did not record an OpenXR session test")
    if "openxrRendererSession" in observed:
        require("openxrSession" in observed, "Android preflight did not record the preceding OpenXR diagnostic session")
        renderer = receipt_fields(observed["openxrRendererSession"], {"abi", "outcome", "referenceSpaces", "swapchainFormats"},
                                  {"vulkanApiVersion", "displayRefreshRates"}, "Android OpenXR renderer session test")
        check_openxr_session_census(renderer, abi)
        if "displayRefreshRates" in renderer:
            check_openxr_display_refresh_rates(renderer["displayRefreshRates"])
        if "vulkanApiVersion" in renderer:
            supported_apis = {"1.2.0", "1.3.0"} if require_frame else {"1.3.0"}
            require(in_set(renderer["vulkanApiVersion"], supported_apis), "Android OpenXR renderer API is not admitted for this route")
    if "openxrProjectionTarget" in observed:
        require("openxrRendererSession" in observed, "Android preflight did not record the renderer-owned OpenXR session")
        if action_input and not require_frame:
            check_openxr_projection_target_outcome(observed["openxrProjectionTarget"], abi)
        else:
            check_openxr_projection_target(observed["openxrProjectionTarget"], abi)
    if action_input:
        require("openxrProjectionTarget" in observed, "Android preflight did not record the OpenXR projection target outcome")
        check_openxr_action_input(observed["openxrActionInput"], abi)
    if require_frame:
        require(action_input, "Android preflight did not record the preceding OpenXR action Input evidence")
        frame = fields(observed["openxrFrame"], {"abi", "outcome", "views", "frames"}, "Android OpenXR projection frame")
        require(frame["abi"] == abi and frame["outcome"] == "accepted" and is_json_integer(frame["views"])
                and frame["views"] == 2 and is_json_integer(frame["frames"]) and frame["frames"] == 1,
                "Invalid OpenXR projection frame evidence")


def check_openxr_session_census(session: dict, abi: str) -> None:
    """Validate a retired session's bounded census for the selected ABI."""
    require(session["abi"] == abi and session["outcome"] == "passed", "Expected a successful OpenXR session on the selected ABI")
    spaces, formats = session.get("referenceSpaces"), session.get("swapchainFormats")
    require(is_json_integer(spaces) and 2 <= spaces < 2**32 and is_json_integer(formats) and 0 < formats < 2**32,
            "Invalid OpenXR session capability counts")


def check_recommended_stereo_extents(value: object) -> None:
    """Check cold view recommendations without using them as physical display evidence."""
    require(isinstance(value, list) and len(value) == 2, "Invalid Android stereo view count")
    for entry in value:
        extent = fields(entry, {"width", "height"}, "Android stereo view extent")
        require(all(is_json_integer(dimension) and 0 < dimension < 2**32 for dimension in extent.values()),
                "Invalid Android stereo view extent")


def check_android_apk_provenance(data: bytes, profile: dict, artifact: dict, abi: str) -> None:
    """Bind the embedded package declaration to the deployment receipt and its verified native images."""
    require(hashlib.sha256(data).hexdigest() == artifact["provenanceSha256"],
            "Android preflight provenance digest does not match the APK")
    try:
        provenance = decode_record(data)
    except (ValueError, RecursionError):
        raise ValueError("Invalid Android APK provenance") from None
    require(isinstance(provenance, dict) and is_json_integer(provenance.get("schema")) and provenance["schema"] == 1,
            "Invalid Android APK provenance schema")
    require(provenance.get("sourceRevision") == artifact["sourceRevision"],
            "Android APK provenance uses a different source revision")
    require(canonical_json(provenance.get("profile")) == canonical_json(profile),
            "Android APK provenance uses a different diagnostic profile")
    abis = provenance.get("abis")
    require(isinstance(abis, dict) and abis.keys() == set(artifact["abis"]),
            "Android APK provenance uses a different packaged ABI inventory")
    libraries = abis[abi]
    require(isinstance(libraries, list) and 1 <= len(libraries) <= 256, "Invalid Android APK native library inventory")
    images = artifact["openxrImages"]
    for label, name, digest in diagnostic_members(profile, images):
        matches = [record for record in libraries if isinstance(record, dict) and record.get("name") == name]
        require(len(matches) == 1 and matches[0].get("sha256") == digest,
                f"Android APK provenance uses a different {label} digest")


def diagnostic_members(profile: dict, images: dict) -> tuple[tuple[str, str, str], ...]:
    """Return the local ABI member names and digests measured by the deployer."""
    return (("diagnostic host", f"lib{profile['nativeLibrary']}.so", images["diagnosticHostSha256"]),
            ("loader", OPENXR_LOADER_NAME, images["loaderSha256"]))


def check_android_apk_members(apk: BinaryIO, profile: dict, artifact: dict, abi: str) -> None:
    """Match receipt digests to the named members of the already opened APK."""
    images = artifact["openxrImages"]
    try:
        with zipfile.ZipFile(apk) as archive:
            archive_limits(archive)
            with archive.open(PROVENANCE_ASSET) as member:
                data = member.read(MAX_RECORD_BYTES + 1)
            require(len(data) <= MAX_RECORD_BYTES, "Android APK provenance exceeds the size limit")
            for label, name, digest in diagnostic_members(profile, images):
                with archive.open(f"lib/{abi}/{name}") as member:
                    actual = hashlib.file_digest(member, "sha256").hexdigest()
                require(actual == digest, f"Android preflight {label} digest does not match the APK")
            check_android_apk_provenance(data, profile, artifact, abi)
    except (EOFError, KeyError, RuntimeError, zipfile.BadZipFile, zlib.error):
        raise ValueError("Android diagnostic APK members could not be read") from None


def apk_stamp(info: os.stat_result, description: str = "Android diagnostic APK") -> tuple[int, int, int, int]:
    require(stat.S_ISREG(info.st_mode) and not getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT,
            f"{description} is not a regular file")
    return info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns


@contextmanager
def verified_android_artifact(path: Path, expected_digest: str, description: str, mismatch: str) -> Iterator[BinaryIO]:
    """Hash and inspect the same opened, bounded artifact with stable file identity."""
    stamp = apk_stamp(path.lstat(), description)
    require(0 < stamp[2] <= MAX_ARTIFACT_BYTES, f"{description} exceeds the size limit or is empty")
    with path.open("rb") as source:
        require(apk_stamp(os.fstat(source.fileno()), description) == stamp, f"{description} changed before verification")
        digest = hashlib.sha256()
        remaining = stamp[2]
        while remaining and (chunk := source.read(min(remaining, 1024 * 1024))):
            digest.update(chunk)
            remaining -= len(chunk)
        require(not remaining and not source.read(1), f"{description} changed during verification")
        require(digest.hexdigest() == expected_digest, mismatch)
        source.seek(0)
        yield source
        require(apk_stamp(os.fstat(source.fileno()), description) == stamp and apk_stamp(path.lstat(), description) == stamp,
                f"{description} changed during verification")


def check_android_apk(path: Path, profile: dict, artifact: dict, abi: str) -> None:
    """Verify the whole APK and its selected images through the same opened file."""
    with verified_android_artifact(path, artifact["apkSha256"], "Android diagnostic APK",
                                   "Android diagnostic APK does not match the approved digest") as source:
        check_android_apk_members(source, profile, artifact, abi)


def is_qualification_application(value: object) -> bool:
    return isinstance(value, str) and (value == QUALIFICATION_ANDROID_APPLICATION
                                       or value.startswith(QUALIFICATION_ANDROID_APPLICATION + "."))


def qualification_product_record(data: bytes, *, embedded: bool = False) -> bool:
    """Recognize the qualification assembler's provenance and deployment records."""
    try:
        record = decode_record(data)
    except (ValueError, RecursionError):
        require(not embedded, "Invalid Android package provenance")
        return False
    if not isinstance(record, dict):
        return False
    profile, deployment = record.get("profile"), record.get("artifact")
    return ((isinstance(profile, dict) and (is_qualification_application(profile.get("applicationId"))
                                           or profile.get("nativeLibrary") == QUALIFICATION_ANDROID_LIBRARY))
            or (isinstance(deployment, dict) and is_qualification_application(deployment.get("applicationId"))))


def check_android_product_archive(source: BinaryIO) -> None:
    """Reject the reserved qualification host and its bounded embedded provenance."""
    try:
        with zipfile.ZipFile(source) as archive:
            for entry in archive.infolist():
                name = entry.filename
                require(not (name.startswith("lib/") and name.count("/") == 2
                             and name.endswith(f"/lib{QUALIFICATION_ANDROID_LIBRARY}.so")), QUALIFICATION_PRODUCT_ERROR)
            if PROVENANCE_ASSET in archive.namelist():
                archive_limits(archive)
                with archive.open(PROVENANCE_ASSET) as member:
                    data = member.read(MAX_RECORD_BYTES + 1)
                require(not qualification_product_record(data, embedded=True), QUALIFICATION_PRODUCT_ERROR)
    except (EOFError, KeyError, RuntimeError, zipfile.BadZipFile, zlib.error):
        raise ValueError("Android product archive could not be read") from None


def check_android_product_artifact(path: Path, digest: str) -> None:
    """Verify product bytes and keep self-identifying diagnostics in their setup role."""
    with verified_android_artifact(path, digest, "Android product artifact", f"Artifact content does not match {digest}") as source:
        if zipfile.is_zipfile(source):
            check_android_product_archive(source)
            return
        source.seek(0)
        record = source.read(MAX_RECORD_BYTES + 1)
        if record.lstrip().startswith(b"{"):
            require(not qualification_product_record(record), QUALIFICATION_PRODUCT_ERROR)


def check_android_preflight(data: bytes, expected: dict, revision: str, runtime_version: str,
                            *, apk: Path | None = None, physical: dict | None = None, require_session: bool = False) -> None:
    """Bind a retired Android probe to the independently declared package, device build and runtime."""
    require(0 < len(data) <= MAX_ANDROID_RECEIPT_BYTES, "Android preflight exceeds the size limit")
    require(hashlib.sha256(data).hexdigest() == expected["receiptSha256"], "Android preflight receipt digest does not match")
    receipt = decode_record(data)
    require(isinstance(receipt, dict) and is_json_integer(receipt.get("schema")) and receipt["schema"] == 1,
            "Unsupported Android preflight receipt schema")
    require(receipt.get("status") == "diagnostic_complete" and receipt.get("stage") == "diagnostics",
            "Expected a completed Android preflight")
    require("error" not in receipt and "bundleError" not in receipt, "Android preflight reported a failure")
    fields(receipt, ANDROID_RECEIPT_FIELDS, "Android preflight receipt")
    cleanup = fields(receipt.get("cleanup"), {"status"}, "Android preflight cleanup")
    require(in_set(cleanup["status"], {"stopped", "already_exited"}), "Android preflight process retirement is unconfirmed")
    _, profile = android_profile(expected["profile"])
    abi = check_android_target(receipt, expected, profile, runtime_version)
    if physical is not None and "androidAbi" in physical:
        require(abi == physical["androidAbi"] and receipt["device"]["androidApi"] == physical["androidApi"],
                "Android preflight and physical smoke use different ABI or API levels")
    artifact = receipt["artifact"]
    check_android_artifact(artifact, expected, profile, revision, abi)
    require_frame = profile["openxrProfile"]["activityRoute"] == OPENXR_IMMERSIVE_ROUTE
    check_android_discovery(receipt.get("observed"), runtime_version, abi,
                            require_session=require_session, require_frame=require_frame)
    if apk is not None:
        check_android_apk(apk, profile, artifact, abi)


def check_android_preflight_file(path: Path, apk: Path, expected: dict, record: dict) -> frozenset[str]:
    """Match a deployment receipt to the smoke run and return its setup-only artifact digests."""
    identity = record["tuple"]
    require(is_standalone_android(identity), "Android preflight requires a standalone Android tuple")
    product_artifacts = {identity["buildSha256"], identity["packageReceiptSha256"]}
    require(product_artifacts.isdisjoint({expected["apkSha256"], expected["receiptSha256"]}),
            "Android preflight artifacts cannot identify the qualified product")
    provenance = record["provenance"]
    observed_build = provenance.get("androidDeviceBuildSha256")
    require(observed_build is not None, "Physical smoke record does not identify its Android system build")
    require(observed_build == expected["deviceBuildSha256"],
            "Android preflight and physical smoke use different system builds")
    revision = provenance.get("sourceRevision")
    require(revision is not None, "Device evidence does not record a source revision")
    with path.open("rb") as source:
        check_android_preflight(source.read(MAX_ANDROID_RECEIPT_BYTES + 1), expected, revision, identity["runtimeVersion"],
                                apk=apk, physical=provenance)
    return frozenset({expected["apkSha256"], expected["receiptSha256"]})
