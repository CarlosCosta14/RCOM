#!/bin/bash
# Runs ./download on valid and invalid URLs and shows what was parsed.
# Usage (from download/):  make && bash tests/test_url.sh

BIN=./download

valid=(
  "ftp://ftp.up.pt/pub/gnu/emacs/elisp-manual-21-2.8.tar.gz"
  "ftp://demo:password@test.rebex.net/readme.txt"
  "FTP://ftp.up.pt/readme"
  "ftp://user%40mail:p%3Ass@test.rebex.net/pub/file.txt"
)

invalid=(
  "http://ftp.up.pt/file"            # wrong scheme
  "ftp://ftp.up.pt"                  # no path
  "ftp://ftp.up.pt/"                 # empty path
  "ftp://ftp.up.pt/pub/"             # directory, not a file
  "ftp://:pass@ftp.up.pt/file"       # empty user
  "ftp://ftp.up.pt:21/file"          # port not supported
  "ftp://ftp.up.pt/a%0D%0AQUIT"      # CR/LF injection
  "ftp://ftp.up.pt/a%zz"             # malformed escape
  "ftp://no-such-host.invalid/file"  # parses, but DNS fails
)

for u in "${valid[@]}" "${invalid[@]}"; do
  echo "=== $u"
  $BIN "$u"
  echo "--- exit code: $?"
done
