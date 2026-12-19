"""Verify an XR 1.0 matrix against the declared release evidence."""

from __future__ import annotations

import argparse
import hashlib
from pathlib import Path
from typing import NamedTuple

from qualify_xr_android import (
    DEPLOY_REPORT_BYTES, check_android_host_deployment, check_android_host_qualification, check_android_preflight_file,
    check_android_product_artifact, validate_android_preflight,
)
from qualify_xr_device import (
    CATEGORIES, DESKTOP_HOSTS, DESKTOP_RENDERER, LEVELS, MAX_DESKTOP_PREFLIGHT_BYTES, MAX_RECORD_BYTES,
    OBSERVED_STATUSES, OPTIONAL_CHECKS, STATUSES,
    artifact_path, check_desktop_preflight, check_display_capture, check_physical_gate, check_render_timing_file, decode_record,
    desktop_receipt_digest, fields, in_set, is_digest, is_json_integer, is_source_revision, is_standalone_android, is_token, load_record,
    physical_check_evidence, reported_mixed_reality, require,
    validate_declaration, validate_record,
    validate_timing_limits, verified_observation_records, verify_artifact, verify_physical_observations,
)


REVIEWS = {"foundation", "backend", "input", "renderer", "interaction"}
INTERACTION_SCENARIOS = {
    "ray", "directTouch", "worldSpaceUi", "locomotion", "reducedMotion", "trackingLoss",
    "captureCancellation", "invalidTeleport", "sessionRestart", "unsupportedInteraction", "shutdown",
}
MAX_TUPLES = 64
PRIMARY_STEREO_VIEW_COUNT = 2


class PlanningEvidence(NamedTuple):
    description: str
    observations: set[str]
    level: str | None = None


class EvidenceLevels:
    """Track nonphysical evidence so another report cannot claim stronger observations from the same bytes."""

    def __init__(self) -> None:
        self.nonphysical: set[str] = set()
        self.synthetic: set[str] = set()
        self.static: set[str] = set()

    def record(self, digests: set[str], level: str | None) -> None:
        if level is None or level == "PhysicalDeviceQualification":
            return
        self.nonphysical.update(digests)
        if level != "RuntimeCompatibility":
            self.synthetic.update(digests)
        if level == "StaticContract":
            self.static.update(digests)

    def check_level(self, digests: set[str], level: str, source: str, *, target: str = "Review") -> None:
        if level == "PhysicalDeviceQualification":
            require(digests.isdisjoint(self.nonphysical), f"{target} cannot upgrade {source} evidence to {level}")
        elif level == "RuntimeCompatibility":
            require(digests.isdisjoint(self.synthetic), f"{target} cannot upgrade {source} evidence to {level}")
        elif level in {"DeterministicFake", "SimulatorReplay"}:
            require(digests.isdisjoint(self.static), f"{target} cannot upgrade {source} evidence to {level}")


class ReviewArtifacts(NamedTuple):
    reserved: frozenset[str]
    physical: set[str]
    planning: EvidenceLevels


class VerifiedClaim(NamedTuple):
    status: str
    observations: set[str]
    android_host_artifacts: set[str]


class Evidence:
    """Verifies the local content-addressed artifacts required by the matrix."""

    def __init__(self, root: Path) -> None:
        self.root = root
        self.verified: set[str] = set()

    def path(self, digest: str) -> Path:
        return artifact_path(self.root, digest)

    def verify(self, digest: str) -> None:
        require(is_digest(digest), "Missing or invalid artifact digest")
        if digest in self.verified:
            return
        verify_artifact(self.path(digest), digest)
        self.verified.add(digest)

    def desktop_preflight(self, digest: str, identity: dict, component_digest: str | None) -> None:
        with self.path(digest).open("rb") as source:
            view_count = check_desktop_preflight(source.read(MAX_DESKTOP_PREFLIGHT_BYTES + 1), identity, digest, component_digest)
        if view_count is not None:
            require(view_count == PRIMARY_STEREO_VIEW_COUNT, "Desktop preflight must report primary stereo for XR 1.0")

    def android_preflight(self, expected: dict, record: dict) -> None:
        check_android_preflight_file(self.path(expected["receiptSha256"]), self.path(expected["apkSha256"]), expected, record)

    def android_product(self, digest: str) -> None:
        check_android_product_artifact(self.path(digest), digest)
        self.verified.add(digest)

    def android_host_qualification(self, digest: str, record: dict) -> set[str]:
        with self.path(digest).open("rb") as source:
            receipt = check_android_host_qualification(source.read(MAX_RECORD_BYTES + 1), digest, record)
        deployment = receipt["deploymentSha256"]
        with self.path(deployment).open("rb") as source:
            package = check_android_host_deployment(source.read(DEPLOY_REPORT_BYTES + 1), receipt)
        launch_artifacts = {digest, deployment} | package
        observations = set(receipt["checks"].values())
        require(observations.isdisjoint(launch_artifacts),
                "Android host scenario observations cannot reuse the host receipt, deployment or diagnostic package")
        for observation in sorted(observations):
            self.verify(observation)
        return launch_artifacts | observations

    def smoke_record(self, digest: str) -> dict:
        with self.path(digest).open("rb") as source:
            data = source.read(MAX_RECORD_BYTES + 1)
        require(hashlib.sha256(data).hexdigest() == digest, f"Smoke record content does not match {digest}")
        return validate_record(decode_record(data))

    def display_capture(self, record: dict) -> None:
        with self.path(record["display"]["evidenceSha256"]).open("rb") as source:
            check_display_capture(source.read(MAX_RECORD_BYTES + 1), record)

    def render_timing(self, record: dict, limits: dict) -> None:
        digest = record["checks"]["renderTiming"]["evidenceSha256"]
        check_render_timing_file(self.path(digest), record, limits)

    def mixed_reality_capture(self, record: dict) -> bytes:
        with self.path(record["checks"]["optionalMR"]["evidenceSha256"]).open("rb") as source:
            return source.read(MAX_RECORD_BYTES + 1)


def validate_preflight_declarations(row: dict) -> None:
    preflight = row.get("desktopPreflightSha256")
    require(preflight is None or is_digest(preflight), "Invalid Desktop preflight digest")
    component = row.get("desktopComponentSha256")
    require(component is None or is_digest(component), "Invalid Desktop component digest")
    host = row.get("androidHostQualificationSha256")
    require(host is None or is_digest(host), "Invalid Android host qualification digest")
    if "androidPreflight" in row:
        validate_android_preflight(row["androidPreflight"])


def validate_row(value: object) -> dict:
    required = {"id", "category", "owner", "releaseClaim", "declaration", "requiredOptionalChecks", "recordSha256"}
    if isinstance(value, dict):
        required |= value.keys() & {"desktopPreflightSha256", "desktopComponentSha256", "androidPreflight",
                                    "androidHostQualificationSha256", "renderTimingLimits"}
    row = fields(value, required, "matrix row")
    require(is_token(row["id"]) and is_token(row["owner"]), "Each matrix row requires an ID and owner")
    require(in_set(row["category"], CATEGORIES), "Invalid matrix planning category")
    require(type(row["releaseClaim"]) is bool, "Release claim must be explicit")
    if row["releaseClaim"]:
        require(row["category"] not in {"Conditional", "Future"}, "Conditional and Future rows are planning only")
        require(row["declaration"] is not None, "Claimed tuple requires a release declaration")
        require("renderTimingLimits" in row, "Claimed tuple requires render timing limits")
    if "renderTimingLimits" in row:
        validate_timing_limits(row["renderTimingLimits"])
    optional = row["requiredOptionalChecks"]
    require(isinstance(optional, list) and all(in_set(name, OPTIONAL_CHECKS) for name in optional),
            "Invalid optional physical checks")
    require(len(optional) == len(set(optional)), "Duplicate optional physical checks")
    if row["declaration"] is not None:
        validate_declaration(row["declaration"], set(optional))
    require(row["recordSha256"] is None or is_digest(row["recordSha256"]), "Invalid smoke record digest")
    validate_preflight_declarations(row)
    return row


def verify_review(name: str, value: object, evidence: Evidence, revision: str, artifacts: ReviewArtifacts) -> set[str]:
    review = fields(value, {"owner", "status", "sourceRevision", "evidenceLevel", "artifactSha256"}, "subsystem review")
    require(is_token(review["owner"]), "Subsystem review needs an owner")
    require(in_set(review["status"], STATUSES), "Invalid subsystem review status")
    require(review["status"] == "Passed", f"Subsystem review {review['status']}")
    require(review["sourceRevision"] == revision, "Subsystem review is from another source revision")
    require(in_set(review["evidenceLevel"], LEVELS), "Invalid subsystem evidence level")
    require(is_digest(review["artifactSha256"]), "Invalid subsystem review artifact digest")
    require(review["artifactSha256"] not in artifacts.reserved,
            "Subsystem review cannot use a product artifact or XR preflight evidence as its report")
    require(review["artifactSha256"] not in artifacts.physical,
            "Subsystem review cannot use physical qualification evidence as its report")
    digests = {review["artifactSha256"]}
    if name == "interaction":
        digests.update(verify_interaction_report(review, evidence, artifacts))
    else:
        digest = review["artifactSha256"]
        verify_artifact(evidence.path(digest), digest, require_content=True)
    artifacts.planning.check_level(digests, review["evidenceLevel"], "planning")
    return digests


def verify_interaction_report(review: dict, evidence: Evidence, artifacts: ReviewArtifacts) -> set[str]:
    digest = review["artifactSha256"]
    with evidence.path(digest).open("rb") as source:
        data = source.read(MAX_RECORD_BYTES + 1)
    require(hashlib.sha256(data).hexdigest() == digest, "Interaction report content changed")
    report = fields(decode_record(data), {"schemaVersion", "sourceRevision", "evidenceLevel", "scenarios"},
                    "interaction qualification report")
    require(is_json_integer(report["schemaVersion"]) and report["schemaVersion"] == 1,
            "Unsupported interaction report schema")
    require(report["sourceRevision"] == review["sourceRevision"], "Interaction report is from another source revision")
    require(report["evidenceLevel"] == review["evidenceLevel"], "Interaction report evidence level differs from its review")
    require(report["evidenceLevel"] != "StaticContract", "Static contracts cannot prove interaction scenario execution")
    scenarios = fields(report["scenarios"], INTERACTION_SCENARIOS, "interaction qualification scenarios")
    observations = set()
    for name, value in sorted(scenarios.items()):
        scenario = fields(value, {"status", "artifactSha256"}, f"interaction scenario {name}")
        require(scenario["status"] == "Passed", f"Interaction scenario {name} has no passing evidence")
        artifact = scenario["artifactSha256"]
        require(is_digest(artifact), f"Invalid artifact digest for interaction scenario {name}")
        require(artifact != digest and artifact not in artifacts.reserved and artifact not in artifacts.physical,
                f"Interaction scenario {name} must reference its own qualification evidence")
        if artifact in observations:
            continue
        for capture in verified_observation_records(evidence.root, artifact):
            require(capture.get("sourceRevision", review["sourceRevision"]) == review["sourceRevision"],
                    f"Interaction scenario {name} is from another source revision")
            require(capture.get("evidenceLevel", review["evidenceLevel"]) == review["evidenceLevel"],
                    f"Interaction scenario {name} evidence level differs from its review")
        observations.add(artifact)
    return observations


def verify_packaged_route(row: dict, evidence: Evidence, identity: dict) -> None:
    component = row.get("desktopComponentSha256")
    if identity["connectionMode"] == "Standalone":
        require(is_standalone_android(identity) and identity["renderer"].lower() == "vulkan",
                "XR 1.0 standalone claims require the packaged Android Vulkan route")
        require(row.get("desktopPreflightSha256") is None and component is None,
                "Desktop preflight is unavailable for this tuple")
        return
    require(identity["hostPlatform"].lower() in DESKTOP_HOSTS and identity["renderer"].lower() == DESKTOP_RENDERER,
            "Unsupported PCVR host or renderer for the packaged OpenXR route")
    digest = desktop_preflight_receipt(row)
    require(digest is not None, "Required Desktop preflight was not run")
    expected = desktop_receipt_digest(identity["packageReceiptSha256"], digest, component)
    evidence.desktop_preflight(expected, identity, component)


def declared_android_preflight_artifacts(row: dict) -> set[str]:
    """Return identities that can only serve as Android diagnostic setup evidence."""
    android = row.get("androidPreflight")
    return {android["receiptSha256"], android["apkSha256"]} if android is not None else set()


def desktop_preflight_receipt(row: dict) -> str | None:
    """Resolve a separately declared Desktop receipt or the legacy PCVR package receipt."""
    if "desktopPreflightSha256" in row:
        return row["desktopPreflightSha256"]
    declaration = row["declaration"]
    if declaration is not None and declaration["tuple"]["connectionMode"] != "Standalone":
        return declaration["tuple"]["packageReceiptSha256"]
    return None


def check_product_artifact_roles(row: dict, android: frozenset[str], desktop: frozenset[str], components: frozenset[str]) -> None:
    """Keep setup evidence separate from product identity, including across matrix rows."""
    identity = row["declaration"]["tuple"]
    build, package = identity["buildSha256"], identity["packageReceiptSha256"]
    require(android.isdisjoint((build, package)), "Android preflight artifacts cannot identify the qualified product")
    require(components.isdisjoint((build, package)), "Desktop component identity cannot identify the qualified product")
    legacy_pcvr_receipt = identity["connectionMode"] != "Standalone" and desktop_preflight_receipt(row) == package
    require(build not in desktop and (package not in desktop or legacy_pcvr_receipt),
            "Desktop preflight receipt cannot identify the qualified product")


def declared_preflight_artifacts(row: dict) -> set[str]:
    """Return digests reserved for setup by a validated matrix row."""
    artifacts = {row.get("desktopPreflightSha256"), row.get("desktopComponentSha256"),
                 row.get("androidHostQualificationSha256")} - {None}
    return artifacts | declared_android_preflight_artifacts(row)


def verify_claim(row: dict, evidence: Evidence, revision: str, *, product_artifacts: frozenset[str],
                 preflight_artifacts: frozenset[str]) -> VerifiedClaim:
    record = evidence.smoke_record(row["recordSha256"])
    require(record["category"] == row["category"], "Evidence category does not match the matrix row")
    optional = set(row["requiredOptionalChecks"])
    mr_capture = evidence.mixed_reality_capture(record) if reported_mixed_reality(record) else None
    check_physical_gate(record, row["declaration"], optional, mr_capture=mr_capture)
    require(len(record["display"]["viewExtents"]) == PRIMARY_STEREO_VIEW_COUNT, "XR 1.0 requires a primary stereo display capture")
    observed_revision = record["provenance"].get("sourceRevision")
    require(observed_revision is not None, "Device evidence does not record a source revision")
    require(observed_revision == revision, "Device evidence is from another source revision")
    identity = record["tuple"]
    standalone_android = is_standalone_android(identity)
    if not standalone_android:
        evidence.verify(identity["buildSha256"])
        evidence.verify(identity["packageReceiptSha256"])
    verify_packaged_route(row, evidence, identity)
    if "androidPreflight" in row:
        evidence.android_preflight(row["androidPreflight"], record)
    host = row.get("androidHostQualificationSha256")
    android_host_artifacts: set[str] = set()
    if standalone_android:
        require(host is not None, "Missing Android host qualification for standalone claim")
        android_host_artifacts = evidence.android_host_qualification(host, record)
        require(android_host_artifacts.isdisjoint(product_artifacts),
                "Android host qualification artifacts cannot identify the qualified product")
        evidence.android_product(identity["buildSha256"])
        evidence.android_product(identity["packageReceiptSha256"])
    else:
        require(host is None, "Android host qualification requires a standalone Android tuple")
    evidence.display_capture(record)
    evidence.render_timing(record, row["renderTimingLimits"])
    observations = {record["display"]["evidenceSha256"], record["checks"]["renderTiming"]["evidenceSha256"]}
    if mr_capture is not None:
        observations.add(record["checks"]["optionalMR"]["evidenceSha256"])
    receipts, physical_observations = physical_check_evidence(evidence.root, record, optional)
    check_digests = {check["evidenceSha256"] for check in record["checks"].values()} - observations - receipts - {None}
    physical_artifacts = observations | receipts | physical_observations | {row["recordSha256"]}
    require(physical_artifacts.isdisjoint(product_artifacts),
            "Physical observation refers to a product build or package receipt")
    require(physical_artifacts.isdisjoint(preflight_artifacts),
            "Physical observation refers to an XR preflight artifact")
    verify_physical_observations(evidence.root, record, physical_observations, preflight_artifacts=preflight_artifacts,
                                 other_products=product_artifacts)
    for digest in sorted(check_digests - physical_observations):
        evidence.verify(digest)
    return VerifiedClaim(record["status"], physical_artifacts, android_host_artifacts)


def validate_matrix_rows(raw_rows: object) -> tuple[list[dict], list[dict]]:
    """Admit the bounded inventory and its distinct product claims."""
    require(isinstance(raw_rows, list) and len(raw_rows) <= MAX_TUPLES, "Invalid matrix tuple inventory")
    rows = [validate_row(row) for row in raw_rows]
    require(len({row["id"] for row in rows}) == len(rows), "Duplicate matrix row IDs")
    claims = [row for row in rows if row["releaseClaim"]]
    identities = [row["declaration"]["tuple"] for row in claims]
    require(all(identity not in identities[:position] for position, identity in enumerate(identities)),
            "Duplicate claimed product tuple")
    return rows, claims


def assess_reviews(reviews: dict, evidence: Evidence, revision: str, artifacts: ReviewArtifacts) -> tuple[list[str], EvidenceLevels]:
    """Retain review failures and observed levels for cross-checking the planning rows."""
    failures = []
    levels = EvidenceLevels()
    verified = {}
    for name, review in sorted(reviews.items()):
        owner = review.get("owner") if isinstance(review, dict) else None
        label = f"{name} ({owner})" if is_token(owner) else name
        try:
            digests = verify_review(name, review, evidence, revision, artifacts)
            levels.record(digests, review["evidenceLevel"])
            verified[label] = (digests, review["evidenceLevel"])
        except (OSError, ValueError) as error:
            failures.append(f"{label}: {error}")
    # Resolve shared observations after all reviews so the stronger claim is flagged in either order.
    for label, (digests, level) in verified.items():
        try:
            levels.check_level(digests, level, "subsystem")
        except ValueError as error:
            failures.append(f"{label}: {error}")
    return failures, levels


def reference_tuple_failures(claims: list[dict]) -> list[str]:
    """Require both reference connection classes independently of optional claims."""
    modes = {row["declaration"]["tuple"]["connectionMode"] for row in claims if row["category"] == "Reference"}
    failures = []
    if "Standalone" not in modes:
        failures.append("Missing declared standalone reference tuple")
    if not modes.intersection({"Tethered", "WirelessStreaming"}):
        failures.append("Missing declared PCVR reference tuple")
    return failures


def describe_planning_row(row: dict, evidence: Evidence) -> PlanningEvidence:
    """Report an attached observation at its original evidence level without qualifying the tuple."""
    description = f"{row['category']} planning"
    if row["recordSha256"] is None:
        return PlanningEvidence(description, set())

    record = evidence.smoke_record(row["recordSha256"])
    require(record["category"] == row["category"], "Evidence category does not match the matrix row")
    if (declaration := row["declaration"]) is not None:
        require(record["tuple"] == declaration["tuple"], "Evidence does not match the declared product tuple")
        require(record["provenance"]["testPlan"] == declaration["testPlan"], "Evidence uses a different test plan")
    observations = {check["evidenceSha256"] for check in record["checks"].values() if check["status"] in OBSERVED_STATUSES}
    return PlanningEvidence(f"{description} ({record['evidenceLevel']}, {record['status']})", observations, record["evidenceLevel"])


def assess(value: object, evidence: Evidence) -> tuple[list[str], list[str]]:
    matrix = fields(value, {"schemaVersion", "sourceRevision", "reviews", "tuples"}, "release matrix")
    require(is_json_integer(matrix["schemaVersion"]) and matrix["schemaVersion"] == 1, "Unsupported release matrix schema")
    revision = matrix["sourceRevision"]
    require(is_source_revision(revision), "Missing exact release source revision")
    reviews = fields(matrix["reviews"], REVIEWS, "subsystem reviews")
    rows, claims = validate_matrix_rows(matrix["tuples"])
    declared_tuples = [row["declaration"]["tuple"] for row in rows if row["declaration"] is not None]
    product_artifacts = frozenset(
        identity[name] for identity in declared_tuples for name in ("buildSha256", "packageReceiptSha256")
    )
    preflight_artifacts = frozenset(artifact for row in rows for artifact in declared_preflight_artifacts(row))
    android_diagnostics = frozenset(artifact for row in rows for artifact in declared_android_preflight_artifacts(row))
    desktop_receipts = frozenset(filter(None, map(desktop_preflight_receipt, rows)))
    desktop_components = frozenset(filter(None, (row.get("desktopComponentSha256") for row in rows)))
    android_host_receipts = frozenset(row["androidHostQualificationSha256"] for row in rows
                                      if row.get("androidHostQualificationSha256") is not None)
    require(product_artifacts.isdisjoint(android_host_receipts), "Android host qualification cannot identify a qualified product")
    require(desktop_components.isdisjoint(desktop_receipts | android_diagnostics | android_host_receipts),
            "Desktop component identity cannot identify an XR setup artifact")
    messages: dict[str, str] = {}
    failures = reference_tuple_failures(claims)
    planning_levels = EvidenceLevels()
    plans: dict[str, PlanningEvidence] = {}
    claimed_observations: set[str] = set()
    verified_claims: dict[str, VerifiedClaim] = {}
    for row in rows:
        label = f"{row['id']} ({row['owner']})"
        try:
            if not row["releaseClaim"]:
                planning = describe_planning_row(row, evidence)
                plans[label] = planning
                planning_levels.record(planning.observations, planning.level)
                messages[label] = f"{label}: {planning.description}"
                continue
            check_product_artifact_roles(row, android_diagnostics, desktop_receipts, desktop_components)
            claim = verify_claim(row, evidence, revision, product_artifacts=product_artifacts,
                                 preflight_artifacts=preflight_artifacts)
            require(claimed_observations.isdisjoint(claim.observations), "Physical observation artifact was reused across smoke runs")
            claimed_observations.update(claim.observations)
            verified_claims[label] = claim
            messages[label] = f"{label}: {claim.status}"
        except (OSError, ValueError, RecursionError) as error:
            failures.append(f"{label}: {error}")
    host_artifacts = {artifact for claim in verified_claims.values() for artifact in claim.android_host_artifacts}
    for label, claim in verified_claims.items():
        if not planning_levels.nonphysical.isdisjoint(claim.observations | claim.android_host_artifacts):
            failures.append(f"{label}: Physical observation refers to nonphysical planning evidence")
            del messages[label]
        elif not host_artifacts.isdisjoint(claim.observations):
            failures.append(f"{label}: Physical observation refers to Android host qualification evidence")
            del messages[label]
    reserved_review_artifacts = product_artifacts | preflight_artifacts | desktop_receipts
    physical_artifacts = claimed_observations | host_artifacts | {row["recordSha256"] for row in rows if row["recordSha256"] is not None}
    artifacts = ReviewArtifacts(reserved_review_artifacts, physical_artifacts, planning_levels)
    review_failures, review_levels = assess_reviews(reviews, evidence, revision, artifacts)
    failures.extend(review_failures)
    for label, plan in plans.items():
        if plan.level is None:
            continue
        try:
            planning_levels.check_level(plan.observations, plan.level, "planning", target="Planning row")
            review_levels.check_level(plan.observations, plan.level, "subsystem", target="Planning row")
        except ValueError as error:
            failures.append(f"{label}: {error}")
            del messages[label]
    return list(messages.values()), failures


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("matrix", type=Path)
    parser.add_argument("--evidence-dir", type=Path, required=True)
    args = parser.parse_args()
    try:
        messages, failures = assess(load_record(args.matrix), Evidence(args.evidence_dir))
    except (OSError, ValueError, RecursionError) as error:
        parser.exit(1, f"XR matrix rejected: {error}\n")
    for message in messages:
        print(message)
    if failures:
        parser.exit(1, "\n".join(failures) + "\n")
    print("XR 1.0 matrix evidence passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
