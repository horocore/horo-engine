'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const networkChanged = require('../../.github/scripts/network_changes');

async function selected(files) {
  return networkChanged({
    context: { eventName: 'pull_request', payload: { pull_request: { base: { sha: 'a' }, head: { sha: 'b' } } } },
    github: { request: async () => ({ data: { files } }) },
    core: { warning: assert.fail },
  });
}

test('network checks cover application bindings and product composition including renames', async () => {
  for (const filename of [
    'tests/cmake/HoroNetworkApplicationTests.cmake', 'tests/cmake/HoroNetworkCoreTests.cmake',
    'include/Horo/Application/NetworkSchemaRelease.h', 'src/application/network/NetworkTransportPackage.cpp',
    'tests/unit/application/NetworkTransportPackageTests.cpp', 'apps/horo-engine/NetworkProductLaunch.cpp',
    'apps/horo-engine/composition/network/NetworkProductHost.cpp', 'tests/integration/network/NetworkProductSessionTests.cpp',
  ]) {
    assert.equal(await selected([{ filename }]), true, filename);
    assert.equal(await selected([{ filename: 'other.cpp', previous_filename: filename }]), true, filename);
  }
});

test('unrelated application work stays out and incomplete comparisons still qualify', async () => {
  assert.equal(await selected([{ filename: 'src/application/release/ReleaseService.cpp' }]), false);
  assert.equal(await selected(Array(300).fill({ filename: 'unrelated.cpp' })), true);
  assert.equal(await selected(undefined), true);
  assert.equal(await selected([{}]), true);
});
