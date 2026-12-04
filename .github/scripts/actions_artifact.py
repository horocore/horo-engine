"""Read canonical Actions metadata and download immutable, bounded artifacts."""
from __future__ import annotations

import json
import os
from pathlib import Path
import re
import stat
import urllib.error
import urllib.parse
import urllib.request
import zipfile

import dependency_package as package

REPOSITORY = "horocore/horo-engine"
DIGEST = re.compile(r"sha256:[0-9a-f]{64}")
MAX_METADATA_BYTES = 8 * 1024 ** 2
_BLOCK = 1024 * 1024


class NoRedirect(urllib.request.HTTPRedirectHandler):
    """Keep the GitHub bearer token on the GitHub API origin only."""

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def api_request(path: str):
    if not path.startswith(f"repos/{REPOSITORY}/actions/"):
        raise ValueError("Unexpected Actions API path")
    request = urllib.request.Request("https://api.github.com/" + path,
                                     headers={"Authorization": "Bearer " + os.environ["GITHUB_TOKEN"],
                                              "Accept": "application/vnd.github+json",
                                              "X-GitHub-Api-Version": "2022-11-28"})
    return urllib.request.build_opener(NoRedirect()).open(request, timeout=30)


def api_document(path: str) -> dict:
    with api_request(path) as response:
        data = response.read(MAX_METADATA_BYTES + 1)
    if len(data) > MAX_METADATA_BYTES:
        raise ValueError("Actions metadata exceeds its bound")
    return json.loads(data, object_pairs_hook=package.unique_object)


def signed_storage_response(location: str):
    """Open only an admitted HTTPS storage origin without API authorization."""
    parsed = urllib.parse.urlsplit(location)
    hostname = parsed.hostname or ""
    if (parsed.scheme != "https" or parsed.username or parsed.password
            or not hostname.endswith((".blob.core.windows.net", ".actions.githubusercontent.com"))):
        raise ValueError("Unexpected artifact storage origin")
    return urllib.request.build_opener(NoRedirect()).open(location, timeout=120)


def download_artifact(artifact_id: str, destination: Path, expected_size: int, expected_digest: str,
                      *, max_bytes: int) -> None:
    """Follow one signed storage redirect and verify the archive before use."""
    if not re.fullmatch(r"[1-9][0-9]{0,19}", artifact_id):
        raise ValueError("Invalid artifact ID")
    if type(expected_size) is not int or not 0 < expected_size <= max_bytes:
        raise ValueError("Invalid server artifact size")
    try:
        response = api_request(f"repos/{REPOSITORY}/actions/artifacts/{artifact_id}/zip")
    except urllib.error.HTTPError as error:
        if error.code != 302:
            raise
        response = signed_storage_response(error.headers["Location"])
    with response, destination.open("xb") as output:
        total = 0
        while chunk := response.read(_BLOCK):
            total += len(chunk)
            if total > expected_size:
                raise ValueError("The downloaded artifact exceeds its server size")
            output.write(chunk)
    if total != expected_size or package.digest_file(destination) != expected_digest.removeprefix("sha256:"):
        raise ValueError("The artifact digest differs from GitHub's immutable record")


def extract_single_payload(archive: Path, output: Path, *, max_bytes: int) -> None:
    """Read one bounded, explicitly named member without archive path extraction."""
    with zipfile.ZipFile(archive) as zipped:
        members = zipped.infolist()
        if len(members) != 1 or members[0].filename != output.name:
            raise ValueError("The artifact must contain exactly one declared payload")
        member = members[0]
        mode = member.external_attr >> 16
        if stat.S_ISLNK(mode) or not 0 < member.file_size <= max_bytes:
            raise ValueError("The artifact payload is a link or oversized")
        with zipped.open(member) as source, output.open("xb") as destination:
            remaining = member.file_size
            while remaining:
                chunk = source.read(min(remaining, _BLOCK))
                if not chunk:
                    raise ValueError("Truncated artifact payload")
                destination.write(chunk)
                remaining -= len(chunk)
            if source.read(1):
                raise ValueError("The artifact payload exceeds its declared size")
