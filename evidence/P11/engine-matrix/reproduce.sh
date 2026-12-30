#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout a36495fea96e21e2e19399d9d846bcbd09a5acae
exec tools/bf bench matrix --profile native
