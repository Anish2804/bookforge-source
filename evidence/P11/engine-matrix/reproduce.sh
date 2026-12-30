#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout 07b02be8de64bfbd3b0289ae33d8fa5ddd701c22
exec tools/bf bench matrix --profile native
