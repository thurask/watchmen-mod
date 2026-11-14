#!/bin/sh
# tools/check_third_party.sh [<third_party dir>] - the third-party headers must be exactly the reviewed ones listed in
# <dir>/SOURCES.sha256: the ReShade 6.8.0 add-on headers (submodule third_party/reshade, include/), the Dear ImGui headers
# (submodule third_party/imgui) and their licences. build.sh runs it as step 0; test_host/run_tests.sh runs it on a copy with one
# changed byte (it must fail). Exit 1 and 'third_party hash mismatch' on any difference or missing file.
set -eu
DIR=${1:-third_party}
if [ ! -f "$DIR/reshade/include/reshade.hpp" ] || [ ! -f "$DIR/imgui/imgui.h" ]; then
	echo "third_party: the submodules are not checked out (run: git submodule update --init)"
	echo 'third_party hash mismatch'; exit 1
fi
(cd "$DIR" && sha256sum -c --quiet SOURCES.sha256) || { echo 'third_party hash mismatch'; exit 1; }
echo "third_party: $(grep -c . "$DIR/SOURCES.sha256") files match SOURCES.sha256"
