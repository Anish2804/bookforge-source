#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout 71601310cb36f0892907907783f2cd90de35ca7b
exec tools/bf bench builds
