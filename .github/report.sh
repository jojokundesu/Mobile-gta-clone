#!/usr/bin/env bash
# Stores the files of out/ in the repository as loose objects (no commit, no branch) and prints their ids, so that they can be read
# through the API where logs and artifacts cannot be downloaded.
list=
for f in out/*; do
  [ -f "$f" ] || continue
  sha=$(base64 -w0 "$f" | jq -Rs '{content: ., encoding: "base64"}' | gh api "repos/$GITHUB_REPOSITORY/git/blobs" --input - -q .sha) || continue
  list="$list${f##*/}=$sha "
done
echo "::notice title=report::$list"
