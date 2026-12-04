#!/bin/sh
# (this fork) Brings a new official release into origin-plus: the official branch (remote "origin", stremio-origin/webos)
# is fetched, local main follows it, and main is merged into origin-plus. It stops at a conflict for a person to settle
# (usually a change of this fork that upstream folded in, or rewrote nearby); nothing is pushed.
#   tools/sync-upstream.sh          check and merge
#   tools/sync-upstream.sh --check  only say whether there is something new
set -e
cd "$(dirname "$0")/.."
[ -z "$(git status --porcelain --untracked-files=no)" ] || { echo "uncommitted changes: commit or stash them first"; exit 1; }
git fetch -q origin --tags
new=$(git rev-list --count main..origin/main)
if [ "$new" = 0 ]; then echo "up to date with the official app ($(git describe --tags --abbrev=0 origin/main 2>/dev/null || git rev-parse --short origin/main))"; exit 0; fi
echo "$new new official commit(s):"; git log --oneline main..origin/main | head -30
[ "$1" = "--check" ] && exit 0
back=$(git rev-parse --abbrev-ref HEAD)
git checkout -q main && git merge -q --ff-only origin/main
git checkout -q origin-plus
if ! git merge --no-edit main; then
  echo; echo "conflicts to settle (then: git add <files> && git commit):"; git diff --name-only --diff-filter=U; exit 2
fi
[ "$back" = origin-plus ] || git checkout -q "$back"
cat <<EOF

merged into origin-plus. Next:
  1. on the build server, its clone on the new main:  git fetch origin && git checkout -q \$(git rev-parse origin/main)
  2. build and install as usual (the patch is: git diff --binary main origin-plus)
  3. test on the TV, then:  git push fork main origin-plus
EOF
