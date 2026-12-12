const buildFiles = new Set([
  'CMakeLists.txt', 'CMakePresets.json', '.github/workflows/ci.yml',
  '.github/scripts/network_changes.js', 'tests/cmake/HoroCiSuites.cmake',
]);
const networkPrefixes = [
  'cmake/', '.github/actions/', 'include/Horo/Network/',
  'apps/horo-engine/NetworkProductLaunch', 'apps/horo-engine/composition/network/',
  'include/Horo/Application/Network', 'src/application/network/', 'tests/unit/application/Network',
  'tests/cmake/HoroNetwork', 'tests/cmake/NetworkProduct', 'tests/cmake/RunNetwork',
  'src/runtime/networking/', 'tests/unit/runtime/networking/', 'tests/integration/network/',
];

function affectsNetwork(path) {
  return typeof path === 'string' && (buildFiles.has(path) || path.endsWith('/CMakeLists.txt')
    || networkPrefixes.some(prefix => path.startsWith(prefix)));
}

/** Select optional checks from the event's commits, including renames. */
module.exports = async function networkChanged({ github, context, core }) {
  if (context.eventName === 'workflow_dispatch') return true;
  const pr = context.payload.pull_request;
  const base = pr ? pr.base.sha : context.payload.before;
  const head = pr ? pr.head.sha : context.sha;
  if (!base || /^0+$/.test(base)) return true;

  try {
    const { data } = await github.request('GET /repos/{owner}/{repo}/compare/{basehead}', {
      ...context.repo, basehead: `${base}...${head}`, per_page: 1,
    });
    // GitHub returns at most 300 files. Incomplete input must run the checks.
    if (!Array.isArray(data.files) || data.files.length >= 300) return true;
    return data.files.some(file => typeof file?.filename !== 'string' || !file.filename
      || affectsNetwork(file.filename) || affectsNetwork(file.previous_filename));
  } catch {
    core.warning('Change comparison unavailable; running network checks.');
    return true;
  }
};
