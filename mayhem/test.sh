#!/usr/bin/env bash
#
# mayhem/test.sh — run upstream's C++ test suite (test/cxx, the TUT runner `rake test:cxx` runs),
# built unsanitized by mayhem/build.sh as mayhem/out-test/cxx-test-main, plus the extra
# known-answer checks in mayhem/out-test/selftest. Like rake, the runner runs from test/ with a
# config.json there (upstream's Linux CI values, test/config.json.github-ci-linux).
set -uo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${SRC:=/mayhem}"
cd "$SRC"

emit_ctrf() {
  local tool="$1" passed="$2" failed="$3" skipped="${4:-0}" pending="${5:-0}" other="${6:-0}"
  local tests=$(( passed + failed + skipped + pending + other ))
  cat > "${CTRF_REPORT:-$SRC/ctrf-report.json}" <<JSON
{
  "results": {
    "tool": { "name": "$tool" },
    "summary": {
      "tests": $tests,
      "passed": $passed,
      "failed": $failed,
      "pending": $pending,
      "skipped": $skipped,
      "other": $other
    }
  }
}
JSON
  printf 'CTRF {"results":{"tool":{"name":"%s"},"summary":{"tests":%d,"passed":%d,"failed":%d,"pending":%d,"skipped":%d,"other":%d}}}\n' \
    "$tool" "$tests" "$passed" "$failed" "$pending" "$skipped" "$other"
  [ "$failed" -eq 0 ]
}

# Every TUT group in test/cxx, except where a test spawns a real app from test/stub through the spawn
# loaders: the image has no Ruby, so the spawn fails and the runner aborts.
#   Core_SpawningKit_DirectSpawnerTest, Core_SpawningKit_SmartSpawnerTest: every test runs `ruby start.rb`
#     (SpawnerTestCases.cpp), so both groups are left out.
#   Core_ApplicationPool_PoolTest: runs with the dummy spawner (createOptions(): spawnMethod "dummy",
#     which forks nothing), except tests 21, 33, 44, 45, 76, 77, 78, 79, 84, 85, 86 and 95, which set
#     spawnMethod "direct" and spawn the stub/wsgi app; only those 12 are left out (POOL_TESTS below).
POOL_TESTS=1,2,3,4,5,6,7,8,9,10,11,13,14,15,16,17,18,19,20,30,31,32,34,35,40,41,42,43,46,50,51,52,53,54,60,61,70,71,72,73,74,75,80,81,82,83,87,88,89
TUT_GROUPS=(
  Base64DecodingTest CachedFileStatTest
  ConfigKit_ErrorTest ConfigKit_NestedSchemaTest ConfigKit_SchemaTest ConfigKit_StoreTest
  ConfigKit_SubSchemaTest ConfigKit_TranslationTest
  Core_ApplicationPool_OptionsTest Core_ApplicationPool_ProcessTest
  Core_ControllerTest Core_ResponseCacheTest Core_SecurityUpdateCheckerTest Core_TelemetryCollectorTest
  Core_SpawningKit_ConfigTest Core_SpawningKit_HandshakePerformTest Core_SpawningKit_HandshakePrepareTest
  Core_SpawningKit_JourneyTest Core_SpawningKit_UserSwitchingRulesTest
  DataStructures_LStringTest DataStructures_StringKeyTableTest DataStructures_StringMapTest
  DateParsingTest FileChangeCheckerTest FileDescriptorTest FileTools_PathSecurityCheckTest
  InstanceDirectoryTest
  IOTools_BufferedIOTest IOTools_IOUtilsTest IOTools_MessageIOTest IOTools_MessageSerializationTest
  MemoryKit_MbufTest MemoryKit_PallocTest MessagePassingTest
  ServerKit_ChannelTest ServerKit_CookieUtilsTest ServerKit_FileBufferedChannelTest
  ServerKit_HeaderTableTest ServerKit_HttpServerTest ServerKit_ServerTest
  SpawnEnvSetupperTest StaticStringTest StrIntTools_StrIntUtilsTest StrIntTools_TemplateTest
  SystemTools_ProcessMetricsCollectorTest SystemTools_SystemTimeTest UtilsTest VariantMapTest
  Watchdog_ApiServerTest
  "Core_ApplicationPool_PoolTest:$POOL_TESTS"
)
# Passing TUT tests in those groups (TUT prints "N... ✔" per test; its "N... skipped" lines are the
# unused test<N> slots of a group, not tests), and the selftest's known-answer checks.
EXPECTED_TUT=834
EXPECTED_KAT=28

runner=mayhem/out-test/cxx-test-main
kat=mayhem/out-test/selftest
for r in "$runner" "$kat" buildout/support-binaries/PassengerAgent; do
  if [ ! -x "$r" ]; then
    echo "test.sh: $r missing — mayhem/build.sh did not build it" >&2
    emit_ctrf passenger-tut 0 1
    exit 1
  fi
done

cp test/config.json.github-ci-linux test/config.json
args=()
for g in "${TUT_GROUPS[@]}"; do args+=(-g "$g"); done
tut=$(cd test && "../$runner" "${args[@]}" 2>&1); tut_rc=$?
echo "$tut"
t_passed=$(grep -c '✔' <<<"$tut")
t_failed=$(grep -c '✗\|😮' <<<"$tut")

out=$("$kat" 2>&1); kat_rc=$?
echo "$out"
k_passed=$(grep -c '^PASS ' <<<"$out")
k_failed=$(grep -c '^FAIL ' <<<"$out")

passed=$(( t_passed + k_passed ))
failed=$(( t_failed + k_failed ))
# A runner that exits early, crashes or runs fewer tests must not pass.
[ "$t_passed" -eq "$EXPECTED_TUT" ] || { echo "test.sh: $t_passed TUT tests passed, expected $EXPECTED_TUT" >&2; failed=$(( failed + 1 )); }
[ "$k_passed" -eq "$EXPECTED_KAT" ] || { echo "test.sh: $k_passed known-answer checks passed, expected $EXPECTED_KAT" >&2; failed=$(( failed + 1 )); }
[ "$tut_rc" -eq 0 ] || [ "$t_failed" -gt 0 ] || failed=$(( failed + 1 ))
[ "$kat_rc" -eq 0 ] || [ "$k_failed" -gt 0 ] || failed=$(( failed + 1 ))
emit_ctrf passenger-tut "$passed" "$failed"
