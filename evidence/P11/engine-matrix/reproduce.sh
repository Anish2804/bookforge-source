#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout ad2b806f1f9849eed9e2d66ca265b89cbb2dd1cf
exec tools/bf bench matrix --profile native
