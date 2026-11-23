#!/bin/bash
# End-to-end tests of ./download: real downloads + error cases (phase reported).
#
# Usage (from download/):
#   bash tests/test_download.sh                 # default test set (needs Internet)
#   bash tests/test_download.sh --big           # also a 16 MB file
#   bash tests/test_download.sh <url> [<url>]   # only these URLs (e.g. in the lab:
#                                               #   ftp://ftp.netlab.fe.up.pt/pub/...)
#
# Files are downloaded into a temporary directory that is removed at the end.
# If curl is installed, each file's md5 is compared with curl's download.

make -s || exit 1
BIN=$PWD/download
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
cd "$TMP" || exit 1

pass=0
fail=0
ok()  { echo "  PASS: $1"; pass=$((pass + 1)); }
bad() { echo "  FAIL: $1"; fail=$((fail + 1)); }

# expect_success <url>: exit 0, file exists, same md5 as curl (if available)
expect_success() {
    local url=$1 file=${1##*/}
    echo "=== $url"
    if ! timeout 300 "$BIN" "$url" > out.txt 2>&1; then
        bad "exit code != 0"; tail -3 out.txt; return
    fi
    if [ ! -f "$file" ]; then
        bad "file \"$file\" not created"; return
    fi
    local size; size=$(stat -c %s "$file")
    if command -v curl > /dev/null; then
        local ours theirs
        ours=$(md5sum < "$file" | cut -d' ' -f1)
        theirs=$(curl -s "$url" | md5sum | cut -d' ' -f1)
        if [ "$ours" = "$theirs" ]; then ok "$size bytes, md5 matches curl"
        else bad "md5 differs from curl ($ours vs $theirs)"; fi
    else
        ok "$size bytes (curl not installed, md5 not checked)"
    fi
    rm -f "$file"
}

# expect_failure <url> <phase>: exit != 0 and stderr names the expected phase
expect_failure() {
    local url=$1 phase=$2
    echo "=== $url  (expect: $phase)"
    if timeout 60 "$BIN" "$url" > out.txt 2> err.txt; then
        bad "exit code 0, expected failure"; return
    fi
    if grep -q "Error in phase $phase" err.txt; then
        ok "$(grep 'Error in phase' err.txt)"
    else
        bad "wrong phase: $(cat err.txt | tail -1)"
    fi
    if ls -A | grep -qvE '^(out|err)\.txt$'; then
        bad "left a file behind: $(ls -A | grep -vE '^(out|err)\.txt$')"
    fi
}

if [ $# -gt 0 ] && [ "$1" != "--big" ]; then
    for url in "$@"; do expect_success "$url"; done
else
    expect_success "ftp://ftp.up.pt/debian/README"
    expect_success "ftp://test.rebex.net/readme.txt"
    expect_success "ftp://anonymous:me%40example.com@test.rebex.net/readme.txt"
    [ "$1" = "--big" ] && expect_success "ftp://ftp.up.pt/debian/ls-lR.gz"

    expect_failure "http://ftp.up.pt/debian/README"           "PARSE URL"
    expect_failure "ftp://ftp.up.pt"                          "PARSE URL"   # no path
    expect_failure "ftp://ftp.up.pt/debian/"                  "PARSE URL"   # directory
    expect_failure "ftp://:pass@ftp.up.pt/debian/README"      "PARSE URL"   # empty user
    expect_failure "ftp://ftp.up.pt:21/debian/README"         "PARSE URL"   # port
    expect_failure "ftp://ftp.up.pt/a%0D%0AQUIT"              "PARSE URL"   # CRLF injection
    expect_failure "ftp://ftp.up.pt/a%zz"                     "PARSE URL"   # bad escape
    expect_failure "ftp://no-such-host.invalid/file"          "RESOLVE HOST"
    expect_failure "ftp://demo:errada@test.rebex.net/readme.txt" "LOGIN"
    expect_failure "ftp://ftp.up.pt/debian/nao-existe.txt"    "RETRIEVE"
    expect_failure "ftp://ftp.up.pt/debian"                   "RETRIEVE"
fi

echo
echo "Result: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
