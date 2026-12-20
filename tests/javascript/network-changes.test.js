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
    'scripts/qualify_network_release.py', 'tests/python/test_qualify_network_release.py', 'tests/python/test_network_product_interrupt.py',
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

test('network checks follow preview, console, product smoke and CI evidence in both rename directions', async () => {
  for (const filename of [
    'apps/shared/console/NetworkConsoleInspection.cpp', 'include/Horo/Application/PlayPreviewSession.h',
    'include/Horo/Application/PlayTopology.h', 'src/application/project/NetworkSettingsTargets.cmake',
    'tests/unit/application/PlayPreviewNativeTests.cpp', 'tests/unit/application/PlayTopologyTests.cpp',
    'tests/unit/runtime/console/NetworkConsoleInspectionTests.cpp', 'tests/integration/network_product_interrupt.sh',
    'tests/support/NetworkTransportLinkProbe.cpp', 'tests/support/AssertNetworkTransportLinkage.cmake',
    'tests/javascript/network-changes.test.js',
  ]) {
    assert.equal(await selected([{ filename }]), true, filename);
    assert.equal(await selected([{ filename: 'other.cpp', previous_filename: filename }]), true, filename);
  }
  assert.equal(await selected([{ filename: 'tests/unit/application/PlaybackTests.cpp' }]), false);
});

test('missing comparison inputs and incomplete renames select network checks without exposing diagnostics', async () => {
  assert.equal(await selected([{ filename: 'other.cpp', status: 'renamed' }]), true);
  assert.equal(await selected([{ filename: 'other.cpp', status: 'renamed', previous_filename: 7 }]), true);
  const warnings = [];
  const context = { eventName: 'push', payload: { before: 'a' }, sha: 'b' };
  const github = { request: async () => { throw new Error('private upstream detail'); } };
  const core = { warning: message => warnings.push(message) };
  assert.equal(await networkChanged({ context, github, core }), true);
  assert.deepEqual(warnings, ['Change comparison unavailable; running network checks.']);
  assert.equal(await networkChanged({ context: { ...context, sha: undefined }, github, core }), true);
  assert.equal(warnings.length, 1);
});

test('network settings migrations and shared network fixtures qualify in either rename direction', async () => {
  for (const filename of [
    'include/Horo/Application/ProjectNetworkSettings.h', 'src/application/project/ProjectNetworkSettings.cpp',
    'src/application/project_migrations/definitions/0.2.0/stages/NormalizeNetworkSettingsStage.cpp',
    'src/application/project_migrations/definitions/1.0.0/stages/NormalizeNetworkSettingsStage.h',
    'tests/unit/application/ProjectNetworkSourceDocumentTests.cpp', 'tests/support/network/ChaosScenarioTransport.h',
    'tests/support/PlayPreviewTestChild.cpp', 'tests/support/PlayTopologyPublicHeaderConsumer.cpp',
    'tests/support/ReplicationDeclarationPublicHeaderConsumer.cpp', 'tests/helpers/ProjectReplicationTestSupport.h',
  ]) {
    assert.equal(await selected([{ filename, status: 'renamed', previous_filename: 'old.cpp' }]), true, filename);
    assert.equal(await selected([{ filename: 'new.cpp', status: 'renamed', previous_filename: filename }]), true, filename);
  }
  assert.equal(await selected([
    { filename: 'src/application/project_migrations/definitions/0.2.0/stages/NormalizeEditorSettingsStage.cpp' },
    { filename: 'tests/support/PlaybackTestChild.cpp' },
    { filename: 'tests/support/networking_notes.md' },
  ]), false);
});
