# Cinematic camera qualification

The current matrix includes the Windows MSVC and native Vulkan and OpenGL
evidence collected for [PR #3566](https://github.com/horocore/horo-engine/pull/3566)
on 2026-11-19. The original November 13 qualification record follows the matrix.

| Child | GitHub / Jira | Tracking status | Implementation and acceptance evidence |
|---|---|---|---|
| CIN-003.1 | #1700 / HORO-1659 | Closed / Done | ADR-119 authority contract is present in the normative cinematic architecture. Existing context, arbitration, handoff and frame-immutability tests are retained. |
| CIN-003.2 | #1723 / HORO-1682 | Closed / In Review | Existing runtime and editor hard-cut entry points are reused. Four-field camera keys retain their original hard-cut behavior. |
| CIN-003.3 | #1724 / HORO-1683 | Delivered for PR #3566 | Authored duration and curve, Camera-owned pose/lens interpolation, capability admission and live degradation are verified. Windows OpenGL and Vulkan produce the authored dual-view blend. Vulkan also presents the single-view fallback when live resource pressure removes the prior capacity. |
| CIN-003.4 | #1725 / HORO-1684 | Open / To Do | Current publication resolves both endpoints from one scene borrow. A committed World origin rebase preserves the camera and animated drawable's relative view. Desktop Mounted World replaces a stale packet under the same Scene and renderer owner. Native resize and fullscreen evidence is recorded below. |
| CIN-003.5 | #1726 / HORO-1685 | Open / To Do | Runtime/editor parity, capability/fallback, malformed input, lens compatibility, cancellation and rebase regressions are added. See the Linux regression results and retained Windows device evidence below. |

The direct predecessor of CIN-003.3 is CIN-003.2. CIN-003.4 is blocked by
CIN-003.3. CIN-003.5 has no recorded direct blocked-by relationship, and its
integrated acceptance needs the blend and presentation outcomes.

## Matrix

| Scenario | Evidence target | Current result |
|---|---|---|
| Hard cut, boundaries, stop, scene replacement, invalid targets, immutable frame | HoroCameraCutRuntimeTests | Passed on Windows |
| Linear and SmoothStep duration, tick/seek parity, reverse seek | HoroCameraCutRuntimeTests | Passed on Windows |
| Host denies single-view blend, explicit hard fallback, required dual-view denial | HoroCameraCutRuntimeTests | Passed on Windows |
| Compatible lens interpolation and rotation, incompatible projection rejection | HoroCameraCutRuntimeTests | Passed on Windows |
| Anchor-relative root/child scene publication during a blend | HoroCameraCutRuntimeTests | Passed on Windows |
| Committed World rebase and current renderer publication | HoroCameraCutRuntimeTests, HoroRenderOriginSceneTests, HoroWorldCookIntegrationTests | The origin transaction preserves the relative camera and drawable at the same authored time and retires the old renderer lease. The desktop integration verifies exact same-owner replacement, stale packet rejection, and typed refusal for placement without a canonical World position. |
| Actual editor controller extraction versus runtime selection | HoroCameraCutEditorIntegrationTests | Linear and SmoothStep parity and same-position fallback passed on Windows. |
| Public header boundary and legacy initializer compatibility | HoroCameraCutPublicHeaderConsumer | Passed on Windows |
| Windows OpenGL camera blend and viewport resize rendering | HoroEditorViewportOpenGLSmoke | Passed real SDL pixel resize and viewport resize. The retained Linear/SmoothStep player advances once and readback verifies the new silhouette. |
| Windows OpenGL native surface resize/suspension | HoroOpenGLSurfaceLifecycleSmoke | Two real SDL surface lifecycle tests passed. |
| Windows Vulkan camera blend rendering | HoroEditorVulkanPresentationSmoke | Windows registration is added for the supported SDL host. The retained player advances across presented/cancelled frames. Execution and packaged shader inputs are pending. |
| Windows Vulkan camera and native surface resize | HoroEditorVulkanPresentationSmoke | Captured distinct camera silhouettes before and after the SDL resize. The old pixel extent refused admission. The new surface presented the advanced camera and its GUI sample. |
| Native display change and fullscreen during cinematic playback | HoroEditorViewportOpenGLSmoke | Windows fullscreen passed for Linear and SmoothStep. The separate second-display case skipped because the display count was less than two. |
| Metal/macOS | Native GPU smoke | Requires a macOS host and Metal device |
| Admitted dual-view cross-fade and budget exhaustion | HoroEditorViewportOpenGLSmoke, HoroEditorVulkanPresentationSmoke | On Windows at `91f931272`, both native cross-fade cases passed. The Vulkan case proved bounded rejection/recovery and read the exact GUI-sampled RGBA8 texture. Both cases verified the 50/50 mix of distinct camera rasters. |
| Live dual-view loss and recovery | HoroCameraCutRuntimeTests, HoroCameraCutEditorIntegrationTests, HoroEditorVulkanPresentationSmoke | Windows runtime and editor tests passed same-position fallback, strict refusal, immutable committed frames and generation fences. The real Vulkan viewport presented and read back the single-view frame at the original authored time after resource pressure reduced native capacity. |

## Linux regression results for PR #3581

GCC Release ran all 50 cases in `HoroCameraCutRuntimeTests`,
`HoroCameraCutEditorIntegrationTests` and `HoroRenderOriginSceneTests`.
The public header consumer also built. The packaged hard-cut sequence now
visits every frame forward and backward. For Linear and SmoothStep requests,
the editor and runtime compare the selected position at every tick from the
first authored camera through tick 9 and back. The matrix includes hard-cut
fallback, single-view fallback and admitted dual-view composition. For each
dual-view frame it compares the outgoing camera and destination weight.

With `HORO_ENABLE_GPU_SMOKE_TESTS=ON`, the OpenGL viewport executable ran
`[cinematic]~[display],[cross-fade]` under Xvfb with xfwm4. All three cases
passed (587 assertions) on Mesa 25.0.7 llvmpipe, OpenGL 4.5. This covers
512×384 resize, 1280×720 fullscreen and two-raster composition. A bare Xvfb
server lacked a window manager for the fullscreen acknowledgement.
The run used software rendering and one virtual display. Physical display
migration and Metal remain unverified. Vulkan results in the matrix above
are from the earlier Windows run.

## Presentation source evidence

`EditorWorkspaceController::ResolveCameraCutPreview` republishes from the current
scene before each extraction. Preview extraction bypasses the scene-definition
cache while an active camera preview exists. The OpenGL viewport validates the
pass target and allocated extent in `ValidatePassRequest`. Vulkan validates both
in `PrepareStaticMeshPass`. `EditorPresentationSurface` owns the existing surface
generation and native realization transaction. The matrix records the native
resize, display and fullscreen outcomes for those seams.

The native camera fixture authors a three-tick blend starting at tick 5. At
tick 6, Linear and SmoothStep produce distinct expected Z positions
(approximately 3.666667 and 3.518519). The retained player then advances to
tick 8 and the destination Z position 5. The OpenGL host observes the actual
native output transition before publishing this next camera. The assertions
passed in the separately registered Windows resize and
fullscreen cases. Physical second-display qualification and production
publication of animated global placement in a mounted World remain open.

## November 13 historical validation

### Outstanding acceptance and required owners

The 2026-11-11 acceptance audit reread the parent and all five children in
GitHub and Jira. Closed tracker state is not execution evidence for the changed
composition. No child or parent acceptance is declared complete by this report.

| Remaining evidence | Required input or owner | Next bounded action |
|---|---|---|
| Runtime, public consumer and editor regression execution | Nonblocking acquisition of the canonical physical lock and available CPU/RAM headroom | Configure the camera worktree, build the camera targets with one worker, then run their CTest cases under the verified common physical lock. |
| OpenGL cinematic resize and native surface execution | The same physical lock and the current Windows display/device | Run the opt-in OpenGL viewport and production surface lifecycle smoke tests. Record camera readback and actual renderer output. |
| Display migration and fullscreen during playback | Physical lock acquisition and an available display configuration | Run the native OpenGL window-transition scenarios, which briefly show the test window. Record the actual display/extent and camera readback. A skipped second-display case leaves that acceptance unqualified. |
| Vulkan cinematic execution | Verified cooked viewport/shadow shaders, the required validation layer and physical lock acquisition | Run the production Vulkan presentation smoke without weakening validation or cook provenance. |
| Metal matrix | macOS/Metal validation host | Run the same authored camera scenarios on the native peer. Windows cannot establish this evidence. |
| Final source quality | A camera compilation database and authenticated/trusted managed IDE and Codacy configuration | Run the full final-base preflight. Report Sonar IDE, CLI secrets and Codacy separately. |

The Windows OpenGL and Vulkan fixtures use distinct scenes and each checks the
same per-channel blend equation against its own source and destination rasters.
This evidence covers both native compositors on those fixtures. Identical-scene
pixel comparison across backends and Metal native presentation require separate
qualification.

Formatting and `git diff --check` have run. The 2026-11-13 restart removes the
old named-grant scheduling gate. The first nonblocking physical lock attempt
was busy and started no configure child or background waiter. Each later
bounded batch must hold `scripts/dev.py`'s common-repository `heavy_build_lock`, use
`--parallel 1`, and set `CTEST_PARALLEL_LEVEL=1`.
The validation helper also checks its own open lock handle with `psutil` before
starting configure, compilation, CTest or analysis. A matching Git identity
alone does not establish that the physical shared lock is held.

The offline analysis doctor reports `ready_for_local_check` after resolving the
installed CMake/Ninja tool directories, the portable VS Code settings profile
and the existing Sonar extension directory. Final Sonar IDE, CLI secrets and
Codacy checks remain pending. Doctor is prerequisite evidence and does not
constitute source analysis or connected-mode authentication evidence.
The online doctor could not compare Codacy cloud configuration because its CLI
request exited 2. Configuration-drift verification remains incomplete.

The first full three-provider check on 2026-11-13 covered the `dbfc0abc3`
snapshot against the published base. The report was fresh and incomplete:
secrets completed cleanly, Sonar IDE lacked this worktree's compilation context,
and Codacy reported 18 Lizard complexity/length findings with no tool errors.
Two CMake inputs had no configured local analyzer. The report also retained two
advisory clone groups. Subsequent source changes separate transition validation,
binding and commit phases and split transition regressions into a second source
within the same test executable. All 26 runtime case identities and their
explicit assertions are preserved. This source audit does not establish C++
execution or a final quality pass; the full scope must be rerun after these edits.

Windows reports AMD Radeon graphics and an NVIDIA GeForce RTX 5080 with driver
32.0.16.1088. Device enumeration establishes availability for attempting native
tests. The Vulkan editor fixture additionally requires packaged viewport and
shadow shaders through `HORO_EDITOR_VULKAN_ASSET_ROOT`; shader tool/catalog
verification remains the production cook owner's responsibility.

`vulkaninfo --summary` reports loader 1.4.341 and RTX 5080 driver 610.88.
Its installed layer list omits `VK_LAYER_KHRONOS_validation`, which the native
Vulkan fixture requests. It also reports a missing third-party Epic overlay
manifest. Required validation stays enabled. A device-backed camera pass still
needs the validation layer and verified packaged shader inputs before it can
satisfy the Vulkan row.
