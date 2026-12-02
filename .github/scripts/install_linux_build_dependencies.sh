#!/usr/bin/env bash
# Bound network acquisition separately from dpkg: a slow mirror must not hold
# every PR for minutes, and retrying a download must never interrupt installation.
set -euo pipefail

packages=(
  ninja-build ccache lld unzip python3-venv xvfb xauth libssl-dev
  libwayland-dev wayland-protocols libxkbcommon-dev
  libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev
  libxext-dev libxss-dev libxtst-dev libxxf86vm-dev
  libgl1-mesa-dev libglu1-mesa-dev
  libvulkan1 mesa-vulkan-drivers vulkan-validationlayers vulkan-tools glslang-tools
)
if [[ "${HORO_CI_X11_FULLSCREEN:-false}" == true ]]; then
  packages+=(openbox x11-utils)
fi

distribution="$(lsb_release --id --short)"
codename="$(lsb_release --codename --short)"
architecture="$(dpkg --print-architecture)"
if [[ "$distribution" != Ubuntu || ! "$codename" =~ ^[a-z]+$ || "$architecture" != amd64 ]]; then
  echo "::error::Linux CI dependency installation requires an Ubuntu amd64 runner."
  exit 1
fi

# Scope sources and package indexes to this invocation. In particular, unrelated
# Azure CLI/Microsoft repositories cannot delay setup or need global deletion.
apt_root="$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/horo-ci-apt.XXXXXX")"
trap 'sudo -n rm -rf -- "$apt_root"' EXIT
chmod 755 "$apt_root"
mkdir -p "$apt_root/archives/partial" "$apt_root/lists/partial"
# The scoped official sources must not inherit unrelated image package pins.
: > "$apt_root/preferences"

apt_options=(
  -o "Dir::Etc::sourcelist=$apt_root/ubuntu.sources"
  -o 'Dir::Etc::sourceparts=-'
  -o "Dir::Etc::preferences=$apt_root/preferences"
  -o 'Dir::Etc::preferencesparts=-'
  -o 'APT::Get::allow-downgrades=false'
  -o "Dir::State::lists=$apt_root/lists"
  -o "Dir::Cache::archives=$apt_root/archives"
  -o 'APT::Update::Error-Mode=any'
  -o 'Acquire::Retries=0'
  -o 'Acquire::http::Timeout=20'
  -o 'Acquire::https::Timeout=20'
  -o 'Acquire::Languages=none'
)

report_phase() {
  local phase="$1" result="$2" elapsed="$3"
  echo "Linux dependencies: $phase: $result (${elapsed}s)"
  if [[ -n "${GITHUB_STEP_SUMMARY:-}" ]]; then
    printf '| %s | %s | %ss |\n' "$phase" "$result" "$elapsed" >> "$GITHUB_STEP_SUMMARY"
  fi
}

acquire() {
  local phase="$1" limit="$2" started="$SECONDS" result=0
  shift 2
  # GNU timeout runs the root-owned apt process in its own process group. Only
  # index/download operations are bounded; dpkg has not started at this point.
  sudo -n timeout --signal=TERM --kill-after=10s "$limit" apt-get "${apt_options[@]}" "$@" || result=$?
  report_phase "$phase" "$result" "$((SECONDS - started))"
  if [[ "$result" == 130 || "$result" == 143 ]]; then
    exit "$result"
  fi
  return "$result"
}

diagnose_packages() {
  # Only requested packages and the isolated signed indexes are inspected. These
  # bounded diagnostics must never authorize a downgrade or start installation.
  sudo -n timeout --signal=TERM --kill-after=2s 10s apt-cache "${apt_options[@]}" policy "${packages[@]}" || true
  timeout --signal=TERM --kill-after=2s 5s dpkg-query -W -f="\${binary:Package}\t\${Version}\n" "${packages[@]}" || true
}

if [[ -n "${GITHUB_STEP_SUMMARY:-}" ]]; then
  printf '\n### Linux dependency setup\n\n| Phase | Exit status | Duration |\n| --- | --- | --- |\n' >> "$GITHUB_STEP_SUMMARY"
fi

# Mirrors serve Ubuntu-signed indexes and packages. APT retains its normal
# signature/hash checks, including when completed archives survive a retry.
# Inherit APT's runner architecture/variant selection: forcing baseline amd64
# indexes would replace installed amd64v3 packages even at equal versions.
mirrors=(
  https://archive.ubuntu.com/ubuntu
  https://mirrors.edge.kernel.org/ubuntu
  https://mirrors.mit.edu/ubuntu
)
downloaded=false
for mirror in "${mirrors[@]}"; do
  cat > "$apt_root/ubuntu.sources" <<EOF
Types: deb
URIs: $mirror
Suites: $codename $codename-updates $codename-backports $codename-security
Components: main restricted universe multiverse
Signed-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg
EOF
  echo "Acquiring Linux dependencies from $mirror"
  if acquire "$mirror indexes" 45s update &&
     acquire "$mirror archives" 90s install --download-only --yes --no-install-recommends "${packages[@]}"; then
    downloaded=true
    break
  fi
  echo "::warning::Dependency acquisition failed or exceeded its budget at $mirror."
done

if [[ "$downloaded" != true ]]; then
  echo '::error::No configured Ubuntu mirror supplied all required dependencies within the acquisition policy and budget.'
  diagnose_packages
  exit 1
fi

# Do not retry a partially completed installation or silently fetch again. All
# required archives must already be present and verified by APT.
started="$SECONDS"
result=0
sudo -n env DEBIAN_FRONTEND=noninteractive apt-get "${apt_options[@]}" \
  install --no-download --yes --no-install-recommends "${packages[@]}" || result=$?
report_phase installation "$result" "$((SECONDS - started))"
if [[ "$result" == 130 || "$result" == 143 ]]; then
  exit "$result"
fi
if [[ "$result" != 0 ]]; then
  diagnose_packages
fi
exit "$result"
