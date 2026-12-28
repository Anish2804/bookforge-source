#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout 378eb8ab364fde3db56b75840a0a5d140de46e93
exec tools/bf bench baseline --workload W2
