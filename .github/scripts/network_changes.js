const buildFiles = new Set([
  'CMakeLists.txt', 'CMakePresets.json', '.github/workflows/ci.yml',
  'scripts/qualify_network_release.py', 'tests/python/test_qualify_network_release.py', 'tests/python/test_network_product_interrupt.py',
  '.github/scripts/network_changes.js', 'tests/cmake/HoroCiSuites.cmake',
  'tests/support/AssertNetworkTransportLinkage.cmake', 'tests/javascript/network-changes.test.js',
  'src/application/project/NetworkSettingsTargets.cmake', 'include/Horo/Application/ProjectNetworkSettings.h',
  'src/application/project/ProjectNetworkSettings.cpp', 'tests/unit/application/ProjectNetworkSourceDocumentTests.cpp',
  'tests/support/PlayPreviewTestChild.cpp', 'tests/support/PlayTopologyPublicHeaderConsumer.cpp',
  'tests/support/ReplicationDeclarationPublicHeaderConsumer.cpp', 'tests/helpers/ProjectReplicationTestSupport.h',
]);
const networkPrefixes = [
  'cmake/', '.github/actions/', 'include/Horo/Network/',
  'apps/horo-engine/NetworkProductLaunch', 'apps/horo-engine/composition/network/',
  'include/Horo/Application/Network', 'src/application/network/', 'tests/unit/application/Network',
  'tests/cmake/HoroNetwork', 'tests/cmake/NetworkProduct', 'tests/cmake/RunNetwork',
  'apps/shared/console/Network', 'tests/unit/runtime/console/Network', 'tests/support/Network', 'tests/support/network/',
  'include/Horo/Application/PlayPreview', 'include/Horo/Application/PlayTopology',
  'tests/unit/application/PlayPreview', 'tests/unit/application/PlayTopology', 'tests/integration/network_',
  'src/runtime/networking/', 'tests/unit/runtime/networking/', 'tests/integration/network/',
];

function affectsNetwork(path) {
  return typeof path === 'string' && (buildFiles.has(path) || path.endsWith('/CMakeLists.txt')
    || /^src\/application\/project_migrations\/definitions\/[^/]+\/stages\/NormalizeNetworkSettingsStage\.(cpp|h)$/.test(path)
    || networkPrefixes.some(prefix => path.startsWith(prefix)));
}

function needsQualification(file) {
  if (!file?.filename || typeof file.filename !== 'string') return true;
  if (file.status === 'renamed' && (!file.previous_filename || typeof file.previous_filename !== 'string')) return true;
  return affectsNetwork(file.filename) || affectsNetwork(file.previous_filename);
}

/** Select optional checks from the event's commits, including renames. */
module.exports = async function networkChanged({ github, context, core }) {
  if (context.eventName === 'workflow_dispatch') return true;
  const pr = context.payload.pull_request;
  const base = pr ? pr.base?.sha : context.payload.before;
  const head = pr ? pr.head?.sha : context.sha;
  if (![base, head].every(sha => typeof sha === 'string' && sha && !/^0+$/.test(sha))) return true;

  try {
    const { data } = await github.request('GET /repos/{owner}/{repo}/compare/{basehead}', {
      ...context.repo, basehead: `${base}...${head}`, per_page: 1,
    });
    // GitHub returns at most 300 files. Incomplete input must run the checks.
    if (!Array.isArray(data.files) || data.files.length >= 300) return true;
    return data.files.some(needsQualification);
  } catch {
    core.warning('Change comparison unavailable; running network checks.');
    return true;
  }
};
