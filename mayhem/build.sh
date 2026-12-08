#!/usr/bin/env bash
#
# mayhem/build.sh — build Passenger's C++ support library (src/cxx_supportlib: ServerKit HTTP
# parsing on llhttp, url_parser, MemoryKit, jsoncpp, StrIntTools, IOTools, boost/oxt) and the
# fuzz harnesses in mayhem/harnesses, plus upstream's test/cxx TUT suite and mayhem/tests/selftest.cpp.
#
# Upstream builds with Rake (Ruby). The fuzzed code is the C++ support library the agent
# links, so we compile those same sources directly with the same include paths and portability
# defines upstream's build/basics.rb + platform_info/cxx_portability.rb use on Linux. That needs
# no Ruby and no network, and is re-runnable (objects are rebuilt in place under mayhem/out*).
set -euo pipefail

[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}" ; : "${LIB_FUZZING_ENGINE:=-fsanitize=fuzzer}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
: "${SRC:=/mayhem}"
export SANITIZER_FLAGS DEBUG_FLAGS CC CXX LIB_FUZZING_ENGINE MAYHEM_JOBS COVERAGE_FLAGS

cd "$SRC"
SL=src/cxx_supportlib
INCLUDES="-I$SL -I$SL/vendor-copy -I$SL/vendor-modified -I$SL/vendor-copy/libuv/include -I$SL/vendor-modified/libev"
DEFINES="-D_REENTRANT -DBOOST_HAS_STDINT_H -DBOOST_SP_USE_PTHREADS -DHAVE_ACCEPT4 -DBOOST_DISABLE_ASSERTS"

# The library sources (upstream's common_library.rb :base set + the ServerKit/llhttp/MemoryKit
# objects, and the boost_oxt library from build/common_library.rb).
LIB_SOURCES=(
  $SL/Exceptions.cpp
  $SL/Utils.cpp
  $SL/LoggingKit/Implementation.cpp
  $SL/FileTools/PathManip.cpp
  $SL/FileTools/FileManip.cpp
  $SL/FileTools/PathSecurityCheck.cpp
  $SL/ProcessManagement/Spawn.cpp
  $SL/ProcessManagement/Utils.cpp
  $SL/SystemTools/UserDatabase.cpp
  $SL/SystemTools/SystemTime.cpp
  $SL/Utils/Socket.cpp
  $SL/StrIntTools/StrIntUtils.cpp
  $SL/StrIntTools/StrIntUtilsNoStrictAliasing.cpp
  $SL/IOTools/IOUtils.cpp
  $SL/Algorithms/Hasher.cpp
  $SL/vendor-modified/jsoncpp/jsoncpp.cpp
  $SL/MemoryKit/mbuf.cpp
  $SL/MemoryKit/palloc.cpp
  $SL/DataStructures/LString.cpp
  $SL/vendor-modified/modp_b64.cpp
  $SL/vendor-modified/modp_b64_strict_aliasing.cpp
  $SL/ServerKit/url_parser.c
  $SL/ServerKit/Implementation.cpp
  $SL/vendor-copy/llhttp/llhttp.c
  $SL/vendor-copy/llhttp/http.c
  $SL/vendor-copy/llhttp/api.c
)
mapfile -t BOOST_SOURCES < <(find $SL/vendor-modified/boost/libs -name '*.cpp' | LC_ALL=C sort)
mapfile -t OXT_SOURCES < <(find $SL/oxt -maxdepth 1 -name '*.cpp' | LC_ALL=C sort)
ALL_SOURCES=("${LIB_SOURCES[@]}" "${BOOST_SOURCES[@]}" "${OXT_SOURCES[@]}")

# build_lib <outdir> <cflags...>: compile every library source into <outdir>/libpassenger.a
build_lib() {
  local out="$1"; shift

  export FLAGS="$*"
  mkdir -p "$out/obj"
  local objs=() src obj
  for src in "${ALL_SOURCES[@]}"; do
    objs+=("$out/obj/$(echo "$src" | tr '/' '_').o")
  done
  for src in "${ALL_SOURCES[@]}"; do
    echo "$src $out/obj/$(echo "$src" | tr '/' '_').o"
  done | xargs -P "$MAYHEM_JOBS" -n 2 bash -c '
    src="$0"; obj="$1"
    case "$src" in
      *.c) $CC $FLAGS $DEFINES $INCLUDES -c "$src" -o "$obj" ;;
      *modp_b64.cpp|*StrIntUtilsNoStrictAliasing.cpp)
           $CXX -std=gnu++14 -fno-strict-aliasing $FLAGS $DEFINES $INCLUDES -w -c "$src" -o "$obj" ;;
      *)   $CXX -std=gnu++14 $FLAGS $DEFINES $INCLUDES -w -c "$src" -o "$obj" ;;
    esac' || return 1
  rm -f "$out/libpassenger.a"
  ar rcs "$out/libpassenger.a" "${objs[@]}"
}
export DEFINES INCLUDES

# 1) Sanitized + instrumented library for the fuzzers.
build_lib mayhem/out-fuzz \
  "-O1 $SANITIZER_FLAGS -fsanitize=fuzzer-no-link $DEBUG_FLAGS"

# 1b) What the Core::Controller target (fuzz_controller) needs on top: the vendored libev and libuv,
# configured and built the way upstream's build/common_library.rb does (out of tree, static,
# uninstrumented infrastructure), and the agent objects from build/agent.rb that hold the
# Controller, ApplicationPool and SpawningKit, plus the remaining common-library objects they use.
# These are the fuzzed code, so they get the sanitizer + SanCov flags.
build_eventlib() {
  local name="$1" srcdir="$2" out="mayhem/out-fuzz/$1"
  if [ ! -f "$out/.libs/$name.a" ]; then
    mkdir -p "$out"
    # Keep make from regenerating autotools files when git checkout left them with odd mtimes.
    (cd "$srcdir" && touch aclocal.m4 configure Makefile.in)
    (cd "$out" && sh "$SRC/$srcdir/configure" --disable-shared --enable-static \
        CC="$CC" CFLAGS="-O1 $DEBUG_FLAGS -w" orig_CFLAGS=1 >/dev/null)
    make -C "$out" -j"$MAYHEM_JOBS" "$name.la" >/dev/null
  fi
}
build_eventlib libev $SL/vendor-modified/libev
build_eventlib libuv $SL/vendor-copy/libuv

AGENT_SOURCES=(
  src/agent/Shared/Fundamentals/Implementation.cpp
  src/agent/Core/ApplicationPool/Implementation.cpp
  src/agent/Core/Controller/Implementation.cpp
  $SL/BackgroundEventLoop.cpp
  $SL/SecurityKit/Crypto.cpp
  $SL/Utils/CachedFileStat.cpp
  $SL/AppTypeDetector/CBindings.cpp
  $SL/WrapperRegistry/CBindings.cpp
  $SL/ProcessManagement/Ruby.cpp
)
AGENT_FLAGS="-std=gnu++14 -O1 $SANITIZER_FLAGS -fsanitize=fuzzer-no-link $DEBUG_FLAGS $DEFINES -Isrc/agent $INCLUDES -w"
export AGENT_FLAGS
mkdir -p mayhem/out-fuzz/agent
for src in "${AGENT_SOURCES[@]}"; do
  echo "$src mayhem/out-fuzz/agent/$(echo "$src" | tr '/' '_').o"
done | xargs -P "$MAYHEM_JOBS" -n 2 bash -c '$CXX $AGENT_FLAGS -c "$0" -o "$1"'
rm -f mayhem/out-fuzz/libagent.a
ar rcs mayhem/out-fuzz/libagent.a mayhem/out-fuzz/agent/*.o
CONTROLLER_LIBS="mayhem/out-fuzz/libagent.a mayhem/out-fuzz/libpassenger.a mayhem/out-fuzz/libev/.libs/libev.a mayhem/out-fuzz/libuv/.libs/libuv.a -lcrypto -lm -ldl"

# 2) Harnesses: libFuzzer binary + standalone reproducer each.
HFLAGS="-std=gnu++14 -O1 $SANITIZER_FLAGS -fsanitize=fuzzer-no-link $DEBUG_FLAGS $DEFINES $INCLUDES -w"
$CXX $SANITIZER_FLAGS $DEBUG_FLAGS -c mayhem/lsan_off.cc -o mayhem/out-fuzz/lsan_off.o
$CC $SANITIZER_FLAGS $DEBUG_FLAGS -c "$STANDALONE_FUZZ_MAIN" -o mayhem/out-fuzz/standalone_main.o
for h in mayhem/harnesses/fuzz_*.cpp; do
  name=$(basename "$h" .cpp)
  libs=mayhem/out-fuzz/libpassenger.a extra=
  if [ "$name" = fuzz_controller ]; then
    libs=$CONTROLLER_LIBS extra="-Isrc/agent -DPSG_ROOT=\"$SRC\""
  fi
  $CXX $HFLAGS $extra -c "$h" -o "mayhem/out-fuzz/$name.o"
  $CXX $SANITIZER_FLAGS $DEBUG_FLAGS $LIB_FUZZING_ENGINE "mayhem/out-fuzz/$name.o" \
    mayhem/out-fuzz/lsan_off.o $libs -lpthread -o "/mayhem/$name"
  $CXX $SANITIZER_FLAGS $DEBUG_FLAGS "mayhem/out-fuzz/$name.o" mayhem/out-fuzz/standalone_main.o \
    mayhem/out-fuzz/lsan_off.o $libs -lpthread -o "/mayhem/$name-standalone"
done

# 3) Upstream's own C++ test suite (test/cxx, the TUT runner `rake test:cxx` builds), with NORMAL
# flags and no sanitizers, as build/cxx_tests.rb links it: the test objects (compiled with
# -DTESTING_APPLICATION_POOL and TestSupport.h force-included, in place of upstream's PCH), every
# agent object except AgentMain, the whole common library + boost/oxt, libev, libuv, libcurl, zlib
# and libcrypto. The library is a separate unsanitized build in mayhem/out-test.
TEST_EXTRA_LIB_SOURCES=(
  $SL/WatchdogLauncher.cpp
  $SL/SecurityKit/Crypto.cpp
  $SL/Utils/CachedFileStat.cpp
  $SL/AppTypeDetector/CBindings.cpp
  $SL/WrapperRegistry/CBindings.cpp
  $SL/JsonTools/CBindings.cpp
  $SL/FileTools/PathManipCBindings.cpp
  $SL/ProcessManagement/Ruby.cpp
  $SL/BackgroundEventLoop.cpp
)
ALL_SOURCES+=("${TEST_EXTRA_LIB_SOURCES[@]}")
build_lib mayhem/out-test "-O1 $COVERAGE_FLAGS"

TEST_AGENT_SOURCES=(
  src/agent/Shared/Fundamentals/Implementation.cpp
  src/agent/Watchdog/WatchdogMain.cpp
  src/agent/Core/CoreMain.cpp
  src/agent/Core/ApplicationPool/Implementation.cpp
  src/agent/Core/Controller/Implementation.cpp
  src/agent/SystemMetrics/SystemMetricsMain.cpp
  src/agent/TempDirToucher/TempDirToucherMain.cpp
  src/agent/SpawnEnvSetupper/SpawnEnvSetupperMain.cpp
  src/agent/ExecHelper/ExecHelperMain.cpp
  src/agent/FileReadHelper/FileReadHelperMain.cpp
)
# TEST_CXX_OBJECTS from build/cxx_tests.rb.
TEST_SOURCES=(
  test/cxx/CxxTestMain.cpp test/cxx/TestSupport.cpp
  test/cxx/Core/ApplicationPool/OptionsTest.cpp test/cxx/Core/ApplicationPool/ProcessTest.cpp
  test/cxx/Core/ApplicationPool/PoolTest.cpp
  test/cxx/Core/SpawningKit/ConfigTest.cpp test/cxx/Core/SpawningKit/JourneyTest.cpp
  test/cxx/Core/SpawningKit/HandshakePrepareTest.cpp test/cxx/Core/SpawningKit/HandshakePerformTest.cpp
  test/cxx/Core/SpawningKit/UserSwitchingRulesTest.cpp test/cxx/Core/SpawningKit/DirectSpawnerTest.cpp
  test/cxx/Core/SpawningKit/SmartSpawnerTest.cpp
  test/cxx/Core/ResponseCacheTest.cpp test/cxx/Core/SecurityUpdateCheckerTest.cpp
  test/cxx/Core/TelemetryCollectorTest.cpp test/cxx/Core/ControllerTest.cpp
  test/cxx/SpawnEnvSetupperTest.cpp
  test/cxx/ServerKit/ChannelTest.cpp test/cxx/ServerKit/FileBufferedChannelTest.cpp
  test/cxx/ServerKit/HeaderTableTest.cpp test/cxx/ServerKit/ServerTest.cpp
  test/cxx/ServerKit/HttpServerTest.cpp
  test/cxx/Watchdog/ApiServerTest.cpp test/cxx/ServerKit/CookieUtilsTest.cpp
  test/cxx/ConfigKit/SchemaTest.cpp test/cxx/ConfigKit/StoreTest.cpp test/cxx/ConfigKit/ErrorTest.cpp
  test/cxx/ConfigKit/TranslationTest.cpp test/cxx/ConfigKit/SubSchemaTest.cpp
  test/cxx/ConfigKit/NestedSchemaTest.cpp
  test/cxx/MemoryKit/MbufTest.cpp test/cxx/MemoryKit/PallocTest.cpp
  test/cxx/DataStructures/LStringTest.cpp test/cxx/DataStructures/StringKeyTableTest.cpp
  test/cxx/DataStructures/StringMapTest.cpp
  test/cxx/FileTools/PathSecurityCheckTest.cpp test/cxx/InstanceDirectoryTest.cpp
  test/cxx/IOTools/MessageSerializationTest.cpp test/cxx/StaticStringTest.cpp
  test/cxx/FileChangeCheckerTest.cpp test/cxx/FileDescriptorTest.cpp
  test/cxx/SystemTools/ProcessMetricsCollectorTest.cpp test/cxx/SystemTools/SystemTimeTest.cpp
  test/cxx/CachedFileStatTest.cpp
  test/cxx/IOTools/BufferedIOTest.cpp test/cxx/IOTools/IOUtilsTest.cpp test/cxx/IOTools/MessageIOTest.cpp
  test/cxx/MessagePassingTest.cpp test/cxx/VariantMapTest.cpp test/cxx/DateParsingTest.cpp
  test/cxx/UtilsTest.cpp
  test/cxx/StrIntTools/StrIntUtilsTest.cpp test/cxx/StrIntTools/TemplateTest.cpp
  test/cxx/Base64DecodingTest.cpp
)
TEST_AGENT_FLAGS="-std=gnu++14 -O1 $COVERAGE_FLAGS $DEFINES -Isrc/agent $INCLUDES -w"
TEST_OBJ_FLAGS="$TEST_AGENT_FLAGS -DTESTING_APPLICATION_POOL -Itest/cxx -Itest/support -include test/cxx/TestSupport.h"
export TEST_AGENT_FLAGS TEST_OBJ_FLAGS
mkdir -p mayhem/out-test/agent mayhem/out-test/cxx
rm -f mayhem/out-test/agent/*.o mayhem/out-test/cxx/*.o
{
  for src in "${TEST_AGENT_SOURCES[@]}"; do echo "agent $src mayhem/out-test/agent/$(echo "$src" | tr '/' '_').o"; done
  for src in "${TEST_SOURCES[@]}"; do echo "test $src mayhem/out-test/cxx/$(echo "$src" | tr '/' '_').o"; done
} | xargs -P "$MAYHEM_JOBS" -n 3 bash -c '
  if [ "$0" = agent ]; then $CXX $TEST_AGENT_FLAGS -c "$1" -o "$2"; else $CXX $TEST_OBJ_FLAGS -c "$1" -o "$2"; fi'
$CXX -O1 $COVERAGE_FLAGS mayhem/out-test/cxx/*.o mayhem/out-test/agent/*.o \
  mayhem/out-test/libpassenger.a mayhem/out-fuzz/libev/.libs/libev.a mayhem/out-fuzz/libuv/.libs/libuv.a \
  -lcurl -lz -lcrypto -lpthread -ldl -lm -o mayhem/out-test/cxx-test-main
# The support binary the SpawningKit tests exec (HandshakePrepare/Perform, SpawnEnvSetupper): the
# PassengerAgent multiplexer, AgentMain + the same agent objects, where ResourceLocator looks for it.
$CXX $TEST_AGENT_FLAGS -c src/agent/AgentMain.cpp -o mayhem/out-test/AgentMain.o
mkdir -p buildout/support-binaries
$CXX -O1 $COVERAGE_FLAGS mayhem/out-test/AgentMain.o mayhem/out-test/agent/*.o \
  mayhem/out-test/libpassenger.a mayhem/out-fuzz/libev/.libs/libev.a mayhem/out-fuzz/libuv/.libs/libuv.a \
  -lcurl -lz -lcrypto -lpthread -ldl -lm -o buildout/support-binaries/PassengerAgent
# The C helper ProcessMetricsCollectorTest runs, where the test expects it (../buildout/test from test/).
mkdir -p buildout/test
$CC -O1 test/support/allocate_memory.c -o buildout/test/allocate_memory

# 4) Extra known-answer checks (mayhem/tests/selftest.cpp), on the same unsanitized library.
$CXX -std=gnu++14 -O1 $COVERAGE_FLAGS $DEFINES $INCLUDES -w mayhem/tests/selftest.cpp \
  mayhem/out-test/libpassenger.a -lpthread -o mayhem/out-test/selftest
