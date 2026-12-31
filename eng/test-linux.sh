#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"
timeout --kill-after=3s 120s sh "$root/eng/build-linux.sh"
timeout --kill-after=3s 120s sh "$root/eng/test-capability-gaps-linux.sh"
tests="$root/build/linux/tests"
CDX_GIT=$(command -v git)
export CDX_GIT
mkdir -p "$tests"
cc=${CC:-gcc}
version=${CDX_VERSION:-0.1.0-dev}
version_define="-DCDX_VERSION=\"$version\""
cflags='-std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pedantic -O2 -Iinclude'
timeout --kill-after=2s 30s "$cc" $cflags tests/core/test_project_facts.c src/cdx-core/project_facts.c -o "$tests/cdx-project-facts-tests"
timeout --kill-after=2s 30s "$cc" $cflags tests/core/test_failure_loop.c src/cdx-core/failure_loop.c -o "$tests/cdx-failure-loop-tests"
timeout --kill-after=2s 30s "$cc" $cflags tests/core/test_diagnostic_views.c src/cdx-core/diagnostic_views.c -o "$tests/cdx-diagnostic-view-tests"
timeout --kill-after=2s 10s "$tests/cdx-project-facts-tests"
timeout --kill-after=2s 10s "$tests/cdx-failure-loop-tests"
timeout --kill-after=2s 10s "$tests/cdx-diagnostic-view-tests"
timeout --kill-after=2s 30s "$cc" $cflags tests/protocol/test_phone.c src/cdx-core/phone.c src/cdx-core/phone_protocol.c src/cdx-core/phone_posix.c src/cdx-protocol/json.c src/cdx-workspace/encoding_posix.c -lm -o "$tests/cdx-phone-tests"
timeout --kill-after=2s 15s "$tests/cdx-phone-tests"
timeout --kill-after=2s 30s "$cc" $cflags "$version_define" tests/process/process_fixture_posix.c -o "$tests/cdx-process-fixture"
timeout --kill-after=2s 30s "$cc" $cflags "$version_define" tests/process/test_process_posix.c src/cdx-core/process_posix.c src/cdx-core/result.c -pthread -o "$tests/cdx-process-tests"
timeout --kill-after=2s 30s "$cc" $cflags "$version_define" tests/protocol/test_json.c src/cdx-protocol/json.c -lm -o "$tests/cdx-json-tests"
timeout --kill-after=2s 30s "$cc" $cflags tests/protocol/test_presentation.c src/cdx-protocol/presentation.c src/cdx-protocol/json.c -o "$tests/cdx-presentation-tests"
timeout --kill-after=2s 15s "$cc" $cflags tests/protocol/test_tool_profiles.c src/cdx-protocol/tool_profiles.c -o "$tests/cdx-tool-profile-tests"
timeout --kill-after=2s 30s "$cc" $cflags "$version_define" tests/protocol/test_stdio.c src/cdx-protocol/json.c -lm -o "$tests/cdx-stdio-tests"
timeout --kill-after=2s 30s "$cc" $cflags "$version_define" tests/protocol/test_adapters.c src/cdx-protocol/adapters.c src/cdx-protocol/git_snapshot.c src/cdx-protocol/json.c src/cdx-core/process_posix.c src/cdx-core/result.c src/cdx-core/filesystem.c src/cdx-core/filesystem_posix.c src/cdx-workspace/encoding_posix.c -pthread -lm -o "$tests/cdx-adapter-tests"
timeout --kill-after=2s 60s "$cc" $cflags "$version_define" tests/protocol/test_process_query.c src/cdx-protocol/json.c src/cdx-protocol/operations.c src/cdx-protocol/presentation.c src/cdx-protocol/context.c src/cdx-core/project_facts.c src/cdx-core/failure_loop.c src/cdx-core/diagnostic_views.c src/cdx-protocol/data_query.c src/cdx-protocol/discovery.c src/cdx-protocol/program_discovery.c src/cdx-protocol/file_operations.c src/cdx-protocol/batch_read.c src/cdx-protocol/metadata.c src/cdx-core/file_ops.c src/cdx-core/file_ops_posix.c src/cdx-core/file_stat.c src/cdx-core/file_stat_posix.c src/cdx-protocol/adapters.c src/cdx-protocol/git_snapshot.c src/cdx-protocol/ssh.c src/cdx-protocol/xshell.c src/cdx-protocol/http.c src/cdx-protocol/serial.c src/cdx-protocol/network.c src/cdx-protocol/screenshot.c src/cdx-protocol/vnc.c src/cdx-core/ssh_client.c src/cdx-core/sftp_client.c src/cdx-core/sftp_tree.c src/cdx-core/ssh_posix.c src/cdx-core/xshell_posix.c src/cdx-core/proxy_posix.c src/cdx-core/http_posix.c src/cdx-core/serial_posix.c src/cdx-core/network_posix.c src/cdx-core/screenshot_posix.c src/cdx-core/vnc_posix.c src/cdx-core/query_processes_posix.c src/cdx-core/phone.c src/cdx-core/phone_protocol.c src/cdx-core/phone_posix.c src/cdx-core/process_posix.c src/cdx-core/result.c src/cdx-core/filesystem.c src/cdx-core/filesystem_posix.c src/cdx-workspace/encoding_posix.c src/cdx-workspace/document_common.c src/cdx-workspace/document_posix.c src/cdx-workspace/create_file.c src/cdx-workspace/create_file_posix.c -pthread -lm -o "$tests/cdx-process-query-tests"
timeout --kill-after=2s 30s "$cc" $cflags "$version_define" tests/workspace/test_document_posix.c src/cdx-workspace/document_common.c src/cdx-workspace/document_posix.c src/cdx-workspace/encoding_posix.c -o "$tests/cdx-document-tests"
timeout --kill-after=2s 30s "$cc" $cflags tests/workspace/test_edit_batch.c src/cdx-workspace/document_common.c src/cdx-workspace/document_posix.c src/cdx-workspace/encoding_posix.c -o "$tests/cdx-edit-batch-tests"
timeout --kill-after=2s 30s "$cc" $cflags "$version_define" tests/workspace/test_create_file.c src/cdx-workspace/create_file.c src/cdx-workspace/create_file_posix.c src/cdx-workspace/document_common.c src/cdx-workspace/document_posix.c src/cdx-workspace/encoding_posix.c src/cdx-core/filesystem.c src/cdx-core/filesystem_posix.c -o "$tests/cdx-create-file-tests"
cd "$tests"
timeout --kill-after=2s 30s "$cc" $cflags "$version_define" "$root/tests/workspace/test_create_directory.c" "$root/src/cdx-core/filesystem.c" "$root/src/cdx-core/filesystem_posix.c" "$root/src/cdx-workspace/encoding_posix.c" -I"$root/include" -o "$tests/cdx-create-directory-tests"
timeout --kill-after=3s 30s ./cdx-create-directory-tests "$tests" --pilot
timeout --kill-after=3s 30s ./cdx-create-directory-tests "$tests"
timeout --kill-after=3s 60s ./cdx-process-tests "$tests/cdx-process-fixture" --pilot
CDX_PILOT=1 timeout --kill-after=3s 30s ./cdx-document-tests "$tests"
timeout --kill-after=3s 30s ./cdx-create-file-tests "$tests" --pilot
timeout --kill-after=3s 15s ./cdx-json-tests --pilot
timeout --kill-after=3s 10s ./cdx-presentation-tests --pilot
timeout --kill-after=3s 10s ./cdx-tool-profile-tests --pilot
timeout --kill-after=3s 15s ./cdx-stdio-tests "$root/build/linux/bin/cdx" "$tests/cdx-process-fixture" --pilot
timeout --kill-after=3s 15s ./cdx-process-query-tests
timeout --kill-after=3s 60s ./cdx-process-tests "$tests/cdx-process-fixture"
timeout --kill-after=3s 60s ./cdx-document-tests "$tests"
timeout --kill-after=3s 30s ./cdx-edit-batch-tests "$tests" --pilot
timeout --kill-after=3s 30s ./cdx-edit-batch-tests "$tests"
batch_receipts=$(mktemp -d "$root/build/edit-batch-linux.XXXXXX")
timeout --kill-after=3s 30s python3 "$root/tests/protocol/edit_batch_stdio.py" --executable "$root/build/linux/bin/cdx" --output "$batch_receipts/pilot" --pilot
timeout --kill-after=3s 125s python3 "$root/tests/protocol/edit_batch_stdio.py" --executable "$root/build/linux/bin/cdx" --output "$batch_receipts/full"
timeout --kill-after=3s 30s ./cdx-create-file-tests "$tests"
timeout --kill-after=3s 15s ./cdx-json-tests
timeout --kill-after=3s 10s ./cdx-presentation-tests
timeout --kill-after=3s 10s ./cdx-tool-profile-tests
timeout --kill-after=3s 75s ./cdx-stdio-tests "$root/build/linux/bin/cdx" "$tests/cdx-process-fixture"
if command -v rg >/dev/null 2>&1; then
    timeout --kill-after=5s 85s sh "$root/eng/test-adapters-linux.sh"
else
    echo 'ripgrep adapter NOT_RUN: this environment has no rg; validating Git only' >&2
    timeout --kill-after=5s 85s sh "$root/eng/test-adapters-linux.sh" --git-only
fi
