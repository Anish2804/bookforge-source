#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout 9159801f21c53b9697e7c66d911ce1a00c42451d
exec tools/bf bench matrix --profile native
