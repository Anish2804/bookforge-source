#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout 59fe0af40b748786a9670c31b0e8d9037bc612ab
exec tools/bf bench matrix --profile native
