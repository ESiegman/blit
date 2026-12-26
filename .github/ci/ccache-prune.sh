#!/bin/sh
# The ccache entries a run's own save has replaced, deleted (tests.yml's
# build and linux-build, after they save; nightly.yml's caches): every entry of the run's ref
# (main, or the pull request's) whose key starts with PREFIX, but KEEP's.
# main keeps only its latest and each pull request only its own latest,
# so the cache's 10 GB are not filled with ccache states no run restores.
#
#   .github/ci/ccache-prune.sh PREFIX SHA     (the kept key is PREFIX SHA)
#
# Needs GH_TOKEN with actions: write; without it (a fork's pull request)
# it says so and leaves the cache as it is: never a red run.
set -u
prefix=${1:?prefix} keep="$1${2:?sha}"
repo=${GITHUB_REPOSITORY:?} ref=${GITHUB_REF:?}
ids=$(gh api -X GET "repos/$repo/actions/caches" -f key="$prefix" -f ref="$ref" -F per_page=100 \
    --jq ".actions_caches[] | select(.key != \"$keep\") | .id") || { echo "ccache entries not listed: left as they are"; exit 0; }
for id in $ids; do
    gh api -X DELETE "repos/$repo/actions/caches/$id" >/dev/null && echo "deleted ccache entry $id" || echo "ccache entry $id not deleted"
done
echo "kept $keep"
