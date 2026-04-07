#!/usr/bin/env bash
set -eu
cd /mnt/d/SynologyDrive/CURRENT/AI-vibe-os/codes/gpt-verif-git
(sleep 1; printf 'trapinfo
exptest
halt
') | timeout 12s make run