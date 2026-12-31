# Photon Fork Changes — connectedhomeip (rebase guide)

**Purpose:** exact record of every Photon change to this connectedhomeip fork, so a future
rebase/sync onto a newer upstream can be reproduced precisely.

- **Fork base:** branch `fresh-v1.4.0`: upstream `v1.4.2.0` code plus master through `860799f811`, declared as
  Matter 1.4.0 (Category F). Categories A and B were
  committed on top of `fresh-v1.4.0-photon.6` (`8392e7fec3`); before that they existed only as
  uncommitted edits in one local checkout, so the app's CHIP libs could not be rebuilt from any
  fork commit. A3 (`shutdownFabricSessions`) was added on top of `fresh-v1.4.0-photon.10`.
- **Consumed by:** the Android app `fresh-android-app`, which vendors the built
  `libCHIPController.so` + `libc++_shared.so` (×4 ABIs) and eight jars (`CHIPController`,
  `CHIPClusterID`, `CHIPClusters`, `CHIPInteractionModel`, `OnboardingPayload`, `libMatterTlv`,
  `libMatterJson`, `AndroidPlatform`) under `app/thirdparty/connectedhomeip/libs/`, plus the
  cluster XMLs it uses under `app/matter-spec/`, all pinned to one `fresh-v1.4.0-photon.N` tag in
  `app/matter-fork.lock`.
- Last updated: 2026-12-12.

---

## TL;DR rebase checklist

1. **Re-apply Category A verbatim** — the fabric-GC and session-shutdown JNI/Java. These are Photon-only; upstream
   will never have them. They are the only *functional* product change.
2. **Category B — check upstream first.** These are upstream's own Android NDK-r28 / SDK-34 /
   JDK-17 toolchain modernization, backported onto our older 1.4.0 tree. If the rebase target
   already contains them, **take upstream's versions and drop ours.** If not, re-apply ours.
3. **Category C — ignore/revert** (file-mode flip + submodule dirtiness; not real changes).
4. **Category D — separate workstreams** (iOS), out of scope here.
5. **Category F — carry the recorded decisions** (1.4.0 declaration, the Photon reporting hooks,
   UTC times for events logged before the first clock sync, upstream code to take from upstream).
6. **Rebuild 4 ABIs + re-vendor** into the app (see "Build & re-vendor recipe").
7. **Re-run on-device verification** (commissioning end-to-end, fabric-GC, 16 KB) — per the
   matter-commissioning skill, an SDK bump requires re-validating callback/ICD paths.

---

## Category A — Photon-only additions (RE-APPLY ON EVERY REBASE)

Implements **Matter fabric-table garbage collection**: removing a home or logging out never
freed the home's fabric from CHIP's `FabricTable`, so fabrics accumulated to
`CHIP_CONFIG_MAX_FABRICS` (16) and bricked all further commissioning. These JNI methods let the
app delete fabrics (by fabric-id, or all) from the process-wide shared `FabricTable`.

A3 adds one more controller method, `shutdownFabricSessions()`, so the app can close its fabric's
subscriptions and sessions itself when it goes to the background or loses its network, instead of
leaving CHIP to retry.

Two files. Both are pure additions (no upstream lines modified), so they re-apply cleanly.

### A1 — `src/controller/java/CHIPDeviceController-JNI.cpp`

**(a) Three includes** (add alongside the existing controller/credentials/transport includes):

```cpp
#include <controller/CHIPDeviceControllerFactory.h>   // DeviceControllerFactory::GetInstance().GetSystemState()
#include <credentials/FabricTable.h>                   // FabricTable::Delete / DeleteAllFabrics / iteration
#include <transport/SessionManager.h>                  // SessionManager::ExpireAllSessionsForFabric
```

**(b) Two JNI methods** — insert immediately after the `shutdownCommissioning` JNI_METHOD:

```cpp
JNI_METHOD(void, deleteAllFabricsFromTable)(JNIEnv * env, jobject self, jlong handle)
{
    chip::DeviceLayer::StackLock lock;

    // Logout: clears EVERY fabric (incl. prior-session ones with no live
    // controller) from the shared FabricTable in one shot. Leaves the in-memory
    // table empty (count 0, indices reusable) -- next login starts clean with no
    // factory teardown or process restart.
    const DeviceControllerSystemState * systemState = DeviceControllerFactory::GetInstance().GetSystemState();
    VerifyOrReturn(systemState != nullptr && !systemState->IsShutDown() && systemState->Fabrics() != nullptr,
                   ChipLogError(Controller, "deleteAllFabricsFromTable(): no live system state"));

    if (systemState->SessionMgr() != nullptr)
    {
        for (const auto & fabric : *systemState->Fabrics())
        {
            systemState->SessionMgr()->ExpireAllSessionsForFabric(fabric.GetFabricIndex());
        }
    }

    systemState->Fabrics()->DeleteAllFabrics();
    ChipLogProgress(Controller, "deleteAllFabricsFromTable: removed all fabrics");
}

JNI_METHOD(void, deleteFabricByFabricId)(JNIEnv * env, jobject self, jlong handle, jlong fabricIdJ)
{
    chip::DeviceLayer::StackLock lock;
    const FabricId fabricId = static_cast<FabricId>(fabricIdJ);

    // Delete the fabric whose Matter Fabric-ID matches, regardless of which
    // controller is active. Lets a home be deleted from "Manage Homes" (a
    // NON-active home) without disturbing the active home's fabric. The app's
    // model is one unique fabric-id per home, so the match is unambiguous.
    const DeviceControllerSystemState * systemState = DeviceControllerFactory::GetInstance().GetSystemState();
    VerifyOrReturn(systemState != nullptr && !systemState->IsShutDown() && systemState->Fabrics() != nullptr,
                   ChipLogError(Controller, "deleteFabricByFabricId(): no live system state"));

    FabricTable * fabricTable = systemState->Fabrics();
    FabricIndex targetIndex   = kUndefinedFabricIndex;
    for (const auto & fabricInfo : *fabricTable)
    {
        if (fabricInfo.GetFabricId() == fabricId)
        {
            targetIndex = fabricInfo.GetFabricIndex();
            break;
        }
    }
    VerifyOrReturn(targetIndex != kUndefinedFabricIndex,
                   ChipLogProgress(Controller, "deleteFabricByFabricId(0x%llx): no matching fabric (already removed?)",
                                   static_cast<unsigned long long>(fabricId)));

    if (systemState->SessionMgr() != nullptr)
    {
        systemState->SessionMgr()->ExpireAllSessionsForFabric(targetIndex);
    }
    CHIP_ERROR err = fabricTable->Delete(targetIndex);
    VerifyOrReturn(err == CHIP_NO_ERROR,
                   ChipLogError(Controller, "deleteFabricByFabricId: Delete(0x%x) failed: %" CHIP_ERROR_FORMAT,
                                static_cast<unsigned>(targetIndex), err.Format()));
    ChipLogProgress(Controller, "deleteFabricByFabricId: removed fabric id 0x%llx (index 0x%x)",
                    static_cast<unsigned long long>(fabricId), static_cast<unsigned>(targetIndex));
}
```

> Relies on `using namespace chip;` + `using namespace chip::Controller;` already at the top of
> this file (gives `FabricId`, `FabricIndex`, `kUndefinedFabricIndex`, `DeviceControllerFactory`,
> `DeviceControllerSystemState`, `FabricTable` unqualified).

> **Note:** the app uses `deleteFabricByFabricId` for delete-home and `deleteAllFabricsFromTable`
> for logout. (An earlier index-based `deleteFabricFromTable(int)` was added, then removed as unused.)

### A2 — `src/controller/java/src/chip/devicecontroller/ChipDeviceController.java`

**(a) Two public methods** — add after the `shutdownCommissioning()` method:

```java
  /**
   * Deletes ALL fabrics from the controller's shared fabric table (in-memory + persistent storage),
   * including fabrics persisted by prior sessions that no live controller references. Intended for
   * logout / full reset.
   */
  public void deleteAllFabricsFromTable() {
    deleteAllFabricsFromTable(deviceControllerPtr);
  }

  /**
   * Deletes the fabric whose Matter Fabric-ID matches {@code fabricId} from the controller's shared
   * fabric table (in-memory + persistent storage), regardless of which controller is active. Use
   * this to remove a specific home's fabric — including a home that is not the currently active one.
   * No-op if no fabric matches. The AndroidKeyStore alias is removed separately.
   */
  public void deleteFabricByFabricId(long fabricId) {
    deleteFabricByFabricId(deviceControllerPtr, fabricId);
  }
```

**(b) Two native declarations** — add next to the `shutdownCommissioning` native decl:

```java
  private native void deleteAllFabricsFromTable(long deviceControllerPtr);

  private native void deleteFabricByFabricId(long deviceControllerPtr, long fabricId);
```

### A3 — `shutdownFabricSessions()` (both files)

Closes the controller's fabric the way `DeviceController::Shutdown()` does, minus tearing the
controller down. The order matters: expiring sessions while subscriptions are still open makes
each subscription resubscribe, which means more retrying, not less.

1. `InteractionModelEngine::ShutdownSubscriptions(fabricIndex)` closes each subscription with
   `CHIP_NO_ERROR`. Java gets `onDone`, with no error and no resubscribe.
2. `CASESessionManager::ReleaseSessionsForFabric(fabricIndex)` cancels in-flight CASE
   establishment and CHIP's automatic CASE retries. `~OperationalSessionSetup` fails each pending
   `getConnectedDevicePointer` callback with `CHIP_ERROR_CANCELLED`, so none is left hanging.
3. `SessionManager::ExpireAllSessionsForFabric(fabricIndex)` drops the secure sessions, so the
   next interaction does a fresh CASE.

The fabric index is the controller's own (`wrapper->Controller()->GetFabricIndex()`), so Java
cannot reach another home's fabric.

**JNI** — insert after `deleteFabricByFabricId` in `CHIPDeviceController-JNI.cpp`:

```cpp
JNI_METHOD(void, shutdownFabricSessions)(JNIEnv * env, jobject self, jlong handle)
{
    chip::DeviceLayer::StackLock lock;

    // App backgrounded or offline: the app owns the teardown instead of leaving CHIP to retry.
    // These are the session steps of DeviceController::Shutdown(), but the controller and its
    // fabric stay up, so the next interaction with a device starts a fresh CASE session.
    AndroidDeviceControllerWrapper * wrapper = AndroidDeviceControllerWrapper::FromJNIHandle(handle);
    VerifyOrReturn(wrapper != nullptr && wrapper->Controller() != nullptr,
                   ChipLogError(Controller, "shutdownFabricSessions(): no controller"));
    const FabricIndex fabricIndex = wrapper->Controller()->GetFabricIndex();
    VerifyOrReturn(fabricIndex != kUndefinedFabricIndex, ChipLogError(Controller, "shutdownFabricSessions(): no fabric"));

    const DeviceControllerSystemState * systemState = DeviceControllerFactory::GetInstance().GetSystemState();
    VerifyOrReturn(systemState != nullptr && !systemState->IsShutDown(),
                   ChipLogError(Controller, "shutdownFabricSessions(): no live system state"));

    // 1. Close subscriptions with CHIP_NO_ERROR, which ends their auto-resubscribe. Expiring the
    //    sessions first would make every subscription resubscribe instead.
    app::InteractionModelEngine::GetInstance()->ShutdownSubscriptions(fabricIndex);

    // 2. Cancel in-flight CASE establishment and its automatic retries. Pending
    //    getConnectedDevicePointer callbacks fail with CHIP_ERROR_CANCELLED.
    if (systemState->CASESessionMgr() != nullptr)
    {
        systemState->CASESessionMgr()->ReleaseSessionsForFabric(fabricIndex);
    }

    // 3. Expire the secure sessions, so nothing reuses one the device may no longer have.
    if (systemState->SessionMgr() != nullptr)
    {
        systemState->SessionMgr()->ExpireAllSessionsForFabric(fabricIndex);
    }
    ChipLogProgress(Controller, "shutdownFabricSessions: closed subscriptions and sessions for fabric index 0x%x",
                    static_cast<unsigned>(fabricIndex));
}
```

**Java** — public method after `deleteFabricByFabricId(long)`, native declaration after its
native declaration, in `ChipDeviceController.java`:

```java
  /**
   * Closes every subscription, in-flight CASE session setup and secure session on this
   * controller's fabric, without shutting the controller down or touching the fabric table. Call it
   * when the app goes to the background or loses its network, so CHIP stops retrying on its own.
   * The next interaction with a device on the fabric starts a fresh CASE session.
   *
   * <p>Closed subscriptions end through {@code onDone}, without an error and without
   * resubscribing. Pending {@link #getConnectedDevicePointer} calls fail with CHIP_ERROR_CANCELLED.
   */
  public void shutdownFabricSessions() {
    shutdownFabricSessions(deviceControllerPtr);
  }

  private native void shutdownFabricSessions(long deviceControllerPtr);
```

---

## Category B — Upstream toolchain backports (DROP IF TARGET UPSTREAM ALREADY HAS THEM)

These are **not Photon inventions** — they are upstream connectedhomeip's own modernization of
the Android build to **NDK r28.2 / SDK 34 / JDK 17 / Gradle 8.7**, backported onto our older
CHIP 1.4.0 tree so it builds with that toolchain (needed for 16 KB-page alignment). The upstream
commit(s) touched `build/chip/java/BUILD.gn`, `scripts/build/builders/android.py`, and
`docs/platforms/android/android_building.md` together.

**On rebase:** if the target upstream is new enough to already contain this modernization
(check whether `build/chip/java/BUILD.gn`'s `shared_cpplib` already reads from
`toolchains/llvm/prebuilt/.../sysroot/usr/lib/<triple>/libc++_shared.so`), then **discard our
versions of B1–B3 and take upstream's.** Only re-apply ours if rebasing onto a tree that still
predates the modernization.

Upstream source of each file (all three are byte-identical to upstream at that commit):

| File | Upstream commit |
|---|---|
| `build/chip/java/BUILD.gn` | `8adaf97c15` (#40613), on top of `cbc3feed2e` (#40455, NDK r28c + 16 KB) |
| `scripts/build/builders/android.py` | `8adaf97c15` (#40613), on top of `eef3dff349` (#40476) |
| `docs/platforms/android/android_building.md` | `f5389c21eb` (#40616) |

Not taken from those upstream commits: #40455's `-Wl,-z,max-page-size=16384` in
`src/controller/java/BUILD.gn` (NDK r28 already aligns 64-bit segments to 16 KB by default; check
with `llvm-readelf` as in the recipe), its `InetInterfaceImpl.cpp` unused-variable cleanup (covered
by `treat_warnings_as_errors = false`), and #40616's API-level bump in the BUILD.gn files. So the
Java targets still compile against `platforms/android-30/android.jar`, even though B3's doc text
says SDK 34.

### B1 — `build/chip/java/BUILD.gn`  (the load-bearing one)
Old code copied `libc++_shared.so` from the **pre-r25** path
`${android_ndk_root}/sources/cxx-stl/llvm-libc++/libs/${android_abi}/` — which **NDK r28 removed**,
breaking the `:java` target (and thus `CHIPController.jar`). The replacement:
- derives `android_ndk_host_platform` from `host_os` (e.g. `darwin-x86_64`),
- maps `current_cpu` → toolchain triple (`arm`→`arm-linux-androideabi`, `arm64`→`aarch64-linux-android`,
  `x64`→`x86_64-linux-android`, `x86`→`i686-linux-android`, `riscv64`→`riscv64-linux-android`),
- copies from `${android_ndk_root}/toolchains/llvm/prebuilt/${host}/sysroot/usr/lib/<triple>/libc++_shared.so`.

The `print(...)` statements that fire on every `gn gen` are upstream's own (still present on
upstream `master`). They are kept so the file stays byte-identical to upstream for rebases.

### B2 — `scripts/build/builders/android.py`
sdkmanager discovery across modern (`cmdline-tools/latest`), versioned (`cmdline-tools/10.0`),
and legacy (`tools/bin`) SDK layouts + a license-acceptance helper. **Off the path we actually
build with** (`gn gen` + `ninja` directly; this file is only used by `build_examples.py`), so it
does not affect the vendored artifacts. Pure convenience/robustness backport.

### B3 — `docs/platforms/android/android_building.md`
Doc bump: SDK 26→34, NDK 23.2.8568313→28.2.13676358, Gradle 7.3.3→8.7, JDK 11→17. Doc only.

---

## Category E — Generated code must be committed with its IDL

`3c1db1718a` (#14) added the `FreshWaterHeaterController` `NotifyError` event to
`controller-clusters.matter` and listed its Kotlin event classes in both `files.gni` files, but
never committed the two `FreshWaterHeaterControllerClusterNotifyErrorEvent.kt` files. Every
Android build of `photon.6` then failed at `ninja` with "missing and no known rule to make it".
The files were added afterwards, generated with `scripts/codegen.py` (`java-class` /
`kotlin-class`) and formatted with `ktfmt 0.51 --google-style`, the same steps
`scripts/tools/zap_regen_all.py` runs. That process reproduces the committed `FreshMideaController`
siblings byte-for-byte.

After changing a Photon cluster, regenerate and **commit the new untracked files too**
(`git status --untracked-files=all`). `git commit -a` silently skips them.

---

## Category F — Other Photon decisions to carry on every rebase (recorded 2026-11-29 and 2026-12-05)

- **Matter 1.4.0 certification declaration.** Photon certifies as Matter 1.4.0, so the fork
  reports DataModelRevision 18 and SpecificationVersion `0x01040000`
  (`src/app/SpecificationDefinedRevisions.h`, `8afc397f60` and `69ecf004cb`) on code that is
  upstream `v1.4.2.0` plus master through `860799f811`, and `8afc397f60` keeps the generated
  cluster revisions at their 1.4.0 values. Keep these on every rebase and re-check them after a
  merge, since a merge that does not conflict there can still overwrite them. In-tree tests that
  expect revision 19 (for example BINFO-2.1) are expected to disagree. `kInteractionModelRevision`
  stays 12: the Matter 1.4 Core specification (section 8.1.1) defines revision 12 as arriving with
  Matter 1.3, so it is the 1.4 value even though the SDK's `v1.4.0.0` tag still sent 11.
  GroupKeyManagement reports revision 2 (`kImplementedClusterRevision` in its attribute access
  `Read()`), matching the 1.4 spec.
- **AnnounceOTAProvider stays at Operate.** Upstream `2960abcbcf` (#40243) raises the OTA
  Requestor's AnnounceOTAProvider command to Administer. Photon keeps Operate until a new product
  needs certification against that requirement, so the fork does not take it; when merging an
  upstream branch that carries it, revert it in a follow-up commit.
- **RevokeCommissioning tearing down PASE** (upstream #41715, backport #42018) is not taken: it
  changes certified commissioning-window behaviour. Take it only with a commissioning-window check.
- **`ClusterState` constructor is public** (`src/controller/java/src/chip/devicecontroller/model/ClusterState.java`,
  in `69ecf004cb`; upstream is `protected`). The app's unit tests build `ClusterState` values
  directly (`LocalMatterTransportEventReadTest`). Re-apply on rebase.
- **Photon reporting hooks** (`src/app/reporting/PhotonReporting.h`). The Interaction Model calls
  `PhotonReporting::NotifyAttributeChanged` from `Engine::SetDirty` and `NotifyEventLogged` (path,
  fabric index, priority, event number, `Timestamp`) from `EventManagement::LogEventPrivate`. The
  application registers typed function pointers with `PhotonReporting::SetHooks` before the stack
  starts; its only user is esp-photon-matter's `CHIPDeviceManager`. The retired global hooks
  `PhotonReportingAttributeChangeCallback` and `PhotonReportingNewEventGenerated` stay defined as
  strong no-ops in `PhotonReporting.cpp`, so a component still implementing them fails to link
  instead of silently losing events. Keep both on every rebase.
- **`config/esp32/components/chip/create_args_gn.py`** is upstream master's file as of
  2026-11-29, byte-identical, which includes #43668, #72093, #72157 and #72181. `3c1db1718a`'s
  message credits #43668 alone.
- **Upstream code in Photon commits.** Take these from upstream on a rebase rather than
  re-applying the Photon commit: the AP removal `90e11bdfdb` is upstream #39734 (`661f292287`)
  apart from two blank lines and one log format; the ESP-Hosted changes are #41422 and
  #41741/#42094; the IM session-release fix `e488616a80` is upstream's backport `e34fbb83e5`
  (#71868), whose `TestSessionRelease.cpp` is now also in the fork.
- **`FctryStoreManager`** (`src/platform/ESP32/FctryStoreManager*`) writes Photon data to NVS
  namespace `PHOTON` on the 24K `fctry` partition, which esp-photon-agent also writes
  (`photon_system/Kconfig`). It is Photon code in the SDK; moving it to esp-photon-matter, and
  agreeing key names with esp-photon-agent, is still to do.
- **UTC times for events logged before the first clock sync** (`src/app/EventManagement.cpp`,
  `src/app/EventManagement.h`, `src/app/EventLoggingTypes.h`). The firmware apps set
  `CHIP_DEVICE_CONFIG_EVENT_LOGGING_UTC_TIMESTAMPS 1`, so an event logged after SNTP sync has an epoch timestamp,
  while one logged between a cold boot and the first sync has a system timestamp the cloud cannot place. The apps
  read events out only after sync, so the fork converts them then:
  - `EventManagement` and `EventLoadOutContext` each gain `std::optional<System::Clock::Milliseconds64>
    mStartupEpochTime`. `FetchEventsSince`, under `CHIP_DEVICE_CONFIG_EVENT_LOGGING_UTC_TIMESTAMPS`, sets it once,
    the first time `GetClock_RealTimeMS()` succeeds, to `utcNow - (monotonicNow - mMonotonicStartupTime)`, and
    copies it into the load-out context on every read; `Init` clears it. Computing it once keeps a re-read event's
    time stable through SNTP slews (the cloud keys door alerts by event time).
  - `EventIterator` turns a stored system timestamp into `Timestamp::Epoch(mStartupEpochTime + systemValue)`. The
    event buffer is unchanged; with the clock not synced the system timestamp is copied as is.
  - `CopyAndAdjustDeltaTime` writes a converted event as an absolute `EpochTimestamp`, as upstream does for a
    stored epoch event. Device Ingest `main` reads only absolute epoch timestamps.
  - Upstream's `CopyEventsSince` copies only `mPreviousTime.mValue`, never the type, so an epoch timestamp is never
    delta-encoded. Keep that line. If a rebase target tracks the type, epoch events go out as
    `DeltaEpochTimestamp`: check that Device Ingest decodes them first.
  - Tests: the `TestEventLoggingClockSync` cases in `src/app/tests/TestEventLogging.cpp`.
- **CASE clock log** (`src/protocols/secure_channel/CASESession.cpp`, `SetEffectiveTime`). When
  `GetClock_RealTimeMS()` fails, CASE falls back to Last Known Good Time, which the spec requires. Upstream
  logs every failure as an ERROR saying the device "does not support" the API. On ESP32 the failure is
  `CHIP_ERROR_REAL_TIME_NOT_SYNCED` until SNTP first syncs, so every BLE commissioning logged it. The fork logs
  `CHIP_ERROR_REAL_TIME_NOT_SYNCED` at progress level ("Real time not synced yet") and keeps any other error at
  ERROR ("Real time unavailable"). "Failed to retrieve Last Known Good UTC Time" stays an ERROR. Generic: a
  candidate for an upstream PR.

- **Water heater errors** (`fresh-water-heater-errors.xml`, `0x15E7FC09`). This cluster replaces attribute 0x001B
  (`ErrorCode`) and event 0x02 (`NotifyError`) of `FreshWaterHeaterController`, which is revision 2 without them.
  Never reuse the two ids. The cluster follows Alarm Base without its Reset feature, so attribute 0x0001 (Latch)
  and command 0x00 (Reset) stay free. Its name and XML file name are those of a deleted cluster on `0x15E7FC06`,
  now Photon Time: do not bring the old file back on a merge.
- **Wi-Fi disconnect record** (`src/platform/ESP32/NetworkCommissioningDriver.cpp` and `.h`). `LastNetworkingStatus`,
  `LastNetworkID` and `LastConnectErrorValue` record a disconnect and its reason, once per disconnect, until the
  reconnect sets them back to Success. Upstream v1.4.2, v1.5 and `master` never record it. Generic: a candidate for
  an upstream PR.
- **Link proof** (`photon-smart-cluster.xml`, `PhotonSmart`). Commands 0x04 (`GetLinkProof`) and 0x05
  (`GetLinkProofResponse`) let the cloud link a device to a home as soon as commissioning ends. The fork holds only
  the definition and the generated code; the answer belongs in `photon_matter`.
- **Handshake exchange leak** (`src/protocols/secure_channel/`, `src/app/icd/server/ICDCheckInSender.*`) is upstream's
  #74348 (`c11ec17c4f`), ported by hand. Without it, each handshake whose final status report fails to send keeps one
  unauthenticated session, and once all are taken the device answers no new local handshake until it restarts. On a
  rebase take upstream's version and drop ours. Ours differs only where this base is older: the TCP callbacks stay
  static functions on `ActiveTCPConnectionState *`, so `ExchangeHolder` does not forward them, and upstream's TCP
  connection tests are left out.
- **Session resumption index overflow** (`src/protocols/secure_channel/DefaultSessionResumptionStorage.cpp`) is upstream's
  #75052. Without it, a full index whose eviction write fails gets one entry past its end, and the over-full index is
  then saved. On a rebase take upstream's version; only the test differs, because this base has no write patterns for
  poison keys.
- **Android read and subscribe without a session** (`src/controller/java/AndroidInteractionClient.cpp`) is upstream's
  #75509, unchanged. Without it, a session that is evicted before the call aborts the app.

---

## Category C — Incidental, not real changes (ignore / revert on rebase)

- **`scripts/py_matter_idl/setup.py`** — file **mode** flip `100644 → 100755` only (no content
  change). Revert with `chmod 644 scripts/py_matter_idl/setup.py` (or ignore).
- **`third_party/*` submodules** showing dirty (`asr`, `boringssl`, `infineon`, `mbed-*`,
  `mt793x_sdk/*`, …) — submodule working-tree state from checkout/build, **not Photon edits**.
  `git submodule update --init` resets them. Do **not** commit these.

---

## Category D — Separate workstreams (NOT part of this Android fabric-GC work)

- **`src/darwin/PhotonMatter/`** (untracked) — iOS Photon work (separate codebase/team). iOS uses
  the factory-reset pattern (`stopControllerFactory` / `MTRStorage` wipe / `startControllerFactory`)
  for the equivalent fabric cleanup; it does **not** use these Android JNI methods. Document/track
  separately.
- **`ChipLogError-Audit.md`** (untracked) — audit note from prior work; unrelated to fabric-GC.

---

## Build & re-vendor recipe (after a rebase)

**Toolchain (validated):** NDK **28.2.13676358**, JDK **17** (e.g. corretto-17 / temurin-17),
`kotlinc` on PATH (2.1.x), Android SDK **34** plus the SDK platform **`android-30`** (the Java
targets compile against `platforms/android-30/android.jar`). macOS host: NDK prebuilt is
`darwin-x86_64`.

**One-time checkout setup** (a fresh clone has none of this):
```bash
./scripts/checkout_submodules.py --platform android --shallow
source scripts/bootstrap.sh                   # creates .environment + build_overrides/pigweed_environment.gni
third_party/java_deps/set_up_java_deps.sh     # jsr305, gson, kotlin-stdlib, … into third_party/java_deps/artifacts
python3 third_party/android_deps/set_up_android_deps.py   # androidx annotation-1.1.0.jar, needed by AndroidPlatform.jar
```
`set_up_android_deps.py` runs a Gradle task and re-formats `third_party/android_deps/BUILD.gn`.
Its only artifact is `third_party/android_deps/artifacts/annotation-1.1.0.jar`, so downloading
`androidx/annotation/annotation/1.1.0/annotation-1.1.0.jar` from Google's Maven repository into
that directory is equivalent and leaves tracked files untouched.

**Per-ABI `args.gn`** (in each `out/android-<cpu>-chip-tool/`; NOT committed — `out/` is build
output). `<cpu>` ∈ {`arm64`,`arm`,`x64`,`x86`}:
```gn
target_os = "android"
target_cpu = "arm64"   # arm64 | arm | x64 | x86
android_ndk_root = "<ANDROID_HOME>/ndk/28.2.13676358"
android_sdk_root = "<ANDROID_HOME>"
chip_enable_nfc_based_commissioning = true
chip_build_controller_dynamic_server = true
treat_warnings_as_errors = false
enable_im_pretty_print = false
```
> `treat_warnings_as_errors = false` is required because NDK r28's clang-19 emits new warnings
> (e.g. `-Wunused-but-set-variable`) that `-Werror` makes fatal on the **1.4.0** tree. After
> rebasing onto a newer upstream that compiles cleanly under clang-19, this can likely be dropped.
>
> `enable_im_pretty_print = false` turns off `CHIP_CONFIG_IM_PRETTY_PRINT`, which defaults on
> because `is_debug` is true and floods logcat with every parsed read/write/invoke/report payload.
> The libs vendored in the app were built with it off.

**Build (per ABI):**
```bash
export ANDROID_HOME=<sdk>; export ANDROID_NDK_HOME=$ANDROID_HOME/ndk/28.2.13676358
export JAVA_HOME=<jdk17>; export PATH="$JAVA_HOME/bin:$PATH"
source scripts/activate.sh
gn gen out/android-<cpu>-chip-tool          # only needed when args.gn / BUILD.gn changed
ninja -C out/android-<cpu>-chip-tool \
  src/controller/java:jni src/controller/java:java src/controller/java:chipclusterID \
  src/controller/java:chipcluster src/controller/java:android_chip_im \
  src/controller/java:onboarding_payload src/controller/java:tlv src/controller/java:jsontlv \
  src/platform/android:java
# capture RC=$? immediately after ninja (a ninja wrapper can mask its exit code)
```
- `:jni` → `out/android-<cpu>-chip-tool/lib/jni/<abi>/libCHIPController.so` (+ `libc++_shared.so`)
- the jars → `.../lib/src/controller/java/{CHIPController,CHIPClusterID,CHIPClusters,CHIPInteractionModel,OnboardingPayload,libMatterTlv,libMatterJson}.jar`
  and `.../lib/src/platform/android/AndroidPlatform.jar`. They are ABI-independent; the app takes
  them from the arm64 build.

**Verify the rebuilt `.so`** carries the Photon symbols:
```bash
$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/darwin-x86_64/bin/llvm-nm -D <libCHIPController.so> \
  | grep -E "deleteAllFabricsFromTable|deleteFabricByFabricId|shutdownFabricSessions"
```
…and that 64-bit libs are 16 KB-aligned (`llvm-readelf -l … | grep LOAD` → `0x4000`; 32-bit stays `0x1000`, which is correct).

**Re-vendor into the app** (`fresh-android-app`): run
`tools/matter-fork/sync.sh <this-checkout> <fresh-v1.4.0-photon.N>` there. It requires this
checkout to be exactly at the tag with clean tracked files and all four `out/` dirs up to date,
then copies the libs (abi map: arm64→arm64-v8a, arm→armeabi-v7a, x64→x86_64, x86→x86) and the
cluster XMLs the app already vendors, and rewrites `app/matter-fork.lock`, which the app's build
checks.

The app calls the fabric-GC methods via `ChipClient` → `FabricGarbageCollector` (delete-home /
logout). After re-vendoring, run the app's `./gradlew testDebugUnitTest lint assembleDebug` and
the on-device fabric-GC checks.
